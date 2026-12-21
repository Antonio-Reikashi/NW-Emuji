// SPDX-License-Identifier: GPL-2.0-or-later
#include <official_cpu/cached_ir.h>
#include "../src/arm_fp.h"
#include <dynarmic/frontend/A32/a32_ir_emitter.h>
#include <dynarmic/frontend/A32/a32_types.h>
#include <dynarmic/ir/ir_emitter.h>
#include <dynarmic/ir/acc_type.h>
#include <chrono>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <random>
#include <thread>

using namespace official_cpu;
namespace IR=Dynarmic::IR;
namespace A32=Dynarmic::A32;
size_t checks=0;
void check(bool success,const char* message) {
    ++checks;
    if(!success) throw std::runtime_error(message);
}
void arm_program() {
    Engine e(4096);
    e.load32(0,{0xe3a00000,0xe3a0100a,0xe0800001,0xe2511001,
                 0x1afffffc,0xe5820000,0xe5923000,0xe12fff1e});
    e.state.r[2]=512;e.state.r[14]=256;
    for(unsigned i=0;i<100&&e.state.r[15]!=256;i++)e.run(1);
    check(e.state.r[15]==256,"ARM return PC");
    check(e.state.r[0]==55&&e.state.r[1]==0&&e.state.r[3]==55,"ARM sum/registers");
    check(e.read(512,4)==55,"ARM store/load");
    check((e.state.cpsr&0xf0000000)==0x60000000,"ARM SUBS flags");
    check(e.cache_hits>0,"ARM block cache reuse");
}
void thumb_program() {
    Engine e(4096);
    e.load16(0,{0x2000,0x210a,0x1840,0x3901,0xd1fc,0x6010,0x6813,0x4770});
    e.state.cpsr|=0x20;e.state.r[2]=512;e.state.r[14]=257;
    for(unsigned i=0;i<100&&e.state.r[15]!=256;i++)e.run(1);
    check(e.state.r[15]==256,"Thumb return PC");
    check(e.state.r[0]==55&&e.state.r[1]==0&&e.state.r[3]==55,"Thumb sum/registers");
    check(e.state.cpsr&0x20,"Thumb interworking return");
    check(e.read(512,4)==55,"Thumb memory");
}
void predication_and_interworking() {
    Engine e(4096);
    e.load32(0,{0xe3500000,0x03a0100b,0x13a01016,0xe12fff12});
    e.load16(128,{0x2307,0x4770});
    e.state.r[0]=1;e.state.r[2]=129;e.state.r[14]=256;
    for(unsigned i=0;i<30&&e.state.r[15]!=256;i++)e.run(1);
    check(e.state.r[1]==22,"ARM predication");
    check(e.state.r[3]==7,"ARM to Thumb interworking");
    check(!(e.state.cpsr&0x20),"Thumb to ARM interworking");
}
void cp15_tls() {
    Engine e(4096);
    e.load32(0,{0xee1d0f70,0xee0d1f50,0xee1d2f50,0xe12fff1e});
    e.state.cp15[0]=0x12345678;e.state.r[1]=0x87654321;e.state.r[14]=256;
    e.run(1);
    check(e.state.r[0]==0x12345678,"CP15 TPIDRURO guest read");
    check(e.state.r[2]==0x87654321&&e.state.cp15[1]==0x87654321,"CP15 TPIDRURW guest read/write");
    e.state.r[15]=0;e.state.r[0]=99;
    e.load32(0,{0xe3a00001,0xee1d0e70,0xe12fff1e});
    bool rejected=false;try{e.run(1);}catch(const Unsupported&){rejected=true;}
    check(rejected&&e.state.r[0]==99,"unsupported coprocessor encoding fails before mutation");
}
Program arithmetic_program(IR::Opcode opcode,uint32_t a,uint32_t b,bool carry) {
    A32::LocationDescriptor location(0,A32::PSR{0x10},A32::FPSCR{0});
    IR::Block block{location};
    block.AppendNewInst(opcode,{IR::Value(a),IR::Value(b),IR::Value(carry)});
    auto* operation=&block.back();
    block.AppendNewInst(IR::Opcode::A32SetRegister,{IR::Value(A32::Reg::R0),IR::Value(operation)});
    block.AppendNewInst(IR::Opcode::GetNZCVFromOp,{IR::Value(operation)});
    auto* flags=&block.back();
    block.AppendNewInst(IR::Opcode::A32SetCpsrNZCV,{IR::Value(flags)});
    block.SetTerminal(IR::Term::ReturnToDispatch{});
    return Engine::lower(block);
}
void arithmetic_differential() {
    Engine e(64);
    std::mt19937 random(0x56495441);
    const uint32_t edge[]={0,1,0x7fffffff,0x80000000,0xfffffffe,0xffffffff};
    for(bool sub:{false,true})for(unsigned i=0;i<10000;i++) {
        uint32_t a=i<36?edge[i/6]:random(),b=i<36?edge[i%6]:random();
        bool carry=random()&1;
        e.execute(arithmetic_program(sub?IR::Opcode::Sub32:IR::Opcode::Add32,a,b,carry));
        const int64_t signed_result=int64_t(int32_t(a))+(sub?-int64_t(int32_t(b)):int64_t(int32_t(b)))+(sub?int(carry)-1:int(carry));
        const uint64_t unsigned_sum=sub?uint64_t(a)+uint64_t(uint32_t(~b))+carry:uint64_t(a)+b+carry;
        const uint32_t result=uint32_t(unsigned_sum);
        const uint32_t flags=(result&0x80000000u)|(result==0?0x40000000u:0)|(unsigned_sum>UINT32_MAX?0x20000000u:0)|
            (signed_result>INT32_MAX||signed_result<INT32_MIN?0x10000000u:0);
        check(e.state.r[0]==result,"32-bit add/sub differential result");
        check((e.state.cpsr&0xf0000000)==flags,"32-bit add/sub differential flags");
    }
}
void intended_width_boundaries() {
    Engine e(64);
    e.execute(arithmetic_program(IR::Opcode::Add32,UINT32_MAX,1,false));
    check(e.state.r[0]==0&&(e.state.cpsr&0xf0000000)==0x60000000,"explicit 32-bit addition truncates while retaining wide carry");
    e.execute(arithmetic_program(IR::Opcode::Sub32,0,1,true));
    check(e.state.r[0]==UINT32_MAX&&(e.state.cpsr&0xf0000000)==0x80000000,"explicit 32-bit subtraction wraps without carry");
    A32::LocationDescriptor location(0,A32::PSR{0x10},A32::FPSCR{0});
    for(uint32_t target:{UINT32_MAX,UINT32_MAX-3}) {
        IR::Block block{location};
        block.AppendNewInst(IR::Opcode::A32BXWritePC,{IR::Value(target)});
        block.SetTerminal(IR::Term::ReturnToDispatch{});
        e.state.cpsr=0xa0000010;e.execute(Engine::lower(block));
        check(e.state.r[15]==(target&(target&1?~1u:~3u)),"BX retains intended 32-bit high address");
        check(e.state.cpsr==(0xa0000010u|(uint32_t(target&1)<<5)),"BX Thumb bit conversion preserves CPSR flags");
    }
}
void shifts_differential() {
    Engine e(64);
    std::mt19937 random(0x53484946);
    const IR::Opcode operations[]={IR::Opcode::LogicalShiftLeft32,IR::Opcode::LogicalShiftRight32,IR::Opcode::ArithmeticShiftRight32,IR::Opcode::RotateRight32};
    for(auto opcode:operations)for(unsigned shift:{0,1,7,8,15,16,31,32,33,63,64,127,255})for(unsigned i=0;i<50;i++) {
        uint32_t value=random(),ref=value;bool carry=random()&1,ref_carry=carry;
        if(opcode==IR::Opcode::RotateRight32) {
            for(unsigned j=0;j<shift;j++){ref_carry=ref&1;ref=(ref>>1)|(ref_carry?0x80000000u:0);}
        } else for(unsigned j=0;j<shift;j++) {
            if(opcode==IR::Opcode::LogicalShiftLeft32) {ref_carry=ref>>31;ref<<=1;}
            else {ref_carry=ref&1;ref=(ref>>1)|(opcode==IR::Opcode::ArithmeticShiftRight32?ref&0x80000000u:0);}
        }
        A32::LocationDescriptor location(0,A32::PSR{0x10},A32::FPSCR{0});IR::Block block{location};
        block.AppendNewInst(opcode,{IR::Value(value),IR::Value(uint8_t(shift)),IR::Value(carry)});
        auto* result=&block.back();
        block.AppendNewInst(IR::Opcode::A32SetRegister,{IR::Value(A32::Reg::R0),IR::Value(result)});
        block.AppendNewInst(IR::Opcode::GetCarryFromOp,{IR::Value(result)});
        auto* cf=&block.back();
        block.AppendNewInst(IR::Opcode::A32SetCheckBit,{IR::Value(cf)});
        block.SetTerminal(IR::Term::ReturnToDispatch{});
        e.execute(Engine::lower(block));
        check(e.state.r[0]==ref,"shift differential result");check(e.state.check==ref_carry,"shift differential carry");
    }
}
Program fp_program(IR::Opcode opcode,const std::vector<uint64_t>& arguments) {
    A32::LocationDescriptor location(0,A32::PSR{0x10},A32::FPSCR{0});IR::Block block{location};
    std::vector<IR::Value> args;
    for(size_t i=0;i<arguments.size();i++) {
        const auto type=IR::GetArgTypeOf(opcode,i);const auto v=arguments[i];
        if(type==IR::Type::U1)args.emplace_back(bool(v));
        else if(type==IR::Type::U8)args.emplace_back(uint8_t(v));
        else if(type==IR::Type::U16)args.emplace_back(uint16_t(v));
        else if(type==IR::Type::U32)args.emplace_back(uint32_t(v));
        else args.emplace_back(uint64_t(v));
    }
    if(args.size()==1)block.AppendNewInst(opcode,{args[0]});
    else if(args.size()==2)block.AppendNewInst(opcode,{args[0],args[1]});
    else block.AppendNewInst(opcode,{args[0],args[1],args[2]});
    auto* result=&block.back();
    const auto type=IR::GetTypeOf(opcode);
    if(type==IR::Type::U16) {
        block.AppendNewInst(IR::Opcode::ZeroExtendHalfToWord,{IR::Value(result)});result=&block.back();
    }
    block.AppendNewInst(type==IR::Type::U64?IR::Opcode::A32SetExtendedRegister64:IR::Opcode::A32SetExtendedRegister32,
        {IR::Value(type==IR::Type::U64?A32::ExtReg::D0:A32::ExtReg::S0),IR::Value(result)});
    block.SetTerminal(IR::Term::ReturnToDispatch{});return Engine::lower(block);
}
uint64_t fp_result(Engine& e,IR::Opcode opcode,const std::vector<uint64_t>& args) {
    e.execute(fp_program(opcode,args));
    return e.state.ext[0]|(IR::GetTypeOf(opcode)==IR::Type::U64?uint64_t(e.state.ext[1])<<32:0);
}
void fp_software_differential() {
    Engine e(128);std::mt19937 random(0x46504650);
    for(unsigned i=0;i<10000;i++) {
        const uint32_t a=(random()&0x807fffffu)|((80+random()%90)<<23);
        const uint32_t b=(random()&0x807fffffu)|((80+random()%90)<<23);
        const uint32_t c=(random()&0x807fffffu)|((80+random()%90)<<23);
        const float ref=std::fma(std::bit_cast<float>(b),std::bit_cast<float>(c),std::bit_cast<float>(a));
        check(fp_result(e,IR::Opcode::FPMulAdd32,{a,b,c})==std::bit_cast<uint32_t>(ref),"software fma32 versus libc");
        const double widened=double(std::bit_cast<float>(a));
        check(fp_result(e,IR::Opcode::FPSingleToDouble,{a,0})==std::bit_cast<uint64_t>(widened),"software float-to-double versus native");
    }
    e.state.fpscr=0;
    check(fp_result(e,IR::Opcode::FPMulAdd32,{0x80000000,0x80000000,0x3f800000})==0x80000000,"fma signed zero");
    check(fp_result(e,IR::Opcode::FPMulAdd32,{0,0x7f800000,0})==0x7fc00000,"fma infinity times zero");
    check(e.state.fpscr&1,"invalid operation cumulative flag");
    e.state.fpscr=1u<<25;
    check(fp_result(e,IR::Opcode::FPSingleToDouble,{0x7fc12345,0})==0x7ff8000000000000ULL,"default NaN conversion");
    e.state.fpscr=0;
    check(fp_result(e,IR::Opcode::FPSingleToDouble,{0x7f812345,0})==0x7ff82468a0000000ULL,"signaling NaN payload conversion");
    check(e.state.fpscr&1,"signaling NaN raises IOC");
    e.state.fpscr=1u<<24;
    check(fp_result(e,IR::Opcode::FPSingleToFixedS32,{1,0,0})==0,"flush input denormal to zero");
    check(e.state.fpscr&0x80,"flush input denormal raises IDC");
    e.state.fpscr=0;
    const uint32_t one_point_five=0x3fc00000;
    check(fp_result(e,IR::Opcode::FPSingleToFixedS32,{one_point_five,0,0})==2,"conversion nearest even");
    check(fp_result(e,IR::Opcode::FPSingleToFixedS32,{one_point_five,0,1})==2,"conversion round positive");
    check(fp_result(e,IR::Opcode::FPSingleToFixedS32,{one_point_five,0,2})==1,"conversion round negative");
    check(fp_result(e,IR::Opcode::FPSingleToFixedS32,{one_point_five,0,3})==1,"conversion truncate");
    e.state.fpscr=1u<<8;
    const auto p=fp_program(IR::Opcode::FPMulAdd32,{0,0x7f800000,0});
    e.state.ext[0]=0x12345678;
    bool rejected=false;try{e.execute(p);}catch(const Unsupported&){rejected=true;}
    check(rejected&&e.state.ext[0]==0x12345678,"enabled FP traps reject before mutation");
}
void vector_differential() {
    Engine e(128);std::mt19937 random(0x4e454f4e);
    const IR::Opcode ops[]={IR::Opcode::VectorAdd8,IR::Opcode::VectorAdd16,IR::Opcode::VectorAdd32,IR::Opcode::VectorAdd64,
        IR::Opcode::VectorSub8,IR::Opcode::VectorSub16,IR::Opcode::VectorSub32,IR::Opcode::VectorSub64,
        IR::Opcode::VectorMultiply8,IR::Opcode::VectorMultiply16,IR::Opcode::VectorMultiply32,IR::Opcode::VectorMultiply64,
        IR::Opcode::VectorEqual8,IR::Opcode::VectorEqual16,IR::Opcode::VectorEqual32,IR::Opcode::VectorEqual64};
    for(size_t k=0;k<16;k++) {
        const unsigned bits=8u<<(k%4),bytes=bits/8;
        A32::LocationDescriptor location(0,A32::PSR{0x10},A32::FPSCR{0});IR::Block block{location};
        block.AppendNewInst(IR::Opcode::A32GetVector,{IR::Value(A32::ExtReg::Q0)});auto* lhs=&block.back();
        block.AppendNewInst(IR::Opcode::A32GetVector,{IR::Value(A32::ExtReg::Q1)});auto* rhs=&block.back();
        block.AppendNewInst(ops[k],{IR::Value(lhs),IR::Value(rhs)});auto* result=&block.back();
        block.AppendNewInst(IR::Opcode::A32SetVector,{IR::Value(A32::ExtReg::Q2),IR::Value(result)});
        block.SetTerminal(IR::Term::ReturnToDispatch{});const auto p=Engine::lower(block);
        for(unsigned iteration=0;iteration<200;iteration++) {
            for(unsigned i=0;i<8;i++)e.state.ext[i]=random();
            if(iteration==0)for(unsigned i=0;i<4;i++)e.state.ext[i+4]=e.state.ext[i];
            e.execute(p);
            for(unsigned lane=0;lane<16/bytes;lane++) {
                uint64_t a=0,b=0,result_bits=0;
                for(unsigned j=0;j<bytes;j++) {
                    const unsigned n=lane*bytes+j;
                    a|=uint64_t((e.state.ext[n/4]>>((n%4)*8))&255)<<(j*8);
                    b|=uint64_t((e.state.ext[4+n/4]>>((n%4)*8))&255)<<(j*8);
                    result_bits|=uint64_t((e.state.ext[8+n/4]>>((n%4)*8))&255)<<(j*8);
                }
                const uint64_t mask=UINT64_MAX>>(64-bits);
                uint64_t ref=k<4?a+b:k<8?a-b:k<12?a*b:a==b?mask:0;
                check(result_bits==(ref&mask),"NEON lane differential result");
            }
        }
    }
    A32::LocationDescriptor location(0,A32::PSR{0x10},A32::FPSCR{0});IR::Block block{location};
    block.AppendNewInst(IR::Opcode::A32GetVector,{IR::Value(A32::ExtReg::D31)});auto* value=&block.back();
    block.AppendNewInst(IR::Opcode::A32SetVector,{IR::Value(A32::ExtReg::D0),IR::Value(value)});
    block.SetTerminal(IR::Term::ReturnToDispatch{});e.state.ext[62]=123;e.state.ext[63]=456;e.state.ext[2]=789;
    e.execute(Engine::lower(block));check(e.state.ext[0]==123&&e.state.ext[1]==456&&e.state.ext[2]==789,"D/Q alias bounds");
}
void arm_fp_arithmetic_differential() {
    std::mt19937 random(0x534f4654);
    const FPArithmetic ops[]={FPArithmetic::add,FPArithmetic::sub,FPArithmetic::mul,FPArithmetic::div,FPArithmetic::sqrt};
    for(auto op:ops)for(unsigned i=0;i<10000;i++) {
        uint32_t a=(random()&0x807fffffu)|((80+random()%90)<<23),b=(random()&0x807fffffu)|((80+random()%90)<<23);
        if(op==FPArithmetic::sqrt)a&=0x7fffffff;
        volatile float lhs=std::bit_cast<float>(a),rhs=std::bit_cast<float>(b);
        float expected=0;
        switch(op) {
        case FPArithmetic::add:expected=lhs+rhs;break;case FPArithmetic::sub:expected=lhs-rhs;break;
        case FPArithmetic::mul:expected=lhs*rhs;break;case FPArithmetic::div:expected=lhs/rhs;break;
        case FPArithmetic::sqrt:expected=std::sqrt(lhs);break;default:break;
        }
        check(arm_fp(32,op,a,b,0).bits==std::bit_cast<uint32_t>(expected),"SoftFloat ARM32 arithmetic versus native");
        uint64_t da=(uint64_t(random())<<32)|random(),db=(uint64_t(random())<<32)|random();
        da=(da&0x800fffffffffffffULL)|(uint64_t(950+random()%150)<<52);
        db=(db&0x800fffffffffffffULL)|(uint64_t(950+random()%150)<<52);
        if(op==FPArithmetic::sqrt)da&=0x7fffffffffffffffULL;
        volatile double dlhs=std::bit_cast<double>(da),drhs=std::bit_cast<double>(db);
        double dexp=0;
        switch(op) {
        case FPArithmetic::add:dexp=dlhs+drhs;break;case FPArithmetic::sub:dexp=dlhs-drhs;break;
        case FPArithmetic::mul:dexp=dlhs*drhs;break;case FPArithmetic::div:dexp=dlhs/drhs;break;
        case FPArithmetic::sqrt:dexp=std::sqrt(dlhs);break;default:break;
        }
        check(arm_fp(64,op,da,db,0).bits==std::bit_cast<uint64_t>(dexp),"SoftFloat ARM64 arithmetic versus native");
    }
    check(arm_fp(32,FPArithmetic::div,0x3f800000,0,0).bits==0x7f800000,"FP divide zero infinity");
    check(arm_fp(32,FPArithmetic::div,0x3f800000,0,0).exceptions==2,"FP divide zero DZC");
    check(arm_fp(32,FPArithmetic::div,0,0,0).bits==0x7fc00000,"FP zero divide zero NaN");
    check(arm_fp(32,FPArithmetic::sqrt,0xbf800000,0,0).exceptions==1,"FP negative sqrt IOC");
    check(arm_fp(32,FPArithmetic::sqrt,0x80000000,0,0).bits==0x80000000,"FP sqrt negative zero");
    check(arm_fp(32,FPArithmetic::add,0x7fc12345,0x7f854321,0).bits==0x7fc54321,"ARM signaling NaN precedence/payload");
    check(arm_fp(32,FPArithmetic::add,0x7fc12345,0x3f800000,1u<<25).bits==0x7fc00000,"ARM DN arithmetic");
    check(arm_fp(32,FPArithmetic::add,1,0x3f800000,1u<<24).exceptions==0x80,"ARM FZ input IDC");
    auto tiny=arm_fp(32,FPArithmetic::mul,0x00800000,0x3f000000,1u<<24);
    check(tiny.bits==0&&tiny.exceptions==8,"ARM FZ exact tiny output UFC without IXC");
    tiny=arm_fp(32,FPArithmetic::mul,0x00800000,0x3f7fffff,1u<<24);
    check(tiny.bits==0&&tiny.exceptions==8,"ARM FZ tiny before rounding to normal");
    const uint32_t positive[]={0x3f800000,0x3f800001,0x3f800000,0x3f800000};
    const uint32_t negative[]={0xbf800000,0xbf800000,0xbf800001,0xbf800000};
    for(unsigned mode=0;mode<4;mode++) {
        check(arm_fp(32,FPArithmetic::add,0x3f800000,0x33800000,mode<<22).bits==positive[mode],"ARM add rounding positive tie");
        check(arm_fp(32,FPArithmetic::add,0xbf800000,0xb3800000,mode<<22).bits==negative[mode],"ARM add rounding negative tie");
    }
    check(arm_fp(32,FPArithmetic::compare,0x80000000,0,0).nzcv==0x60000000,"FP compare signed zeros");
    check(arm_fp(32,FPArithmetic::compare,0x7fc00000,0,0,false).exceptions==0,"VCMP quiet NaN");
    check(arm_fp(32,FPArithmetic::compare,0x7fc00000,0,0,true).exceptions==1,"VCMPE quiet NaN IOC");
    check(arm_fp(32,FPArithmetic::compare,0x7fc00000,0,0).nzcv==0x30000000,"FP unordered NZCV");
    bool thread_one=true,thread_two=true;
    std::thread one([&]{for(unsigned i=0;i<10000;i++)thread_one&=arm_fp(32,FPArithmetic::add,0x3f800000,0x33800000,1u<<22).bits==0x3f800001;});
    std::thread two([&]{for(unsigned i=0;i<10000;i++)thread_two&=arm_fp(32,FPArithmetic::add,0x3f800000,0x33800000,3u<<22).bits==0x3f800000;});
    one.join();two.join();check(thread_one&&thread_two,"SoftFloat rounding/status are thread-local");
}
Program vector_fp_program(IR::Opcode opcode,bool controlled,bool double_register=false) {
    A32::LocationDescriptor location(0,A32::PSR{0x10},A32::FPSCR{0});IR::Block block{location};
    const auto first=double_register?A32::ExtReg::D0:A32::ExtReg::Q0;
    const auto second=double_register?A32::ExtReg::D1:A32::ExtReg::Q1;
    block.AppendNewInst(IR::Opcode::A32GetVector,{IR::Value(first)});auto* a=&block.back();
    if(IR::GetNumArgsOf(opcode)==3) {
        block.AppendNewInst(IR::Opcode::A32GetVector,{IR::Value(second)});auto* b=&block.back();
        block.AppendNewInst(opcode,{IR::Value(a),IR::Value(b),IR::Value(controlled)});
    } else block.AppendNewInst(opcode,{IR::Value(a),IR::Value(controlled)});
    auto* result=&block.back();
    block.AppendNewInst(IR::Opcode::A32SetVector,{IR::Value(double_register?A32::ExtReg::D3:A32::ExtReg::Q3),IR::Value(result)});
    block.SetTerminal(IR::Term::ReturnToDispatch{});return Engine::lower(block);
}
void vector_fp_differential() {
    Engine e(4096);std::mt19937 random(0x56465033);
    const IR::Opcode opcodes[]={IR::Opcode::FPVectorAdd32,IR::Opcode::FPVectorSub32,IR::Opcode::FPVectorMul32,IR::Opcode::FPVectorDiv32};
    for(unsigned op=0;op<4;op++) {
        const auto p=vector_fp_program(opcodes[op],false);
        for(unsigned i=0;i<2000;i++) {
            uint32_t expected[4];
            for(unsigned lane=0;lane<4;lane++) {
                const uint32_t a=(random()&0x807fffffu)|((80+random()%90)<<23),b=(random()&0x807fffffu)|((80+random()%90)<<23);
                e.state.ext[lane]=a;e.state.ext[lane+4]=b;
                volatile float lhs=std::bit_cast<float>(a),rhs=std::bit_cast<float>(b);float ref=0;
                if(op==0)ref=lhs+rhs;else if(op==1)ref=lhs-rhs;else if(op==2)ref=lhs*rhs;else ref=lhs/rhs;
                expected[lane]=std::bit_cast<uint32_t>(ref);
            }
            e.execute(p);
            for(unsigned lane=0;lane<4;lane++)check(e.state.ext[12+lane]==expected[lane],"NEON software FP arithmetic versus native lanes");
        }
    }
    const auto uncontrolled=vector_fp_program(IR::Opcode::FPVectorAdd32,false);
    const auto controlled=vector_fp_program(IR::Opcode::FPVectorAdd32,true);
    for(unsigned lane=0;lane<4;lane++){e.state.ext[lane]=0x3f800000;e.state.ext[lane+4]=0x33800000;}
    e.state.fpscr=1u<<22;e.execute(uncontrolled);
    check(e.state.ext[12]==0x3f800000,"NEON standard FPSCR ignores scalar rounding mode");
    e.execute(controlled);check(e.state.ext[12]==0x3f800001,"controlled vector uses scalar rounding mode");
    for(unsigned lane=0;lane<4;lane++){e.state.ext[lane]=0x7fc12345;e.state.ext[lane+4]=0x3f800000;}
    e.state.fpscr=0;e.execute(uncontrolled);check(e.state.ext[12]==0x7fc00000,"NEON standard default NaN");
    e.state.fpscr=0;e.execute(controlled);check(e.state.ext[12]==0x7fc12345,"controlled vector NaN payload");
    e.state.ext[0]=0x3f800000;e.state.ext[1]=0x40000000;e.state.fpscr=0;
    e.execute(vector_fp_program(IR::Opcode::FPVectorRecipEstimate32,false,true));
    check((e.state.fpscr&3)==0,"D-register inactive lanes do not raise FP exceptions");
    e.state.r[15]=0;e.state.r[14]=256;e.load32(0,{0xf2000d40,0xe12fff1e});
    for(unsigned lane=0;lane<4;lane++)e.state.ext[lane]=0x3fc00000;
    e.run(1);for(unsigned lane=0;lane<4;lane++)check(e.state.ext[lane]==0x40400000,"decoded guest NEON VADD.F32");
    e.state.r[15]=0;e.load32(0,{0xf2220844,0xe12fff1e});
    for(unsigned lane=0;lane<4;lane++){e.state.ext[4+lane]=lane;e.state.ext[8+lane]=lane+10;}
    e.run(1);for(unsigned lane=0;lane<4;lane++)check(e.state.ext[lane]==lane*2+10,"decoded guest NEON VADD.I32");
    e.state.r[15]=0;e.load32(0,{0xee300a00,0xe12fff1e});e.state.ext[0]=0x3fc00000;
    e.run(1);check(e.state.ext[0]==0x40400000,"decoded guest scalar VADD.F32");
}
Program exclusive_program(bool store,unsigned bytes,uint32_t address,uint64_t value=0) {
    const IR::Opcode reads[]={IR::Opcode::A32ExclusiveReadMemory8,IR::Opcode::A32ExclusiveReadMemory16,IR::Opcode::A32ExclusiveReadMemory32,IR::Opcode::A32ExclusiveReadMemory64};
    const IR::Opcode writes[]={IR::Opcode::A32ExclusiveWriteMemory8,IR::Opcode::A32ExclusiveWriteMemory16,IR::Opcode::A32ExclusiveWriteMemory32,IR::Opcode::A32ExclusiveWriteMemory64};
    unsigned index=bytes==1?0:bytes==2?1:bytes==4?2:3;
    A32::LocationDescriptor location(0,A32::PSR{0x10},A32::FPSCR{0});IR::Block block{location};
    if(store) {
        IR::Value data=bytes==1?IR::Value(uint8_t(value)):bytes==2?IR::Value(uint16_t(value)):bytes==4?IR::Value(uint32_t(value)):IR::Value(value);
        block.AppendNewInst(writes[index],{IR::Value(uint64_t(0)),IR::Value(address),data,IR::Value(IR::AccType::ATOMIC)});
    }else block.AppendNewInst(reads[index],{IR::Value(uint64_t(0)),IR::Value(address),IR::Value(IR::AccType::ATOMIC)});
    auto* result=&block.back();
    if(!store&&bytes<4) {
        block.AppendNewInst(bytes==1?IR::Opcode::ZeroExtendByteToWord:IR::Opcode::ZeroExtendHalfToWord,{IR::Value(result)});result=&block.back();
    }
    if(store)block.AppendNewInst(IR::Opcode::A32SetRegister,{IR::Value(A32::Reg::R0),IR::Value(result)});
    else block.AppendNewInst(bytes==8?IR::Opcode::A32SetExtendedRegister64:IR::Opcode::A32SetExtendedRegister32,
        {IR::Value(bytes==8?A32::ExtReg::D0:A32::ExtReg::S0),IR::Value(result)});
    block.SetTerminal(IR::Term::ReturnToDispatch{});return Engine::lower(block);
}
void exclusive_semantics() {
    for(unsigned bytes:{1,2,4,8}) {
        Engine e(4096);const uint64_t mask=UINT64_MAX>>((8-bytes)*8);
        const uint64_t original=0x8877665544332211ULL&mask,replacement=0x1122334455667788ULL&mask;
        e.write(512,original,bytes);const auto load=exclusive_program(false,bytes,512),store=exclusive_program(true,bytes,512,replacement);
        e.execute(load);
        check((e.state.ext[0]|(bytes==8?uint64_t(e.state.ext[1])<<32:0))==original,"LDREX size result");
        e.execute(store);check(e.state.r[0]==0&&e.read(512,bytes)==replacement,"STREX succeeds with reservation");
        e.execute(store);check(e.state.r[0]==1,"STREX clears reservation after success");
        e.execute(load);e.clear_exclusive();e.execute(store);check(e.state.r[0]==1,"context switch clears reservation");
        e.execute(load);e.write(512,replacement,bytes);e.execute(store);check(e.state.r[0]==1,"normal store invalidates reservation even for same value");
        e.execute(load);e.execute(exclusive_program(true,bytes,520,replacement));check(e.state.r[0]==1,"STREX address mismatch fails");
        e.execute(store);check(e.state.r[0]==1,"failed STREX clears reservation");
        if(bytes>1) {
            bool fault=false;try{e.execute(exclusive_program(false,bytes,513));}catch(const MemoryFault& f){fault=f.address==513;}
            check(fault,"unaligned exclusive read faults");
        }
        bool fault=false;try{e.execute(exclusive_program(false,bytes,4096));}catch(const MemoryFault& f){fault=f.address==4096;}
        check(fault,"exclusive read checks complete memory range");
    }
}
void fail_closed() {
    Engine e(4096);
    e.load32(0,{0xe3a0002a,0xf3b00040,0xe12fff1e});e.state.r[0]=123;
    bool rejected=false;
    try {e.run(1);}catch(const Unsupported& error){
        rejected=true;check(error.pc==0,"unsupported block PC");
        check(error.guest_pc==4,"unsupported exact guest instruction PC");
        check(std::string(error.what()).find("VectorReverseElementsInLongGroups8")!=std::string::npos,"exact unsupported NEON name");
    }
    check(rejected,"FP must reject");check(e.state.r[0]==123&&e.state.r[15]==0,"unsupported block has no mutations");
    e.load32(0,{0xef000000});
    e.run(1);check(e.supervisor_call==0&&e.state.r[15]==4,"SVC exits with following PC");
    check(e.run(1)==0,"unhandled SVC prevents further execution");
    e.supervisor_call.reset();e.state.r[15]=0;
    e.load32(0,{0xe7f000f0});
    try {e.run(1);check(false,"UDF must reject");}catch(const Unsupported&){}
}
void invalidation_fault_stop_step() {
    Engine e(4096);
    e.load32(0,{0xe3a00001,0xe12fff1e});e.state.r[14]=256;
    e.run(1);check(e.state.r[0]==1,"initial translated instruction");
    e.write(0,0xe3a00002,4);e.state.r[15]=0;e.run(1);
    check(e.state.r[0]==2&&e.translations==2,"self-modifying invalidation");
    e.state.r[15]=0;e.run(1,true);check(e.state.r[15]==4,"single-step PC");
    e.stop_requested=true;check(e.run(100)==0,"stop before guest mutation");
    bool fault=false;try {e.write(4095,123,4);}catch(const MemoryFault& f){fault=f.address==4095;}
    check(fault,"write fault exact address");check(e.read(4095,1)==0,"fault preflight no partial write");
    e.stop_requested=false;e.state.r[15]=0;
    e.load32(0,{0xe5920000,0xe12fff1e});e.state.r[2]=4095;
    fault=false;try{e.run(1);}catch(const MemoryFault& f){fault=f.address==4095;}
    check(fault,"guest load fault exact address");
}
void benchmark() {
    Engine e(4096);e.load32(0,{0xe2800001,0xeafffffd});
    e.run(1);
    auto start=std::chrono::steady_clock::now();e.run(1000000);
    double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    std::cout<<"synthetic cached ARM loop: "<<2000000.0/seconds/1e6<<" Mguest instructions/s, "<<seconds<<" s; translations="<<e.translations<<", cache_hits="<<e.cache_hits<<"; no retail speed implication\n";
    check(e.state.r[0]==1000001,"benchmark correctness");
}
int main(int argc,char**) {
    try {
        arm_program();thumb_program();predication_and_interworking();cp15_tls();
        arithmetic_differential();intended_width_boundaries();shifts_differential();fp_software_differential();vector_differential();arm_fp_arithmetic_differential();vector_fp_differential();exclusive_semantics();fail_closed();invalidation_fault_stop_step();
        if(argc>1)benchmark();
        size_t supported=0;
        for(size_t i=0;i<IR::OpcodeCount;i++)supported+=Engine::supports(IR::Opcode(i));
        std::cout<<"PASS "<<checks<<" semantic checks; "<<supported<<"/"<<IR::OpcodeCount<<" total IR opcodes implemented (includes A64 outside Vita scope in denominator)\n";
    }catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
}
