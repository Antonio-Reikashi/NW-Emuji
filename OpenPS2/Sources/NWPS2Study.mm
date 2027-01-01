// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWPS2Study.h"
#import "NWOpenStudy.h"
#import "NWStorageLayout.h"
#include "pcsx2/VMManager.h"
#include "pcsx2/MTGS.h"
#include "pcsx2/Host.h"
#include "pcsx2/R5900.h"
#include "pcsx2/Memory.h"
#include "pcsx2/GS.h"
#include "pcsx2/Gif_Unit.h"
#include <vector>
#include <string>
#include <memory>
#include <atomic>
#include <cmath>
#import <QuartzCore/QuartzCore.h>
namespace {
std::atomic<uint64_t> nw_video_sequence{0};
std::atomic<float> nw_video_fps{0};
std::atomic<float> nw_game_fps{0};
std::atomic<float> nw_speed_percent{0};
std::atomic<bool> nw_game_fps_valid{false};
std::atomic<bool> nw_speed_valid{false};
std::atomic<double> nw_video_updated_at{0};
}
void NWPS2PublishFrameRates(float gameFPS, BOOL gameFPSValid, float videoFPS, float speedPercent) {
    if (!std::isfinite(videoFPS) || videoFPS < 0) return;
    const bool gameValid = gameFPSValid && std::isfinite(gameFPS) && gameFPS > 0;
    const bool speedValid = std::isfinite(speedPercent) && speedPercent >= 0;
    nw_video_sequence.fetch_add(1);
    nw_video_fps.store(videoFPS);
    nw_game_fps.store(gameValid ? gameFPS : 0);
    nw_speed_percent.store(speedValid ? speedPercent : 0);
    nw_game_fps_valid.store(gameValid);
    nw_speed_valid.store(speedValid);
    nw_video_updated_at.store(CACurrentMediaTime());
    nw_video_sequence.fetch_add(1);
}
NWPS2FPSSnapshot NWPS2ReadVideoFPS(void) {
    NWPS2FPSSnapshot snapshot{};
    const VMState state = VMManager::GetState();
    snapshot.paused = state == VMState::Paused;
    for (unsigned attempt = 0; attempt != 2; ++attempt) {
        const uint64_t first = nw_video_sequence.load();
        if (first & 1u) continue;
        const float fps = nw_video_fps.load();
        const float gameFPS = nw_game_fps.load();
        const float speed = nw_speed_percent.load();
        const bool gameValid = nw_game_fps_valid.load();
        const bool speedValid = nw_speed_valid.load();
        const double stamp = nw_video_updated_at.load();
        if (first != nw_video_sequence.load()) continue;
        snapshot.videoFPS = fps;
        snapshot.gameFPS = gameFPS;
        snapshot.speedPercent = speed;
        snapshot.gameFPSValid = gameValid;
        snapshot.speedValid = speedValid;
        snapshot.updatedAt = stamp;
        const double age = CACurrentMediaTime() - stamp;
        snapshot.valid = state == VMState::Running && stamp > 0 && age >= 0 && age <= 2.0 && std::isfinite(fps);
        break;
    }
    return snapshot;
}

static UIImage *NWImage(const std::vector<u32>& pixels,u32 width,u32 height){
    if(!width || !height || pixels.size()!=size_t(width)*height)return nil;
    NSData *data=[NSData dataWithBytes:pixels.data() length:pixels.size()*4];
    CGDataProviderRef provider=CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
    CGColorSpaceRef space=CGColorSpaceCreateDeviceRGB();
    CGImageRef cg=CGImageCreate(width,height,8,32,width*4,space,kCGImageAlphaPremultipliedLast,provider,NULL,false,kCGRenderingIntentDefault);
    UIImage *image=cg?[UIImage imageWithCGImage:cg]:nil;
    if(cg)CGImageRelease(cg);CGColorSpaceRelease(space);CGDataProviderRelease(provider);return image;
}
struct NWCaptureState {
    std::atomic<bool> finished{false};
    dispatch_block_t resume;
};
void NWPS2Capture(void (^done)(UIImage *,NSString *,dispatch_block_t)){
    auto state=std::make_shared<NWCaptureState>();
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,8*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        if(state->finished.exchange(true))return;
        if(state->resume)state->resume();
        done(nil,@"La cattura ha superato il tempo disponibile. Riprendi e riprova.",^{});
    });
    Host::RunOnCPUThread([done,state](){
        if(state->finished.load())return;
        if(!VMManager::HasValidVM()){dispatch_async(dispatch_get_main_queue(),^{if(!state->finished.exchange(true))done(nil,@"Avvia prima un gioco o il BIOS.",^{});});return;}
        const bool ownsPause=VMManager::GetState()==VMState::Running;
        const std::string serial(VMManager::GetDiscSerial());const u32 crc=VMManager::GetDiscCRC();
        if(ownsPause)VMManager::SetPaused(true);
        dispatch_block_t resume=^{
            if([UIApplication sharedApplication].applicationState!=UIApplicationStateActive)return;
            Host::RunOnCPUThread([ownsPause,serial,crc](){
                if(ownsPause && VMManager::HasValidVM() && VMManager::GetDiscSerial()==serial && VMManager::GetDiscCRC()==crc && VMManager::GetState()==VMState::Paused)VMManager::SetPaused(false);
            },false);
        };
        dispatch_async(dispatch_get_main_queue(),^{state->resume=resume;if(state->finished.load())resume();});
        Host::RunOnGSThread([done,state,resume](){
            if(state->finished.load())return;
            u32 width=0,height=0;std::vector<u32> pixels;
            const bool ok=GSSaveSnapshotToMemory(960,720,true,true,&width,&height,&pixels);
            UIImage *image=ok?NWImage(pixels,width,height):nil;
            dispatch_async(dispatch_get_main_queue(),^{
                if(state->finished.exchange(true)){resume();return;}
                done(image,image?nil:@"Nessun fotogramma leggibile. Riprendi il gioco e riprova.",resume);
            });
        });
    },false);
}
void NWPS2OpenSettings(UIViewController *host){NWOpenServiceSettings(host);}
void NWPS2RuntimeReport(void){
    Host::RunOnCPUThread([](){
        const bool valid=VMManager::HasValidVM();
        NSDictionary *record=@{@"validVM":@(valid),@"state":@((int)VMManager::GetState()),@"pc":@(valid?cpuRegs.pc:0),@"cycles":@(valid?cpuRegs.cycle:0),@"demoCounter":@(valid?memRead32(0x2f0000):0),@"memorySizeCall":@(valid?memRead32(0x2f0004):0),@"entryWord":@(valid?memRead32(0x100000):0),@"gsPMODE":@(valid?*(u32*)PS2GS_BASE(0x12000000):0),@"gsDISPFB":@(valid?*(u32*)PS2GS_BASE(0x12000070):0),@"gsDISPLAYlow":@(valid?*(u32*)PS2GS_BASE(0x12000080):0),@"gsDISPLAYhigh":@(valid?*(u32*)PS2GS_BASE(0x12000084):0),@"gifSTAT":@(valid?memRead32(0x10003020):0),@"gifPathState":@(valid?(int)gifUnit.gifPath[GIF_PATH_3].state:0),@"gifPathSize":@(valid?gifUnit.gifPath[GIF_PATH_3].curSize:0)};
        dispatch_async(dispatch_get_main_queue(),^{
            NSURL *reports=[NSURL fileURLWithPath:NWStorageDiagnostics() isDirectory:YES];
            [[NSJSONSerialization dataWithJSONObject:record options:NSJSONWritingPrettyPrinted error:nil] writeToURL:[reports URLByAppendingPathComponent:@"WayfinderPS2Runtime.json"] atomically:YES];
        });
    },false);
}
