// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace emuji_bios {

class StateWriter;
class StateReader;

inline constexpr std::uint32_t kIopTrapCodeBase = 0xE1000u;
enum class IopTrap : std::uint32_t {
    Return = 0x002,
    Interrupt = 0x003,
    ThreadExit = 0x005,
    ServiceBase = 0x100
};
inline constexpr std::uint32_t kIopRamBytes = 2u << 20;

constexpr std::uint32_t iopTrapInstruction(std::uint32_t id) {
    return 0x0000000cu | ((kIopTrapCodeBase | (id & 0xFFFu)) << 6);
}

class IopKernelHost {
public:
    virtual ~IopKernelHost() = default;
    virtual std::uint8_t* ram() = 0;
    virtual void codeWritten(std::uint32_t address, std::uint32_t bytes) = 0;
    virtual std::uint32_t gpr(unsigned index) = 0;
    virtual void setGpr(unsigned index, std::uint32_t value) = 0;
    virtual std::uint32_t pc() = 0;
    virtual void setPc(std::uint32_t pc) = 0;
    virtual std::uint32_t status() = 0;
    virtual void setStatus(std::uint32_t status) = 0;
    virtual std::uint32_t epc() = 0;
    virtual std::uint32_t cause() = 0;
    virtual void saveContext(std::uint32_t slot) = 0;
    virtual void restoreContext(std::uint32_t slot) = 0;
    virtual void dropContext(std::uint32_t slot) = 0;
    virtual std::uint32_t hwRead32(std::uint32_t address) = 0;
    virtual void hwWrite32(std::uint32_t address, std::uint32_t value) = 0;
    virtual std::uint64_t cycles() = 0;
    virtual std::optional<std::vector<std::uint8_t>> readDiscFile(const std::string& path) = 0;
    virtual bool writeEeMemory(std::uint32_t , const void* , std::size_t ) { return false; }
    virtual void log(const std::string&) {}
    virtual std::uint32_t lineCycles() { return 2343; }
};

enum class IopKernelOutcome { Resume, Halted };
struct IopKernelResult {
    IopKernelOutcome outcome = IopKernelOutcome::Resume;
    std::string message;
};

struct IopResidentLibrary {
    const char* guest_import_key;
    std::uint32_t emuji_library;
};
const std::vector<IopResidentLibrary>& iopResidentLibraries();
bool iopIsResidentModuleName(const std::string& irx_module_name);

struct IopKernelConfig {
    std::string first_boot_image;
};

struct IopKernelEvent {
    std::string kind;
    std::uint32_t a = 0, b = 0, c = 0;
    std::string text;
};

enum class IopStepKind : std::uint8_t {
    None, RpcLoop, ServiceReturn, ServiceReturnZero, IoOpenDone, IoOpDone, ModuleStarted, LoadStarted,
    ModuleStopped, PostBoot, RpcGuestDone, IntrDone, VblankDone, TimerDone, LoaderReply, BootNext,
    ModLoadReply, RpcReply, BootThread, Sif0Done, Sif1Received, ProcessTimers, ArmSif1, GuestHandler,
    Count
};
struct IopStep {
    IopStepKind kind = IopStepKind::None;
    std::vector<std::uint32_t> v;
    std::string text;
    std::vector<IopStep> next;
    explicit operator bool() const noexcept { return kind != IopStepKind::None; }
};

class IopKernel {
public:
    explicit IopKernel(IopKernelHost& host, IopKernelConfig config = {});
    ~IopKernel();
    IopKernelResult boot();
    IopKernelResult trap(std::uint32_t trap_id);
    const std::vector<IopKernelEvent>& events() const noexcept { return events_; }
    std::function<void(const IopKernelEvent&)> on_event;

    void saveState(StateWriter& out) const;
    bool loadState(StateReader& in);

    using StepKind = IopStepKind;
    using Step = IopStep;
    static Step step(StepKind kind, std::vector<std::uint32_t> v = {}, std::string text = {}, Step next = {});
    static constexpr std::uint32_t kStatusOnly = 1;
    void run(const Step& s, std::uint32_t a = 0, std::uint32_t b = 0);
    struct Cont {
        Step fn;
        std::uint32_t slot = 0;
    };
    enum class ThState { Dormant, Ready, Running, Waiting };
    enum class WaitKind { None, Sleep, Delay, Sema, EventFlag, Vblank, Mailbox, Host };
    struct Thread {
        std::uint32_t id = 0, attr = 0, option = 0, entry = 0, stack = 0, stack_size = 0, gp = 0;
        std::uint32_t init_prio = 0, prio = 0, wakeups = 0, start_arg = 0;
        ThState state = ThState::Dormant;
        WaitKind wait = WaitKind::None;
        std::uint32_t wait_id = 0, evf_bits = 0, evf_mode = 0, evf_res = 0;
        bool has_context = false;
        std::optional<std::uint32_t> pending_v0;
        Step host_resume;
        Step host_entry;
        std::vector<Cont> conts;
    };
    struct Sema { std::uint32_t attr = 0, option = 0, count = 0, max = 0, init = 0; std::deque<std::uint32_t> waiters; };
    struct EventFlag { std::uint32_t attr = 0, option = 0, bits = 0, init = 0; std::deque<std::uint32_t> waiters; };
    struct Mailbox { std::uint32_t attr = 0, option = 0; std::deque<std::uint32_t> messages, waiters; };
    struct IntrHandler { std::uint32_t func = 0, arg = 0, gp = 0, mode = 0; };
    struct Timer {
        std::uint32_t id = 0; std::uint64_t due = 0; std::uint32_t interval = 0;
        std::uint32_t func = 0, arg = 0, gp = 0; std::uint32_t thread = 0;
        int kind = 0;
    };
    struct VblankHandler { std::uint32_t edge = 0, prio = 0, func = 0, arg = 0, gp = 0; };
    struct Library { std::string name; std::uint16_t version = 0; std::uint32_t table = 0; std::vector<std::uint32_t> funcs; };
    struct Module {
        std::uint32_t id = 0, base = 0, bytes = 0, entry = 0, gp = 0, text_size = 0; std::uint16_t version = 0;
        std::string name, path;
    };
    struct Block { std::uint32_t addr = 0, size = 0; };
    struct RpcRequest { std::uint32_t sd = 0, fno = 0, size = 0, receive = 0, rsize = 0, rmode = 0, client = 0, pkt = 0, rid = 0, recid = 0; };
    struct RpcServer { std::uint32_t sd = 0, sid = 0, func = 0, buff = 0, cfunc = 0, cbuff = 0, qd = 0, gp = 0; bool loader = false; };
    struct RpcQueue { std::uint32_t qd = 0, thread = 0; std::deque<RpcRequest> pending; };
    struct SifOut { std::vector<std::array<std::uint32_t, 4>> tags; std::uint32_t id = 0, cb = 0, cb_arg = 0, cb_gp = 0; };
    struct Device { std::string name; std::uint32_t dev = 0, ops = 0, gp = 0; };
    struct File { std::uint32_t dev_index = 0; std::uint32_t file_struct = 0; bool used = false; };
    struct Heap { std::uint32_t base = 0, size = 0; std::map<std::uint32_t, std::uint32_t> used; };
    struct HardTimer { std::uint32_t id = 0, counter = 0, compare = 0, func = 0, arg = 0, gp = 0, soft = 0; bool allocated = false; };
    struct CmdHandler { std::uint32_t func = 0, data = 0, gp = 0; };
    struct Service {
        std::string lib; std::uint32_t ordinal = 0;
        void (*fn)(IopKernel&) = nullptr;
    };

    IopKernelHost& host_;
    IopKernelConfig config_;
    std::vector<IopKernelEvent> events_;
    bool halted_ = false;
    std::uint64_t diag_calls_ = 0;
    std::uint64_t trace_services_left = 0, trace_services_from = 0;
    std::uint32_t timer_log_ = 0;
    std::uint32_t evf_irq_thread_logged_ = 0;
    std::uint32_t boot_count_ = 0;
    void queueIntrHandler(std::uint32_t irq);
    void queueVblankHandlers(unsigned edge);
    std::string current_image_;
    std::map<std::string, std::uint32_t> stub_tables_;
    std::uint32_t stub_table_next_ = 0x8000;
    std::set<std::uint32_t> first_call_done_;
    std::string halt_message_;

    std::vector<Block> blocks_;
    std::map<std::uint32_t, Thread> threads_;
    std::array<std::deque<std::uint32_t>, 128> ready_{};
    std::array<std::uint64_t, 2> ready_bits_{};
    std::uint32_t current_ = 0, next_thread_id_ = 1;
    bool in_interrupt_ = false;
    std::uint32_t next_slot_ = 0x20000;
    std::map<std::uint32_t, Sema> semas_;
    std::map<std::uint32_t, EventFlag> evfs_;
    std::map<std::uint32_t, Mailbox> mailboxes_;
    std::uint32_t next_sync_id_ = 1;
    std::map<std::uint32_t, IntrHandler> intr_;
    std::deque<Step> intr_work_;
    std::vector<VblankHandler> vblank_handlers_;
    std::vector<std::uint32_t> vblank_waiters_[2];
    std::vector<Timer> timers_;
    std::string pending_reboot_image_;
    std::uint32_t next_timer_id_ = 1;
    std::array<HardTimer, 6> hard_timers_{};
    std::vector<Library> libraries_;
    std::vector<Module> modules_;
    std::uint32_t next_module_id_ = 1;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> post_boot_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> post_boot_gp_;
    std::vector<std::vector<std::uint8_t>> boot_files_;
    std::vector<std::string> boot_names_;
    std::vector<Service> services_;
    std::vector<std::uint64_t> service_calls_;
    std::map<std::pair<std::string, std::uint32_t>, std::uint32_t> service_index_;
    std::map<std::uint32_t, std::uint32_t> unknown_logged_;
    std::uint32_t ee_buffer_ = 0;
    std::array<std::uint32_t, 32> sregs_{};
    std::deque<SifOut> sif_out_;
    bool sif0_busy_ = false;
    std::uint32_t sif_next_id_ = 1, sif_done_id_ = 0, packet_ring_ = 0, other_data_calls_ = 0;
    std::map<std::uint32_t, CmdHandler> cmd_handlers_;
    std::uint32_t user_cmd_table_ = 0, user_cmd_entries_ = 0, user_cmd_gp_ = 0;
    struct ClientRequest { std::uint32_t command = 0, gp = 0; };
    std::map<std::uint32_t, ClientRequest> rpc_clients_;
    std::uint32_t client_rpc_id_ = 0;
    std::map<std::uint32_t, RpcServer> servers_;
    std::map<std::uint32_t, RpcQueue> queues_;
    std::map<std::uint32_t, RpcRequest> taken_requests_;
    std::array<std::uint32_t, 16> dma_dir_{};
    std::vector<Device> devices_;
    std::array<File, 32> files_{};
    std::map<std::uint32_t, Heap> heaps_;
    std::uint32_t loader_requests_ = 0;

    void reset();
    void writeVectors();
    void hardwareInit();
    void emit(const std::string& kind, std::uint32_t a, std::uint32_t b = 0, std::uint32_t c = 0, std::string text = {});
    void note(const std::string& s);
    void fail(const std::string& s);
    std::uint8_t* ram() { return host_.ram(); }
    std::uint32_t rd32(std::uint32_t a) const;
    void wr32(std::uint32_t a, std::uint32_t v);
    std::uint8_t rd8(std::uint32_t a) const;
    void wr8(std::uint32_t a, std::uint8_t v);
    std::string rdStr(std::uint32_t a, std::size_t max = 256) const;
    void wrBytes(std::uint32_t a, const void* p, std::size_t n);
    std::uint32_t arg(unsigned i);
    void serviceReturn(std::uint32_t v0);
    std::uint32_t alloc(std::uint32_t mode, std::uint32_t size, std::uint32_t addr = 0);
    bool freeBlock(std::uint32_t addr);
    std::uint32_t maxFree() const;
    std::uint32_t totalFree() const;
    std::uint32_t createThread(std::uint32_t attr, std::uint32_t entry, std::uint32_t stack_size, std::uint32_t prio, std::uint32_t gp, std::uint32_t option = 0);
    void startThread(std::uint32_t id, std::uint32_t arg);
    std::uint32_t kernelThread(std::uint32_t prio, Step body);
    void makeReady(std::uint32_t id);
    void unready(std::uint32_t id);
    std::optional<std::uint32_t> firstReady() const;
    void blockCurrent(WaitKind kind, std::uint32_t wait_id, Step host_resume = {});
    void wake(std::uint32_t id, std::uint32_t v0);
    void schedule();
    void saveCurrent();
    void dispatch(std::uint32_t id);
    void goIdle();
    Thread* cur();
    std::uint32_t threadStatusWord(const Thread& t) const;
    void callGuest(std::uint32_t func, std::uint32_t gp, std::vector<std::uint32_t> args, Step then,
                   std::uint32_t reserve = 0, std::function<void(std::uint32_t, std::vector<std::uint32_t>&)> prep = {});
    void threadExit(bool from_trap);
    IopKernelResult interruptTrap();
    void runIntrWork();
    void queueGuestHandler(std::uint32_t func, std::uint32_t gp, std::vector<std::uint32_t> args, Step then = {});
    bool intr_guest_active_ = false;
    Step intr_guest_then_;
    bool intr_return_delayed_ = false;
    std::uint32_t intr_extra_cycles_ = 0;
    bool collectInterrupts();
    void queueDelay(std::uint32_t cycles, bool front);
    bool bootend_signalled_ = false;
    std::uint32_t kernel_timer_due_irq_ = 0;
    void enableIrq(std::uint32_t irq, bool on);
    bool irqEnabled(std::uint32_t irq);
    std::uint32_t addTimer(Timer t);
    void removeTimer(std::uint32_t id);
    void processTimers(bool interrupt_context);
    void armKernelTimer();
    void armSif1();
    void sif1Received();
    void sif0Done();
    void sifKick();
    std::uint32_t sifSendCmd(std::uint32_t cid, const std::uint32_t* packet_words, std::uint32_t psize, std::uint32_t src, std::uint32_t dest, std::uint32_t size);
    std::uint32_t sifSetDma(std::uint32_t list, std::uint32_t count);
    void rpcSendEnd(const RpcRequest& r, std::uint32_t data, std::uint32_t data_bytes);
    void rpcLoopStep(std::uint32_t qd);
    void rpcExec(const RpcRequest& r, Step then);
    void registerLoaderServer(std::uint32_t sid, std::uint32_t sd, std::uint32_t buff, std::uint32_t prio);
    void loaderRequest(const RpcRequest& r, const Step& done);
    void doReboot(const std::string& image_path);
    std::optional<std::array<char, 4>> imageLoaderVersion();
    struct LoadResult { std::int32_t id = 0; std::uint32_t res = 0; };
    void loadStart(const std::vector<std::uint8_t>& file, const std::string& path, const std::vector<std::string>& args, Step then);
    std::int32_t loadModule(const std::vector<std::uint8_t>& file, const std::string& path, Module& out, std::uint32_t at = 0, bool high = false);
    bool linkImports(std::uint32_t text, std::uint32_t text_bytes, std::string& missing);
    std::int32_t registerLibrary(std::uint32_t table);
    void bootStep(std::size_t index, bool publish_boot_end);
    void postBootStep(std::vector<std::uint32_t> order, std::size_t index, bool publish_boot_end);
    std::optional<std::vector<std::uint8_t>> readModuleFile(const std::string& path);
    std::int32_t loadEeProgram(const std::vector<std::uint8_t>& file, const std::string& section, std::uint32_t& entry, std::uint32_t& gp);
    void buildServiceTable();
    std::uint32_t serviceFor(const std::string& lib, std::uint32_t ordinal);
    void callService(std::uint32_t index);
    std::string formatPrintf(std::uint32_t fmt, const std::function<std::uint32_t()>& next_arg);
    void ioOpen(std::uint32_t path, std::uint32_t mode, unsigned op = 3);
    void ioOp(unsigned op, std::uint32_t fd, std::vector<std::uint32_t> args);
    void addDevice(std::uint32_t dev);
};

}
