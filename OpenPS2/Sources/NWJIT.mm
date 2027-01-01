// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWJIT.h"
#import <TargetConditionals.h>
#include <atomic>
#include <unistd.h>
#if NW_PLAYER_DEVELOPMENT_JIT && !NW_IOS_STATIC_EXECUTION && !TARGET_OS_SIMULATOR
extern "C" int csops(pid_t,unsigned int,void *,size_t);
#endif
static std::atomic<unsigned> memoryState{0};
void NWJITPublishMemoryState(BOOL allocated,BOOL usesJIT) {
#if NW_IOS_STATIC_EXECUTION && !NW_SIDELOAD_JIT
    (void)allocated;(void)usesJIT;memoryState.store(0,std::memory_order_release);
#else
    memoryState.store((allocated?1u:0u)|(allocated&&usesJIT?2u:0u),std::memory_order_release);
#endif
}

BOOL NWJITDevelopmentBuild(void) {
#if NW_PLAYER_DEVELOPMENT_JIT && !NW_IOS_STATIC_EXECUTION && !TARGET_OS_SIMULATOR
    return YES;
#else
    return NO;
#endif
}
NSDictionary<NSString *,id> *NWJITStatusSnapshot(void) {
    bool attached=false;
#if NW_PLAYER_DEVELOPMENT_JIT && !NW_IOS_STATIC_EXECUTION && !TARGET_OS_SIMULATOR
    uint32_t flags=0;
    attached=csops(getpid(),0,&flags,sizeof(flags))==0 && (flags&0x10000000u)!=0;
#endif
    const auto state=memoryState.load(std::memory_order_acquire);
    const bool codeMemory=(state&1u)!=0;
    const bool interpreter=(state&2u)==0;
    return @{ @"developmentBuild":@(NWJITDevelopmentBuild()),
        @"processID":@(getpid()), @"debugAuthorization":@(attached),
        @"codeMemoryReady":@(codeMemory), @"forcedInterpreter":@(interpreter),
        @"jitMemoryReady":@(NWJITDevelopmentBuild() && attached && codeMemory && !interpreter) };
}
