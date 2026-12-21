// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "original_hle/ee_kernel.hpp"
#include "emuji_bios/state_stream.hpp"

#include <algorithm>
#include <utility>

namespace emuji_bios {
namespace {
using namespace ee_call;

constexpr unsigned kV0 = 2, kV1 = 3, kA0 = 4, kGp = 28, kSp = 29, kRa = 31;
constexpr std::uint32_t kFrameStackBytes = 0x2000;
constexpr std::size_t kMaxFrames = 8;

constexpr std::uint32_t addiuV1(std::int32_t imm) {
    return 0x24030000u | (static_cast<std::uint32_t>(imm) & 0xffffu);
}
constexpr std::uint32_t kSyscallOp = 0x0000000cu, kNop = 0, kSpin = 0x1000ffffu,
    kLuiV1Builtin = 0x3c034000u, kOriV1 = 0x34630000u, kJrRa = 0x03e00008u;

std::uint64_t sext(std::uint32_t value) {
    return static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(value)));
}

bool isBuiltin(std::int32_t n) {
    static constexpr std::int32_t implemented[] = {VideoModeSet, ProgramExit, ProgramExecute, IntcHandlerAdd,
        IntcHandlerRemove, DmacHandlerAdd, DmacHandlerRemove, IntcCauseEnable, IntcCauseDisable,
        DmacCauseEnable, DmacCauseDisable, AlarmSet, AlarmRelease, ThreadCreate, ThreadDelete, ThreadStart, ThreadExit, ThreadExitDelete, ThreadTerminate,
        ThreadPrioritySet, ThreadRotate, ThreadSelf, ThreadQuery, ThreadSleep, ThreadWakeup, ThreadWakeupCancel, ThreadSuspend, ThreadResume,
        MainStackSetup, HeapSetup,
        HeapEndQuery, SemaCreate, SemaDelete, SemaSignal, SemaWait, SemaPoll, SemaQuery,
        ServiceEntryQuery, CacheSync, CacheSyncIrq, SifDmaHalt, GsImrRead, GsImrWrite, ServiceInstall, SifDmaStatus,
        SifDmaQueue, SifReceiveArm, SifRegWrite, SifRegRead, DebugPortCall,
        SystemConfigWrite, SystemConfigRead, VsyncFlagSet};
    return std::find(std::begin(implemented), std::end(implemented), n) != std::end(implemented);
}
}

bool eeKernelImplements(std::int32_t number) {
    static constexpr std::int32_t aliases[] = {GuestCallReturn, ProgramLoadExecute, TlbVectorSet, CommonVectorSet, CacheEnable, CacheDisable, Cop0Read, MemorySizeQuery, IntcCauseEnableIrq, IntcCauseDisableIrq,
        DmacCauseEnableIrq, DmacCauseDisableIrq, AlarmSetIrq, AlarmReleaseIrq, ThreadPrioritySetIrq, ThreadSelfIrq, ThreadQueryIrq, SemaSignalIrq,
        SemaPollIrq, SemaQueryIrq, ThreadWakeupIrq, ThreadWakeupCancelIrq, ThreadSuspendIrq, ThreadResumeIrq, -CacheSyncIrq, -GsImrRead, -GsImrWrite, -SifDmaStatus, -SifDmaQueue, -SifReceiveArm};
    return isBuiltin(number) ||
        std::find(std::begin(aliases), std::end(aliases), number) != std::end(aliases);
}

EeKernel::EeKernel(EeKernelHost& host, EeKernelConfig config)
    : host_(host), config_(std::move(config)), system_config_(config_.system_config) {}

std::optional<std::uint32_t> EeKernel::read32(std::uint32_t address) {
    std::uint8_t bytes[4];
    if ((address & 3u) || !host_.readMemory(address, bytes, 4)) return std::nullopt;
    return static_cast<std::uint32_t>(bytes[0]) | static_cast<std::uint32_t>(bytes[1]) << 8 |
        static_cast<std::uint32_t>(bytes[2]) << 16 | static_cast<std::uint32_t>(bytes[3]) << 24;
}

bool EeKernel::write32(std::uint32_t address, std::uint32_t value) {
    return writeWords(address, {value});
}

std::optional<std::vector<std::uint32_t>> EeKernel::readWords(std::uint32_t address,
                                                              std::size_t count) {
    if (address & 3u) return std::nullopt;
    std::vector<std::uint8_t> bytes(count * 4);
    if (!host_.readMemory(address, bytes.data(), bytes.size())) return std::nullopt;
    std::vector<std::uint32_t> words(count);
    for (std::size_t i = 0; i < count; ++i)
        for (unsigned b = 0; b < 4; ++b)
            words[i] |= static_cast<std::uint32_t>(bytes[i * 4 + b]) << (8 * b);
    return words;
}

bool EeKernel::writeWords(std::uint32_t address, const std::vector<std::uint32_t>& words) {
    if (address & 3u) return false;
    std::vector<std::uint8_t> bytes(words.size() * 4);
    for (std::size_t i = 0; i < words.size(); ++i)
        for (unsigned b = 0; b < 4; ++b)
            bytes[i * 4 + b] = static_cast<std::uint8_t>(words[i] >> (8 * b));
    return host_.writeMemory(address, bytes.data(), bytes.size());
}

std::optional<std::string> EeKernel::readString(std::uint32_t address, std::size_t limit) {
    std::string text;
    for (std::size_t i = 0; i < limit; ++i) {
        char c = 0;
        if (!host_.readMemory(address + static_cast<std::uint32_t>(i), &c, 1)) return std::nullopt;
        if (c == '\0') return text;
        text.push_back(c);
    }
    return std::nullopt;
}

bool EeKernel::initialize() {
    if (initialized_) return true;
    const std::vector<std::uint32_t> fixed = {
        addiuV1(GuestCallReturn), kSyscallOp, kNop, kNop,
        addiuV1(ThreadExit), kSyscallOp, kNop, kNop,
        kSpin, kNop, kNop, kNop, kNop, kNop, kNop, kNop
    };
    if (!writeWords(config_.stub_base, fixed)) return false;
    std::vector<std::uint32_t> stubs;
    stubs.reserve(kEeSyscallMax * 8);
    for (std::uint32_t n = 0; n < kEeSyscallMax; ++n)
        stubs.insert(stubs.end(), {kLuiV1Builtin, kOriV1 | n, kSyscallOp, kJrRa, kNop, kNop, kNop, kNop});
    if (!writeWords(builtinStub(0), stubs)) return false;
    std::vector<std::uint32_t> returns;
    for (std::size_t d = 1; d < kMaxFrames; ++d) returns.insert(returns.end(), {addiuV1(GuestCallReturn), kSyscallOp, kNop, kNop});
    if (!writeWords(frameReturnStub(1), returns)) return false;
    initialized_ = true;
    for (std::int32_t n = 0; n < static_cast<std::int32_t>(kEeSyscallMax); ++n) writeSyscallMirror(n);
    EeThread main;
    main.id = 1;
    main.state = EeThreadState::Running;
    main.dispatched_at = host_.cycles();
    threads_[1] = main;
    current_ = 1;
    return true;
}

void EeKernel::writeSyscallMirror(std::int32_t number) {
    if (!config_.syscall_table_mirror || number < 0 ||
        number >= static_cast<std::int32_t>(kEeSyscallMax)) return;
    const auto found = installed_.find(number);
    const std::uint32_t value = found != installed_.end() ? found->second :
        (isBuiltin(number) ? builtinStub(static_cast<std::uint32_t>(number)) : 0u);
    if (!write32(*config_.syscall_table_mirror + 4u * static_cast<std::uint32_t>(number), value))
        diagnose(number, "syscall table mirror write faulted");
}

void EeKernel::resetProgramState() {
    for (auto& t : threads_) t.reset();
    thread_id_fresh_ = 2;
    thread_ids_freed_.clear();
    for (auto& q : ready_) q.clear();
    ready_bits_ = {};
    for (auto& s : semas_) s.reset();
    for (auto& h : intc_) h.clear();
    for (auto& h : dmac_) h.clear();
    for (auto& d : debug_ports_) d.reset();
    next_handler_id_ = 1;
    vsync_flag_ = vsync_field_ = 0;
    exception_vectors_ = {};
    alarms_ = {};
    alarm_compare_ = 0;
    frames_.clear();
    heap_end_ = 0;
    need_resched_ = yield_equal_ = deferred_resched_ = false;
    current_ = 0;
}

EeKernelResult EeKernel::startProgram(std::uint32_t entry, std::uint32_t gp, bool set_stack) {
    EeThread main;
    main.id = 1;
    main.state = EeThreadState::Running;
    main.entry = entry;
    main.gp = gp;
    main.dispatched_at = host_.cycles();
    threads_[1] = main;
    current_ = 1;
    host_.setPc(entry);
    if (gp != 0) host_.setGpr(kGp, sext(gp));
    if (set_stack) host_.setGpr(kSp, sext(config_.boot_stack_pointer));
    host_.setExecutionMode(EeExecMode::Thread);
    return {EeKernelOutcome::ProgramStarted, ProgramExecute, {}};
}

EeKernelResult EeKernel::bootElf(const std::vector<std::uint8_t>& elf, const std::string& path,
                                 ElfProfile profile) {
    if (!initialize()) return halt(ProgramExecute, "kernel stub area is not writable");
    if (inHandler()) return halt(ProgramExecute, "bootElf while a guest call is live");
    auto loaded = loadElf(elf, profile);
    if (!loaded) return halt(ProgramExecute, "ELF rejected: " + loaded.error.message);
    for (const auto& segment : loaded.value->plan.segments) {
        if (segment.memory_size == 0) continue;
        if (!host_.writeMemory(segment.address, loaded.value->ram.data() + segment.address,
                               segment.memory_size))
            return halt(ProgramExecute, "guest memory refused an ELF segment");
    }
    const auto entry = loaded.value->plan.entry;
    const auto gp = loaded.value->plan.register_info ? loaded.value->plan.register_info->gp_bits : 0u;
    launch_args_ = {path};
    host_.flushCache(0);
    host_.flushCache(2);
    resetProgramState();
    host_.resetContext();
    host_.setGpr(kA0, sext(entry));
    host_.setGpr(kA0 + 1, sext(gp));
    host_.setGpr(kA0 + 2, 1);
    host_.setGpr(kA0 + 3, 0);
    return startProgram(entry, gp, true);
}

EeKernelResult EeKernel::programLoadExecute(const Call& call) {
    if (inHandler()) return halt(call.number, "ProgramLoadExecute from a guest handler");
    const auto argc = call.arg(1), argv = call.arg(2);
    const auto path = readString(call.arg(0), 256);
    if (!path || argc > 15) return finish(call, kEeError);
    std::vector<std::string> arguments{*path};
    for (std::uint32_t i = 0; i < argc; ++i) {
        const auto pointer = read32(argv + 4 * i);
        const auto text = pointer ? readString(*pointer, 256) : std::nullopt;
        if (!text) { diagnose(call.number, "unreadable ProgramLoadExecute argv"); return finish(call, kEeError); }
        arguments.push_back(*text);
    }
    const auto file = host_.readProgramFile(*path);
    if (!file) { diagnose(call.number, "cannot read " + *path); return finish(call, kEeError); }
    auto loaded = loadElf(*file, ElfProfile::Ps2Observed);
    if (!loaded) { diagnose(call.number, "ELF rejected: " + loaded.error.message); return finish(call, kEeError); }
    for (const auto& segment : loaded.value->plan.segments) {
        if (segment.memory_size == 0) continue;
        if (!host_.writeMemory(segment.address, loaded.value->ram.data() + segment.address, segment.memory_size))
            return halt(call.number, "guest memory refused an ELF segment");
    }
    const auto entry = loaded.value->plan.entry;
    const auto gp = loaded.value->plan.register_info ? loaded.value->plan.register_info->gp_bits : 0u;
    launch_args_ = std::move(arguments);
    host_.flushCache(0);
    host_.flushCache(2);
    resetProgramState();
    host_.resetContext();
    host_.programReplaced(*path);
    host_.setGpr(kA0, sext(entry));
    host_.setGpr(kA0 + 1, sext(gp));
    host_.setGpr(kA0 + 2, launch_args_.size());
    host_.setGpr(kA0 + 3, 0);
    return startProgram(entry, gp, true);
}

void EeKernel::diagnose(std::int32_t number, std::string message) {
    host_.kernelDiagnostic({number, std::move(message)});
}

EeKernelResult EeKernel::halt(std::int32_t number, std::string message) {
    diagnose(number, message);
    return {EeKernelOutcome::Halted, number, std::move(message)};
}

EeKernelResult EeKernel::unsupported(const Call& call, const std::string& why) {
    const auto message = "unsupported syscall " + std::to_string(call.number) + ": " + why;
    if (!config_.unsupported_returns_error) return halt(call.number, message);
    diagnose(call.number, message);
    return finish(call, kEeError);
}

EeKernelResult EeKernel::finish(const Call& call, std::optional<std::uint64_t> v0, bool sign_extend) {
    if (v0) host_.setGpr(kV0, sign_extend ? sext(static_cast<std::uint32_t>(*v0)) : *v0);
    host_.setPc(call.pc + 4);
    if (!inHandler() && need_resched_) return reschedule(yield_equal_);
    return {EeKernelOutcome::Resume, call.number, {}};
}

EeKernelResult EeKernel::syscall(std::uint32_t syscall_pc) {
    if (!initialized_) return halt(0, "syscall before EeKernel::initialize");
    Call call;
    call.number = static_cast<std::int32_t>(static_cast<std::uint32_t>(host_.gpr(kV1)));
    call.pc = syscall_pc;
    for (unsigned i = 0; i < 8; ++i) call.a[i] = host_.gpr(kA0 + i);
    if (exit_code_) return halt(call.number, "syscall after Exit");
    if (!inHandler() && current_ == 0) return halt(call.number, "syscall from the idle loop");
    const auto raw = static_cast<std::uint32_t>(call.number);
    if (call.number > 0 && (raw & ee_call::kBuiltinSelector) &&
        (raw & ~ee_call::kBuiltinSelector) < kEeSyscallMax) {
        call.number = static_cast<std::int32_t>(raw & ~ee_call::kBuiltinSelector);
        return dispatch(call, true);
    }
    return dispatch(call, false);
}

EeKernelResult EeKernel::dispatch(const Call& call, bool bypass_installed) {
    if (call.number == GuestCallReturn) {
        const bool interrupt_frame = !frames_.empty() && frames_.back().interrupt;
        const auto depth = frames_.size();
        auto result = handlerReturn(call);
        if (interrupt_frame && frames_.size() < depth && result.outcome != EeKernelOutcome::Halted)
            result.cycles = kInterruptPathCycles;
        return result;
    }
    if (!bypass_installed) {
        const auto found = installed_.find(call.number >= 0 ? call.number : -call.number);
        if (found != installed_.end()) return enterInstalledSyscall(call, found->second);
    }
    const bool from_thread = !inHandler();
    auto result = builtin(call);
    if (from_thread && call.number == ThreadRotate && result.outcome == EeKernelOutcome::Switched)
        result.cycles = kThreadRotateSwitchCycles;
    else if (result.outcome != EeKernelOutcome::Resume || !from_thread) result.cycles = 0;
    else if (!result.cycles) result.cycles = consoleCallCycles(call.number);
    return result;
}

std::uint32_t consoleCallCycles(std::int32_t number) noexcept {
    struct Entry { std::int32_t number; std::uint32_t cycles; };
    static constexpr Entry kTable[] = {
        {VideoModeSet, 119029}, {IntcHandlerAdd, 204}, {DmacHandlerAdd, 198}, {DmacHandlerRemove, 152},
        {IntcCauseEnable, 67}, {DmacCauseEnable, 67}, {DmacCauseDisable, 65}, {ThreadCreate, 219}, {ThreadStart, 513},
        {ThreadPrioritySet, 589}, {ThreadRotate, 500}, {ThreadSelf, 58}, {ThreadSelfIrq, 44}, {ThreadQuery, 132},
        {ThreadWakeup, 534}, {ThreadWakeupIrq, 140}, {MainStackSetup, 418}, {HeapSetup, 89}, {HeapEndQuery, 65},
        {SemaCreate, 99}, {SemaDelete, 507}, {SemaSignal, 477}, {SemaSignalIrq, 186}, {SemaWait, 385}, {SemaPoll, 68},
        {SemaQuery, 82}, {SemaQueryIrq, 63}, {SystemConfigWrite, 111}, {SystemConfigRead, 111},
        {ServiceEntryQuery, 65}, {CacheSync, 786}, {SifDmaHalt, 68}, {GsImrRead, 57}, {GsImrWrite, 61},
        {ServiceInstall, 59}, {SifDmaStatus, 66}, {SifDmaQueue, 407}, {-SifDmaQueue, 558}, {-SifReceiveArm, 52},
        {SifReceiveArm, 71}, {SifRegWrite, 87}, {SifRegRead, 118}, {DebugPortCall, 294}};
    for (const auto& e : kTable)
        if (e.number == number) return e.cycles;
    return 0;
}

std::optional<std::uint32_t> EeKernel::installedSyscall(std::int32_t number) const {
    const auto found = installed_.find(number);
    if (found == installed_.end()) return std::nullopt;
    return found->second;
}

EeKernelResult EeKernel::builtin(const Call& call) {
    switch (call.number) {
    case VideoModeSet:
        host_.setVideoMode(call.arg(0), call.arg(1), call.arg(2));
        return finish(call, std::nullopt);
    case ProgramExit:
        exit_code_ = call.arg(0);
        return {EeKernelOutcome::Exited, ProgramExit, {}};
    case ProgramLoadExecute:
        return programLoadExecute(call);
    case ProgramExecute:
        return programExecute(call);
    case IntcHandlerAdd: case IntcHandlerRemove: case DmacHandlerAdd: case DmacHandlerRemove:
    case IntcCauseEnable: case IntcCauseDisable: case DmacCauseEnable: case DmacCauseDisable:
    case IntcCauseEnableIrq: case IntcCauseDisableIrq: case DmacCauseEnableIrq: case DmacCauseDisableIrq:
        return handlerService(call);
    case AlarmSet: case AlarmRelease: case AlarmSetIrq: case AlarmReleaseIrq:
        return alarmService(call);
    case ThreadCreate: case ThreadDelete: case ThreadStart: case ThreadExit: case ThreadExitDelete: case ThreadTerminate: case ThreadTerminateIrq:
    case ThreadPrioritySet: case ThreadPrioritySetIrq: case ThreadRotate: case ThreadRotateIrq: case ThreadSelf: case ThreadSelfIrq:
    case ThreadQuery: case ThreadQueryIrq:
    case ThreadSleep: case ThreadWakeup: case ThreadWakeupIrq: case ThreadWakeupCancel: case ThreadWakeupCancelIrq:
    case ThreadSuspend: case ThreadSuspendIrq: case ThreadResume: case ThreadResumeIrq:
        return threadService(call);
    case MainStackSetup: case HeapSetup: case HeapEndQuery:
        return setupService(call);
    case SemaCreate: case SemaDelete: case SemaSignal: case SemaSignalIrq: case SemaWait:
    case SemaPoll: case SemaPollIrq: case SemaQuery: case SemaQueryIrq:
        return semaService(call);
    case SystemConfigRead:
        if (!write32(call.arg(0), system_config_)) diagnose(call.number, "configuration output not writable");
        return finish(call, std::nullopt);
    case SystemConfigWrite: {
        const auto value = read32(call.arg(0));
        if (value) system_config_ = *value; else diagnose(call.number, "configuration input not readable");
        return finish(call, std::nullopt);
    }
    case ServiceEntryQuery: {
        const auto n = static_cast<std::int32_t>(call.arg(0));
        if (const auto installed = installedSyscall(n)) return finish(call, *installed);
        if (n >= 0 && n < static_cast<std::int32_t>(kEeSyscallMax) && isBuiltin(n))
            return finish(call, builtinStub(static_cast<std::uint32_t>(n)));
        return finish(call, 0u);
    }
    case CacheSync:
    case CacheSyncIrq: case -CacheSyncIrq:
        host_.flushCache(call.arg(0));
        return finish(call, std::nullopt);
    case GsImrRead: case -GsImrRead:
        return finish(call, gs_imr_, false);
    case GsImrWrite: case -GsImrWrite: {
        const auto raw = call.a[0];
        host_.writeGsImr((raw & 0x1f00u) | 0x6000u);
        gs_imr_ = raw;
        return finish(call, raw, false);
    }
    case ServiceInstall: {
        const auto n = static_cast<std::int32_t>(call.arg(0));
        if (n < 0 || n >= static_cast<std::int32_t>(kEeSyscallMax)) {
            diagnose(call.number, "ServiceInstall number outside the 0..511 table; ignored");
            return finish(call, std::nullopt);
        }
        if (call.arg(1) == 0) installed_.erase(n);
        else installed_[n] = call.arg(1);
        writeSyscallMirror(n);
        return finish(call, std::nullopt);
    }
    case SifDmaHalt: case SifDmaStatus: case -SifDmaStatus: case SifDmaQueue: case -SifDmaQueue:
    case SifReceiveArm: case -SifReceiveArm: case SifRegWrite: case SifRegRead:
        return sifService(call);
    case DebugPortCall:
        return debugPortService(call);
    case TlbVectorSet: case CommonVectorSet: {
        const auto cause = call.arg(0);
        const bool valid = call.number == TlbVectorSet ? cause >= 1 && cause <= 3 : cause >= 4 && cause <= 13;
        if (!valid) return finish(call, 0u);
        const auto previous = exception_vectors_[cause];
        exception_vectors_[cause] = call.arg(1);
        return finish(call, previous);
    }
    case Cop0Read: {
        const auto value = host_.cop0Register(call.arg(0) & 31u);
        if (!value) return unsupported(call, "COP0 register not available from this host");
        return finish(call, *value);
    }
    case CacheEnable:
    case CacheDisable: {
        const auto config = host_.cop0Register(16);
        const std::uint32_t bits = (call.arg(0) & 3u) << 16;
        if (!config || !host_.setCop0Register(16, call.number == CacheEnable ? (*config | bits) : (*config & ~bits)))
            return unsupported(call, "COP0 Config not writable from this host");
        return finish(call, std::nullopt);
    }
    case MemorySizeQuery:
        return finish(call, 0x02000000u);
    case VsyncFlagSet:
        vsync_flag_ = call.arg(0);
        vsync_field_ = call.arg(1);
        return finish(call, std::nullopt);
    default:
        return unsupported(call, "no public or observed semantics are implemented");
    }
}

std::uint32_t EeKernel::frameStackTop() const noexcept {
    return config_.handler_stack_top -
        static_cast<std::uint32_t>(frames_.empty() ? 0 : frames_.size() - 1) * kFrameStackBytes;
}

EeKernelResult EeKernel::enterInstalledSyscall(const Call& call, std::uint32_t handler) {
    if (frames_.size() >= kMaxFrames) return halt(call.number, "guest-call nesting limit reached");
    host_.setPc(call.pc + 4);
    host_.saveContext(kEeFrameSlotBase + static_cast<EeContextSlot>(frames_.size()));
    Frame frame;
    frame.resume_mode = inHandler() ? frames_.back().mode : EeExecMode::Thread;
    frame.mode = call.number < 0 ? EeExecMode::Exception : EeExecMode::Handler;
    frames_.push_back(std::move(frame));
    if (call.number >= 0) host_.setGpr(kSp, sext(frameStackTop()));
    else host_.setGpr(kSp, sext(static_cast<std::uint32_t>(host_.gpr(kSp)) - 0x10u));
    host_.setGpr(kRa, sext(frameReturnStub(frames_.size() - 1)));
    host_.setGpr(kV1, sext(static_cast<std::uint32_t>(call.number < 0 ? -call.number : call.number) * 4u));
    host_.setPc(handler);
    host_.setExecutionMode(frames_.back().mode);
    return {EeKernelOutcome::GuestCall, call.number, {}};
}

std::size_t EeKernel::returningDepth(std::uint32_t syscall_pc) const noexcept {
    for (std::size_t d = 0; d < frames_.size(); ++d)
        if (syscall_pc == frameReturnStub(d) + 4) return d;
    return frames_.empty() ? 0 : frames_.size() - 1;
}

EeKernelResult EeKernel::handlerReturn(const Call& call) {
    if (frames_.empty()) return halt(call.number, "handler return without a live guest call");
    const auto depth = returningDepth(call.pc);
    if (depth + 1 < frames_.size()) frames_.resize(depth + 1);
    auto& frame = frames_.back();
    const auto v0 = host_.gpr(kV0);
    if (frame.interrupt) {
        const auto& item = frame.queue[frame.next++];
        const auto done = item.handler;
        if (!item.routine && static_cast<std::int32_t>(static_cast<std::uint32_t>(v0)) < 0) {
            while (frame.next < frame.queue.size() && frame.queue[frame.next].handler.kind == done.kind &&
                   frame.queue[frame.next].handler.cause == done.cause)
                ++frame.next;
        }
        return runNextHandler();
    }
    const auto mode = frame.resume_mode;
    frames_.pop_back();
    host_.restoreContext(kEeFrameSlotBase + static_cast<EeContextSlot>(frames_.size()));
    host_.setGpr(kV0, v0);
    host_.setExecutionMode(mode);
    if (!inHandler() && need_resched_) return reschedule(yield_equal_);
    return {EeKernelOutcome::Resume, call.number, {}};
}

EeKernelResult EeKernel::interrupt() {
    if (!initialized_) return halt(0, "interrupt before EeKernel::initialize");
    if (exit_code_) return halt(0, "interrupt after Exit");
    if (inHandler()) return halt(0, "interrupt delivered while a guest call is live");
    Frame frame;
    frame.interrupt = true;
    frame.resume_mode = current_ ? EeExecMode::Thread : EeExecMode::Idle;
    const auto epc = host_.pc();
    const auto intc = host_.intcStatus() & host_.intcMask() & ((1u << kEeIntcCauses) - 1);
    for (std::uint32_t cause = 0; cause < kEeIntcCauses; ++cause) {
        if (!(intc & (1u << cause))) continue;
        host_.acknowledgeIntc(1u << cause);
        if (cause == 2 && (vsync_flag_ || vsync_field_)) {
            if (vsync_flag_ && !write32(vsync_flag_, 1)) diagnose(VsyncFlagSet, "vsync flag not writable");
            if (vsync_field_) {
                const std::uint64_t csr = host_.gsCsr();
                if (!writeWords(vsync_field_ & ~3u, {static_cast<std::uint32_t>(csr), static_cast<std::uint32_t>(csr >> 32)}))
                    diagnose(VsyncFlagSet, "vsync field not writable");
            }
            vsync_flag_ = vsync_field_ = 0;
        }
        if (cause == kTimerIntcCause) {
            if (const auto routine = installedSyscall(TimerRoutine)) {
                PendingHandler item;
                item.handler.cause = cause;
                item.handler.function = *routine;
                item.epc = epc;
                item.routine = true;
                frame.queue.push_back(item);
            } else {
                const std::uint32_t fired = alarm_compare_;
                bool any = false;
                for (const auto& al : alarms_) any = any || (al.used && al.target == fired);
                const auto head = any ? std::nullopt : earliestAlarm();
                std::vector<PendingHandler> due;
                for (std::uint32_t id = 0; id < alarms_.size(); ++id) {
                    auto& al = alarms_[id];
                    if (!al.used || (head ? id != *head : al.target != fired)) continue;
                    PendingHandler item;
                    item.handler.cause = cause;
                    item.handler.function = al.function;
                    item.handler.arg = al.arg;
                    item.epc = epc;
                    item.alarm = true;
                    item.alarm_id = id;
                    item.alarm_target = al.target;
                    due.push_back(item);
                    al.used = al.held = false;
                }
                armAlarmTimer();
                for (auto& item : due) frame.queue.push_back(item);
            }
        }
        for (const auto& h : intc_[cause]) frame.queue.push_back({h, epc});
    }
    const auto dmac = host_.dmacStatus() & host_.dmacMask() & ((1u << kEeDmacCauses) - 1);
    for (std::uint32_t cause = 0; cause < kEeDmacCauses; ++cause) {
        if (!(dmac & (1u << cause))) continue;
        host_.acknowledgeDmac(1u << cause);
        for (const auto& h : dmac_[cause]) frame.queue.push_back({h, epc});
    }
    if (frame.queue.empty())
        return {current_ ? EeKernelOutcome::Resume : EeKernelOutcome::Idle, 0, {}};
    host_.saveContext(kEeFrameSlotBase);
    frames_.push_back(std::move(frame));
    return runNextHandler();
}

EeKernelResult EeKernel::runNextHandler() {
    auto& frame = frames_.back();
    if (frame.next >= frame.queue.size()) return finishInterrupt();
    const auto& item = frame.queue[frame.next];
    host_.setGpr(kA0, sext(item.handler.cause));
    if (item.alarm) {
        host_.setGpr(kA0, item.alarm_id);
        host_.setGpr(kA0 + 1, item.alarm_target);
        host_.setGpr(kA0 + 2, sext(item.handler.arg));
        host_.setGpr(kA0 + 3, item.alarm_target);
    } else if (item.routine) {
        host_.setGpr(kA0 + 1, sext(item.handler.function));
        host_.setGpr(kA0 + 2, 1);
        host_.setGpr(kA0 + 3, 1);
    } else {
        host_.setGpr(kA0 + 1, sext(item.handler.arg));
        host_.setGpr(kA0 + 2, sext(item.epc));
        host_.setGpr(kGp, sext(item.handler.gp));
    }
    host_.setGpr(kSp, sext(frameStackTop()));
    host_.setGpr(kRa, sext(frameReturnStub(frames_.size() - 1)));
    host_.setPc(item.handler.function);
    frame.mode = item.routine ? EeExecMode::Handler : EeExecMode::UserHandler;
    host_.setExecutionMode(frame.mode);
    return {EeKernelOutcome::GuestCall, GuestCallReturn, {}};
}

EeKernelResult EeKernel::finishInterrupt() {
    frames_.pop_back();
    host_.restoreContext(kEeFrameSlotBase);
    if (current_ != 0) {
        host_.setExecutionMode(EeExecMode::Thread);
        if (need_resched_ || deferred_resched_) return reschedule(false);
        return {EeKernelOutcome::Resume, GuestCallReturn, {}};
    }
    need_resched_ = yield_equal_ = deferred_resched_ = false;
    if (bestReady()) return dispatchNext();
    host_.setExecutionMode(EeExecMode::Idle);
    return {EeKernelOutcome::Idle, GuestCallReturn, {}};
}

EeThread* EeKernel::threadPtr(std::uint32_t id) noexcept {
    if (id == 0 || id >= kEeThreadMax || !threads_[id]) return nullptr;
    return &*threads_[id];
}

const EeThread* EeKernel::thread(std::uint32_t id) const noexcept {
    if (id == 0 || id >= kEeThreadMax || !threads_[id]) return nullptr;
    return &*threads_[id];
}

void EeKernel::makeReady(std::uint32_t id, bool head) {
    auto* t = threadPtr(id);
    t->state = EeThreadState::Ready;
    if (t->suspended) return;
    auto& queue = ready_[t->current_priority];
    if (head) queue.push_front(id); else queue.push_back(id);
#if defined(NW_EMUJI_BIOS_READY_BITS) && NW_EMUJI_BIOS_READY_BITS
    ready_bits_[t->current_priority >> 6] |= std::uint64_t(1) << (t->current_priority & 63);
#endif
}

void EeKernel::unready(std::uint32_t id) {
#if defined(NW_EMUJI_BIOS_READY_BITS) && NW_EMUJI_BIOS_READY_BITS
    for (unsigned w = 0; w < 2; ++w)
        for (std::uint64_t bits = ready_bits_[w]; bits; bits &= bits - 1) {
            const unsigned p = w * 64 + static_cast<unsigned>(__builtin_ctzll(bits));
            auto& queue = ready_[p];
            queue.erase(std::remove(queue.begin(), queue.end(), id), queue.end());
            if (queue.empty()) ready_bits_[w] &= ~(std::uint64_t(1) << (p & 63));
        }
#else
    for (auto& queue : ready_)
        queue.erase(std::remove(queue.begin(), queue.end(), id), queue.end());
#endif
}

std::optional<std::uint32_t> EeKernel::bestReady() const {
#if defined(NW_EMUJI_BIOS_READY_BITS) && NW_EMUJI_BIOS_READY_BITS
    for (unsigned w = 0; w < 2; ++w)
        if (ready_bits_[w]) return ready_[w * 64 + static_cast<unsigned>(__builtin_ctzll(ready_bits_[w]))].front();
#else
    for (const auto& queue : ready_)
        if (!queue.empty()) return queue.front();
#endif
    return std::nullopt;
}

EeKernelResult EeKernel::reschedule(bool current_to_tail) {
    need_resched_ = yield_equal_ = deferred_resched_ = false;
    auto* current = threadPtr(current_);
    const auto best = bestReady();
    if (!current || !best) return {EeKernelOutcome::Resume, 0, {}};
    const auto best_priority = threadPtr(*best)->current_priority;
    const bool preempt = best_priority < current->current_priority ||
        (current_to_tail && best_priority == current->current_priority);
    if (!preempt) return {EeKernelOutcome::Resume, 0, {}};
    host_.saveContext(current_);
    current->run_cycles += host_.cycles() - current->dispatched_at;
    makeReady(current_, !current_to_tail);
    current_ = 0;
    return dispatchNext();
}

EeKernelResult EeKernel::blockCurrent(const Call& call) {
    auto* current = threadPtr(current_);
    host_.setPc(call.pc + 4);
    host_.saveContext(current_);
    current->run_cycles += host_.cycles() - current->dispatched_at;
    current_ = 0;
    return dispatchNext();
}

EeKernelResult EeKernel::dispatchNext() {
    if (const auto best = bestReady()) return switchTo(*best);
    host_.setPc(idleStub());
    host_.setExecutionMode(EeExecMode::Idle);
    return {EeKernelOutcome::Idle, 0, {}};
}

EeKernelResult EeKernel::switchTo(std::uint32_t id) {
    auto* t = threadPtr(id);
    unready(id);
    t->state = EeThreadState::Running;
    current_ = id;
    if (t->fresh) {
        host_.resetContext();
        host_.setGpr(kA0, sext(t->start_arg));
        host_.setGpr(kSp, sext(t->stack + t->stack_size - 0x20));
        host_.setGpr(kGp, sext(t->gp));
        host_.setGpr(kRa, sext(threadExitStub()));
        host_.setPc(t->entry);
        t->fresh = false;
    } else {
        host_.restoreContext(id);
        if (t->pending_v0) host_.setGpr(kV0, sext(*t->pending_v0));
    }
    t->pending_v0.reset();
    t->dispatched = true;
    t->dispatched_at = host_.cycles();
    ++t->switches_in;
    host_.setExecutionMode(EeExecMode::Thread);
    return {EeKernelOutcome::Switched, 0, {}};
}

std::uint32_t EeKernel::threadStatus(const EeThread& t) const noexcept {
    switch (t.state) {
    case EeThreadState::Running: return t.dispatched ? 0x01 : 0x02;
    case EeThreadState::Ready: return t.suspended ? 0x08 : 0x02;
    case EeThreadState::Waiting: return t.suspended ? 0x0c : 0x04;
    case EeThreadState::Dormant: return 0x10;
    }
    return 0;
}

namespace {

constexpr std::uint32_t kEeStateVersion = 1;
constexpr std::size_t kMaxItems = 1u << 16;

void writeHandler(StateWriter& w, const EeHandler& h) {
    w.u32(h.id);
    w.u8(static_cast<std::uint8_t>(h.kind));
    for (std::uint32_t v : {h.cause, h.function, h.gp, h.arg}) w.u32(v);
}
EeHandler readHandler(StateReader& r) {
    EeHandler h;
    h.id = r.u32();
    const std::uint8_t kind = r.u8();
    if (kind > static_cast<std::uint8_t>(EeHandlerKind::Dmac)) r.fail("bad EE handler kind");
    h.kind = static_cast<EeHandlerKind>(kind);
    for (std::uint32_t* v : {&h.cause, &h.function, &h.gp, &h.arg}) *v = r.u32();
    return h;
}
template <typename C> void writeIds(StateWriter& w, const C& c) {
    w.count(c.size());
    for (std::uint32_t x : c) w.u32(x);
}
template <typename C> void readIds(StateReader& r, C& c) {
    c.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n; ++i) c.push_back(r.u32());
}
void writeOptional(StateWriter& w, const std::optional<std::uint32_t>& v) {
    w.flag(v.has_value());
    w.u32(v.value_or(0));
}
std::optional<std::uint32_t> readOptional(StateReader& r) {
    const bool has = r.flag();
    const std::uint32_t v = r.u32();
    return has ? std::optional<std::uint32_t>(v) : std::nullopt;
}
EeExecMode readMode(StateReader& r) {
    const std::uint8_t m = r.u8();
    if (m > static_cast<std::uint8_t>(EeExecMode::Exception)) r.fail("bad EE execution mode");
    return static_cast<EeExecMode>(m);
}

}

void EeKernel::saveState(StateWriter& w) const {
    w.u32(kEeStateVersion);
    for (std::uint32_t v : {config_.stub_base, config_.handler_stack_top, config_.boot_stack_pointer, config_.ram_bytes}) w.u32(v);
    writeOptional(w, config_.syscall_table_mirror);
    w.flag(config_.unsupported_returns_error);
    w.u32(config_.system_config);
    w.flag(initialized_);

    for (const auto& slot : threads_) {
        w.flag(slot.has_value());
        if (!slot) continue;
        const EeThread& t = *slot;
        w.u32(t.id);
        w.u8(static_cast<std::uint8_t>(t.state));
        for (std::uint32_t v : {t.entry, t.stack, t.stack_size, t.gp, t.initial_priority, t.current_priority, t.attr, t.option,
                                t.wait_type, t.wait_id, t.wakeup_count, t.start_arg, t.root})
            w.u32(v);
        w.flag(t.fresh);
        w.flag(t.dispatched);
        w.flag(t.suspended);
        writeOptional(w, t.pending_v0);
        w.u64(t.run_cycles);
        w.u64(t.dispatched_at);
        w.u64(t.switches_in);
    }
    w.u32(thread_id_fresh_);
    writeIds(w, thread_ids_freed_);
    for (const auto& q : ready_) writeIds(w, q);
    w.u32(current_);
    w.flag(need_resched_);
    w.flag(deferred_resched_);
    w.flag(yield_equal_);
    for (const auto& slot : semas_) {
        w.flag(slot.has_value());
        if (!slot) continue;
        for (std::uint32_t v : {slot->id, slot->count, slot->max_count, slot->init_count, slot->attr, slot->option}) w.u32(v);
        writeIds(w, slot->waiters);
    }
    for (const auto& list : intc_) { w.count(list.size()); for (const EeHandler& h : list) writeHandler(w, h); }
    for (const auto& list : dmac_) { w.count(list.size()); for (const EeHandler& h : list) writeHandler(w, h); }
    w.u32(next_handler_id_);
    w.count(frames_.size());
    for (const Frame& f : frames_) {
        w.flag(f.interrupt);
        w.u8(static_cast<std::uint8_t>(f.resume_mode));
        w.u8(static_cast<std::uint8_t>(f.mode));
        w.count(f.queue.size());
        for (const PendingHandler& p : f.queue) {
            writeHandler(w, p.handler);
            w.u32(p.epc);
            w.flag(p.routine);
            w.flag(p.alarm);
            w.u32(p.alarm_id);
            w.u32(p.alarm_target);
        }
        w.count(f.next);
    }
    w.count(installed_.size());
    for (const auto& [number, address] : installed_) { w.u32(static_cast<std::uint32_t>(number)); w.u32(address); }
    w.u32(heap_end_);
    w.u64(gs_imr_);
    w.u32(vsync_flag_);
    w.u32(vsync_field_);
    for (const Alarm& a : alarms_) {
        w.flag(a.used);
        for (std::uint32_t v : {a.target, a.set_count, a.function, a.arg}) w.u32(v);
        w.flag(a.held);
    }
    w.u32(alarm_compare_);
    w.u32(system_config_);
    w.count(launch_args_.size());
    for (const std::string& a : launch_args_) w.text(a);
    for (const auto& port : debug_ports_) {
        w.flag(port.has_value());
        if (port) for (std::uint32_t v : {port->protocol, port->option, port->callback}) w.u32(v);
    }
    for (std::uint32_t v : sif_keys_) w.u32(v);
    w.count(sif_transfers_.size());
    for (const SifTransfer& t : sif_transfers_) { w.u32(t.id); w.u64(t.ticket); }
    w.u32(next_sif_id_);
    writeOptional(w, exit_code_);
}

bool EeKernel::loadState(StateReader& r) {
    if (r.u32() != kEeStateVersion) { r.fail("EE kernel state from another version"); return false; }
    for (std::uint32_t* v : {&config_.stub_base, &config_.handler_stack_top, &config_.boot_stack_pointer, &config_.ram_bytes}) *v = r.u32();
    config_.syscall_table_mirror = readOptional(r);
    config_.unsupported_returns_error = r.flag();
    config_.system_config = r.u32();
    initialized_ = r.flag();

    for (std::size_t id = 0; id < threads_.size(); ++id) {
        threads_[id].reset();
        if (!r.flag()) continue;
        EeThread t;
        t.id = r.u32();
        const std::uint8_t state = r.u8();
        if (state > static_cast<std::uint8_t>(EeThreadState::Dormant) || t.id != id) r.fail("bad EE thread record");
        t.state = static_cast<EeThreadState>(state);
        for (std::uint32_t* v : {&t.entry, &t.stack, &t.stack_size, &t.gp, &t.initial_priority, &t.current_priority, &t.attr, &t.option,
                                 &t.wait_type, &t.wait_id, &t.wakeup_count, &t.start_arg, &t.root})
            *v = r.u32();
        t.fresh = r.flag();
        t.dispatched = r.flag();
        t.suspended = r.flag();
        t.pending_v0 = readOptional(r);
        t.run_cycles = r.u64();
        t.dispatched_at = r.u64();
        t.switches_in = r.u64();
        threads_[id] = t;
    }
    thread_id_fresh_ = r.u32();
    readIds(r, thread_ids_freed_);
    for (auto& q : ready_) readIds(r, q);
    ready_bits_ = {};
    for (std::uint32_t p = 0; p < ready_.size(); ++p)
        if (!ready_[p].empty()) ready_bits_[p >> 6] |= std::uint64_t(1) << (p & 63);
    current_ = r.u32();
    need_resched_ = r.flag();
    deferred_resched_ = r.flag();
    yield_equal_ = r.flag();
    for (auto& slot : semas_) {
        slot.reset();
        if (!r.flag()) continue;
        EeSemaphore s;
        for (std::uint32_t* v : {&s.id, &s.count, &s.max_count, &s.init_count, &s.attr, &s.option}) *v = r.u32();
        readIds(r, s.waiters);
        slot = std::move(s);
    }
    for (auto& list : intc_) { list.clear(); for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) list.push_back(readHandler(r)); }
    for (auto& list : dmac_) { list.clear(); for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) list.push_back(readHandler(r)); }
    next_handler_id_ = r.u32();
    frames_.clear();
    for (std::size_t i = 0, n = r.count(256); i < n && r.ok(); ++i) {
        Frame f;
        f.interrupt = r.flag();
        f.resume_mode = readMode(r);
        f.mode = readMode(r);
        for (std::size_t q = 0, qn = r.count(kMaxItems); q < qn && r.ok(); ++q) {
            PendingHandler p;
            p.handler = readHandler(r);
            p.epc = r.u32();
            p.routine = r.flag();
            p.alarm = r.flag();
            p.alarm_id = r.u32();
            p.alarm_target = r.u32();
            f.queue.push_back(p);
        }
        f.next = r.count(f.queue.size());
        frames_.push_back(std::move(f));
    }
    installed_.clear();
    for (std::size_t i = 0, n = r.count(kEeSyscallMax * 2); i < n && r.ok(); ++i) {
        const auto number = static_cast<std::int32_t>(r.u32());
        installed_[number] = r.u32();
    }
    heap_end_ = r.u32();
    gs_imr_ = r.u64();
    vsync_flag_ = r.u32();
    vsync_field_ = r.u32();
    for (Alarm& a : alarms_) {
        a.used = r.flag();
        for (std::uint32_t* v : {&a.target, &a.set_count, &a.function, &a.arg}) *v = r.u32();
        a.held = r.flag();
    }
    alarm_compare_ = r.u32();
    system_config_ = r.u32();
    launch_args_.clear();
    for (std::size_t i = 0, n = r.count(64); i < n && r.ok(); ++i) launch_args_.push_back(r.text());
    for (auto& port : debug_ports_) {
        port.reset();
        if (!r.flag()) continue;
        DebugPortSocket s;
        for (std::uint32_t* v : {&s.protocol, &s.option, &s.callback}) *v = r.u32();
        port = s;
    }
    for (std::uint32_t& v : sif_keys_) v = r.u32();
    sif_transfers_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        SifTransfer t;
        t.id = r.u32();
        t.ticket = r.u64();
        sif_transfers_.push_back(t);
    }
    next_sif_id_ = r.u32();
    exit_code_ = readOptional(r);

    if (r.ok()) {
        const auto inside = [](std::uint32_t id) { return id < kEeThreadMax; };
        if (!inside(current_)) r.fail("EE current thread out of range");
        for (const auto& q : ready_) for (std::uint32_t id : q) if (!inside(id)) r.fail("EE ready queue out of range");
        for (const auto& s : semas_) if (s) for (std::uint32_t id : s->waiters) if (!inside(id)) r.fail("EE semaphore waiter out of range");
    }
    return r.ok();
}

}
