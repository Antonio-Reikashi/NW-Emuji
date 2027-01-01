// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "original_hle/ee_kernel.hpp"

#include <algorithm>

namespace emuji_bios {
namespace {
using namespace ee_call;
constexpr std::uint32_t kStackReserve = 0x2a0;
constexpr std::uint32_t kMaxSifDescriptors = 32;
constexpr std::size_t kSifHistory = 256;
}

const std::vector<TlbEntry>& bootTlbEntries() {
    static const std::vector<TlbEntry> entries = [] {
        const auto ucab = [](std::uint32_t physical) { return ((physical >> 12) << 6) | 0x3fu; };
        std::vector<TlbEntry> v{
            {0x01ffe000, 0x20000000, 0x00000017, 0x00040017},
            {0x00000000, 0x70000000, 0x80000007, 0x00000001},
            {0x001fe000, 0x30000000, 0x00000001, ucab(0x00100000)},
        };
        for (std::uint32_t va = 0x30200000; va < 0x30800000; va += 0x200000)
            v.push_back({0x001fe000, va, ucab(va - 0x30000000), ucab(va - 0x30000000 + 0x100000)});
        for (std::uint32_t va = 0x30800000; va < 0x32000000; va += 0x800000)
            v.push_back({0x007fe000, va, ucab(va - 0x30000000), ucab(va - 0x30000000 + 0x400000)});
        return v;
    }();
    return entries;
}

std::optional<std::uint32_t> bootTlbTranslate(std::uint32_t va) {
    for (const auto& e : bootTlbEntries()) {
        const std::uint32_t page = ((e.page_mask >> 13) + 1) << 12;
        const std::uint32_t base = e.entry_hi & ~(2 * page - 1);
        if (va < base || va - base >= 2 * page) continue;
        const std::uint32_t lo = (va - base) < page ? e.entry_lo0 : e.entry_lo1;
        if (!(lo & 2u) || (lo & 0x80000000u)) return std::nullopt;
        return ((lo >> 6) << 12) + ((va - base) % page);
    }
    return std::nullopt;
}

std::optional<GsCrtRegisters> videoModeRegisters(std::uint32_t interlace, std::uint32_t mode, std::uint32_t ffmd) {
    struct Row { std::uint32_t mode; GsCrtRegisters r; std::uint64_t syncv_progressive; };
    static constexpr Row rows[] = {
        {0x02, {0x0000000740814504ull, 0, 8, 0x0007f5b61f06f040ull, 0x000000000033a4d8ull, 0x00c7800601a01801ull}, 0x00c7800601a01802ull},
        {0x03, {0x0000000740816504ull, 0, 8, 0x0007f5c21fc83030ull, 0x00000000003484bcull, 0x00a9000502101401ull}, 0x00a9000502101404ull},
        {0x1a, {0x000000134040047aull, 0, 4, 0x000602603002882full, 0x0000000000178a0full, 0x004780000210000aull}, 0},
        {0x50, {0x0000001740410504ull, 0, 4, 0x000402da2003282full, 0x0000000000195a75ull, 0x00c7800001e00009ull}, 0},
        {0x51, {0x00000003402004b2ull, 1, 4, 0x000344200b04182dull, 0x000000000020fb61ull, 0x0150e00201c00005ull}, 0},
        {0x52, {0x00000013402004b2ull, 0, 4, 0x000343110a061847ull, 0x000000000017920eull, 0x00ab400001400005ull}, 0},
        {0x53, {0x0000001740490504ull, 0, 4, 0x000402e02003c827ull, 0x000000000019ca67ull, 0x00a9000002700005ull}, 0},
    };
    for (const auto& row : rows) {
        if (row.mode != mode) continue;
        GsCrtRegisters r = row.r;
        if (mode == 0x02 || mode == 0x03) {
            r.smode2 = (interlace & 1) ? (1u | ((ffmd & 1) << 1)) : 0u;
            if (!(interlace & 1)) r.syncv = row.syncv_progressive;
        }
        return r;
    }
    return std::nullopt;
}

const EeSemaphore* EeKernel::semaphore(std::uint32_t id) const noexcept {
    return id < kEeSemaMax && semas_[id] ? &*semas_[id] : nullptr;
}

std::vector<EeHandler> EeKernel::handlers(EeHandlerKind kind, std::uint32_t cause) const {
    if (kind == EeHandlerKind::Intc) return cause < kEeIntcCauses ? intc_[cause] : std::vector<EeHandler>{};
    return cause < kEeDmacCauses ? dmac_[cause] : std::vector<EeHandler>{};
}

void EeKernel::wake(std::uint32_t thread_id, std::uint32_t v0) {
    auto* t = threadPtr(thread_id);
    t->wait_type = 0;
    t->wait_id = 0;
    t->pending_v0 = v0;
    makeReady(thread_id);
    need_resched_ = true;
}

EeKernelResult EeKernel::threadService(const Call& call) {
    switch (call.number) {
    case ThreadSleep: {
        auto* t = threadPtr(current_);
        if (!t) return finish(call, kEeError);
        if (t->wakeup_count) { --t->wakeup_count; return finish(call, current_); }
        if (inHandler()) { diagnose(call.number, "sleep inside a guest handler"); return finish(call, kEeError); }
        t->state = EeThreadState::Waiting;
        t->wait_type = 1;
        t->wait_id = 0;
        return blockCurrent(call);
    }
    case ThreadWakeup: case ThreadWakeupIrq: {
        const std::uint32_t id = call.arg(0);
        auto* t = threadPtr(id);
        if (!t || t->state == EeThreadState::Dormant) return finish(call, kEeError);
        if (id == current_) {
            if (call.number == ThreadWakeupIrq && inHandler()) { ++t->wakeup_count; return finish(call, id); }
            return finish(call, kEeError);
        }
        if (t->state == EeThreadState::Waiting && t->wait_type == 1) {
            const bool before = need_resched_;
            wake(id, id);
            if (call.number == ThreadWakeupIrq && !inHandler()) { need_resched_ = before; deferred_resched_ = true; }
        } else {
            ++t->wakeup_count;
        }
        return finish(call, id);
    }
    case ThreadWakeupCancel: case ThreadWakeupCancelIrq: {
        const std::uint32_t id = call.arg(0) ? call.arg(0) : current_;
        auto* t = threadPtr(id);
        if (!t) return finish(call, 0);
        const std::uint32_t old = t->wakeup_count;
        t->wakeup_count = 0;
        return finish(call, old);
    }
    case ThreadSuspend: case ThreadSuspendIrq: {
        const std::uint32_t id = call.arg(0);
        auto* t = threadPtr(id);
        if (!t || id == current_ || t->state == EeThreadState::Dormant || t->suspended) return finish(call, kEeError);
        t->suspended = true;
        if (t->state == EeThreadState::Ready) unready(id);
        return finish(call, id);
    }
    case ThreadResume: case ThreadResumeIrq: {
        const std::uint32_t id = call.arg(0);
        auto* t = threadPtr(id);
        if (!t || !t->suspended) return finish(call, kEeError);
        t->suspended = false;
        if (t->state == EeThreadState::Ready) {
            makeReady(id);
            if (call.number == ThreadResumeIrq && !inHandler()) deferred_resched_ = true;
            else need_resched_ = true;
        }
        return finish(call, id);
    }
    case ThreadCreate: {
        const auto w = readWords(call.arg(0), 9);
        if (!w) { diagnose(call.number, "unreadable thread parameter block"); return finish(call, kEeError); }
        const auto entry = (*w)[1], stack = (*w)[2], size = (*w)[3], priority = (*w)[5];
        if (entry == 0 || (entry & 3u) || size < 0x30 || size >= 0x80000000u || priority >= 128) {
            diagnose(call.number, "ThreadCreate parameters out of range");
            return finish(call, kEeError);
        }
        std::uint32_t id = 0;
        if (thread_id_fresh_ < kEeThreadMax) id = thread_id_fresh_++;
        else if (!thread_ids_freed_.empty()) { id = thread_ids_freed_.front(); thread_ids_freed_.pop_front(); }
        if (!id || threads_[id]) return finish(call, kEeError);
        EeThread t;
        t.id = id;
        t.entry = entry;
        t.stack = stack;
        t.stack_size = size;
        t.gp = (*w)[4];
        t.initial_priority = t.current_priority = priority;
        t.attr = (*w)[7];
        t.option = (*w)[8];
        threads_[id] = t;
        return finish(call, id);
    }
    case ThreadDelete: {
        auto* t = threadPtr(call.arg(0));
        if (!t || t->id == current_ || t->state != EeThreadState::Dormant) return finish(call, kEeError);
        threads_[t->id].reset();
        thread_ids_freed_.push_back(call.arg(0));
        return finish(call, call.arg(0));
    }
    case ThreadStart: {
        auto* t = threadPtr(call.arg(0));
        if (!t || t->state != EeThreadState::Dormant) return finish(call, kEeError);
        t->fresh = true;
        t->suspended = false;
        t->start_arg = call.arg(1);
        t->current_priority = t->initial_priority;
        t->wait_type = t->wait_id = 0;
        makeReady(t->id);
        need_resched_ = true;
        return finish(call, t->id);
    }
    case ThreadExit:
    case ThreadExitDelete: {
        if (inHandler()) return halt(call.number, "ThreadExit from a guest handler");
        auto* t = threadPtr(current_);
        t->state = EeThreadState::Dormant;
        t->current_priority = t->initial_priority;
        t->run_cycles += host_.cycles() - t->dispatched_at;
        if (call.number == ThreadExitDelete && current_ != 1) { threads_[current_].reset(); thread_ids_freed_.push_back(current_); }
        current_ = 0;
        return dispatchNext();
    }
    case ThreadTerminate:
    case ThreadTerminateIrq: {
        const auto id = call.arg(0);
        auto* t = threadPtr(id);
        if (!t || id == current_ || t->state == EeThreadState::Dormant) return finish(call, kEeError);
        unready(id);
        for (auto& s : semas_)
            if (s) s->waiters.erase(std::remove(s->waiters.begin(), s->waiters.end(), id), s->waiters.end());
        t->state = EeThreadState::Dormant;
        t->suspended = false;
        t->pending_v0.reset();
        t->wait_type = t->wait_id = 0;
        t->wakeup_count = 0;
        t->current_priority = t->initial_priority;
        return finish(call, id);
    }
    case ThreadPrioritySet:
    case ThreadPrioritySetIrq: {
        const auto id = call.arg(0) == 0 ? current_ : call.arg(0);
        auto* t = threadPtr(id);
        const auto priority = call.arg(1);
        if (!t || priority >= 128) return finish(call, kEeError);
        const auto previous = t->current_priority;
        if (t->state == EeThreadState::Ready) {
            unready(id);
            t->current_priority = priority;
            makeReady(id);
        } else {
            t->current_priority = priority;
        }
        need_resched_ = true;
        if (id == current_ && call.number == ThreadPrioritySet) { yield_equal_ = true; t->dispatched = true; }
        return finish(call, previous);
    }
    case ThreadRotate:
    case ThreadRotateIrq: {
        const auto priority = call.arg(0);
        if (priority >= 128) return finish(call, kEeError);
        auto& queue = ready_[priority];
        const auto* self = thread(current_);
        if (call.number == ThreadRotate && !inHandler() && self && self->current_priority == priority) {
            if (!queue.empty()) { need_resched_ = true; yield_equal_ = true; }
        } else if (queue.size() > 1) {
            queue.push_back(queue.front());
            queue.pop_front();
            need_resched_ = true;
        }
        return finish(call, priority);
    }
    case ThreadSelf:
    case ThreadSelfIrq:
        return finish(call, current_);
    case ThreadQuery:
    case ThreadQueryIrq: {
        const auto id = call.arg(0) == 0 ? current_ : call.arg(0);
        const auto* t = thread(id);
        if (!t && std::find(thread_ids_freed_.begin(), thread_ids_freed_.end(), id) != thread_ids_freed_.end()) return finish(call, 0);
        if (!t) return finish(call, kEeError);
        const auto status = threadStatus(*t);
        if (call.arg(1) != 0) {
            const std::vector<std::uint32_t> words = {status, t->entry, t->stack, t->stack_size,
                t->gp, t->initial_priority, t->current_priority, t->attr, t->option,
                t->wait_type, t->wait_id, t->wakeup_count};
            if (!writeWords(call.arg(1), words)) return finish(call, kEeError);
        }
        return finish(call, status);
    }
    default:
        return unsupported(call, "thread call");
    }
}

EeKernelResult EeKernel::semaService(const Call& call) {
    if (call.number == SemaCreate) {
        const auto w = readWords(call.arg(0), 6);
        if (!w) { diagnose(call.number, "unreadable semaphore parameter block"); return finish(call, kEeError); }
        const auto max = (*w)[1], init = (*w)[2];
        if (max >= 0x80000000u || (max != 0 && init > max)) {
            diagnose(call.number, "SemaCreate requires init_count <= max_count");
            return finish(call, kEeError);
        }
        std::uint32_t id = 0;
        while (id < kEeSemaMax && semas_[id]) ++id;
        if (id == kEeSemaMax) return finish(call, kEeError);
        EeSemaphore s;
        s.id = id;
        s.count = s.init_count = init;
        s.max_count = max;
        s.attr = (*w)[4];
        s.option = (*w)[5];
        semas_[id] = std::move(s);
        return finish(call, id);
    }
    const auto id = call.arg(0);
    if (id >= kEeSemaMax || !semas_[id]) return finish(call, kEeError);
    auto& s = *semas_[id];
    switch (call.number) {
    case SemaDelete: {
        const auto waiters = s.waiters;
        semas_[id].reset();
        for (const auto tid : waiters) wake(tid, kEeError);
        return finish(call, id);
    }
    case SemaSignal:
    case SemaSignalIrq: {
        const bool woke = !s.waiters.empty();
        if (woke) {
            const auto tid = s.waiters.front();
            s.waiters.pop_front();
            wake(tid, id);
        } else if (s.count < 0x7fffffffu) {
            ++s.count;
        }
        auto result = finish(call, id);
        if (woke && call.number == SemaSignal) result.cycles = kSemaSignalWakeCycles;
        return result;
    }
    case SemaWait:
        if (s.count > 0) { --s.count; return finish(call, id); }
        if (inHandler()) {
            diagnose(call.number, "SemaWait would block inside a guest handler");
            return finish(call, kEeError);
        }
        {
            auto* t = threadPtr(current_);
            t->state = EeThreadState::Waiting;
            t->wait_type = 2;
            t->wait_id = id;
            s.waiters.push_back(current_);
        }
        return blockCurrent(call);
    case SemaPoll:
    case SemaPollIrq:
        if (s.count == 0) return finish(call, kEeError);
        --s.count;
        return finish(call, id);
    case SemaQuery:
    case SemaQueryIrq: {
        const auto out = call.arg(1);
        if (!write32(out, s.count) || !write32(out + 4, s.max_count) ||
            !write32(out + 12, static_cast<std::uint32_t>(s.waiters.size())) ||
            !write32(out + 16, s.attr) || !write32(out + 20, s.option))
            return finish(call, kEeError);
        return finish(call, id);
    }
    default:
        return unsupported(call, "semaphore call");
    }
}

EeKernelResult EeKernel::handlerService(const Call& call) {
    const bool intc = call.number == IntcHandlerAdd || call.number == IntcHandlerRemove ||
        call.number == IntcCauseEnable || call.number == IntcCauseDisable ||
        call.number == IntcCauseEnableIrq || call.number == IntcCauseDisableIrq;
    const auto limit = intc ? kEeIntcCauses : kEeDmacCauses;
    const auto cause = call.arg(0);
    if (cause >= limit) return finish(call, kEeError);
    auto& chain = intc ? intc_[cause] : dmac_[cause];
    switch (call.number) {
    case IntcHandlerAdd:
    case DmacHandlerAdd: {
        const auto function = call.arg(1);
        if (function == 0 || (function & 3u)) return finish(call, kEeError);
        EeHandler h;
        h.id = next_handler_id_++;
        h.kind = intc ? EeHandlerKind::Intc : EeHandlerKind::Dmac;
        h.cause = cause;
        h.function = function;
        h.gp = static_cast<std::uint32_t>(host_.gpr(28));
        h.arg = call.arg(3);
        if (call.arg(2) == 0) chain.insert(chain.begin(), h);
        else chain.push_back(h);
        return finish(call, h.id);
    }
    case IntcHandlerRemove:
    case DmacHandlerRemove: {
        const auto found = std::find_if(chain.begin(), chain.end(),
            [&](const EeHandler& h) { return h.id == call.arg(1); });
        if (found == chain.end()) return finish(call, kEeError);
        chain.erase(found);
        return finish(call, static_cast<std::uint32_t>(chain.size()));
    }
    default: {
        const bool enable = call.number == IntcCauseEnable || call.number == IntcCauseEnableIrq ||
            call.number == DmacCauseEnable || call.number == DmacCauseEnableIrq;
        const auto mask = intc ? host_.intcMask() : host_.dmacMask();
        const auto bit = 1u << cause;
        const auto updated = enable ? (mask | bit) : (mask & ~bit);
        if (updated != mask) {
            if (intc) host_.setIntcMask(updated); else host_.setDmacMask(updated);
        }
        return finish(call, updated != mask ? 1u : 0u);
    }
    }
}

void EeKernel::armAlarmTimer() {
    const std::uint32_t now = host_.timer3Count() & 0xffffu;
    std::uint32_t best = 0x20000u;
    for (const auto& al : alarms_) {
        if (!al.used) continue;
        std::uint32_t d = (al.target - now) & 0xffffu;
        if (d == 0) d = 0x10000u;
        if (d < best) { best = d; alarm_compare_ = al.target; }
    }
    host_.setTimer3Compare(alarm_compare_, best != 0x20000u);
}

EeKernelResult EeKernel::alarmService(const Call& call) {
    if (call.number == AlarmSet || call.number == AlarmSetIrq) {
        for (std::uint32_t id = 0; id < alarms_.size(); ++id) {
            auto& al = alarms_[id];
            if (al.used || al.held) continue;
            const std::uint32_t now = host_.timer3Count() & 0xffffu;
            al = {true, (now + (call.arg(0) & 0xffffu)) & 0xffffu, now, call.arg(1), call.arg(2), true};
            armAlarmTimer();
            return finish(call, id);
        }
        return finish(call, kEeError);
    }
    const std::uint32_t id = call.arg(0);
    if (id >= alarms_.size() || !alarms_[id].held) return finish(call, kEeError);
    alarms_[id].held = false;
    const std::uint32_t elapsed = (host_.timer3Count() - alarms_[id].set_count) & 0xffffu;
    if (call.number == AlarmReleaseIrq) {
        if (const auto head = earliestAlarm()) alarms_[*head].used = false;
        return finish(call, elapsed);
    }
    alarms_[id].used = false;
    armAlarmTimer();
    return finish(call, elapsed);
}

std::optional<std::uint32_t> EeKernel::earliestAlarm() const {
    const std::uint32_t now = host_.timer3Count() & 0xffffu;
    std::uint32_t best = 0x20000u;
    std::optional<std::uint32_t> found;
    for (std::uint32_t id = 0; id < alarms_.size(); ++id) {
        if (!alarms_[id].used) continue;
        std::uint32_t d = (alarms_[id].target - now) & 0xffffu;
        if (d == 0) d = 0x10000u;
        if (d < best) { best = d; found = id; }
    }
    return found;
}

EeKernelResult EeKernel::sifService(const Call& call) {
    switch (call.number) {
    case SifDmaQueue:
    case -SifDmaQueue: {
        const auto count = call.arg(1);
        if (count == 0 || count > kMaxSifDescriptors) return finish(call, 0u);
        const auto w = readWords(call.arg(0), count * 4);
        if (!w) { diagnose(call.number, "unreadable SIF DMA descriptor array"); return finish(call, 0u); }
        std::vector<SifDmaDescriptor> descriptors(count);
        for (std::uint32_t i = 0; i < count; ++i)
            descriptors[i] = {(*w)[i * 4], (*w)[i * 4 + 1], (*w)[i * 4 + 2], (*w)[i * 4 + 3]};
        const auto ticket = host_.sifQueueDma(descriptors);
        if (!ticket) return finish(call, 0u);
        const auto id = next_sif_id_;
        next_sif_id_ = next_sif_id_ >= 0x7fffffffu ? 1u : next_sif_id_ + 1;
        sif_transfers_.push_back({id, *ticket});
        if (sif_transfers_.size() > kSifHistory) sif_transfers_.pop_front();
        return finish(call, id);
    }
    case SifDmaStatus:
    case -SifDmaStatus: {
        const auto found = std::find_if(sif_transfers_.begin(), sif_transfers_.end(),
            [&](const SifTransfer& t) { return t.id == call.arg(0); });
        if (found == sif_transfers_.end()) return finish(call, kEeError);
        switch (host_.sifDmaState(found->ticket)) {
        case SifDmaState::Queued: return finish(call, 1u);
        case SifDmaState::Active: return finish(call, 0u);
        case SifDmaState::Complete: break;
        }
        sif_transfers_.erase(found);
        return finish(call, kEeError);
    }
    case SifReceiveArm:
    case -SifReceiveArm:
        host_.sifArmReceive();
        return finish(call, 0x184);
    case SifDmaHalt:
        host_.sifHaltDma();
        return finish(call, std::nullopt);
    case SifRegWrite:
    case SifRegRead: {
        const auto selector = call.arg(0);
        if (selector >= 0x80000000u && selector <= 0x80000002u) {
            auto& key = sif_keys_[selector - 0x80000000u];
            if (call.number == SifRegRead) return finish(call, key);
            key = call.arg(1);
            return finish(call, 1u);
        }
        if (selector >= 1 && selector <= 4) {
            if (call.number == SifRegWrite)
                return finish(call, host_.setSifRegister(selector, call.arg(1)) ? 1u : kEeError);
            const auto value = host_.sifRegister(selector);
            if (!value) return halt(call.number, "host failed to read a SIF register");
            return finish(call, *value);
        }
        return unsupported(call, "SIF register selector outside 1..4 and 0x80000000..02");
    }
    default:
        return unsupported(call, "SIF call");
    }
}

EeKernelResult EeKernel::setupService(const Call& call) {
    if (call.number == HeapEndQuery) return finish(call, heap_end_);
    if (inHandler()) return halt(call.number, "thread/heap setup from a guest handler");
    auto* main = threadPtr(current_);
    if (call.number == HeapSetup) {
        const auto base = call.arg(0), size = call.arg(1);
        heap_end_ = static_cast<std::int32_t>(size) < 0 ? main->stack : base + size;
        return finish(call, heap_end_);
    }
    const auto gp = call.arg(0), size = call.arg(2), args = call.arg(3), root = call.arg(4);
    auto stack = call.arg(1);
    if (stack == 0xffffffffu) stack = config_.ram_bytes - size;
    if (size < kStackReserve + 0x10 || static_cast<std::uint64_t>(stack) + size > 0xffffffffull) {
        diagnose(call.number, "MainStackSetup stack too small or wraps");
        return finish(call, kEeError);
    }
    if (args != 0) {
        const auto count = std::min<std::size_t>(launch_args_.size(), 15);
        std::vector<std::uint8_t> block(4 + 16 * 4, 0);
        auto put = [&](std::size_t at, std::uint32_t v) {
            for (unsigned b = 0; b < 4; ++b) block[at + b] = static_cast<std::uint8_t>(v >> (8 * b));
        };
        put(0, static_cast<std::uint32_t>(count));
        for (std::size_t i = 0; i < count; ++i) {
            const auto text = launch_args_[i].substr(0, 255);
            put(4 + i * 4, args + static_cast<std::uint32_t>(block.size()));
            block.insert(block.end(), text.begin(), text.end());
            block.push_back(0);
        }
        if (!host_.writeMemory(args, block.data(), block.size())) return finish(call, kEeError);
    }
    main->gp = gp;
    main->stack = stack;
    main->stack_size = size;
    main->root = root;
    return finish(call, stack + size - kStackReserve);
}

EeKernelResult EeKernel::programExecute(const Call& call) {
    if (inHandler()) return halt(call.number, "ProgramExecute from a guest handler");
    const auto entry = call.arg(0), gp = call.arg(1), argc = call.arg(2), argv = call.arg(3);
    if (entry == 0 || (entry & 3u) || argc > 16) return finish(call, kEeError);
    std::vector<std::string> arguments;
    for (std::uint32_t i = 0; i < argc; ++i) {
        const auto pointer = read32(argv + 4 * i);
        const auto text = pointer ? readString(*pointer, 256) : std::nullopt;
        if (!text) { diagnose(call.number, "unreadable ProgramExecute argv"); return finish(call, kEeError); }
        arguments.push_back(*text);
    }
    launch_args_ = std::move(arguments);
    host_.flushCache(0);
    host_.flushCache(2);
    resetProgramState();
    return startProgram(entry, gp, false);
}

EeKernelResult EeKernel::debugPortService(const Call& call) {
    constexpr std::uint32_t kFirstSocket = 5;
    const auto op = call.arg(0), record = call.arg(1);
    switch (op) {
    case 1: {
        const auto w = readWords(record, 3);
        if (!w) return finish(call, kEeError);
        for (const auto& s : debug_ports_)
            if (s && s->protocol == (*w)[0]) return finish(call, 0xfffffffdu);
        const auto slot = std::find_if(debug_ports_.begin(), debug_ports_.end(), [](const auto& s) { return !s; });
        if (slot == debug_ports_.end()) return finish(call, 0xfffffffcu);
        *slot = DebugPortSocket{(*w)[0], (*w)[1], (*w)[2]};
        return finish(call, kFirstSocket + static_cast<std::uint32_t>(slot - debug_ports_.begin()));
    }
    case 2:
    case 3: {
        const auto socket = read32(record);
        if (!socket) return finish(call, kEeError);
        const auto index = *socket - kFirstSocket;
        if (*socket < kFirstSocket || index >= debug_ports_.size() || !debug_ports_[index])
            return finish(call, 0xfffffffeu);
        if (op == 3) return finish(call, 0xfffffff6u);
        debug_ports_[index].reset();
        return finish(call, 1u);
    }
    default:
        diagnose(call.number, "DebugPortCall operation " + std::to_string(op) + " not implemented");
        return finish(call, kEeError);
    }
}

}
