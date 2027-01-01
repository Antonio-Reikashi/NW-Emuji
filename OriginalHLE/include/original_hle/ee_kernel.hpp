// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "original_hle/elf_loader.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace emuji_bios {

class StateWriter;
class StateReader;

namespace ee_call {
inline constexpr std::int32_t VideoModeSet = 0x02, ProgramExit = 0x04, GuestCallReturn = -0x05,
    ProgramLoadExecute = 0x06, ProgramExecute = 0x07, TlbVectorSet = 0x0d, CommonVectorSet = 0x0e, IntcHandlerAdd = 0x10, IntcHandlerRemove = 0x11,
    DmacHandlerAdd = 0x12, DmacHandlerRemove = 0x13, IntcCauseEnable = 0x14,
    IntcCauseDisable = 0x15, DmacCauseEnable = 0x16, DmacCauseDisable = 0x17, AlarmSet = 0x18, AlarmRelease = 0x19, IntcCauseEnableIrq = -0x1a,
    IntcCauseDisableIrq = -0x1b, DmacCauseEnableIrq = -0x1c, DmacCauseDisableIrq = -0x1d,
    AlarmSetIrq = -0x1e, AlarmReleaseIrq = -0x1f,
    ThreadCreate = 0x20, ThreadDelete = 0x21, ThreadStart = 0x22, ThreadExit = 0x23, ThreadExitDelete = 0x24, ThreadTerminate = 0x25,
    ThreadTerminateIrq = -0x26,
    ThreadPrioritySet = 0x29, ThreadPrioritySetIrq = -0x2a, ThreadRotate = 0x2b, ThreadRotateIrq = -0x2c,
    ThreadSelf = 0x2f, ThreadSelfIrq = -0x2f,
    ThreadQuery = 0x30, ThreadQueryIrq = -0x31, MainStackSetup = 0x3c,
    HeapSetup = 0x3d, HeapEndQuery = 0x3e, SemaCreate = 0x40, SemaDelete = 0x41,
    SemaSignal = 0x42, SemaSignalIrq = -0x43, SemaWait = 0x44, SemaPoll = 0x45,
    SemaPollIrq = -0x46, SemaQuery = 0x47, SemaQueryIrq = -0x48,
    ServiceEntryQuery = 0x5b, CacheSync = 0x64, CacheSyncIrq = 0x68, SifDmaHalt = 0x6b, GsImrRead = 0x70,
    GsImrWrite = 0x71, ServiceInstall = 0x74, SifDmaStatus = 0x76, SifDmaQueue = 0x77,
    SifReceiveArm = 0x78, SifRegWrite = 0x79, SifRegRead = 0x7a, DebugPortCall = 0x7c,
    SystemConfigWrite = 0x4a, SystemConfigRead = 0x4b, CacheEnable = 0x61, CacheDisable = 0x62, Cop0Read = 0x63, VsyncFlagSet = 0x73, MemorySizeQuery = 0x7f,
    ThreadSleep = 0x32, ThreadWakeup = 0x33, ThreadWakeupIrq = -0x34, ThreadWakeupCancel = 0x35,
    ThreadWakeupCancelIrq = -0x36, ThreadSuspend = 0x37, ThreadSuspendIrq = -0x38, ThreadResume = 0x39, ThreadResumeIrq = -0x3a;
inline constexpr std::uint32_t kBuiltinSelector = 0x40000000u;
inline constexpr std::int32_t TimerRoutine = 0x12c;
inline constexpr std::uint32_t kTimerIntcCause = 12;
}

inline constexpr std::uint32_t kEeError = 0xffffffffu;
inline constexpr std::uint32_t kEeThreadMax = 256, kEeSemaMax = 256, kEeSyscallMax = 512;
inline constexpr std::uint32_t kEeIntcCauses = 15, kEeDmacCauses = 16;

using EeContextSlot = std::uint32_t;
inline constexpr EeContextSlot kEeFrameSlotBase = 0x1000;

enum class EeExecMode {
    Thread,
    Handler,
    Idle,
    UserHandler,
    Exception
};

struct GsCrtRegisters { std::uint64_t smode1 = 0, smode2 = 0, srfsh = 0, synch1 = 0, synch2 = 0, syncv = 0; };
std::optional<GsCrtRegisters> videoModeRegisters(std::uint32_t interlace, std::uint32_t mode, std::uint32_t ffmd);

struct TlbEntry { std::uint32_t page_mask = 0, entry_hi = 0, entry_lo0 = 0, entry_lo1 = 0; };
const std::vector<TlbEntry>& bootTlbEntries();
std::optional<std::uint32_t> bootTlbTranslate(std::uint32_t virtual_address);

struct SifDmaDescriptor { std::uint32_t src = 0, dest = 0, size = 0, attr = 0; };
enum class SifDmaState { Queued, Active, Complete };

struct EeKernelDiagnostic {
    std::int32_t syscall = 0;
    std::string message;
};

class EeKernelHost {
public:
    virtual ~EeKernelHost() = default;
    virtual bool readMemory(std::uint32_t address, void* out, std::size_t bytes) = 0;
    virtual bool writeMemory(std::uint32_t address, const void* in, std::size_t bytes) = 0;
    virtual std::uint64_t gpr(unsigned index) = 0;
    virtual void setGpr(unsigned index, std::uint64_t value) = 0;
    virtual std::uint32_t pc() = 0;
    virtual void setPc(std::uint32_t pc) = 0;
    virtual void saveContext(EeContextSlot slot) = 0;
    virtual void restoreContext(EeContextSlot slot) = 0;
    virtual void resetContext() = 0;
    virtual void setExecutionMode(EeExecMode mode) = 0;
    virtual std::uint64_t cycles() = 0;
    virtual std::uint32_t intcStatus() = 0;
    virtual void acknowledgeIntc(std::uint32_t cause_bits) = 0;
    virtual std::uint32_t intcMask() = 0;
    virtual void setIntcMask(std::uint32_t mask) = 0;
    virtual std::uint32_t dmacStatus() = 0;
    virtual void acknowledgeDmac(std::uint32_t cause_bits) = 0;
    virtual std::uint32_t dmacMask() = 0;
    virtual void setDmacMask(std::uint32_t mask) = 0;
    virtual void flushCache(std::uint32_t mode) = 0;
    virtual void setVideoMode(std::uint32_t interlace, std::uint32_t mode, std::uint32_t field) = 0;
    virtual void writeGsImr(std::uint64_t effective_imr) = 0;
    virtual std::uint64_t gsCsr() { return 0; }
    virtual std::optional<std::uint32_t> cop0Register(unsigned ) { return std::nullopt; }
    virtual bool setCop0Register(unsigned , std::uint32_t ) { return false; }
    virtual std::optional<std::vector<std::uint8_t>> readProgramFile(const std::string& ) { return std::nullopt; }
    virtual void programReplaced(const std::string& ) {}
    virtual std::uint32_t timer3Count() { return 0; }
    virtual void setTimer3Compare(std::uint32_t , bool ) {}
    virtual std::optional<std::uint32_t> sifRegister(std::uint32_t index) = 0;
    virtual bool setSifRegister(std::uint32_t index, std::uint32_t value) = 0;
    virtual std::optional<std::uint64_t> sifQueueDma(const std::vector<SifDmaDescriptor>&) = 0;
    virtual SifDmaState sifDmaState(std::uint64_t ticket) = 0;
    virtual void sifArmReceive() = 0;
    virtual void sifHaltDma() = 0;
    virtual void kernelDiagnostic(const EeKernelDiagnostic&) {}
};

struct EeKernelConfig {
    std::uint32_t stub_base = 0x00010000;
    std::uint32_t handler_stack_top = 0x00030000;
    std::uint32_t boot_stack_pointer = 0x000fff00;
    std::uint32_t ram_bytes = kRamBytes;
    std::optional<std::uint32_t> syscall_table_mirror;
    bool unsupported_returns_error = false;
    std::uint32_t system_config = 0;
};

enum class EeThreadState { Running, Ready, Waiting, Dormant };

struct EeThread {
    std::uint32_t id = 0;
    EeThreadState state = EeThreadState::Dormant;
    std::uint32_t entry = 0, stack = 0, stack_size = 0, gp = 0;
    std::uint32_t initial_priority = 0, current_priority = 0, attr = 0, option = 0;
    std::uint32_t wait_type = 0, wait_id = 0, wakeup_count = 0, start_arg = 0;
    std::uint32_t root = 0;
    bool fresh = false;
    bool dispatched = false;
    bool suspended = false;
    std::optional<std::uint32_t> pending_v0;
    std::uint64_t run_cycles = 0, dispatched_at = 0, switches_in = 0;
};

struct EeSemaphore {
    std::uint32_t id = 0, count = 0, max_count = 0, init_count = 0, attr = 0, option = 0;
    std::deque<std::uint32_t> waiters;
};

enum class EeHandlerKind { Intc, Dmac };
struct EeHandler {
    std::uint32_t id = 0;
    EeHandlerKind kind = EeHandlerKind::Intc;
    std::uint32_t cause = 0, function = 0, gp = 0, arg = 0;
};

enum class EeKernelOutcome {
    Resume,
    Switched,
    GuestCall,
    Idle,
    ProgramStarted,
    Exited,
    Halted
};

struct EeKernelResult {
    EeKernelOutcome outcome = EeKernelOutcome::Halted;
    std::int32_t syscall = 0;
    std::string message;
    std::uint32_t cycles = 0;
};

std::uint32_t consoleCallCycles(std::int32_t number) noexcept;
inline constexpr std::uint32_t kSemaSignalWakeCycles = 586;
inline constexpr std::uint32_t kThreadRotateSwitchCycles = 500;
inline constexpr std::uint32_t kInterruptPathCycles = 372;

bool eeKernelImplements(std::int32_t number);

class EeKernel {
public:
    explicit EeKernel(EeKernelHost& host, EeKernelConfig config = {});
    bool initialize();
    EeKernelResult bootElf(const std::vector<std::uint8_t>& elf, const std::string& path,
                           ElfProfile profile = ElfProfile::Ps2Observed);
    EeKernelResult syscall(std::uint32_t syscall_pc);
    EeKernelResult interrupt();

    bool initialized() const noexcept { return initialized_; }
    std::uint32_t currentThreadId() const noexcept { return current_; }
    bool guestCallActive() const noexcept { return !frames_.empty(); }
    const EeThread* thread(std::uint32_t id) const noexcept;
    const EeSemaphore* semaphore(std::uint32_t id) const noexcept;
    std::vector<EeHandler> handlers(EeHandlerKind kind, std::uint32_t cause) const;
    std::size_t guestCallDepth() const noexcept { return frames_.size(); }
    std::optional<std::uint32_t> installedSyscall(std::int32_t number) const;
    std::uint32_t heapEnd() const noexcept { return heap_end_; }
    void seedSifSystemKey(std::uint32_t index, std::uint32_t value) noexcept { if (index < sif_keys_.size()) sif_keys_[index] = value; }
    std::uint64_t gsImr() const noexcept { return gs_imr_; }
    const std::vector<std::string>& launchArguments() const noexcept { return launch_args_; }
    std::optional<std::uint32_t> exitCode() const noexcept { return exit_code_; }
    std::uint32_t returnStub() const noexcept { return config_.stub_base; }
    std::uint32_t frameReturnStub(std::size_t depth) const noexcept {
        return depth == 0 ? config_.stub_base : config_.stub_base + 0x40 + kEeSyscallMax * 0x20 +
            static_cast<std::uint32_t>(depth - 1) * 0x10;
    }
    std::uint32_t threadExitStub() const noexcept { return config_.stub_base + 0x10; }
    std::uint32_t idleStub() const noexcept { return config_.stub_base + 0x20; }
    std::uint32_t builtinStub(std::uint32_t n) const noexcept { return config_.stub_base + 0x40 + n * 0x20; }
    const EeKernelConfig& config() const noexcept { return config_; }

    void saveState(StateWriter& out) const;
    bool loadState(StateReader& in);

private:
    struct PendingHandler {
        EeHandler handler; std::uint32_t epc = 0; bool routine = false;
        bool alarm = false; std::uint32_t alarm_id = 0, alarm_target = 0;
    };
    struct Alarm { bool used = false; std::uint32_t target = 0, set_count = 0, function = 0, arg = 0; bool held = false; };
    struct Frame {
        bool interrupt = false;
        EeExecMode resume_mode = EeExecMode::Thread;
        EeExecMode mode = EeExecMode::Handler;
        std::vector<PendingHandler> queue;
        std::size_t next = 0;
    };
    struct DebugPortSocket { std::uint32_t protocol = 0, option = 0, callback = 0; };
    struct SifTransfer { std::uint32_t id = 0; std::uint64_t ticket = 0; };
    struct Call {
        std::int32_t number = 0;
        std::uint32_t pc = 0;
        std::array<std::uint64_t, 8> a{};
        std::uint32_t arg(std::size_t i) const { return static_cast<std::uint32_t>(a[i]); }
    };

    EeKernelHost& host_;
    EeKernelConfig config_;
    bool initialized_ = false;
    std::array<std::optional<EeThread>, kEeThreadMax> threads_{};
    std::uint32_t thread_id_fresh_ = 2;
    std::deque<std::uint32_t> thread_ids_freed_{};
    std::array<std::deque<std::uint32_t>, 128> ready_{};
    std::array<std::uint64_t, 2> ready_bits_{};
    std::uint32_t current_ = 0;
    bool need_resched_ = false;
    bool deferred_resched_ = false;
    bool yield_equal_ = false;
    std::array<std::optional<EeSemaphore>, kEeSemaMax> semas_{};
    std::array<std::vector<EeHandler>, kEeIntcCauses> intc_{};
    std::array<std::vector<EeHandler>, kEeDmacCauses> dmac_{};
    std::uint32_t next_handler_id_ = 1;
    std::vector<Frame> frames_;
    std::map<std::int32_t, std::uint32_t> installed_;
    std::uint32_t heap_end_ = 0;
    std::uint64_t gs_imr_ = 0;
    std::uint32_t vsync_flag_ = 0, vsync_field_ = 0;
    std::array<std::uint32_t, 14> exception_vectors_{};
    std::array<Alarm, 64> alarms_{};
    std::uint32_t alarm_compare_ = 0;
    std::uint32_t system_config_ = 0;
    std::vector<std::string> launch_args_;
    std::array<std::optional<DebugPortSocket>, 12> debug_ports_{};
    std::array<std::uint32_t, 3> sif_keys_{};
    std::deque<SifTransfer> sif_transfers_;
    std::uint32_t next_sif_id_ = 1;
    std::optional<std::uint32_t> exit_code_;

    EeKernelResult dispatch(const Call& call, bool bypass_installed);
    EeKernelResult builtin(const Call& call);
    EeKernelResult finish(const Call& call, std::optional<std::uint64_t> v0, bool sign_extend = true);
    EeKernelResult halt(std::int32_t number, std::string message);
    EeKernelResult unsupported(const Call& call, const std::string& why);
    void diagnose(std::int32_t number, std::string message);
    bool inHandler() const noexcept { return !frames_.empty(); }
    EeKernelResult enterInstalledSyscall(const Call& call, std::uint32_t handler);
    EeKernelResult handlerReturn(const Call& call);
    std::size_t returningDepth(std::uint32_t syscall_pc) const noexcept;
    EeKernelResult runNextHandler();
    EeKernelResult finishInterrupt();
    std::uint32_t frameStackTop() const noexcept;
    EeKernelResult reschedule(bool current_to_tail);
    EeKernelResult blockCurrent(const Call& call);
    EeKernelResult dispatchNext();
    EeKernelResult switchTo(std::uint32_t id);
    void makeReady(std::uint32_t id, bool head = false);
    void unready(std::uint32_t id);
    std::optional<std::uint32_t> bestReady() const;
    EeThread* threadPtr(std::uint32_t id) noexcept;
    std::uint32_t threadStatus(const EeThread& thread) const noexcept;
    void resetProgramState();
    EeKernelResult startProgram(std::uint32_t entry, std::uint32_t gp, bool set_stack);
    void writeSyscallMirror(std::int32_t number);

    EeKernelResult threadService(const Call& call);
    EeKernelResult semaService(const Call& call);
    EeKernelResult handlerService(const Call& call);
    EeKernelResult sifService(const Call& call);
    EeKernelResult setupService(const Call& call);
    EeKernelResult debugPortService(const Call& call);
    EeKernelResult programExecute(const Call& call);
    EeKernelResult programLoadExecute(const Call& call);
    EeKernelResult alarmService(const Call& call);
    void armAlarmTimer();
    std::optional<std::uint32_t> earliestAlarm() const;
    void wake(std::uint32_t thread_id, std::uint32_t v0);

    std::optional<std::uint32_t> read32(std::uint32_t address);
    bool write32(std::uint32_t address, std::uint32_t value);
    std::optional<std::vector<std::uint32_t>> readWords(std::uint32_t address, std::size_t count);
    bool writeWords(std::uint32_t address, const std::vector<std::uint32_t>& words);
    std::optional<std::string> readString(std::uint32_t address, std::size_t limit);
};

}

namespace original_hle = emuji_bios;
