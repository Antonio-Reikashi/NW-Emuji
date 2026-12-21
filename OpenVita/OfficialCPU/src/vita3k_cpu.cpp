// SPDX-License-Identifier: GPL-2.0-or-later
#include <official_cpu/vita3k_cpu.h>
#include <official_cpu/cached_ir.h>
#include <cpu/disasm/functions.h>
#include <mem/ptr.h>
#include <bit>
#include <cstdio>
#include <mutex>
#include <unordered_map>

namespace {
struct SharedReservation {
    const MemState* memory;
    uint32_t address;
    unsigned bytes;
    uint64_t expected;
};
std::mutex guest_memory_mutex;
std::unordered_map<const void*,SharedReservation> guest_reservations;
void invalidate_reservations(const MemState& memory,uint32_t address,unsigned bytes) {
    for(auto it=guest_reservations.begin();it!=guest_reservations.end();) {
        const auto& reservation=it->second;
        if(reservation.memory==&memory&&uint64_t(address)<uint64_t(reservation.address)+reservation.bytes&&uint64_t(address)+bytes>reservation.address)
            it=guest_reservations.erase(it);
        else ++it;
    }
}
class OfficialInterpreterCPU final : public CPUState, private official_cpu::MemoryAccess {
public:
    OfficialInterpreterCPU(MemState& memory, SceUID id, size_t processor, bool optimize)
        : CPUState(memory,id,processor), engine(*this) {engine.optimize=optimize;}
    ~OfficialInterpreterCPU() override {clear_reservation();}
    GuestExit run(RunMode mode) override {
        const bool step=mode==RunMode::single_step;
        for(;;) {
            std::lock_guard lock(mutex);
            if(engine.stop_requested.exchange(false))return {GuestExit::Kind::stopped};
            if(!step && return_pc && get_pc()==(return_pc&~1u) && is_thumb_mode()==bool(return_pc&1))
                return {GuestExit::Kind::returned,get_reg(0)};
            try {
                if(log_code)std::fprintf(stderr,"OfficialCPU thread=%d pc=0x%08x mode=%s\n",thread_id,get_pc(),is_thumb_mode()?"Thumb":"ARM");
                engine.supervisor_call.reset();
                const size_t completed=engine.run(1,step);
                if(engine.supervisor_call) {
                    const uint32_t nid=uint32_t(engine.read(get_pc()+arm::ARM_INSTRUCTION_SIZE,4));
                    engine.supervisor_call.reset();
                    return {GuestExit::Kind::import,nid,step};
                }
                if(step)return {GuestExit::Kind::stopped,0,completed!=0};
            } catch(const std::exception& error) {
                diagnostic=error.what();
                std::fprintf(stderr,"OfficialCPU thread=%d: %s\n",thread_id,diagnostic.c_str());
                return {GuestExit::Kind::fault};
            }
        }
    }
    void request_stop() override {engine.stop_requested.store(true);}
    void invalidate_jit_cache(Address start,size_t length) override {std::lock_guard lock(mutex);engine.invalidate(start,length);}
    void clear_exclusive() override {engine.clear_exclusive();}
    uint32_t get_reg(uint8_t index) override {return engine.state.r.at(index);}
    void set_reg(uint8_t index,uint32_t value) override {engine.state.r.at(index)=value;}
    uint32_t get_cpsr() override {return engine.state.cpsr;}
    void set_cpsr(uint32_t value) override {engine.state.cpsr=value;}
    uint32_t get_tpidruro() override {return engine.state.cp15[0];}
    void set_tpidruro(uint32_t value) override {engine.state.cp15[0]=value;}
    uint32_t get_tpidrurw() override {return engine.state.cp15[1];}
    void set_tpidrurw(uint32_t value) override {engine.state.cp15[1]=value;}
    float get_float_reg(uint8_t index) override {return std::bit_cast<float>(engine.state.ext.at(index));}
    void set_float_reg(uint8_t index,float value) override {engine.state.ext.at(index)=std::bit_cast<uint32_t>(value);}
    uint32_t get_fpscr() override {return engine.state.fpscr;}
    void set_fpscr(uint32_t value) override {engine.state.fpscr=value;}
    CPUContext get_context() override {
        CPUContext result;
        result.cpu_registers=engine.state.r;
        result.fpu_registers=std::bit_cast<std::array<float,64>>(engine.state.ext);
        result.cpsr=engine.state.cpsr;result.fpscr=engine.state.fpscr;result.tpidrurw=get_tpidrurw();
        return result;
    }
    void set_context(const CPUContext& context) override {
        engine.state.r=context.cpu_registers;
        engine.state.ext=std::bit_cast<std::array<uint32_t,64>>(context.fpu_registers);
        engine.state.cpsr=context.cpsr;engine.state.fpscr=context.fpscr;set_tpidrurw(context.tpidrurw);
    }
    void set_log_code(bool value) override {log_code=value;}
    void set_log_mem(bool value) override {log_mem=value;}
    bool get_log_mem() override {return log_mem;}
    std::string diagnostic;
private:
    official_cpu::Engine engine;
    std::mutex mutex;
    bool log_code=false,log_mem=false;
    void check_range(uint32_t address,unsigned bytes) const {
        if(bytes==0||bytes>8||address<mem.host_page_size||uint64_t(address)+bytes>uint64_t(UINT32_MAX)+1||!is_valid_addr_len(mem,address,bytes))
            throw official_cpu::MemoryFault(address);
    }
    uint64_t read_unlocked(uint32_t address,unsigned bytes) const {
        check_range(address,bytes);
        uint64_t result=0;
        for(unsigned i=0;i<bytes;i++)result|=uint64_t(*Ptr<const uint8_t>(address+i).get(mem))<<(i*8);
        if(log_mem)std::fprintf(stderr,"OfficialCPU read%u address=0x%08x\n",bytes*8,address);
        return result;
    }
    void write_unlocked(uint32_t address,uint64_t value,unsigned bytes) {
        check_range(address,bytes);
        for(unsigned i=0;i<bytes;i++)*Ptr<uint8_t>(address+i).get(mem)=uint8_t(value>>(i*8));
        if(log_mem)std::fprintf(stderr,"OfficialCPU write%u address=0x%08x\n",bytes*8,address);
    }
    uint64_t read(uint32_t address,unsigned bytes) const override {
        std::lock_guard lock(guest_memory_mutex);return read_unlocked(address,bytes);
    }
    void write(uint32_t address,uint64_t value,unsigned bytes) override {
        std::lock_guard lock(guest_memory_mutex);
        check_range(address,bytes);invalidate_reservations(mem,address,bytes);write_unlocked(address,value,bytes);
    }
    bool supports_exclusive() const override {return true;}
    uint64_t read_exclusive(uint32_t address,unsigned bytes) override {
        std::lock_guard lock(guest_memory_mutex);
        const uint64_t value=read_unlocked(address,bytes);
        guest_reservations[this]=SharedReservation{&mem,address,bytes,value};
        return value;
    }
    bool write_exclusive(uint32_t address,uint64_t value,unsigned bytes) override {
        std::lock_guard lock(guest_memory_mutex);
        const auto found=guest_reservations.find(this);
        if(found==guest_reservations.end())return false;
        const auto saved=found->second;guest_reservations.erase(found);
        if(saved.memory!=&mem||saved.address!=address||saved.bytes!=bytes)return false;
        if(read_unlocked(address,bytes)!=saved.expected)return false;
        invalidate_reservations(mem,address,bytes);write_unlocked(address,value,bytes);
        return true;
    }
    void clear_reservation() override {
        std::lock_guard lock(guest_memory_mutex);guest_reservations.erase(this);
    }
    std::optional<uint32_t> read_code(uint32_t address) const override {
        try{return uint32_t(read(address,4));}catch(const official_cpu::MemoryFault&){return {};}
    }
};
}
CPUStatePtr create_official_interpreter_cpu(MemState& mem,SceUID thread_id,size_t processor_id,bool optimize) {
    auto cpu=std::make_unique<OfficialInterpreterCPU>(mem,thread_id,processor_id,optimize);
    if(!init(cpu->disasm))return nullptr;
    return cpu;
}
std::string official_interpreter_diagnostic(CPUState& cpu) {
    if(auto* interpreter=dynamic_cast<OfficialInterpreterCPU*>(&cpu))return interpreter->diagnostic;
    return {};
}
