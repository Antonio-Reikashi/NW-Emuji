// SPDX-License-Identifier: GPL-2.0-or-later
#include <official_cpu/cached_ir.h>
#include "arm_fp.h"
#include <dynarmic/frontend/A32/a32_ir_emitter.h>
#include <dynarmic/frontend/A32/a32_types.h>
#include <dynarmic/frontend/A32/translate/a32_translate.h>
#include <dynarmic/frontend/A32/translate/translate_callbacks.h>
#include <dynarmic/common/fp/op.h>
#include <dynarmic/common/fp/fpcr.h>
#include <dynarmic/common/fp/fpsr.h>
#include <dynarmic/ir/opt/passes.h>
#include <algorithm>
#include <bit>
#include <iomanip>
#include <limits>
#include <sstream>
#include <type_traits>

namespace official_cpu {
namespace IR = Dynarmic::IR;
namespace A32 = Dynarmic::A32;
namespace FP = Dynarmic::FP;
using O = IR::Opcode;
namespace {
std::string hex(uint32_t n) { std::ostringstream out; out << "0x" << std::hex << n; return out.str(); }
using Value=RuntimeValue;
template<unsigned bits> uint64_t lane(Value a,unsigned index) {
    constexpr uint64_t mask=UINT64_MAX>>(64-bits);
    return ((index*bits<64?a.lo:a.hi) >> ((index*bits)%64))&mask;
}
template<unsigned bits> void set_lane(Value& a,unsigned index,uint64_t value) {
    constexpr uint64_t mask=UINT64_MAX>>(64-bits);
    auto& word=index*bits<64?a.lo:a.hi;
    const unsigned offset=(index*bits)%64;
    word=(word&~(mask<<offset))|((value&mask)<<offset);
}
template<unsigned bits,class F> Value lanes(Value a,Value b,F function) {
    Value out;
    out.active_bits=std::min(a.active_bits,b.active_bits);
    for(unsigned i=0;i<128/bits;i++)set_lane<bits>(out,i,function(lane<bits>(a,i),lane<bits>(b,i)));
    return out;
}
uint32_t nz(uint64_t v, unsigned bits) {
    if (bits == 32) v = uint32_t(v);
    return uint32_t((v >> (bits - 1)) << 31) | (v == 0 ? 0x40000000u : 0);
}
std::optional<size_t> cp15_index(const IR::Value::CoprocessorInfo& info) {
    if(info[0]!=15||info[2]!=0||info[4]!=0)return {};
    if(info[3]==13&&info[5]==3)return 0;
    if(info[1])return {};
    if(info[3]==13&&info[5]==2)return 1;
    if(info[3]==1&&info[5]==0)return 2;
    if(info[3]==3&&info[5]==0)return 3;
    return {};
}
struct TerminalCheck : boost::static_visitor<bool> {
    TerminalCheck() = default;
    template<class T> bool operator()(const T&) const { return true; }
    bool operator()(const IR::Term::Invalid&) const { return false; }
    bool operator()(const IR::Term::Interpret&) const { return false; }
    bool operator()(const IR::Term::If& t) const { return boost::apply_visitor(*this,t.then_) && boost::apply_visitor(*this,t.else_); }
    bool operator()(const IR::Term::CheckBit& t) const { return boost::apply_visitor(*this,t.then_) && boost::apply_visitor(*this,t.else_); }
    bool operator()(const IR::Term::CheckHalt& t) const { return boost::apply_visitor(*this,t.else_); }
};
struct Callbacks : A32::TranslateCallbacks {
    Engine& engine;
    unsigned count = 0;
    std::vector<std::pair<size_t,uint32_t>> starts;
    explicit Callbacks(Engine& engine) : engine(engine) {}
    std::optional<uint32_t> MemoryReadCode(uint32_t address) override {
        return engine.read_code(address);
    }
    bool PreCodeReadHook(bool, uint32_t, A32::IREmitter& ir) override {
        if (count++ < 64) return true;
        ir.SetTerm(IR::Term::LinkBlock{ir.current_location}); return false;
    }
    void PreCodeTranslationHook(bool, uint32_t pc, A32::IREmitter& ir) override {starts.emplace_back(ir.block.size(),pc);}
    uint64_t GetTicksForCode(bool, uint32_t, uint32_t) override { return 1; }
};
}
Unsupported::Unsupported(uint32_t pc, size_t index, const std::string& op)
    : Unsupported(pc,pc,index,op) {}
Unsupported::Unsupported(uint32_t pc,uint32_t guest_pc,size_t index,const std::string& op)
    : runtime_error("Unsupported official CPU operation at block " + hex(pc) + ", guest PC " + hex(guest_pc) + ", IR " + std::to_string(index) + ": " + op), pc(pc), guest_pc(guest_pc), ir_index(index) {}
MemoryFault::MemoryFault(uint32_t address) : runtime_error("Guest memory fault at " + hex(address)), address(address) {}
bool condition_passed(IR::Cond cond, uint32_t cpsr) {
    const bool n=cpsr>>31, z=(cpsr>>30)&1, c=(cpsr>>29)&1, v=(cpsr>>28)&1;
    switch(cond) {
    case IR::Cond::EQ:return z; case IR::Cond::NE:return !z;
    case IR::Cond::CS:return c; case IR::Cond::CC:return !c;
    case IR::Cond::MI:return n; case IR::Cond::PL:return !n;
    case IR::Cond::VS:return v; case IR::Cond::VC:return !v;
    case IR::Cond::HI:return c&&!z; case IR::Cond::LS:return !c||z;
    case IR::Cond::GE:return n==v; case IR::Cond::LT:return n!=v;
    case IR::Cond::GT:return !z&&n==v; case IR::Cond::LE:return z||n!=v;
    case IR::Cond::AL:return true; case IR::Cond::NV:return false;
    } return false;
}
Engine::Engine(size_t size) : memory(size) {}
Engine::Engine(MemoryAccess& memory) : external_memory(&memory) {}
uint64_t Engine::read(uint32_t address,unsigned bytes) const {
    if(external_memory)return external_memory->read(address,bytes);
    if (bytes == 0 || bytes > 8 || uint64_t(address)+bytes > memory.size()) throw MemoryFault(address);
    uint64_t result=0;
    for(unsigned i=0;i<bytes;i++) result|=uint64_t(memory[address+i])<<(i*8);
    return result;
}
std::optional<uint32_t> Engine::read_code(uint32_t address) const {
    if(external_memory)return external_memory->read_code(address);
    try{return uint32_t(read(address,4));}catch(const MemoryFault&){return {};}
}
void Engine::write(uint32_t address,uint64_t value,unsigned bytes) {
    if(external_memory){external_memory->write(address,value,bytes);invalidate(address,bytes);return;}
    if (bytes == 0 || bytes > 8 || uint64_t(address)+bytes > memory.size()) throw MemoryFault(address);
    if(reservation&&uint64_t(address)<uint64_t(reservation->address)+reservation->bytes&&uint64_t(address)+bytes>reservation->address)reservation.reset();
    for(unsigned i=0;i<bytes;i++) memory[address+i]=uint8_t(value>>(i*8));
    invalidate(address,bytes);
}
void Engine::clear_exclusive() {
    reservation.reset();
    if(external_memory)external_memory->clear_reservation();
}
void Engine::load32(uint32_t address,const std::vector<uint32_t>& words) { for(auto word:words) {write(address,word,4);address+=4;} }
void Engine::load16(uint32_t address,const std::vector<uint16_t>& words) { for(auto word:words) {write(address,word,2);address+=2;} }
void Engine::invalidate(uint32_t address,size_t length) {
    for(auto it=cache.begin();it!=cache.end();) {
        if(uint64_t(address)<uint64_t(it->second->end)+4 && uint64_t(address)+length>it->second->start) it=cache.erase(it);
        else ++it;
    }
}
bool Engine::supports(O op) {
    switch(op) {
#define SUPPORTED(name) case O::name:
#include "supported_ops.inc"
#undef SUPPORTED
        return true;
    default:return false;
    }
}
Program Engine::lower(const IR::Block& block,const std::unordered_map<const IR::Inst*,uint32_t>* origins) {
    Program p;
    p.start=A32::LocationDescriptor(block.Location()).PC();
    p.end=A32::LocationDescriptor(block.EndLocation()).PC();
    p.descriptor=block.Location().Value(); p.end_descriptor=block.EndLocation().Value(); p.guest_instructions=block.CycleCount();
    p.condition=block.GetCondition();
    if(block.HasConditionFailedLocation()) p.condition_failed=block.ConditionFailedLocation();
    p.terminal=block.GetTerminal();
    size_t index=0;
    for(const auto& inst:block) {
        if(!supports(inst.GetOpcode())) {
            const auto origin=origins?origins->find(&inst):std::unordered_map<const IR::Inst*,uint32_t>::const_iterator{};
            const uint32_t guest_pc=origins&&origin!=origins->end()?origin->second:p.start;
            throw Unsupported(p.start,guest_pc,index,IR::GetNameOf(inst.GetOpcode()));
        }
        if(inst.GetOpcode()==O::A32BXWritePC) p.writes_bx=true;
        if(inst.GetOpcode()==O::A32CoprocGetOneWord||inst.GetOpcode()==O::A32CoprocSendOneWord) {
            if(!cp15_index(inst.GetArg(0).GetCoprocInfo())) throw Unsupported(p.start,index,IR::GetNameOf(inst.GetOpcode())+" unsupported CP15 register/encoding");
        }
        if(IR::GetNameOf(inst.GetOpcode()).starts_with("FP")) p.uses_fp=true;
        if(IR::GetNameOf(inst.GetOpcode()).starts_with("A32Exclusive")) p.uses_exclusive=true;
        ++index;
    }
    if(!boost::apply_visitor(TerminalCheck{},p.terminal)) throw Unsupported(p.start,index,"terminal Interpret/Invalid");
    if(p.uses_fp) for(const auto& inst:block) {
        if(inst.GetOpcode()==O::A32SetFpscr) throw Unsupported(p.start,0,"mixed FPSCR writes and FP operations");
    }
    std::unordered_map<const IR::Inst*,size_t> slots;
    for(const auto& inst:block) {
        Operation op{inst.GetOpcode()};
        op.floating_point=IR::GetNameOf(inst.GetOpcode()).starts_with("FP");
        for(size_t i=0;i<inst.NumArgs();i++) {
            const auto arg=inst.GetArg(i);
            if(!arg.IsImmediate()) {
                auto it=slots.find(arg.GetInst());
                if(it==slots.end()) throw Unsupported(p.start,p.ops.size(),"non-topological IR reference");
                op.args[i]={it->second,false};
            } else {
                uint64_t value=0;
                switch(arg.GetType()) {
                case IR::Type::A32Reg:value=uint64_t(arg.GetA32RegRef());break;
                case IR::Type::A32ExtReg:value=uint64_t(arg.GetA32ExtRegRef());break;
                case IR::Type::Cond:value=uint64_t(arg.GetCond());break;
                case IR::Type::AccType:value=uint64_t(arg.GetAccType());break;
                case IR::Type::CoprocInfo:value=*cp15_index(arg.GetCoprocInfo());break;
                default:value=arg.GetImmediateAsU64();break;
                }
                op.args[i]={value,true};
            }
        }
        if(inst.GetOpcode()==O::GetNZFromOp) op.args[1]={inst.GetArg(0).GetType()==IR::Type::U64?64u:32u,true};
        slots[&inst]=p.ops.size();p.ops.push_back(op);
    }
    return p;
}
std::shared_ptr<const Program> Engine::translate(bool single_step) {
    const A32::LocationDescriptor location(state.r[15],A32::PSR{state.cpsr},A32::FPSCR{state.fpscr},single_step);
    const auto key=location.UniqueHash();
    if(auto found=cache.find(key);found!=cache.end()) {++cache_hits;return found->second;}
    Callbacks cb(*this);
    auto block=A32::Translate(location,&cb,{A32::ArchVersion::v7,false,true});
    std::unordered_map<const IR::Inst*,uint32_t> origins;
    size_t original_index=0,start_index=0;
    for(const auto& inst:block) {
        while(start_index+1<cb.starts.size()&&cb.starts[start_index+1].first<=original_index)++start_index;
        if(!cb.starts.empty())origins.emplace(&inst,cb.starts[start_index].second);
        ++original_index;
    }
    if(optimize) {
        Dynarmic::Optimization::A32GetSetElimination(block,{});
        Dynarmic::Optimization::DeadCodeElimination(block);
        Dynarmic::Optimization::ConstantPropagation(block);
        Dynarmic::Optimization::DeadCodeElimination(block);
        Dynarmic::Optimization::IdentityRemovalPass(block);
        Dynarmic::Optimization::VerificationPass(block);
    }
    auto p=std::make_shared<Program>(lower(block,&origins));
    cache.emplace(key,p);++translations;return p;
}
void Engine::apply_location(IR::LocationDescriptor descriptor) {
    const A32::LocationDescriptor loc(descriptor);
    state.r[15]=loc.PC();
    state.cpsr=(state.cpsr & ~A32::LocationDescriptor::CPSR_MODE_MASK) | loc.CPSR().Value();
}
void Engine::terminal(const IR::Terminal& term) {
    if(const auto* t=boost::get<IR::Term::LinkBlock>(&term)) apply_location(t->next);
    else if(const auto* t=boost::get<IR::Term::LinkBlockFast>(&term)) apply_location(t->next);
    else if(const auto* t=boost::get<IR::Term::If>(&term)) terminal(condition_passed(t->if_,state.cpsr)?t->then_:t->else_);
    else if(const auto* t=boost::get<IR::Term::CheckBit>(&term)) terminal(state.check?t->then_:t->else_);
    else if(const auto* t=boost::get<IR::Term::CheckHalt>(&term)) {if(!stop_requested.load(std::memory_order_relaxed))terminal(t->else_);}
}
void Engine::execute(const Program& p) {
    if(p.uses_fp && (state.fpscr&0x00009f00u)) throw Unsupported(p.start,0,"FPSCR enabled exception traps");
    if(p.uses_exclusive&&external_memory&&!external_memory->supports_exclusive())throw Unsupported(p.start,0,"shared exclusive monitor unavailable");
    if(!condition_passed(p.condition,state.cpsr)) {apply_location(p.condition_failed);return;}
    if(scratch.size()<p.ops.size())scratch.resize(p.ops.size());
    auto& values=scratch;
    for(size_t index=0;index<p.ops.size();index++) {
        const auto& op=p.ops[index];
        const auto get=[&](unsigned i)->Value {const auto a=op.args[i];return a.immediate?Value{a.value}:values[a.value];};
        const auto a=get(0),b=get(1),c=get(2);
        const uint64_t x=a.lo,y=b.lo,z=c.lo;
        Value out;
        FP::FPCR fpcr{state.fpscr};FP::FPSR fpsr{state.fpscr};
        switch(op.opcode) {
        case O::Void: case O::PushRSB:break;
        case O::Identity:out=a;break;
        case O::A32GetRegister:out.lo=state.r.at(x);break;
        case O::A32SetRegister:state.r.at(x)=uint32_t(y);break;
        case O::A32GetExtendedRegister32:out.lo=state.ext.at(x);break;
        case O::A32SetExtendedRegister32:state.ext.at(x)=uint32_t(y);break;
        case O::A32GetExtendedRegister64:{size_t n=(x-32)*2;out.lo=state.ext.at(n)|(uint64_t(state.ext.at(n+1))<<32);break;}
        case O::A32SetExtendedRegister64:{size_t n=(x-32)*2;state.ext.at(n)=uint32_t(y);state.ext.at(n+1)=uint32_t(y>>32);break;}
        case O::A32GetVector:{size_t n=x>=64?(x-64)*4:(x-32)*2;out.lo=state.ext.at(n)|(uint64_t(state.ext.at(n+1))<<32);if(x>=64)out.hi=state.ext.at(n+2)|(uint64_t(state.ext.at(n+3))<<32);else out.active_bits=64;break;}
        case O::A32SetVector:{size_t n=x>=64?(x-64)*4:(x-32)*2;state.ext.at(n)=uint32_t(b.lo);state.ext.at(n+1)=uint32_t(b.lo>>32);if(x>=64){state.ext.at(n+2)=uint32_t(b.hi);state.ext.at(n+3)=uint32_t(b.hi>>32);}break;}
        case O::A32GetCpsr:out.lo=state.cpsr;break;
        case O::A32SetCpsr:state.cpsr=uint32_t(x);break;
        case O::A32SetCpsrNZCV:state.cpsr=(state.cpsr&0x0fffffff)|a.flags;break;
        case O::A32SetCpsrNZCVRaw:state.cpsr=(state.cpsr&0x0fffffff)|(uint32_t(x)&0xf0000000);break;
        case O::A32SetCpsrNZCVQ:state.cpsr=(state.cpsr&0x07ffffff)|(uint32_t(x)&0xf8000000);break;
        case O::A32SetCpsrNZ:state.cpsr=(state.cpsr&0x3fffffff)|(a.flags&0xc0000000);break;
        case O::A32SetCpsrNZC:state.cpsr=(state.cpsr&0x1fffffff)|(a.flags&0xc0000000)|(uint32_t(y&1)<<29);break;
        case O::A32GetCFlag:out.lo=(state.cpsr>>29)&1;break;
        case O::A32OrQFlag:state.cpsr|=uint32_t(x&1)<<27;break;
        case O::A32GetGEFlags:out.lo=((state.cpsr>>16)&1?0xffu:0)|((state.cpsr>>17)&1?0xff00u:0)|((state.cpsr>>18)&1?0xff0000u:0)|((state.cpsr>>19)&1?0xff000000u:0);break;
        case O::A32SetGEFlags:state.cpsr=(state.cpsr&~0xf0000u)|((x&0x80)?0x10000:0)|((x&0x8000)?0x20000:0)|((x&0x800000)?0x40000:0)|((x&0x80000000)?0x80000:0);break;
        case O::A32SetGEFlagsCompressed:state.cpsr=(state.cpsr&~0xf0000u)|(uint32_t(x)&0xf0000u);break;
        case O::A32SetCheckBit:state.check=x&1;break;
        case O::A32CallSupervisor:supervisor_call=uint32_t(x);break;
        case O::A32CoprocGetOneWord:out.lo=state.cp15.at(x);break;
        case O::A32CoprocSendOneWord:state.cp15.at(x)=uint32_t(y);break;
        case O::A32ClearExclusive:clear_exclusive();break;
        case O::A32BXWritePC:state.cpsr=(state.cpsr&~0x20u)|(uint32_t(x&1)<<5);state.r[15]=uint32_t(x)&(x&1?~1u:~3u);break;
        case O::A32UpdateUpperLocationDescriptor:
            if(!p.writes_bx) {
                const A32::LocationDescriptor loc(IR::LocationDescriptor{p.end_descriptor});
                state.cpsr=(state.cpsr&~A32::LocationDescriptor::CPSR_MODE_MASK)|loc.CPSR().Value();
            }
            break;
        case O::A32GetFpscr:out.lo=state.fpscr;break;
        case O::A32SetFpscr:state.fpscr=uint32_t(x);break;
        case O::A32GetFpscrNZCV:out.lo=state.fpscr&0xf0000000;break;
        case O::A32SetFpscrNZCV:state.fpscr=(state.fpscr&0x0fffffff)|a.flags;break;
        case O::A32DataSynchronizationBarrier: case O::A32DataMemoryBarrier: case O::A32InstructionSynchronizationBarrier:std::atomic_thread_fence(std::memory_order_seq_cst);break;
        case O::GetCarryFromOp:out.lo=a.carry;break;
        case O::GetOverflowFromOp:out.lo=a.overflow;break;
        case O::GetNZCVFromOp:out.flags=a.flags;break;
        case O::GetNZFromOp:out.flags=nz(x,unsigned(y));break;
        case O::GetCFlagFromNZCV:out.lo=(a.flags>>29)&1;break;
        case O::NZCVFromPackedFlags:out.flags=uint32_t(x)&0xf0000000;break;
        case O::Pack2x32To1x64:out.lo=uint32_t(x)|(uint64_t(uint32_t(y))<<32);break;
        case O::Pack2x64To1x128:out.lo=x;out.hi=y;break;
        case O::ZeroExtendLongToQuad:out.lo=x;break;
        case O::LeastSignificantWord:out.lo=uint32_t(x);break;
        case O::LeastSignificantHalf:out.lo=uint16_t(x);break;
        case O::LeastSignificantByte:out.lo=uint8_t(x);break;
        case O::MostSignificantWord:out.lo=x>>32;break;
        case O::MostSignificantBit:out.lo=(x>>31)&1;break;
        case O::IsZero32:out.lo=uint32_t(x)==0;break;
        case O::IsZero64:out.lo=x==0;break;
        case O::TestBit:out.lo=y<64?(x>>y)&1:0;break;
        case O::ConditionalSelect32:out.lo=uint32_t(condition_passed(IR::Cond(x),state.cpsr)?y:z);break;
        case O::ConditionalSelect64:out.lo=condition_passed(IR::Cond(x),state.cpsr)?y:z;break;
        case O::ConditionalSelectNZCV:out=condition_passed(IR::Cond(x),state.cpsr)?b:c;break;
        case O::Add32: case O::Sub32:{
            const uint32_t lhs=uint32_t(x),rhs=uint32_t(y);
            const bool sub=op.opcode==O::Sub32;
            const uint64_t sum=uint64_t(lhs)+(sub?uint32_t(~rhs):rhs)+(z&1);
            const uint32_t result=uint32_t(sum);
            out.lo=result;out.carry=sum>>32;
            out.overflow=((sub?(lhs^rhs):~(lhs^rhs))&(lhs^result)&0x80000000u)!=0;
            out.flags=nz(result,32)|(uint32_t(out.carry)<<29)|(uint32_t(out.overflow)<<28);break;
        }
        case O::Add64: case O::Sub64:{
            const bool sub=op.opcode==O::Sub64;
            const unsigned __int128 sum=(unsigned __int128)x+(sub?~y:y)+(z&1);
            out.lo=uint64_t(sum);out.carry=sum>>64;
            out.overflow=((sub?(x^y):~(x^y))&(x^out.lo)&(uint64_t(1)<<63))!=0;
            out.flags=nz(out.lo,64)|(uint32_t(out.carry)<<29)|(uint32_t(out.overflow)<<28);break;
        }
        case O::Mul32:out.lo=uint32_t(x)*uint32_t(y);out.lo=uint32_t(out.lo);break;
        case O::Mul64:out.lo=x*y;break;
        case O::SignedMultiplyHigh64:out.lo=uint64_t(((__int128)std::bit_cast<int64_t>(x)*std::bit_cast<int64_t>(y))>>64);break;
        case O::UnsignedMultiplyHigh64:out.lo=uint64_t(((unsigned __int128)x*y)>>64);break;
        case O::UnsignedDiv32:out.lo=uint32_t(y)?uint32_t(x)/uint32_t(y):0;break;
        case O::UnsignedDiv64:out.lo=y?x/y:0;break;
        case O::SignedDiv32:{const int32_t lhs=int32_t(x),rhs=int32_t(y);out.lo=!rhs?0:lhs==INT32_MIN&&rhs==-1?uint32_t(INT32_MIN):uint32_t(lhs/rhs);break;}
        case O::SignedDiv64:{const int64_t lhs=std::bit_cast<int64_t>(x),rhs=std::bit_cast<int64_t>(y);out.lo=!rhs?0:lhs==INT64_MIN&&rhs==-1?uint64_t(INT64_MIN):uint64_t(lhs/rhs);break;}
#define BINARY(name,expr) case O::name##32:out.lo=uint32_t(expr);break;case O::name##64:out.lo=(expr);break
        BINARY(And,x&y); BINARY(AndNot,x&~y); BINARY(Eor,x^y); BINARY(Or,x|y);
#undef BINARY
        case O::Not32:out.lo=~uint32_t(x);out.lo=uint32_t(out.lo);break;
        case O::Not64:out.lo=~x;break;
        case O::SignExtendByteToWord:out.lo=uint32_t(int32_t(int8_t(x)));break;
        case O::SignExtendHalfToWord:out.lo=uint32_t(int32_t(int16_t(x)));break;
        case O::SignExtendByteToLong:out.lo=uint64_t(int64_t(int8_t(x)));break;
        case O::SignExtendHalfToLong:out.lo=uint64_t(int64_t(int16_t(x)));break;
        case O::SignExtendWordToLong:out.lo=uint64_t(int64_t(int32_t(x)));break;
        case O::ZeroExtendByteToWord:case O::ZeroExtendByteToLong:out.lo=uint8_t(x);break;
        case O::ZeroExtendHalfToWord:case O::ZeroExtendHalfToLong:out.lo=uint16_t(x);break;
        case O::ZeroExtendWordToLong:out.lo=uint32_t(x);break;
        case O::ByteReverseWord:out.lo=__builtin_bswap32(uint32_t(x));break;
        case O::ByteReverseHalf:out.lo=__builtin_bswap16(uint16_t(x));break;
        case O::ByteReverseDual:out.lo=__builtin_bswap64(x);break;
        case O::CountLeadingZeros32:out.lo=std::countl_zero(uint32_t(x));break;
        case O::CountLeadingZeros64:out.lo=std::countl_zero(x);break;
        case O::LogicalShiftLeft32:out.lo=y<32?uint32_t(uint32_t(x)<<y):0;out.carry=!y?z:y<=32?(x>>(32-y))&1:0;break;
        case O::LogicalShiftRight32:out.lo=y<32?uint32_t(x)>>y:0;out.carry=!y?z:y<=32?(x>>(y-1))&1:0;break;
        case O::ArithmeticShiftRight32:out.lo=y<32?uint32_t(int32_t(x)>>y):uint32_t(int32_t(x)>>31);out.carry=!y?z:y<32?(x>>(y-1))&1:(x>>31)&1;break;
        case O::RotateRight32:out.lo=std::rotr(uint32_t(x),int(y));out.carry=y?(out.lo>>31)&1:z;break;
        case O::RotateRightExtended:out.lo=(uint32_t(x)>>1)|(uint32_t(y&1)<<31);out.carry=x&1;break;
        case O::LogicalShiftLeft64:out.lo=y<64?x<<y:0;break;
        case O::LogicalShiftRight64:out.lo=y<64?x>>y:0;break;
        case O::ArithmeticShiftRight64:out.lo=uint64_t(std::bit_cast<int64_t>(x)>>(y<64?y:63));break;
        case O::RotateRight64:out.lo=std::rotr(x,int(y));break;
        case O::LogicalShiftLeftMasked32:out.lo=uint32_t(uint32_t(x)<<(y&31));break;
        case O::LogicalShiftRightMasked32:out.lo=uint32_t(x)>>(y&31);break;
        case O::ArithmeticShiftRightMasked32:out.lo=uint32_t(int32_t(x)>>(y&31));break;
        case O::RotateRightMasked32:out.lo=std::rotr(uint32_t(x),int(y&31));break;
        case O::LogicalShiftLeftMasked64:out.lo=x<<(y&63);break;
        case O::LogicalShiftRightMasked64:out.lo=x>>(y&63);break;
        case O::ArithmeticShiftRightMasked64:out.lo=uint64_t(std::bit_cast<int64_t>(x)>>(y&63));break;
        case O::RotateRightMasked64:out.lo=std::rotr(x,int(y&63));break;
        case O::ExtractRegister32:out.lo=z==0?uint32_t(x):z<32?uint32_t((uint32_t(x)>>z)|(uint32_t(y)<<(32-z))):0;break;
        case O::ExtractRegister64:out.lo=z==0?x:z<64?(x>>z)|(y<<(64-z)):0;break;
        case O::ReplicateBit32:out.lo=y<32&&(x>>y&1)?UINT32_MAX:0;break;
        case O::ReplicateBit64:out.lo=y<64&&(x>>y&1)?UINT64_MAX:0;break;
        case O::VectorAnd:out.lo=x&y;out.hi=a.hi&b.hi;out.active_bits=std::min(a.active_bits,b.active_bits);break;
        case O::VectorAndNot:out.lo=x&~y;out.hi=a.hi&~b.hi;out.active_bits=std::min(a.active_bits,b.active_bits);break;
        case O::VectorOr:out.lo=x|y;out.hi=a.hi|b.hi;out.active_bits=std::min(a.active_bits,b.active_bits);break;
        case O::VectorEor:out.lo=x^y;out.hi=a.hi^b.hi;out.active_bits=std::min(a.active_bits,b.active_bits);break;
        case O::VectorNot:out.lo=~x;out.hi=~a.hi;out.active_bits=a.active_bits;break;
#define VECTOR_BINARY(name,bits,expression) case O::Vector##name##bits:out=lanes<bits>(a,b,[](uint64_t lhs,uint64_t rhs){return expression;});break
#define VECTOR_WIDTHS(name,expression) VECTOR_BINARY(name,8,expression);VECTOR_BINARY(name,16,expression);VECTOR_BINARY(name,32,expression);VECTOR_BINARY(name,64,expression)
        VECTOR_WIDTHS(Add,lhs+rhs);VECTOR_WIDTHS(Sub,lhs-rhs);VECTOR_WIDTHS(Multiply,lhs*rhs);
        VECTOR_WIDTHS(Equal,lhs==rhs?UINT64_MAX:0);
#undef VECTOR_WIDTHS
#undef VECTOR_BINARY
#define VECTOR_ELEMENT(bits) \
        case O::VectorGetElement##bits:out.lo=lane<bits>(a,unsigned(y));break; \
        case O::VectorSetElement##bits:out=a;set_lane<bits>(out,unsigned(y),z);break; \
        case O::VectorBroadcast##bits:for(unsigned j=0;j<128/bits;j++)set_lane<bits>(out,j,x);break; \
        case O::VectorBroadcastElement##bits:for(unsigned j=0;j<128/bits;j++)set_lane<bits>(out,j,lane<bits>(a,unsigned(y)));break
        VECTOR_ELEMENT(8);VECTOR_ELEMENT(16);VECTOR_ELEMENT(32);VECTOR_ELEMENT(64);
#undef VECTOR_ELEMENT
        case O::FPAbs16:out.lo=x&0x7fff;break;
        case O::FPAbs32:out.lo=x&0x7fffffff;break;
        case O::FPAbs64:out.lo=x&0x7fffffffffffffff;break;
        case O::FPNeg16:out.lo=x^0x8000;break;
        case O::FPNeg32:out.lo=x^0x80000000;break;
        case O::FPNeg64:out.lo=x^0x8000000000000000;break;
#define FP_ARITH(name,kind,width) case O::FP##name##width:{const auto result=arm_fp(width,FPArithmetic::kind,x,y,state.fpscr,bool(z));out.lo=result.bits;out.flags=result.nzcv;state.fpscr|=result.exceptions;break;}
#define FP_ARITH_WIDTHS(name,kind) FP_ARITH(name,kind,32);FP_ARITH(name,kind,64)
        FP_ARITH_WIDTHS(Add,add);FP_ARITH_WIDTHS(Sub,sub);FP_ARITH_WIDTHS(Mul,mul);FP_ARITH_WIDTHS(Div,div);FP_ARITH_WIDTHS(Sqrt,sqrt);FP_ARITH_WIDTHS(Compare,compare);
#undef FP_ARITH_WIDTHS
#undef FP_ARITH
#define FP_VECTOR_ARITH(name,kind,width) case O::FPVector##name##width:{out.active_bits=std::min(a.active_bits,b.active_bits);const uint32_t control=z?state.fpscr:fpcr.ASIMDStandardValue().Value();for(unsigned j=0;j<out.active_bits/width;j++){const auto r=arm_fp(width,FPArithmetic::kind,lane<width>(a,j),lane<width>(b,j),control);set_lane<width>(out,j,r.bits);state.fpscr|=r.exceptions;}break;}
#define FP_VECTOR_ARITH_WIDTHS(name,kind) FP_VECTOR_ARITH(name,kind,32);FP_VECTOR_ARITH(name,kind,64)
        FP_VECTOR_ARITH_WIDTHS(Add,add);FP_VECTOR_ARITH_WIDTHS(Sub,sub);FP_VECTOR_ARITH_WIDTHS(Mul,mul);FP_VECTOR_ARITH_WIDTHS(Div,div);
#undef FP_VECTOR_ARITH_WIDTHS
#undef FP_VECTOR_ARITH
#define FP_VECTOR_COMPARE(name,width,condition) case O::FPVector##name##width:{out.active_bits=std::min(a.active_bits,b.active_bits);const uint32_t control=z?state.fpscr:fpcr.ASIMDStandardValue().Value();for(unsigned j=0;j<out.active_bits/width;j++){const auto r=arm_fp(width,FPArithmetic::compare,lane<width>(a,j),lane<width>(b,j),control);set_lane<width>(out,j,(condition)?UINT64_MAX:0);state.fpscr|=r.exceptions;}break;}
#define FP_VECTOR_COMPARE_WIDTHS(name,condition) FP_VECTOR_COMPARE(name,32,condition);FP_VECTOR_COMPARE(name,64,condition)
        FP_VECTOR_COMPARE_WIDTHS(Equal,r.nzcv==0x60000000);FP_VECTOR_COMPARE_WIDTHS(Greater,r.nzcv==0x20000000);FP_VECTOR_COMPARE_WIDTHS(GreaterEqual,r.nzcv==0x60000000||r.nzcv==0x20000000);
#undef FP_VECTOR_COMPARE_WIDTHS
#undef FP_VECTOR_COMPARE
#define FP_VECTOR_SQRT(width) case O::FPVectorSqrt##width:{out.active_bits=a.active_bits;const uint32_t control=y?state.fpscr:fpcr.ASIMDStandardValue().Value();for(unsigned j=0;j<out.active_bits/width;j++){const auto r=arm_fp(width,FPArithmetic::sqrt,lane<width>(a,j),0,control);set_lane<width>(out,j,r.bits);state.fpscr|=r.exceptions;}break;}
        FP_VECTOR_SQRT(32);FP_VECTOR_SQRT(64);
#undef FP_VECTOR_SQRT
#define FP_VECTOR_SIGN(width,mask,expression) case O::FPVector##expression##width:{out.active_bits=a.active_bits;for(unsigned j=0;j<out.active_bits/width;j++)set_lane<width>(out,j,lane<width>(a,j) mask);break;}
        FP_VECTOR_SIGN(16,&0x7fff,Abs);FP_VECTOR_SIGN(32,&0x7fffffff,Abs);FP_VECTOR_SIGN(64,&0x7fffffffffffffffULL,Abs);
        FP_VECTOR_SIGN(16,^0x8000,Neg);FP_VECTOR_SIGN(32,^0x80000000,Neg);FP_VECTOR_SIGN(64,^0x8000000000000000ULL,Neg);
#undef FP_VECTOR_SIGN
#define FP_VECTOR_ESTIMATE(name,helper,width,type) case O::FPVector##name##width:{out.active_bits=a.active_bits;const auto control=y?fpcr:fpcr.ASIMDStandardValue();for(unsigned j=0;j<out.active_bits/width;j++)set_lane<width>(out,j,FP::helper<type>(type(lane<width>(a,j)),control,fpsr));break;}
#define FP_VECTOR_ESTIMATE_WIDTHS(name,helper) FP_VECTOR_ESTIMATE(name,helper,16,uint16_t);FP_VECTOR_ESTIMATE(name,helper,32,uint32_t);FP_VECTOR_ESTIMATE(name,helper,64,uint64_t)
        FP_VECTOR_ESTIMATE_WIDTHS(RecipEstimate,FPRecipEstimate);FP_VECTOR_ESTIMATE_WIDTHS(RSqrtEstimate,FPRSqrtEstimate);
#undef FP_VECTOR_ESTIMATE_WIDTHS
#undef FP_VECTOR_ESTIMATE
#define FP_VECTOR_STEP(name,helper,width,type) case O::FPVector##name##width:{out.active_bits=std::min(a.active_bits,b.active_bits);const auto control=z?fpcr:fpcr.ASIMDStandardValue();for(unsigned j=0;j<out.active_bits/width;j++)set_lane<width>(out,j,FP::helper<type>(type(lane<width>(a,j)),type(lane<width>(b,j)),control,fpsr));break;}
#define FP_VECTOR_STEP_WIDTHS(name,helper) FP_VECTOR_STEP(name,helper,16,uint16_t);FP_VECTOR_STEP(name,helper,32,uint32_t);FP_VECTOR_STEP(name,helper,64,uint64_t)
        FP_VECTOR_STEP_WIDTHS(RecipStepFused,FPRecipStepFused);FP_VECTOR_STEP_WIDTHS(RSqrtStepFused,FPRSqrtStepFused);
#undef FP_VECTOR_STEP_WIDTHS
#undef FP_VECTOR_STEP
#define FP_VECTOR_FMA(width,type) case O::FPVectorMulAdd##width:{out.active_bits=std::min({a.active_bits,b.active_bits,c.active_bits});const auto control=get(3).lo?fpcr:fpcr.ASIMDStandardValue();for(unsigned j=0;j<out.active_bits/width;j++)set_lane<width>(out,j,FP::FPMulAdd<type>(type(lane<width>(a,j)),type(lane<width>(b,j)),type(lane<width>(c,j)),control,fpsr));break;}
        FP_VECTOR_FMA(16,uint16_t);FP_VECTOR_FMA(32,uint32_t);FP_VECTOR_FMA(64,uint64_t);
#undef FP_VECTOR_FMA
#define FP_UNARY(name,bits,type) case O::name##bits:out.lo=FP::name<type>(type(x),fpcr,fpsr);break
#define FP_UNARY_WIDTHS(name) FP_UNARY(name,16,uint16_t);FP_UNARY(name,32,uint32_t);FP_UNARY(name,64,uint64_t)
        FP_UNARY_WIDTHS(FPRecipEstimate);FP_UNARY_WIDTHS(FPRecipExponent);FP_UNARY_WIDTHS(FPRSqrtEstimate);
#undef FP_UNARY_WIDTHS
#undef FP_UNARY
#define FP_BINARY(name,bits,type) case O::name##bits:out.lo=FP::name<type>(type(x),type(y),fpcr,fpsr);break
#define FP_BINARY_WIDTHS(name) FP_BINARY(name,16,uint16_t);FP_BINARY(name,32,uint32_t);FP_BINARY(name,64,uint64_t)
        FP_BINARY_WIDTHS(FPRecipStepFused);FP_BINARY_WIDTHS(FPRSqrtStepFused);
#undef FP_BINARY_WIDTHS
#undef FP_BINARY
#define FP_TERNARY(name,bits,type) case O::name##bits:out.lo=FP::name<type>(type(x),type(y),type(z),fpcr,fpsr);break
#define FP_TERNARY_WIDTHS(name) FP_TERNARY(name,16,uint16_t);FP_TERNARY(name,32,uint32_t);FP_TERNARY(name,64,uint64_t)
        FP_TERNARY_WIDTHS(FPMulAdd);FP_TERNARY_WIDTHS(FPMulSub);
#undef FP_TERNARY_WIDTHS
#undef FP_TERNARY
#define FP_CONVERT(name,to,from) case O::name:out.lo=FP::FPConvert<to,from>(from(x),fpcr,FP::RoundingMode(y),fpsr);break
        FP_CONVERT(FPHalfToDouble,uint64_t,uint16_t);FP_CONVERT(FPHalfToSingle,uint32_t,uint16_t);
        FP_CONVERT(FPSingleToDouble,uint64_t,uint32_t);FP_CONVERT(FPSingleToHalf,uint16_t,uint32_t);
        FP_CONVERT(FPDoubleToHalf,uint16_t,uint64_t);FP_CONVERT(FPDoubleToSingle,uint32_t,uint64_t);
#undef FP_CONVERT
#define FP_FIXED(name,type,bits,kind,unsigned_) case O::FP##name##ToFixed##kind##bits:out.lo=FP::FPToFixed<type>(bits,type(x),size_t(y),unsigned_,fpcr,FP::RoundingMode(z),fpsr);break
#define FP_FIXED_WIDTHS(name,type) FP_FIXED(name,type,16,S,false);FP_FIXED(name,type,32,S,false);FP_FIXED(name,type,64,S,false);FP_FIXED(name,type,16,U,true);FP_FIXED(name,type,32,U,true);FP_FIXED(name,type,64,U,true)
        FP_FIXED_WIDTHS(Half,uint16_t);FP_FIXED_WIDTHS(Single,uint32_t);FP_FIXED_WIDTHS(Double,uint64_t);
#undef FP_FIXED_WIDTHS
#undef FP_FIXED
#define FP_ROUND(bits,type) case O::FPRoundInt##bits:out.lo=FP::FPRoundInt<type>(type(x),fpcr,FP::RoundingMode(y),bool(z),fpsr);break
        FP_ROUND(16,uint16_t);FP_ROUND(32,uint32_t);FP_ROUND(64,uint64_t);
#undef FP_ROUND
#define READ(bits) case O::A32ReadMemory##bits:out.lo=read(uint32_t(y),bits/8);break
        READ(8);READ(16);READ(32);READ(64);
#undef READ
#define WRITE(bits) case O::A32WriteMemory##bits:write(uint32_t(y),z,bits/8);break
        WRITE(8);WRITE(16);WRITE(32);WRITE(64);
#undef WRITE
#define EXCLUSIVE_READ(width) case O::A32ExclusiveReadMemory##width:{constexpr unsigned bytes=width/8;if(y%bytes)throw MemoryFault(uint32_t(y));if(external_memory)out.lo=external_memory->read_exclusive(uint32_t(y),bytes);else{out.lo=read(uint32_t(y),bytes);reservation=Reservation{uint32_t(y),bytes,out.lo};}break;}
        EXCLUSIVE_READ(8);EXCLUSIVE_READ(16);EXCLUSIVE_READ(32);EXCLUSIVE_READ(64);
#undef EXCLUSIVE_READ
#define EXCLUSIVE_WRITE(width) case O::A32ExclusiveWriteMemory##width:{constexpr unsigned bytes=width/8;if(y%bytes)throw MemoryFault(uint32_t(y));bool success=false;if(external_memory){success=external_memory->write_exclusive(uint32_t(y),z,bytes);if(success)invalidate(uint32_t(y),bytes);}else{const auto saved=reservation;reservation.reset();if(saved&&saved->address==y&&saved->bytes==bytes&&read(uint32_t(y),bytes)==saved->expected){write(uint32_t(y),z,bytes);success=true;}}out.lo=success?0:1;break;}
        EXCLUSIVE_WRITE(8);EXCLUSIVE_WRITE(16);EXCLUSIVE_WRITE(32);EXCLUSIVE_WRITE(64);
#undef EXCLUSIVE_WRITE
        default:throw Unsupported(p.start,index,IR::GetNameOf(op.opcode));
        }
        if(op.floating_point) state.fpscr|=fpsr.Value()&0x0000009fu;
        values[index]=out;++executed_ir;
    }
    if(!supervisor_call)terminal(p.terminal);
}
size_t Engine::run(size_t budget,bool single_step) {
    size_t count=0;
    for(;count<budget&&!supervisor_call&&!stop_requested.load(std::memory_order_relaxed);count++) {
        const auto p=translate(single_step); execute(*p);
    }
    return count;
}
}
