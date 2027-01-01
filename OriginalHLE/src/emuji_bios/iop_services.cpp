// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "emuji_bios/iop_kernel.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace emuji_bios {
namespace {

using K = IopKernel;
constexpr std::uint32_t kErr = 0xFFFFFFFFu;
constexpr std::uint32_t E(std::int32_t v) { return static_cast<std::uint32_t>(v); }
constexpr std::int32_t KE_ILLEGAL_CONTEXT = -100, KE_CPUDI = -102, KE_INTRDISABLE = -103, KE_FOUND_HANDLER = -104,
    KE_NOTFOUND_HANDLER = -105, KE_NO_TIMER = -150, KE_ILLEGAL_TIMERID = -151, KE_NO_MEMORY = -400,
    KE_UNKNOWN_THID = -407, KE_UNKNOWN_SEMID = -408, KE_UNKNOWN_EVFID = -409, KE_NOT_DORMANT = -414, KE_DORMANT = -413,
    KE_RELEASE_WAIT = -418, KE_SEMA_ZERO = -419, KE_SEMA_OVF = -420, KE_EVF_COND = -421, KE_WAIT_DELETE = -425,
    KE_ILLEGAL_MODE = -405, KE_EVF_MULTI = -422, KE_EVF_ILPAT = -423;
constexpr std::uint32_t kFileStructs = 0x6300, kCtypeTable = 0x6600, kInternalData = 0x6700;
constexpr std::uint64_t kIopClockHz = 36864000;
constexpr std::uint32_t kIopIrqWakeupCallCycles = 101;
constexpr std::uint32_t kSmflag = 0x1D000030;

std::uint32_t chBase(std::uint32_t ch) { return ch < 7 ? 0x1F801080 + ch * 0x10 : 0x1F801500 + (ch - 7) * 0x10; }
std::uint32_t counterBase(std::uint32_t c) { return c < 3 ? 0x1F801100 + c * 0x10 : 0x1F801480 + (c - 3) * 0x10; }
std::uint32_t counterLine(std::uint32_t c) { static const std::uint32_t l[6] = {4, 5, 6, 14, 15, 16}; return l[c % 6]; }

std::uint32_t a(K& k, unsigned i) { return k.arg(i); }
void ret(K& k, std::uint32_t v) { k.serviceReturn(v); }
std::uint32_t self(K& k) { return k.current_; }
std::uint32_t tid(K& k, std::uint32_t id) { return id ? id : k.current_; }

bool evfSatisfied(std::uint32_t bits, std::uint32_t want, std::uint32_t mode) {
    return (mode & 1) ? (bits & want) != 0 : (bits & want) == want;
}

void evfCheck(K& k, std::uint32_t id) {
    auto it = k.evfs_.find(id);
    if (it == k.evfs_.end()) return;
    auto& ev = it->second;
    for (auto w = ev.waiters.begin(); w != ev.waiters.end();) {
        auto t = k.threads_.find(*w);
        if (t == k.threads_.end() || t->second.wait != K::WaitKind::EventFlag) { w = ev.waiters.erase(w); continue; }
        if (!evfSatisfied(ev.bits, t->second.evf_bits, t->second.evf_mode)) { ++w; continue; }
        if (t->second.evf_res) k.wr32(t->second.evf_res, ev.bits);
        if (t->second.evf_mode & 0x10) ev.bits = 0;
        const std::uint32_t th = *w;
        w = ev.waiters.erase(w);
        k.wake(th, 0);
    }
}

void removeWaiter(K& k, std::uint32_t th) {
    for (auto& [id, s] : k.semas_) s.waiters.erase(std::remove(s.waiters.begin(), s.waiters.end(), th), s.waiters.end());
    for (auto& [id, e] : k.evfs_) e.waiters.erase(std::remove(e.waiters.begin(), e.waiters.end(), th), e.waiters.end());
    for (auto& [id, m] : k.mailboxes_) m.waiters.erase(std::remove(m.waiters.begin(), m.waiters.end(), th), m.waiters.end());
    for (auto& v : k.vblank_waiters_) v.erase(std::remove(v.begin(), v.end(), th), v.end());
    k.timers_.erase(std::remove_if(k.timers_.begin(), k.timers_.end(), [th](const K::Timer& t) { return t.kind == 0 && t.thread == th; }), k.timers_.end());
}

void thCreate(K& k) {
    const std::uint32_t p = a(k, 0);
    const std::uint32_t id = k.createThread(k.rd32(p), k.rd32(p + 8), k.rd32(p + 12), k.rd32(p + 16), k.host_.gpr(28), k.rd32(p + 4));
    ret(k, id ? id : E(KE_NO_MEMORY));
}
void thDelete(K& k) {
    auto t = k.threads_.find(a(k, 0));
    if (t == k.threads_.end()) return ret(k, E(KE_UNKNOWN_THID));
    if (t->second.state != K::ThState::Dormant) return ret(k, E(KE_NOT_DORMANT));
    k.freeBlock(t->second.stack);
    k.threads_.erase(t);
    ret(k, 0);
}
void thStart(K& k) {
    auto t = k.threads_.find(a(k, 0));
    if (t == k.threads_.end()) return ret(k, E(KE_UNKNOWN_THID));
    if (t->second.state != K::ThState::Dormant) return ret(k, E(KE_NOT_DORMANT));
    ret(k, 0);
    k.startThread(t->first, a(k, 1));
}
void thExit(K& k) { k.threadExit(false); }
void thExitDelete(K& k) {
    const std::uint32_t id = k.current_;
    k.threadExit(false);
    if (auto t = k.threads_.find(id); t != k.threads_.end()) { k.freeBlock(t->second.stack); k.threads_.erase(t); }
}
void thTerminate(K& k) {
    auto t = k.threads_.find(a(k, 0));
    if (t == k.threads_.end()) return ret(k, E(KE_UNKNOWN_THID));
    removeWaiter(k, t->first);
    k.unready(t->first);
    if (t->second.has_context) { k.host_.dropContext(t->first); t->second.has_context = false; }
    t->second.state = K::ThState::Dormant;
    t->second.conts.clear(); t->second.host_resume = {};
    ret(k, 0);
}
void thChangePrio(K& k) {
    auto t = k.threads_.find(tid(k, a(k, 0)));
    if (t == k.threads_.end()) return ret(k, E(KE_UNKNOWN_THID));
    std::uint32_t p = a(k, 1);
    if (!p) p = t->second.init_prio;
    t->second.prio = std::clamp<std::uint32_t>(p, 1, 126);
    if (t->second.state == K::ThState::Ready) { k.unready(t->first); k.makeReady(t->first); }
    ret(k, 0);
}
void thRotate(K& k) {
    ret(k, 0);
    K::Thread* c = k.cur();
    if (!c || k.in_interrupt_) return;
    std::uint32_t p = a(k, 0);
    if (!p) p = c->prio;
    if (p != c->prio) {
        auto& q = k.ready_[p & 127];
        if (!q.empty()) { q.push_back(q.front()); q.pop_front(); }
        return;
    }
    if (k.ready_[p & 127].empty()) return;
    k.saveCurrent();
    k.current_ = 0;
    k.makeReady(c->id);
}
void thReleaseWait(K& k) {
    auto t = k.threads_.find(a(k, 0));
    if (t == k.threads_.end()) return ret(k, E(KE_UNKNOWN_THID));
    if (t->second.state != K::ThState::Waiting) return ret(k, E(-416));
    removeWaiter(k, t->first);
    k.wake(t->first, E(KE_RELEASE_WAIT));
    ret(k, 0);
}
void thGetId(K& k) { ret(k, k.in_interrupt_ ? E(KE_ILLEGAL_CONTEXT) : self(k)); }
void thRefer(K& k) {
    auto t = k.threads_.find(tid(k, a(k, 0)));
    if (t == k.threads_.end()) return ret(k, E(KE_UNKNOWN_THID));
    const K::Thread& x = t->second;
    const std::uint32_t p = a(k, 1);
    std::uint32_t wt = 0;
    switch (x.wait) { case K::WaitKind::Sleep: wt = 1; break; case K::WaitKind::Delay: wt = 2; break; case K::WaitKind::Sema: wt = 3; break; case K::WaitKind::EventFlag: wt = 4; break; default: break; }
    const std::uint32_t v[17] = {x.attr, x.option, k.threadStatusWord(x), x.entry, x.stack, x.stack_size, x.gp, x.init_prio, x.prio, wt, x.wait_id, x.wakeups, 0, 0, 0, 0, 0};
    if (p) for (std::uint32_t i = 0; i < 17; ++i) k.wr32(p + i * 4, v[i]);
    ret(k, 0);
}
void thSleep(K& k) {
    K::Thread* t = k.cur();
    if (!t) return ret(k, E(KE_ILLEGAL_CONTEXT));
    if (t->wakeups) { --t->wakeups; return ret(k, 0); }
    k.blockCurrent(K::WaitKind::Sleep, 0);
}
void thWakeup(K& k) {
    if (k.in_interrupt_) k.intr_extra_cycles_ += kIopIrqWakeupCallCycles;
    auto t = k.threads_.find(a(k, 0));
    if (t == k.threads_.end()) return ret(k, E(KE_UNKNOWN_THID));
    if (t->second.state == K::ThState::Dormant) return ret(k, E(KE_DORMANT));
    if (t->second.state == K::ThState::Waiting && t->second.wait == K::WaitKind::Sleep) k.wake(t->first, 0);
    else ++t->second.wakeups;
    ret(k, 0);
}
void thCancelWakeup(K& k) {
    auto t = k.threads_.find(tid(k, a(k, 0)));
    if (t == k.threads_.end()) return ret(k, E(KE_UNKNOWN_THID));
    const std::uint32_t n = t->second.wakeups;
    t->second.wakeups = 0;
    ret(k, n);
}
std::uint64_t usecToClock(std::uint64_t us) { return us * kIopClockHz / 1000000; }
void thDelay(K& k) {
    K::Thread* t = k.cur();
    if (!t) return ret(k, E(KE_ILLEGAL_CONTEXT));
    K::Timer tm; tm.kind = 0; tm.thread = t->id; tm.due = k.host_.cycles() + std::max<std::uint64_t>(usecToClock(a(k, 0)), 1);
    const std::uint32_t id = k.addTimer(tm);
    k.blockCurrent(K::WaitKind::Delay, id);
}
void thGetSystemTime(K& k) {
    const std::uint64_t c = k.host_.cycles();
    k.wr32(a(k, 0), static_cast<std::uint32_t>(c)); k.wr32(a(k, 0) + 4, static_cast<std::uint32_t>(c >> 32));
    ret(k, 0);
}
void thSetAlarm(K& k) {
    const std::uint32_t clk = a(k, 0);
    for (const auto& t : k.timers_)
        if (t.kind == 1 && t.func == a(k, 1) && t.arg == a(k, 2)) return ret(k, E(KE_FOUND_HANDLER));
    K::Timer tm; tm.kind = 1; tm.func = a(k, 1); tm.arg = a(k, 2); tm.gp = k.host_.gpr(28);
    tm.due = k.host_.cycles() + std::max<std::uint32_t>(k.rd32(clk), 1);
    k.addTimer(tm);
    ret(k, 0);
}
void thCancelAlarm(K& k) {
    const std::uint32_t f = a(k, 0), arg = a(k, 1);
    for (const auto& t : k.timers_) if (t.kind == 1 && t.func == f && t.arg == arg) { k.removeTimer(t.id); return ret(k, 0); }
    ret(k, E(KE_NOTFOUND_HANDLER));
}
void thUSec2Clock(K& k) {
    const std::uint64_t c = usecToClock(a(k, 0));
    k.wr32(a(k, 1), static_cast<std::uint32_t>(c)); k.wr32(a(k, 1) + 4, static_cast<std::uint32_t>(c >> 32));
    ret(k, 0);
}
void thClock2USec(K& k) {
    const std::uint64_t c = k.rd32(a(k, 0)) | (std::uint64_t(k.rd32(a(k, 0) + 4)) << 32);
    const std::uint64_t us = c * 1000000 / kIopClockHz;
    if (a(k, 1)) k.wr32(a(k, 1), static_cast<std::uint32_t>(us / 1000000));
    if (a(k, 2)) k.wr32(a(k, 2), static_cast<std::uint32_t>(us % 1000000));
    ret(k, 0);
}
void thCurPrio(K& k) { K::Thread* t = k.cur(); ret(k, t ? t->prio : E(KE_ILLEGAL_CONTEXT)); }
void zero(K& k) { ret(k, 0); }

void evCreate(K& k) {
    const std::uint32_t p = a(k, 0);
    K::EventFlag e; e.attr = k.rd32(p); e.option = k.rd32(p + 4); e.bits = e.init = k.rd32(p + 8);
    const std::uint32_t id = k.next_sync_id_++;
    k.evfs_[id] = e;
    ret(k, id);
}
void evDelete(K& k) {
    auto e = k.evfs_.find(a(k, 0));
    if (e == k.evfs_.end()) return ret(k, E(KE_UNKNOWN_EVFID));
    for (std::uint32_t w : e->second.waiters) k.wake(w, E(KE_WAIT_DELETE));
    k.evfs_.erase(e);
    ret(k, 0);
}
bool evIrqOnly(K& k) {
    if (k.in_interrupt_) return false;
    if (!k.evf_irq_thread_logged_++) k.emit("evf-irq-call-from-thread", k.host_.gpr(31));
    ret(k, E(KE_ILLEGAL_CONTEXT));
    return true;
}
bool evBadWait(K& k, std::uint32_t want, std::uint32_t mode) {
    if (!want) { ret(k, E(KE_EVF_ILPAT)); return true; }
    if (mode & ~0x11u) { ret(k, E(KE_ILLEGAL_MODE)); return true; }
    return false;
}
void evSet(K& k) {
    auto e = k.evfs_.find(a(k, 0));
    if (e == k.evfs_.end()) return ret(k, E(KE_UNKNOWN_EVFID));
    e->second.bits |= a(k, 1);
    ret(k, 0);
    evfCheck(k, e->first);
}
void evClear(K& k) {
    auto e = k.evfs_.find(a(k, 0));
    if (e == k.evfs_.end()) return ret(k, E(KE_UNKNOWN_EVFID));
    e->second.bits &= a(k, 1);
    ret(k, 0);
}
void evWait(K& k) {
    if (k.in_interrupt_) return ret(k, E(KE_ILLEGAL_CONTEXT));
    auto e = k.evfs_.find(a(k, 0));
    if (e == k.evfs_.end()) return ret(k, E(KE_UNKNOWN_EVFID));
    const std::uint32_t want = a(k, 1), mode = a(k, 2), res = a(k, 3);
    if (evBadWait(k, want, mode)) return;
    if (!(e->second.attr & 2) && !e->second.waiters.empty()) return ret(k, E(KE_EVF_MULTI));
    if (evfSatisfied(e->second.bits, want, mode)) {
        if (res) k.wr32(res, e->second.bits);
        if (mode & 0x10) e->second.bits = 0;
        return ret(k, 0);
    }
    K::Thread* t = k.cur();
    if (!t) return ret(k, E(KE_ILLEGAL_CONTEXT));
    t->evf_bits = want; t->evf_mode = mode; t->evf_res = res;
    e->second.waiters.push_back(t->id);
    k.blockCurrent(K::WaitKind::EventFlag, e->first);
}
void evPoll(K& k) {
    if (k.in_interrupt_) return ret(k, E(KE_ILLEGAL_CONTEXT));
    auto e = k.evfs_.find(a(k, 0));
    if (e == k.evfs_.end()) return ret(k, E(KE_UNKNOWN_EVFID));
    const std::uint32_t want = a(k, 1), mode = a(k, 2), res = a(k, 3);
    if (evBadWait(k, want, mode)) return;
    if (!(e->second.attr & 2) && !e->second.waiters.empty()) return ret(k, E(KE_EVF_MULTI));
    if (!evfSatisfied(e->second.bits, want, mode)) return ret(k, E(KE_EVF_COND));
    if (res) k.wr32(res, e->second.bits);
    if (mode & 0x10) e->second.bits = 0;
    ret(k, 0);
}
void evRefer(K& k) {
    auto e = k.evfs_.find(a(k, 0));
    if (e == k.evfs_.end()) return ret(k, E(KE_UNKNOWN_EVFID));
    const std::uint32_t p = a(k, 1);
    const std::uint32_t v[7] = {e->second.attr, e->second.option, e->second.init, e->second.bits, static_cast<std::uint32_t>(e->second.waiters.size()), 0, 0};
    for (std::uint32_t i = 0; i < 7; ++i) k.wr32(p + i * 4, v[i]);
    ret(k, 0);
}

void smCreate(K& k) {
    const std::uint32_t p = a(k, 0);
    K::Sema s; s.attr = k.rd32(p); s.option = k.rd32(p + 4); s.count = s.init = k.rd32(p + 8); s.max = k.rd32(p + 12);
    const std::uint32_t id = k.next_sync_id_++;
    k.semas_[id] = s;
    ret(k, id);
}
void smDelete(K& k) {
    auto s = k.semas_.find(a(k, 0));
    if (s == k.semas_.end()) return ret(k, E(KE_UNKNOWN_SEMID));
    for (std::uint32_t w : s->second.waiters) k.wake(w, E(KE_WAIT_DELETE));
    k.semas_.erase(s);
    ret(k, 0);
}
void smSignal(K& k) {
    auto s = k.semas_.find(a(k, 0));
    if (s == k.semas_.end()) return ret(k, E(KE_UNKNOWN_SEMID));
    if (!s->second.waiters.empty()) { const std::uint32_t w = s->second.waiters.front(); s->second.waiters.pop_front(); k.wake(w, 0); return ret(k, 0); }
    if (s->second.max && s->second.count >= s->second.max) return ret(k, E(KE_SEMA_OVF));
    ++s->second.count;
    ret(k, 0);
}
void smWait(K& k) {
    auto s = k.semas_.find(a(k, 0));
    if (s == k.semas_.end()) return ret(k, E(KE_UNKNOWN_SEMID));
    if (s->second.count) { --s->second.count; return ret(k, 0); }
    K::Thread* t = k.cur();
    if (!t) return ret(k, E(KE_ILLEGAL_CONTEXT));
    s->second.waiters.push_back(t->id);
    k.blockCurrent(K::WaitKind::Sema, s->first);
}
void smPoll(K& k) {
    auto s = k.semas_.find(a(k, 0));
    if (s == k.semas_.end()) return ret(k, E(KE_UNKNOWN_SEMID));
    if (!s->second.count) return ret(k, E(KE_SEMA_ZERO));
    --s->second.count;
    ret(k, 0);
}
void smRefer(K& k) {
    auto s = k.semas_.find(a(k, 0));
    if (s == k.semas_.end()) return ret(k, E(KE_UNKNOWN_SEMID));
    const std::uint32_t p = a(k, 1);
    const std::uint32_t v[8] = {s->second.attr, s->second.option, s->second.init, s->second.max, s->second.count, static_cast<std::uint32_t>(s->second.waiters.size()), 0, 0};
    for (std::uint32_t i = 0; i < 8; ++i) k.wr32(p + i * 4, v[i]);
    ret(k, 0);
}

void mbCreate(K& k) {
    K::Mailbox m; m.attr = k.rd32(a(k, 0)); m.option = k.rd32(a(k, 0) + 4);
    const std::uint32_t id = k.next_sync_id_++;
    k.mailboxes_[id] = m;
    ret(k, id);
}
void mbDelete(K& k) {
    auto m = k.mailboxes_.find(a(k, 0));
    if (m == k.mailboxes_.end()) return ret(k, E(-410));
    for (std::uint32_t w : m->second.waiters) k.wake(w, E(KE_WAIT_DELETE));
    k.mailboxes_.erase(m);
    ret(k, 0);
}
void mbSend(K& k) {
    auto m = k.mailboxes_.find(a(k, 0));
    if (m == k.mailboxes_.end()) return ret(k, E(-410));
    const std::uint32_t msg = a(k, 1);
    ret(k, 0);
    if (!m->second.waiters.empty()) {
        const std::uint32_t w = m->second.waiters.front();
        m->second.waiters.pop_front();
        if (auto t = k.threads_.find(w); t != k.threads_.end() && t->second.evf_res) k.wr32(t->second.evf_res, msg);
        k.wake(w, 0);
        return;
    }
    m->second.messages.push_back(msg);
}
void mbReceive(K& k, bool poll) {
    auto m = k.mailboxes_.find(a(k, 1));
    if (m == k.mailboxes_.end()) return ret(k, E(-410));
    if (!m->second.messages.empty()) {
        k.wr32(a(k, 0), m->second.messages.front());
        m->second.messages.pop_front();
        return ret(k, 0);
    }
    K::Thread* t = k.cur();
    if (poll || !t) return ret(k, E(-424));
    t->evf_res = a(k, 0);
    m->second.waiters.push_back(t->id);
    k.blockCurrent(K::WaitKind::Mailbox, m->first);
}
void mbRefer(K& k) {
    auto m = k.mailboxes_.find(a(k, 0));
    if (m == k.mailboxes_.end()) return ret(k, E(-410));
    const std::uint32_t p = a(k, 1);
    const std::uint32_t v[6] = {m->second.attr, m->second.option, static_cast<std::uint32_t>(m->second.waiters.size()), static_cast<std::uint32_t>(m->second.messages.size()), m->second.messages.empty() ? 0 : m->second.messages.front(), 0};
    for (std::uint32_t i = 0; i < 6; ++i) k.wr32(p + i * 4, v[i]);
    ret(k, 0);
}

void inRegister(K& k) {
    const std::uint32_t irq = a(k, 0);
    if (irq >= 64) return ret(k, E(-101));
    if (k.intr_.count(irq)) return ret(k, E(KE_FOUND_HANDLER));
    k.intr_[irq] = {a(k, 2), a(k, 3), k.host_.gpr(28), a(k, 1)};
    k.emit("intr-register", irq, a(k, 2), a(k, 1));
    ret(k, 0);
}
void inRelease(K& k) {
    if (!k.intr_.erase(a(k, 0))) return ret(k, E(KE_NOTFOUND_HANDLER));
    ret(k, 0);
}
void inEnable(K& k) { k.emit("intr-enable", a(k, 0)); k.enableIrq(a(k, 0) & 0xFF, true); ret(k, 0); }
void inDisable(K& k) {
    const std::uint32_t irq = a(k, 0) & 0xFF;
    const bool was = k.irqEnabled(irq);
    k.enableIrq(irq, false);
    if (a(k, 1)) k.wr32(a(k, 1), was ? irq : 0);
    ret(k, was ? 0 : E(KE_INTRDISABLE));
}
void inCpuDisable(K& k) {
    const std::uint32_t s = k.host_.status();
    k.host_.setStatus(s & ~1u);
    ret(k, (s & 1) ? 0 : E(KE_CPUDI));
}
void inCpuEnable(K& k) { ret(k, 0); k.host_.setStatus(k.host_.status() | 1u); }
void inSuspend(K& k) {
    const std::uint32_t s = k.host_.status();
    if (a(k, 0)) k.wr32(a(k, 0), s & 1u);
    k.host_.setStatus(s & ~1u);
    ret(k, (s & 1) ? 0 : E(KE_CPUDI));
}
void inResume(K& k) {
    ret(k, 0);
    if (a(k, 0) & 1) k.host_.setStatus(k.host_.status() | 1u);
}
void inQueryContext(K& k) { ret(k, k.in_interrupt_ ? 1 : 0); }

void dmSetReg(K& k, std::uint32_t off) { k.host_.hwWrite32(chBase(a(k, 0)) + off, a(k, 1)); ret(k, 0); }
void dmGetReg(K& k, std::uint32_t off) { ret(k, k.host_.hwRead32(chBase(a(k, 0)) + off)); }
void dmRequest(K& k) {
    const std::uint32_t ch = a(k, 0);
    k.host_.hwWrite32(chBase(ch), a(k, 1) & 0x00FFFFFFu);
    k.host_.hwWrite32(chBase(ch) + 4, (a(k, 3) << 16) | (a(k, 2) & 0xFFFF));
    k.dma_dir_[ch & 15] = a(k, 4);
    ret(k, 1);
}
void dmTransfer(K& k) {
    const std::uint32_t ch = a(k, 0);
    const std::uint32_t dir = k.dma_dir_[ch & 15] & 1;
    k.host_.hwWrite32(chBase(ch) + 8, (ch == 12 ? 0x41000200u : 0x01000200u) | dir);
    ret(k, 0);
}
void dmPriority(K& k, bool set_prio, bool enable, bool disable) {
    const std::uint32_t ch = a(k, 0);
    const std::uint32_t reg = ch < 7 ? 0x1F8010F0 : 0x1F801570, shift = (ch < 7 ? ch : ch - 7) * 4;
    std::uint32_t v = k.host_.hwRead32(reg);
    if (set_prio) v = (v & ~(7u << shift)) | ((a(k, 1) & 7) << shift);
    if (enable) v |= 8u << shift;
    if (disable) v &= ~(8u << shift);
    k.host_.hwWrite32(reg, v);
    ret(k, 0);
}

void smAlloc(K& k) { ret(k, k.alloc(a(k, 0), a(k, 1), a(k, 2))); }
void smFree(K& k) { ret(k, k.freeBlock(a(k, 0)) ? 0 : kErr); }
void smBlockTop(K& k) {
    const std::uint32_t x = a(k, 0) & (kIopRamBytes - 1);
    for (const auto& b : k.blocks_) if (x >= b.addr && x < b.addr + b.size) return ret(k, b.addr);
    ret(k, kErr);
}
void smBlockSize(K& k) {
    const std::uint32_t x = a(k, 0) & (kIopRamBytes - 1);
    for (const auto& b : k.blocks_) if (x >= b.addr && x < b.addr + b.size) return ret(k, b.size);
    ret(k, kErr);
}
void hpCreate(K& k) {
    const std::uint32_t size = std::max<std::uint32_t>(a(k, 0), 256);
    const std::uint32_t base = k.alloc(0, size);
    if (!base) return ret(k, 0);
    k.heaps_[base] = {base, (size + 255) & ~255u, {}};
    ret(k, base);
}
void hpDelete(K& k) { k.heaps_.erase(a(k, 0)); k.freeBlock(a(k, 0)); ret(k, 0); }
void hpAlloc(K& k) {
    auto h = k.heaps_.find(a(k, 0));
    if (h == k.heaps_.end()) return ret(k, 0);
    const std::uint32_t size = (a(k, 1) + 15) & ~15u;
    std::uint32_t at = h->second.base + 16;
    for (const auto& [addr, len] : h->second.used) { if (addr >= at + size) break; at = std::max(at, addr + len); }
    if (at + size > h->second.base + h->second.size) return ret(k, 0);
    h->second.used[at] = size;
    ret(k, at);
}
void hpFree(K& k) {
    auto h = k.heaps_.find(a(k, 0));
    if (h == k.heaps_.end() || !h->second.used.erase(a(k, 1))) return ret(k, kErr);
    ret(k, 0);
}
void hpFreeSize(K& k) {
    auto h = k.heaps_.find(a(k, 0));
    if (h == k.heaps_.end()) return ret(k, 0);
    std::uint32_t used = 16;
    for (const auto& u : h->second.used) used += u.second;
    ret(k, h->second.size - used);
}

void scSetjmp(K& k) {
    const std::uint32_t b = a(k, 0);
    const unsigned regs[12] = {31, 29, 30, 16, 17, 18, 19, 20, 21, 22, 23, 28};
    for (unsigned i = 0; i < 12; ++i) k.wr32(b + i * 4, k.host_.gpr(regs[i]));
    ret(k, 0);
}
void scLongjmp(K& k) {
    const std::uint32_t b = a(k, 0), v = a(k, 1);
    const unsigned regs[12] = {31, 29, 30, 16, 17, 18, 19, 20, 21, 22, 23, 28};
    for (unsigned i = 0; i < 12; ++i) k.host_.setGpr(regs[i], k.rd32(b + i * 4));
    ret(k, v ? v : 1);
}
std::uint8_t ctypeOf(int c) {
    std::uint8_t f = 0;
    if (c >= 'A' && c <= 'Z') f |= 0x01;
    if (c >= 'a' && c <= 'z') f |= 0x02;
    if (c >= '0' && c <= '9') f |= 0x04;
    if (c == ' ' || (c >= 9 && c <= 13)) f |= 0x08;
    if (c > 32 && c < 127 && !(f & 7)) f |= 0x10;
    if (c < 32 || c == 127) f |= 0x20;
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) f |= 0x40;
    if (c == ' ') f |= 0x80;
    return f;
}
void scLookCtype(K& k) { ret(k, ctypeOf(static_cast<int>(a(k, 0) & 0xFF))); }
void scCtypeTable(K& k) {
    for (int c = 0; c < 256; ++c) k.wr8(kCtypeTable + 1 + static_cast<std::uint32_t>(c), ctypeOf(c));
    ret(k, kCtypeTable);
}
void scToupper(K& k) { const std::uint32_t c = a(k, 0) & 0xFF; ret(k, c >= 'a' && c <= 'z' ? c - 32 : c); }
void scTolower(K& k) { const std::uint32_t c = a(k, 0) & 0xFF; ret(k, c >= 'A' && c <= 'Z' ? c + 32 : c); }
void scMemchr(K& k) { const std::uint32_t p = a(k, 0), c = a(k, 1) & 0xFF, n = a(k, 2); for (std::uint32_t i = 0; i < n; ++i) if (k.rd8(p + i) == c) return ret(k, p + i); ret(k, 0); }
std::int32_t cmpMem(K& k, std::uint32_t x, std::uint32_t y, std::uint32_t n) {
    for (std::uint32_t i = 0; i < n; ++i) { const int d = k.rd8(x + i) - k.rd8(y + i); if (d) return d; }
    return 0;
}
void scMemcmp(K& k) { ret(k, E(cmpMem(k, a(k, 0), a(k, 1), a(k, 2)))); }
void moveMem(K& k, std::uint32_t d, std::uint32_t s, std::uint32_t n) {
    n = std::min<std::uint32_t>(n, kIopRamBytes);
    std::uint8_t* r = k.ram();
    const std::uint32_t m = kIopRamBytes - 1;
    if (((d & m) + n <= kIopRamBytes) && ((s & m) + n <= kIopRamBytes)) std::memmove(r + (d & m), r + (s & m), n);
}
void scMemcpy(K& k) { if (a(k, 0)) moveMem(k, a(k, 0), a(k, 1), a(k, 2)); ret(k, a(k, 0)); }
void scMemmove(K& k) { moveMem(k, a(k, 0), a(k, 1), a(k, 2)); ret(k, a(k, 0)); }
void scMemset(K& k) { const std::uint32_t d = a(k, 0) & (kIopRamBytes - 1), n = a(k, 2); if (d + n <= kIopRamBytes) std::memset(k.ram() + d, static_cast<int>(a(k, 1) & 0xFF), n); ret(k, a(k, 0)); }
void scBcopy(K& k) { moveMem(k, a(k, 1), a(k, 0), a(k, 2)); ret(k, 0); }
void scBzero(K& k) { const std::uint32_t d = a(k, 0) & (kIopRamBytes - 1), n = a(k, 1); if (d + n <= kIopRamBytes) std::memset(k.ram() + d, 0, n); ret(k, 0); }
std::uint32_t slen(K& k, std::uint32_t p) { std::uint32_t n = 0; while (n < kIopRamBytes && k.rd8(p + n)) ++n; return n; }
void scStrlen(K& k) { ret(k, slen(k, a(k, 0))); }
void scStrcpy(K& k) { const std::uint32_t n = slen(k, a(k, 1)); moveMem(k, a(k, 0), a(k, 1), n + 1); ret(k, a(k, 0)); }
void scStrncpy(K& k) {
    const std::uint32_t d = a(k, 0), s = a(k, 1), n = a(k, 2);
    bool end = false;
    for (std::uint32_t i = 0; i < n; ++i) { const std::uint8_t c = end ? 0 : k.rd8(s + i); if (!c) end = true; k.wr8(d + i, c); }
    ret(k, d);
}
void scStrcat(K& k) { const std::uint32_t d = a(k, 0); const std::uint32_t dl = slen(k, d), sl = slen(k, a(k, 1)); moveMem(k, d + dl, a(k, 1), sl + 1); ret(k, d); }
void scStrncat(K& k) {
    const std::uint32_t d = a(k, 0), s = a(k, 1), n = a(k, 2);
    std::uint32_t dl = slen(k, d), i = 0;
    for (; i < n && k.rd8(s + i); ++i) k.wr8(d + dl + i, k.rd8(s + i));
    k.wr8(d + dl + i, 0);
    ret(k, d);
}
std::int32_t cmpStr(K& k, std::uint32_t x, std::uint32_t y, std::uint32_t n) {
    for (std::uint32_t i = 0; i < n; ++i) {
        const int cx = k.rd8(x + i), cy = k.rd8(y + i);
        if (cx != cy) return cx - cy;
        if (!cx) return 0;
    }
    return 0;
}
void scStrcmp(K& k) { ret(k, E(cmpStr(k, a(k, 0), a(k, 1), kIopRamBytes))); }
void scStrncmp(K& k) { ret(k, E(cmpStr(k, a(k, 0), a(k, 1), a(k, 2)))); }
void scStrchr(K& k) { std::uint32_t p = a(k, 0); const std::uint8_t c = static_cast<std::uint8_t>(a(k, 1)); for (;; ++p) { const std::uint8_t x = k.rd8(p); if (x == c) return ret(k, p); if (!x) return ret(k, 0); } }
void scStrrchr(K& k) { std::uint32_t p = a(k, 0), last = 0; const std::uint8_t c = static_cast<std::uint8_t>(a(k, 1)); for (;; ++p) { const std::uint8_t x = k.rd8(p); if (x == c) last = p; if (!x) return ret(k, last); } }
void scStrstr(K& k) {
    const std::string h = k.rdStr(a(k, 0), 65536), n = k.rdStr(a(k, 1), 65536);
    const auto f = h.find(n);
    ret(k, f == std::string::npos ? 0 : a(k, 0) + static_cast<std::uint32_t>(f));
}
void scStrspn(K& k, bool complement) {
    const std::string s = k.rdStr(a(k, 0), 65536), set = k.rdStr(a(k, 1), 256);
    ret(k, static_cast<std::uint32_t>(complement ? std::min(s.size(), s.find_first_of(set)) : std::min(s.size(), s.find_first_not_of(set))));
}
void scStrpbrk(K& k) {
    const std::string s = k.rdStr(a(k, 0), 65536), set = k.rdStr(a(k, 1), 256);
    const auto f = s.find_first_of(set);
    ret(k, f == std::string::npos ? 0 : a(k, 0) + static_cast<std::uint32_t>(f));
}
void scStrtol(K& k, bool is_unsigned) {
    const std::uint32_t s = a(k, 0);
    std::uint32_t p = s;
    while (k.rd8(p) == ' ' || k.rd8(p) == '\t') ++p;
    bool neg = false;
    if (k.rd8(p) == '-' || k.rd8(p) == '+') { neg = k.rd8(p) == '-'; ++p; }
    std::uint32_t base = a(k, 2);
    if ((!base || base == 16) && k.rd8(p) == '0' && (k.rd8(p + 1) | 32) == 'x') { base = 16; p += 2; }
    else if (!base && k.rd8(p) == '0') base = 8;
    else if (!base) base = 10;
    std::uint64_t v = 0;
    for (;; ++p) {
        const int c = k.rd8(p);
        int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'z' ? (c | 32) - 'a' + 10 : 99;
        if (d >= static_cast<int>(base)) break;
        v = v * base + static_cast<std::uint64_t>(d);
    }
    if (a(k, 1)) k.wr32(a(k, 1), p);
    std::uint32_t r = static_cast<std::uint32_t>(v);
    if (neg) r = 0u - r;
    (void)is_unsigned;
    ret(k, r);
}
void scSprintf(K& k) {
    unsigned i = 2;
    const std::string s = k.formatPrintf(a(k, 1), [&k, &i]() { return k.arg(i++); });
    k.wrBytes(a(k, 0), s.c_str(), s.size() + 1);
    ret(k, static_cast<std::uint32_t>(s.size()));
}
void scVsprintf(K& k) {
    std::uint32_t ap = a(k, 2);
    const std::string s = k.formatPrintf(a(k, 1), [&k, &ap]() { const std::uint32_t v = k.rd32(ap); ap += 4; return v; });
    k.wrBytes(a(k, 0), s.c_str(), s.size() + 1);
    ret(k, static_cast<std::uint32_t>(s.size()));
}
void ioPrintf(K& k) {
    unsigned i = 1;
    const std::string s = k.formatPrintf(a(k, 0), [&k, &i]() { return k.arg(i++); });
    k.note("tty: " + s);
    ret(k, static_cast<std::uint32_t>(s.size()));
}

void lcRegister(K& k) { ret(k, E(k.registerLibrary(a(k, 0)))); }
void lcRelease(K& k) {
    const std::uint32_t t = a(k, 0);
    k.libraries_.erase(std::remove_if(k.libraries_.begin(), k.libraries_.end(), [t](const K::Library& l) { return l.table == t; }), k.libraries_.end());
    ret(k, 0);
}
void lcFlushI(K& k) { k.host_.codeWritten(0, kIopRamBytes); ret(k, 0); }
void lcPostBoot(K& k) {
    k.post_boot_.push_back({a(k, 1), a(k, 0)});
    k.post_boot_gp_.push_back({a(k, 1), k.host_.gpr(28)});
    if (a(k, 2)) k.wr32(a(k, 2), 0);
    ret(k, 0);
}
void lcInternal(K& k) { ret(k, kInternalData); }
std::vector<std::string> parseArgs(K& k, std::uint32_t len, std::uint32_t p) {
    std::vector<std::string> v;
    std::string cur;
    for (std::uint32_t i = 0; i < len && i < 1024; ++i) {
        const char c = static_cast<char>(k.rd8(p + i));
        if (c) cur.push_back(c); else { if (!cur.empty()) v.push_back(cur); cur.clear(); }
    }
    if (!cur.empty()) v.push_back(cur);
    return v;
}
void mlLoadStart(K& k) {
    const std::string path = k.rdStr(a(k, 0));
    const std::vector<std::string> args = parseArgs(k, a(k, 1), a(k, 2));
    const std::uint32_t res_ptr = a(k, 3);
    auto f = k.readModuleFile(path);
    if (!f) return ret(k, E(-203));
    k.loadStart(*f, path, args, K::step(K::StepKind::ModLoadReply, {res_ptr}));
}
void mlLoad(K& k) {
    const std::string path = k.rdStr(a(k, 0));
    auto f = k.readModuleFile(path);
    if (!f) return ret(k, E(-203));
    K::Module m;
    ret(k, E(k.loadModule(*f, path, m)));
}
void mlLoadWithOption(K& k) {
    const std::string path = k.rdStr(a(k, 0));
    const std::uint32_t option = a(k, 1);
    const std::uint32_t position = option ? k.rd8(option) : 0;
    auto f = k.readModuleFile(path);
    if (!f) return ret(k, E(-203));
    K::Module m;
    ret(k, E(k.loadModule(*f, path, m, position == 2 ? k.rd32(option + 4) : 0, position == 1)));
}
void mlStart(K& k) {
    const std::uint32_t id = a(k, 0);
    const std::vector<std::string> args = parseArgs(k, a(k, 2), a(k, 3));
    const std::uint32_t res_ptr = a(k, 4);
    for (const auto& m : k.modules_) {
        if (m.id != id) continue;
        std::vector<std::string> argv{m.path};
        argv.insert(argv.end(), args.begin(), args.end());
        std::uint32_t need = static_cast<std::uint32_t>(argv.size() + 1) * 4;
        for (const auto& s : argv) need += static_cast<std::uint32_t>(s.size()) + 1;
        const std::string what = m.name + " " + m.path;
        const std::uint32_t base = m.base;
        k.callGuest(m.entry, m.gp, {static_cast<std::uint32_t>(argv.size()), 0}, K::step(K::StepKind::ModuleStarted, {id, res_ptr, base}, what), need + 16, [&k, argv](std::uint32_t area, std::vector<std::uint32_t>& av) {
            std::uint32_t str = area + static_cast<std::uint32_t>(argv.size() + 1) * 4;
            for (std::size_t i = 0; i < argv.size(); ++i) { k.wr32(area + static_cast<std::uint32_t>(i) * 4, str); k.wrBytes(str, argv[i].c_str(), argv[i].size() + 1); str += static_cast<std::uint32_t>(argv[i].size()) + 1; }
            k.wr32(area + static_cast<std::uint32_t>(argv.size()) * 4, 0);
            av[1] = area;
        });
        return;
    }
    ret(k, E(-202));
}
std::int32_t loadFromBuffer(K& k, std::uint32_t buffer, std::uint32_t at) {
    const std::uint32_t p = buffer & (kIopRamBytes - 1);
    if (p + 52 > kIopRamBytes) return -201;
    const std::uint32_t shoff = k.rd32(p + 32);
    const std::uint32_t shnum = static_cast<std::uint32_t>(k.rd8(p + 48)) | (static_cast<std::uint32_t>(k.rd8(p + 49)) << 8);
    std::uint32_t end = shoff + shnum * 40;
    for (std::uint32_t s = 0; s < shnum; ++s) end = std::max(end, k.rd32(p + shoff + s * 40 + 16) + k.rd32(p + shoff + s * 40 + 20));
    end = std::min(end, kIopRamBytes - p);
    std::vector<std::uint8_t> f(k.ram() + p, k.ram() + p + end);
    K::Module m;
    return k.loadModule(f, "buffer", m, at);
}
void mlLoadBuffer(K& k) { ret(k, E(loadFromBuffer(k, a(k, 0), 0))); }
void mlLoadBufferAddress(K& k) {
    const std::uint32_t addr = a(k, 1);
    ret(k, E(loadFromBuffer(k, a(k, 0), addr ? addr + a(k, 2) : 0)));
}

void vbWait(K& k, unsigned edge) {
    K::Thread* t = k.cur();
    if (!t) return ret(k, E(KE_ILLEGAL_CONTEXT));
    k.vblank_waiters_[edge].push_back(t->id);
    k.enableIrq(edge ? 11 : 0, true);
    k.blockCurrent(K::WaitKind::Vblank, edge);
}
void vbRegister(K& k) {
    for (const auto& h : k.vblank_handlers_)
        if (h.edge == (a(k, 0) & 1) && h.func == a(k, 2)) return ret(k, E(KE_FOUND_HANDLER));
    k.vblank_handlers_.push_back({a(k, 0) & 1, a(k, 1), a(k, 2), a(k, 3), k.host_.gpr(28)});
    std::stable_sort(k.vblank_handlers_.begin(), k.vblank_handlers_.end(), [](const K::VblankHandler& x, const K::VblankHandler& y) { return x.prio < y.prio; });
    if (a(k, 0) & 1) k.enableIrq(11, true);
    ret(k, 0);
}
void vbRelease(K& k) {
    const std::uint32_t edge = a(k, 0) & 1, f = a(k, 1);
    auto& v = k.vblank_handlers_;
    const auto n = v.size();
    v.erase(std::remove_if(v.begin(), v.end(), [edge, f](const K::VblankHandler& h) { return h.edge == edge && h.func == f; }), v.end());
    ret(k, n == v.size() ? E(KE_NOTFOUND_HANDLER) : 0);
}

bool tmCounterCounts(std::uint32_t counter, std::uint32_t source) {
    static const std::uint32_t sources[6] = {1 | 2 | 8, 1 | 4 | 8, 1 | 8, 1 | 4 | 8, 1, 1};
    return !(source & ~sources[counter]);
}
void tmAlloc(K& k) {
    const std::uint32_t source = a(k, 0), size = a(k, 1);
    const std::uint32_t order32[2] = {4, 3}, order16[3] = {2, 1, 0};
    const std::uint32_t* order = size == 32 ? order32 : order16;
    const std::uint32_t n = size == 32 ? 2 : 3;
    for (std::uint32_t i = 0; i < n; ++i) {
        auto& h = k.hard_timers_[order[i]];
        if (h.allocated || !tmCounterCounts(order[i], source)) continue;
        h = {};
        h.allocated = true; h.counter = order[i]; h.id = order[i] + 1; h.soft = (source & 4) ? k.host_.lineCycles() : 1u;
        return ret(k, h.id);
    }
    ret(k, E(KE_NO_TIMER));
}
K::HardTimer* tmFind(K& k, std::uint32_t id) {
    if (!id || id > 6 || !k.hard_timers_[id - 1].allocated) return nullptr;
    return &k.hard_timers_[id - 1];
}
void tmFree(K& k) {
    K::HardTimer* h = tmFind(k, a(k, 0));
    if (!h) return ret(k, E(KE_NO_TIMER));
    if (h->func) for (const auto& t : k.timers_) if (t.kind == 2 && t.arg == h->arg && t.func == h->func) { k.removeTimer(t.id); break; }
    *h = {};
    ret(k, 0);
}
void tmHw(K& k, std::uint32_t off, bool write) {
    K::HardTimer* h = tmFind(k, a(k, 0));
    if (!h) return ret(k, E(KE_ILLEGAL_TIMERID));
    if (write) { k.host_.hwWrite32(counterBase(h->counter) + off, a(k, 1)); if (off == 8) h->compare = a(k, 1); return ret(k, 0); }
    ret(k, k.host_.hwRead32(counterBase(h->counter) + off));
}
void tmIntrCode(K& k) { K::HardTimer* h = tmFind(k, a(k, 0)); ret(k, h ? counterLine(h->counter) : E(KE_ILLEGAL_TIMERID)); }
void tmSetHandler(K& k) {
    K::HardTimer* h = tmFind(k, a(k, 0));
    if (!h) return ret(k, E(KE_ILLEGAL_TIMERID));
    h->compare = a(k, 1); h->func = a(k, 2); h->arg = a(k, 3); h->gp = k.host_.gpr(28);
    ret(k, 0);
}
void tmSetup(K& k) {
    K::HardTimer* h = tmFind(k, a(k, 0));
    if (!h) return ret(k, E(KE_ILLEGAL_TIMERID));
    const std::uint32_t source = a(k, 1), pre = a(k, 3);
    h->soft = (pre ? pre : 1) * ((source & 4) ? k.host_.lineCycles() : 1u);
    ret(k, 0);
}
void tmStart(K& k) {
    K::HardTimer* h = tmFind(k, a(k, 0));
    if (!h) return ret(k, E(KE_ILLEGAL_TIMERID));
    if (h->func && h->compare) {
        K::Timer t; t.kind = 2; t.func = h->func; t.arg = h->arg; t.gp = h->gp;
        t.interval = h->compare * h->soft;
        t.due = k.host_.cycles() + t.interval;
        k.addTimer(t);
    }
    ret(k, 0);
}
void tmStop(K& k) {
    K::HardTimer* h = tmFind(k, a(k, 0));
    if (!h) return ret(k, E(KE_ILLEGAL_TIMERID));
    for (const auto& t : k.timers_) if (t.kind == 2 && t.func == h->func && t.arg == h->arg) { k.removeTimer(t.id); break; }
    ret(k, 0);
}

void sfSetDma(K& k) { ret(k, k.sifSetDma(a(k, 0), a(k, 1))); }
void sfDmaStat(K& k) {
    const std::uint32_t id = a(k, 0);
    if (!id || id <= k.sif_done_id_) return ret(k, kErr);
    ret(k, (!k.sif_out_.empty() && k.sif_out_.front().id == id) ? 0 : 1);
}
void sfSetSmflag(K& k) { k.host_.hwWrite32(kSmflag, a(k, 0)); ret(k, 0); }
void sfOne(K& k) { ret(k, 1); }
void scmAddHandler(K& k) {
    const std::uint32_t cid = a(k, 0);
    if (!(cid & 0x80000000u) && k.user_cmd_table_) {
        if (cid < k.user_cmd_entries_) { k.wr32(k.user_cmd_table_ + cid * 8, a(k, 1)); k.wr32(k.user_cmd_table_ + cid * 8 + 4, a(k, 2)); }
        k.user_cmd_gp_ = k.host_.gpr(28);
        return ret(k, k.user_cmd_table_);
    }
    k.cmd_handlers_[cid] = {a(k, 1), a(k, 2), k.host_.gpr(28)};
    ret(k, 0);
}
void scmSetCmdTable(K& k) {
    for (auto it = k.cmd_handlers_.begin(); it != k.cmd_handlers_.end();)
        it = (it->first & 0x80000000u) ? std::next(it) : k.cmd_handlers_.erase(it);
    const std::uint32_t old = k.user_cmd_table_;
    k.user_cmd_table_ = a(k, 0); k.user_cmd_entries_ = a(k, 1); k.user_cmd_gp_ = k.host_.gpr(28);
    ret(k, old);
}
void scmRemoveHandler(K& k) { k.cmd_handlers_.erase(a(k, 0)); ret(k, 0); }
void scmSendCmd(K& k) {
    std::uint32_t w[28] = {};
    const std::uint32_t psize = std::min<std::uint32_t>(a(k, 2), 112);
    for (std::uint32_t i = 0; i < psize / 4; ++i) w[i] = k.rd32(a(k, 1) + i * 4);
    ret(k, k.sifSendCmd(a(k, 0), w, psize, a(k, 3), a(k, 4), a(k, 5)));
}
void scmGetSreg(K& k) { ret(k, k.sregs_[a(k, 0) & 31]); }
void scmSetSreg(K& k) { k.sregs_[a(k, 0) & 31] = a(k, 1); ret(k, 0); }
void scmSetQueue(K& k) {
    const std::uint32_t qd = a(k, 0), th = a(k, 1);
    for (std::uint32_t i = 0; i < 6; ++i) k.wr32(qd + i * 4, 0);
    k.wr32(qd, th);
    k.queues_[qd] = K::RpcQueue{qd, th, {}};
    ret(k, 0);
}
void scmRegister(K& k) {
    K::RpcServer s;
    s.sd = a(k, 0); s.sid = a(k, 1); s.func = a(k, 2); s.buff = a(k, 3); s.cfunc = a(k, 4); s.cbuff = a(k, 5); s.qd = a(k, 6);
    s.gp = k.host_.gpr(28);
    for (std::uint32_t i = 0; i < 17; ++i) k.wr32(s.sd + i * 4, 0);
    k.wr32(s.sd, s.sid); k.wr32(s.sd + 4, s.func); k.wr32(s.sd + 8, s.buff); k.wr32(s.sd + 16, s.cfunc); k.wr32(s.sd + 20, s.cbuff); k.wr32(s.sd + 64, s.qd);
    k.servers_[s.sd] = s;
    k.emit("register", s.sid, s.sd, s.buff);
    ret(k, 0);
}
void scmRemove(K& k) { k.servers_.erase(a(k, 0)); ret(k, 0); }
void scmNextRequest(K& k) {
    auto q = k.queues_.find(a(k, 0));
    if (q == k.queues_.end() || q->second.pending.empty()) return ret(k, 0);
    const K::RpcRequest r = q->second.pending.front();
    q->second.pending.pop_front();
    k.taken_requests_[r.sd] = r;
    k.wr32(r.sd + 12, r.size); k.wr32(r.sd + 28, r.client); k.wr32(r.sd + 32, r.pkt); k.wr32(r.sd + 36, r.fno);
    k.wr32(r.sd + 40, r.receive); k.wr32(r.sd + 44, r.rsize); k.wr32(r.sd + 48, r.rmode); k.wr32(r.sd + 52, r.rid);
    ret(k, r.sd);
}
void scmExecRequest(K& k) {
    auto r = k.taken_requests_.find(a(k, 0));
    if (r == k.taken_requests_.end()) return ret(k, 0);
    const K::RpcRequest req = r->second;
    k.taken_requests_.erase(r);
    k.rpcExec(req, K::step(K::StepKind::ServiceReturnZero));
}
void scmRpcLoop(K& k) { k.rpcLoopStep(a(k, 0)); }
void scmGetOtherData(K& k) {
    const std::uint32_t rd = a(k, 0), src = a(k, 1), dest = a(k, 2), size = a(k, 3), mode = a(k, 4);
    std::uint32_t w[16] = {};
    w[6] = ++k.other_data_calls_;
    w[7] = rd; w[8] = src; w[9] = dest; w[10] = size;
    k.wr32(rd + 4, w[6]); k.wr32(rd + 16, src); k.wr32(rd + 20, dest); k.wr32(rd + 24, size);
    k.sifSendCmd(0x8000000Cu, w, 64, 0, 0, 0);
    if (mode & 1) return ret(k, 0);
    K::Thread* t = k.cur();
    if (!t) return ret(k, E(KE_ILLEGAL_CONTEXT));
    k.blockCurrent(K::WaitKind::Host, rd);
}

void scmBindRpc(K& k) {
    const std::uint32_t client = a(k, 0), sid = a(k, 1), mode = a(k, 2);
    std::uint32_t w[16] = {};
    w[5] = client; w[6] = ++k.client_rpc_id_; w[7] = client; w[8] = sid;
    k.wr32(client + 16, 0x80000009u); k.wr32(client + 36, 0);
    k.rpc_clients_[client] = {0x80000009u, k.host_.gpr(28)};
    k.sifSendCmd(0x80000009u, w, 64, 0, 0, 0);
    if (mode & 1) return ret(k, 0);
    if (!k.cur()) return ret(k, E(KE_ILLEGAL_CONTEXT));
    k.blockCurrent(K::WaitKind::Host, client);
}
void scmCallRpc(K& k) {
    const std::uint32_t client = a(k, 0), fno = a(k, 1), mode = a(k, 2), send = a(k, 3), ssize = a(k, 4), recv = a(k, 5),
                        rsize = a(k, 6), end_func = a(k, 7), end_param = a(k, 8);
    std::uint32_t w[16] = {};
    w[5] = client; w[6] = ++k.client_rpc_id_; w[7] = client; w[8] = fno; w[9] = ssize; w[10] = recv; w[11] = rsize; w[12] = 1;
    w[13] = k.rd32(client + 36);
    k.wr32(client + 16, 0x8000000Au); k.wr32(client + 28, end_func); k.wr32(client + 32, end_param);
    k.rpc_clients_[client] = {0x8000000Au, k.host_.gpr(28)};
    k.sifSendCmd(0x8000000Au, w, 64, ssize ? send : 0, k.rd32(client + 20), ssize);
    if (mode & 1) return ret(k, 0);
    if (!k.cur()) return ret(k, E(KE_ILLEGAL_CONTEXT));
    k.blockCurrent(K::WaitKind::Host, client);
}
void scmCheckStatRpc(K& k) { ret(k, k.rpc_clients_.count(a(k, 0)) ? 1u : 0u); }

void ioOpenS(K& k) { k.ioOpen(a(k, 0), a(k, 1)); }
void ioCloseS(K& k) { k.ioOp(4, a(k, 0), {}); }
void ioReadS(K& k) { k.ioOp(5, a(k, 0), {a(k, 1), a(k, 2)}); }
void ioWriteS(K& k) { k.ioOp(6, a(k, 0), {a(k, 1), a(k, 2)}); }
void ioLseekS(K& k) { k.ioOp(7, a(k, 0), {a(k, 1), a(k, 2)}); }
void ioIoctlS(K& k) { k.ioOp(8, a(k, 0), {a(k, 1), a(k, 2)}); }
void ioDreadS(K& k) { k.ioOp(14, a(k, 0), {a(k, 1)}); }
void ioDcloseS(K& k) { k.ioOp(13, a(k, 0), {}); }
void ioDopenS(K& k) { k.ioOpen(a(k, 0), 0, 12); }
void ioAddDrvS(K& k) { k.addDevice(a(k, 0)); }

void ioPathOp(K& k, unsigned op, std::initializer_list<std::uint32_t> extra, bool status_only = false) {
    const std::uint32_t path = a(k, 0);
    const std::string p = k.rdStr(path, 256);
    const auto colon = p.find(':');
    std::string dev = p.substr(0, colon);
    std::string digits;
    while (!dev.empty() && std::isdigit(static_cast<unsigned char>(dev.back()))) { digits.insert(digits.begin(), dev.back()); dev.pop_back(); }
    for (const auto& d : k.devices_) {
        if (d.name != dev) continue;
        const std::uint32_t func = k.rd32(d.ops + op * 4);
        if (!func) return ret(k, static_cast<std::uint32_t>(-1));
        const std::uint32_t fs = kFileStructs + 31 * 16;
        k.wr32(fs, 0); k.wr32(fs + 4, static_cast<std::uint32_t>(std::atoi(digits.c_str()))); k.wr32(fs + 8, d.dev); k.wr32(fs + 12, 0);
        const std::uint32_t name = path + (colon == std::string::npos ? 0 : static_cast<std::uint32_t>(colon) + 1);
        std::vector<std::uint32_t> args{fs, name};
        args.insert(args.end(), extra.begin(), extra.end());
        k.callGuest(func, d.gp, args, status_only ? K::step(K::StepKind::ServiceReturn, {K::kStatusOnly}) : K::step(K::StepKind::ServiceReturn));
        return;
    }
    ret(k, static_cast<std::uint32_t>(-19));
}
void ioRemoveS(K& k) { ioPathOp(k, 9, {}); }
void ioMkdirS(K& k) { ioPathOp(k, 10, {a(k, 1)}); }
void ioRmdirS(K& k) { ioPathOp(k, 11, {}); }
void ioGetstatS(K& k) { ioPathOp(k, 15, {a(k, 1)}, true); }
void ioChstatS(K& k) { ioPathOp(k, 16, {a(k, 1), a(k, 2)}); }
void ioFormatS(K& k) { ioPathOp(k, 2, {a(k, 1), a(k, 2), a(k, 3)}); }
void ioDelDrvS(K& k) {
    const std::string n = k.rdStr(a(k, 0), 32);
    for (auto& d : k.devices_) if (d.name == n) { d.name.clear(); return ret(k, 0); }
    ret(k, kErr);
}

void ioDevctlS(K& k) {
    const std::uint32_t path = a(k, 0);
    const std::string p = k.rdStr(path, 256);
    const auto colon = p.find(':');
    std::string dev = p.substr(0, colon);
    std::string digits;
    while (!dev.empty() && std::isdigit(static_cast<unsigned char>(dev.back()))) { digits.insert(digits.begin(), dev.back()); dev.pop_back(); }
    for (const auto& d : k.devices_) {
        if (d.name != dev) continue;
        const std::uint32_t op = k.rd32(d.ops + 23 * 4);
        if (!op || !(k.rd32(d.dev + 4) & 0x10000000u)) return ret(k, E(-48));
        const std::uint32_t fs = kFileStructs + 31 * 16;
        k.wr32(fs, 0); k.wr32(fs + 4, static_cast<std::uint32_t>(std::atoi(digits.c_str()))); k.wr32(fs + 8, d.dev); k.wr32(fs + 12, 0);
        const std::uint32_t name = path + (colon == std::string::npos ? 0 : static_cast<std::uint32_t>(colon) + 1);
        k.callGuest(op, d.gp, {fs, name, a(k, 1), a(k, 2), a(k, 3), a(k, 4), a(k, 5)}, K::step(K::StepKind::ServiceReturn));
        return;
    }
    ret(k, E(-19));
}

void lcQueryTable(K& k) {
    const std::uint32_t d = a(k, 0);
    std::string name;
    for (std::uint32_t i = 0; i < 8; ++i) { const char c = static_cast<char>(k.rd8(d + 12 + i)); if (!c) break; name.push_back(c); }
    for (const auto& l : k.libraries_) if (l.name == name) return ret(k, l.table + 20);
    const bool resident = std::any_of(iopResidentLibraries().begin(), iopResidentLibraries().end(), [&](const IopResidentLibrary& r) { return name == r.guest_import_key; });
    if (!resident) return ret(k, 0);
    if (auto t = k.stub_tables_.find(name); t != k.stub_tables_.end()) return ret(k, t->second);
    constexpr std::uint32_t kOrdinals = 64;
    const std::uint32_t table = k.stub_table_next_, code = table + kOrdinals * 4 + 4;
    if (code + kOrdinals * 8 > 0x1E000) return ret(k, 0);
    for (std::uint32_t o = 0; o < kOrdinals; ++o) {
        k.wr32(table + o * 4, code + o * 8);
        k.wr32(code + o * 8, iopTrapInstruction(static_cast<std::uint32_t>(IopTrap::ServiceBase) + k.serviceFor(name, o)));
        k.wr32(code + o * 8 + 4, 0);
    }
    k.wr32(table + kOrdinals * 4, 0);
    k.host_.codeWritten(table, kOrdinals * 12 + 4);
    k.stub_table_next_ = code + kOrdinals * 8;
    k.stub_tables_[name] = table;
    ret(k, table);
}
void sfSetDmaIntr(K& k) {
    const std::uint32_t id = k.sifSetDma(a(k, 0), a(k, 1));
    for (auto& o : k.sif_out_) if (o.id == id) { o.cb = a(k, 2); o.cb_arg = a(k, 3); o.cb_gp = k.host_.gpr(28); }
    ret(k, id);
}
void vpCreate(K& k) {
    const std::uint32_t p = a(k, 0);
    const std::uint32_t size = std::max<std::uint32_t>(k.rd32(p + 8), 256);
    const std::uint32_t base = k.alloc(0, size + 16);
    if (!base) return ret(k, E(KE_NO_MEMORY));
    k.heaps_[base] = {base, (size + 16 + 255) & ~255u, {}};
    ret(k, base);
}
void vpAlloc(K& k) {
    hpAlloc(k);
    if (!k.host_.gpr(2)) k.host_.setGpr(2, E(KE_NO_MEMORY));
}
void vpRefer(K& k) {
    auto h = k.heaps_.find(a(k, 0));
    if (h == k.heaps_.end()) return ret(k, E(-411));
    std::uint32_t used = 16;
    for (const auto& u : h->second.used) used += u.second;
    const std::uint32_t p = a(k, 1);
    const std::uint32_t v[6] = {0, 0, h->second.size, h->second.size - used, 0, 0};
    for (std::uint32_t i = 0; i < 6; ++i) k.wr32(p + i * 4, v[i]);
    ret(k, 0);
}

struct Entry { const char* lib; std::uint32_t ord; void (*fn)(K&); };

}

std::string IopKernel::formatPrintf(std::uint32_t fmt, const std::function<std::uint32_t()>& next) {
    const std::string f = rdStr(fmt, 1024);
    std::string out;
    for (std::size_t i = 0; i < f.size(); ++i) {
        if (f[i] != '%') { out.push_back(f[i]); continue; }
        std::string spec = "%";
        ++i;
        while (i < f.size() && std::strchr("-+ #0", f[i])) spec.push_back(f[i++]);
        while (i < f.size() && (std::isdigit(static_cast<unsigned char>(f[i])) || f[i] == '.' || f[i] == '*')) {
            if (f[i] == '*') spec += std::to_string(static_cast<std::int32_t>(next())); else spec.push_back(f[i]);
            ++i;
        }
        while (i < f.size() && (f[i] == 'l' || f[i] == 'h')) ++i;
        if (i >= f.size()) break;
        const char c = f[i];
        char buf[512];
        switch (c) {
        case 'd': case 'i': std::snprintf(buf, sizeof buf, (spec + "d").c_str(), static_cast<std::int32_t>(next())); out += buf; break;
        case 'u': case 'x': case 'X': case 'o': std::snprintf(buf, sizeof buf, (spec + c).c_str(), next()); out += buf; break;
        case 'p': std::snprintf(buf, sizeof buf, "%08x", next()); out += buf; break;
        case 'c': out.push_back(static_cast<char>(next())); break;
        case 's': { const std::string s = rdStr(next(), 400); std::snprintf(buf, sizeof buf, (spec + "s").c_str(), s.c_str()); out += buf; break; }
        case '%': out.push_back('%'); break;
        default: out.push_back(c);
        }
    }
    return out;
}

void IopKernel::addDevice(std::uint32_t dev) {
    Device d;
    d.dev = dev; d.name = rdStr(rd32(dev), 32); d.ops = rd32(dev + 16); d.gp = host_.gpr(28);
    devices_.push_back(d);
    emit("device", 0, 0, 0, d.name);
    const std::uint32_t init = rd32(d.ops);
    if (!init) { serviceReturn(0); return; }
    callGuest(init, d.gp, {dev}, step(StepKind::ServiceReturnZero));
}

void IopKernel::ioOpen(std::uint32_t path, std::uint32_t mode, unsigned op) {
    const std::string p = rdStr(path, 256);
    const auto colon = p.find(':');
    std::string dev = colon == std::string::npos ? p : p.substr(0, colon);
    std::uint32_t unit = 0;
    while (!dev.empty() && std::isdigit(static_cast<unsigned char>(dev.back()))) dev.pop_back();
    if (dev.size() < (colon == std::string::npos ? 0 : colon)) unit = static_cast<std::uint32_t>(std::atoi(p.substr(dev.size(), colon - dev.size()).c_str()));
    if (dev == "tty") { serviceReturn(1); return; }
    std::size_t di = devices_.size();
    for (std::size_t i = 0; i < devices_.size(); ++i) if (devices_[i].name == dev) di = i;
    if (di == devices_.size()) { note("io: no device for " + p); serviceReturn(static_cast<std::uint32_t>(-19)); return; }
    std::uint32_t fd = 3;
    while (fd < files_.size() && files_[fd].used) ++fd;
    if (fd >= files_.size()) { serviceReturn(static_cast<std::uint32_t>(-24)); return; }
    const std::uint32_t fs = kFileStructs + fd * 16;
    wr32(fs, mode); wr32(fs + 4, unit); wr32(fs + 8, devices_[di].dev); wr32(fs + 12, 0);
    files_[fd] = {static_cast<std::uint32_t>(di), fs, true};
    const std::uint32_t name = path + (colon == std::string::npos ? 0 : static_cast<std::uint32_t>(colon) + 1);
    const std::uint32_t open = rd32(devices_[di].ops + op * 4);
    callGuest(open, devices_[di].gp, {fs, name, mode}, step(StepKind::IoOpenDone, {fd}));
}

void IopKernel::ioOp(unsigned op, std::uint32_t fd, std::vector<std::uint32_t> args) {
    if (fd == 1 && op == 6) {
        std::string s;
        for (std::uint32_t i = 0; i < args[1] && i < 1024; ++i) s.push_back(static_cast<char>(rd8(args[0] + i)));
        note("tty: " + s);
        serviceReturn(args[1]);
        return;
    }
    if (fd >= files_.size() || !files_[fd].used) { serviceReturn(static_cast<std::uint32_t>(-9)); return; }
    const Device& d = devices_[files_[fd].dev_index];
    const std::uint32_t func = rd32(d.ops + op * 4);
    if (!func) { serviceReturn(static_cast<std::uint32_t>(-1)); return; }
    std::vector<std::uint32_t> all{files_[fd].file_struct};
    all.insert(all.end(), args.begin(), args.end());
    callGuest(func, d.gp, all, step(StepKind::IoOpDone, {op, fd}));
}

void IopKernel::buildServiceTable() {
    static const Entry table[] = {
        {"thbase", 4, thCreate}, {"thbase", 5, thDelete}, {"thbase", 6, thStart}, {"thbase", 7, thStart}, {"thbase", 8, thExit},
        {"thbase", 9, thExitDelete}, {"thbase", 10, thTerminate}, {"thbase", 11, thTerminate}, {"thbase", 12, zero}, {"thbase", 13, zero},
        {"thbase", 14, thChangePrio}, {"thbase", 15, thChangePrio}, {"thbase", 16, thRotate}, {"thbase", 17, zero},
        {"thbase", 18, thReleaseWait}, {"thbase", 19, thReleaseWait}, {"thbase", 20, thGetId}, {"thbase", 21, [](K& k) { ret(k, 0x100); }},
        {"thbase", 22, thRefer}, {"thbase", 23, thRefer}, {"thbase", 24, thSleep}, {"thbase", 25, thWakeup}, {"thbase", 26, thWakeup},
        {"thbase", 27, thCancelWakeup}, {"thbase", 28, thCancelWakeup}, {"thbase", 29, zero}, {"thbase", 30, zero}, {"thbase", 31, zero},
        {"thbase", 32, zero}, {"thbase", 33, thDelay}, {"thbase", 34, thGetSystemTime}, {"thbase", 35, thSetAlarm}, {"thbase", 36, thSetAlarm},
        {"thbase", 37, thCancelAlarm}, {"thbase", 38, thCancelAlarm}, {"thbase", 39, thUSec2Clock}, {"thbase", 40, thClock2USec},
        {"thbase", 41, zero}, {"thbase", 42, thCurPrio}, {"thbase", 43, zero},
        {"thevent", 4, evCreate}, {"thevent", 5, evDelete}, {"thevent", 6, evSet}, {"thevent", 7, [](K& k) { if (!evIrqOnly(k)) evSet(k); }},
        {"thevent", 8, evClear}, {"thevent", 9, [](K& k) { if (!evIrqOnly(k)) evClear(k); }}, {"thevent", 10, evWait},
        {"thevent", 11, evPoll}, {"thevent", 13, evRefer},
        {"thevent", 14, evRefer},
        {"thmsgbx", 4, mbCreate}, {"thmsgbx", 5, mbDelete}, {"thmsgbx", 6, mbSend}, {"thmsgbx", 7, mbSend},
        {"thmsgbx", 8, [](K& k) { mbReceive(k, false); }}, {"thmsgbx", 9, [](K& k) { mbReceive(k, true); }},
        {"thmsgbx", 10, mbRefer}, {"thmsgbx", 11, mbRefer},
        {"secrman", 4, zero}, {"secrman", 5, zero}, {"secrman", 6, [](K& k) { ret(k, 1); }},
        {"thsemap", 4, smCreate}, {"thsemap", 5, smDelete}, {"thsemap", 6, smSignal}, {"thsemap", 7, smSignal}, {"thsemap", 8, smWait},
        {"thsemap", 9, smPoll}, {"thsemap", 10, smPoll}, {"thsemap", 11, smRefer}, {"thsemap", 12, smRefer},
        {"intrman", 4, inRegister}, {"intrman", 5, inRelease}, {"intrman", 6, inEnable}, {"intrman", 7, inDisable},
        {"intrman", 8, inCpuDisable}, {"intrman", 9, inCpuEnable}, {"intrman", 17, inSuspend}, {"intrman", 18, inResume},
        {"intrman", 23, inQueryContext}, {"intrman", 24, zero}, {"intrman", 25, zero},
        {"dmacman", 4, [](K& k) { dmSetReg(k, 0); }}, {"dmacman", 5, [](K& k) { dmGetReg(k, 0); }},
        {"dmacman", 6, [](K& k) { dmSetReg(k, 4); }}, {"dmacman", 7, [](K& k) { dmGetReg(k, 4); }},
        {"dmacman", 8, [](K& k) { dmSetReg(k, 8); }}, {"dmacman", 9, [](K& k) { dmGetReg(k, 8); }},
        {"dmacman", 10, [](K& k) { dmSetReg(k, 12); }}, {"dmacman", 11, [](K& k) { dmGetReg(k, 12); }},
        {"dmacman", 14, [](K& k) { k.host_.hwWrite32(0x1F8010F0, a(k, 0)); ret(k, 0); }}, {"dmacman", 15, [](K& k) { ret(k, k.host_.hwRead32(0x1F8010F0)); }},
        {"dmacman", 16, [](K& k) { k.host_.hwWrite32(0x1F801570, a(k, 0)); ret(k, 0); }}, {"dmacman", 17, [](K& k) { ret(k, k.host_.hwRead32(0x1F801570)); }},
        {"dmacman", 18, [](K& k) { k.host_.hwWrite32(0x1F8015F0, a(k, 0)); ret(k, 0); }}, {"dmacman", 19, [](K& k) { ret(k, k.host_.hwRead32(0x1F8015F0)); }},
        {"dmacman", 20, [](K& k) { k.host_.hwWrite32(0x1F8010F4, a(k, 0)); ret(k, 0); }}, {"dmacman", 21, [](K& k) { ret(k, k.host_.hwRead32(0x1F8010F4)); }},
        {"dmacman", 22, [](K& k) { k.host_.hwWrite32(0x1F801574, a(k, 0)); ret(k, 0); }}, {"dmacman", 23, [](K& k) { ret(k, k.host_.hwRead32(0x1F801574)); }},
        {"dmacman", 28, dmRequest}, {"dmacman", 32, dmTransfer}, {"dmacman", 33, [](K& k) { dmPriority(k, true, false, false); }},
        {"dmacman", 34, [](K& k) { dmPriority(k, false, true, false); }}, {"dmacman", 35, [](K& k) { dmPriority(k, false, false, true); }},
        {"sysmem", 4, smAlloc}, {"sysmem", 5, smFree}, {"sysmem", 6, [](K& k) { ret(k, kIopRamBytes); }},
        {"sysmem", 7, [](K& k) { ret(k, k.maxFree()); }}, {"sysmem", 8, [](K& k) { ret(k, k.totalFree()); }},
        {"sysmem", 9, smBlockTop}, {"sysmem", 10, smBlockSize}, {"sysmem", 14, ioPrintf},
        {"heaplib", 4, hpCreate}, {"heaplib", 5, hpDelete}, {"heaplib", 6, hpAlloc}, {"heaplib", 7, hpFree}, {"heaplib", 8, hpFreeSize},
        {"sysclib", 4, scSetjmp}, {"sysclib", 5, scLongjmp}, {"sysclib", 6, scToupper}, {"sysclib", 7, scTolower},
        {"sysclib", 8, scLookCtype}, {"sysclib", 9, scCtypeTable}, {"sysclib", 10, scMemchr}, {"sysclib", 11, scMemcmp},
        {"sysclib", 12, scMemcpy}, {"sysclib", 13, scMemmove}, {"sysclib", 14, scMemset}, {"sysclib", 15, scMemcmp},
        {"sysclib", 16, scBcopy}, {"sysclib", 17, scBzero}, {"sysclib", 19, scSprintf}, {"sysclib", 20, scStrcat},
        {"sysclib", 21, scStrchr}, {"sysclib", 22, scStrcmp}, {"sysclib", 23, scStrcpy}, {"sysclib", 24, [](K& k) { scStrspn(k, true); }},
        {"sysclib", 25, scStrchr}, {"sysclib", 26, scStrrchr}, {"sysclib", 27, scStrlen}, {"sysclib", 28, scStrncat},
        {"sysclib", 29, scStrncmp}, {"sysclib", 30, scStrncpy}, {"sysclib", 31, scStrpbrk}, {"sysclib", 32, scStrrchr},
        {"sysclib", 33, [](K& k) { scStrspn(k, false); }}, {"sysclib", 34, scStrstr}, {"sysclib", 36, [](K& k) { scStrtol(k, false); }},
        {"sysclib", 38, [](K& k) { scStrtol(k, true); }}, {"sysclib", 42, scVsprintf},
        {"stdio", 4, ioPrintf},
        {"loadcore", 3, lcInternal}, {"loadcore", 4, lcFlushI}, {"loadcore", 5, zero}, {"loadcore", 6, lcRegister}, {"loadcore", 7, lcRelease},
        {"loadcore", 11, lcQueryTable}, {"loadcore", 27, zero}, {"loadcore", 12, zero}, {"loadcore", 13, zero}, {"loadcore", 20, lcPostBoot}, {"loadcore", 21, zero},
        {"modload", 6, mlLoad}, {"modload", 7, mlLoadStart}, {"modload", 8, mlStart}, {"modload", 9, mlLoadBufferAddress}, {"modload", 10, mlLoadBuffer},
        {"modload", 12, zero}, {"modload", 13, zero}, {"modload", 19, mlLoadWithOption},
        {"modload", 28, smAlloc}, {"modload", 29, smFree},
        {"vblank", 4, [](K& k) { vbWait(k, 0); }}, {"vblank", 5, [](K& k) { vbWait(k, 1); }}, {"vblank", 6, [](K& k) { vbWait(k, 1); }},
        {"vblank", 7, zero}, {"vblank", 8, vbRegister}, {"vblank", 9, vbRelease},
        {"timrman", 4, tmAlloc}, {"timrman", 5, zero}, {"timrman", 6, tmFree}, {"timrman", 7, [](K& k) { tmHw(k, 4, true); }},
        {"timrman", 8, [](K& k) { tmHw(k, 4, false); }}, {"timrman", 9, [](K& k) { tmHw(k, 0, true); }}, {"timrman", 10, [](K& k) { tmHw(k, 0, false); }},
        {"timrman", 11, [](K& k) { tmHw(k, 8, true); }}, {"timrman", 12, [](K& k) { tmHw(k, 8, false); }}, {"timrman", 16, tmIntrCode},
        {"timrman", 20, tmSetHandler}, {"timrman", 21, zero}, {"timrman", 22, tmSetup}, {"timrman", 23, tmStart}, {"timrman", 24, tmStop},
        {"sifman", 4, zero}, {"sifman", 5, sfOne}, {"sifman", 6, zero}, {"sifman", 7, sfSetDma}, {"sifman", 8, sfDmaStat},
        {"sifman", 24, sfSetSmflag}, {"sifman", 29, sfOne}, {"sifman", 32, sfSetDmaIntr},
        {"thvpool", 4, vpCreate}, {"thvpool", 5, hpDelete}, {"thvpool", 6, vpAlloc}, {"thvpool", 7, vpAlloc},
        {"thvpool", 8, vpAlloc}, {"thvpool", 9, hpFree}, {"thvpool", 11, vpRefer}, {"thvpool", 12, vpRefer},
        {"sifcmd", 4, zero}, {"sifcmd", 5, zero}, {"sifcmd", 6, scmGetSreg}, {"sifcmd", 7, scmSetSreg}, {"sifcmd", 8, scmSetCmdTable}, {"sifcmd", 10, scmAddHandler},
        {"sifcmd", 11, scmRemoveHandler}, {"sifcmd", 12, scmSendCmd}, {"sifcmd", 13, scmSendCmd}, {"sifcmd", 14, zero}, {"sifcmd", 15, scmBindRpc}, {"sifcmd", 16, scmCallRpc}, {"sifcmd", 18, scmCheckStatRpc},
        {"sifcmd", 17, scmRegister}, {"sifcmd", 19, scmSetQueue}, {"sifcmd", 20, scmNextRequest}, {"sifcmd", 21, scmExecRequest},
        {"sifcmd", 22, scmRpcLoop}, {"sifcmd", 23, scmGetOtherData}, {"sifcmd", 24, scmRemove}, {"sifcmd", 25, zero},
        {"ioman", 4, ioOpenS}, {"ioman", 5, ioCloseS}, {"ioman", 6, ioReadS}, {"ioman", 7, ioWriteS}, {"ioman", 8, ioLseekS},
        {"ioman", 9, ioIoctlS}, {"ioman", 10, ioRemoveS}, {"ioman", 11, ioMkdirS}, {"ioman", 12, ioRmdirS}, {"ioman", 13, ioDopenS},
        {"ioman", 14, ioDcloseS}, {"ioman", 15, ioDreadS}, {"ioman", 16, ioGetstatS}, {"ioman", 17, ioChstatS}, {"ioman", 18, ioFormatS}, {"ioman", 20, ioAddDrvS}, {"ioman", 21, ioDelDrvS}, {"ioman", 31, ioDevctlS},
    };
    services_.clear();
    service_index_.clear();
    for (const Entry& e : table) {
        service_index_[{e.lib, e.ord}] = static_cast<std::uint32_t>(services_.size());
        services_.push_back({e.lib, e.ord, e.fn});
    }
}

std::uint32_t IopKernel::serviceFor(const std::string& lib, std::uint32_t ordinal) {
    auto it = service_index_.find({lib, ordinal});
    if (it != service_index_.end()) return it->second;
    const std::uint32_t idx = static_cast<std::uint32_t>(services_.size());
    if (idx >= 0xF00) return 0;
    services_.push_back({lib, ordinal, nullptr});
    service_index_[{lib, ordinal}] = idx;
    return idx;
}

void IopKernel::callService(std::uint32_t index) {
    if (index >= services_.size()) { fail("service index out of range"); return; }
    const Service& s = services_[index];
    if (service_calls_.size() < services_.size()) service_calls_.resize(services_.size());
    ++service_calls_[index];
    if ((++diag_calls_ & 0x3FFFF) == 0 && diag_calls_ <= (16ull << 18)) emit("hot-service", s.ordinal, host_.gpr(31), host_.gpr(4), s.lib);
    if (trace_services_left && host_.cycles() >= trace_services_from) {
        --trace_services_left;
        char text[96];
        std::snprintf(text, sizeof text, "%s a1=%08x a2=%08x a3=%08x th=%u", s.lib.c_str(), host_.gpr(5), host_.gpr(6), host_.gpr(7), current_);
        emit("svc", s.ordinal, host_.gpr(31), host_.gpr(4), text);
    }
    if (s.fn) { s.fn(*this); return; }
    if (unknown_logged_[index]++ == 0) {
        emit("unknown-service", s.ordinal, host_.gpr(31), host_.gpr(4), s.lib);
        note("service not provided: " + s.lib + " #" + std::to_string(s.ordinal));
    }
    serviceReturn(0);
}

}
