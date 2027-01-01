// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NW3DSSession.h"
#import "NW3DSStorageValidation.h"
#import "NWStorageLayout.h"
#import <AVFoundation/AVFoundation.h>
#import <QuartzCore/QuartzCore.h>
#include "NW3DSEngine.h"
#include "NWEmulationThread.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <sys/resource.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <fstream>
#include <iomanip>
#include <vector>
#include <dlfcn.h>
#include <cstring>
#include <string>

namespace {
std::atomic<bool> coreOwned{false};
struct PlannedInput {uint64_t vi;uint16_t mask;std::array<int16_t,4> axes;NSArray<NSNumber*> *__strong packed;};
struct FrameTrace {uint64_t viBefore,viAfter,startNs,gapNs,runNs,coalesced;NW3DSGPUTimings gpu;};
uint64_t nanoseconds(uint64_t ticks){static const mach_timebase_info_data_t scale=[](){mach_timebase_info_data_t v{};mach_timebase_info(&v);return v;}();return uint64_t((__uint128_t(ticks)*scale.numer)/scale.denom);}
bool traceIncludesVI(uint64_t before,uint64_t start,uint64_t end){return !end || (before>=start && before<end);}
struct AudioRing {
    static constexpr uint64_t capacity=16384;
    std::array<int16_t,capacity*2> samples{};
    std::atomic<uint64_t> read{0},write{0};
    std::atomic<bool> audible{false},cancelled{false};
    std::atomic<bool> flush{false};
    std::atomic<bool> held{false};
    std::atomic<float> gain{1};
    std::atomic<uint32_t> underruns{0},overruns{0};
    std::atomic<uint32_t> fillFrames{0};
    std::atomic<float> lastRatio{1};
    double phase=0;
    void push(const int16_t *data,size_t count){
        if(cancelled.load(std::memory_order_acquire))return;
        const auto w=write.load(std::memory_order_relaxed),r=read.load(std::memory_order_acquire);
        const size_t accepted=std::min<uint64_t>(count,capacity-(w-r));
        if(accepted<count)overruns.fetch_add(1,std::memory_order_relaxed);
        for(size_t i=0;i<accepted;++i){const auto p=((w+i)%capacity)*2;samples[p]=data[i*2];samples[p+1]=data[i*2+1];}
        write.store(w+accepted,std::memory_order_release);
    }
    void render(float *left,float *right,uint32_t count){
        if(flush.exchange(false,std::memory_order_acq_rel)){read.store(write.load(std::memory_order_acquire),std::memory_order_release);phase=0;}
        auto r=read.load(std::memory_order_relaxed);const auto w=write.load(std::memory_order_acquire);
        if(cancelled.load(std::memory_order_acquire) || !audible.load(std::memory_order_acquire) || held.load(std::memory_order_acquire)){std::fill_n(left,count,0);std::fill_n(right,count,0);read.store(w,std::memory_order_release);phase=0;return;}
        const uint64_t available=w-r;fillFrames.store(uint32_t(available),std::memory_order_relaxed);
        const double target=std::max<double>(2048,3.0*count);
        const double ratio=std::clamp(1+0.005*(double(available)-target)/target,0.995,1.005);
        lastRatio.store(float(ratio),std::memory_order_relaxed);
        const float scale=gain.load(std::memory_order_relaxed)/32768.f;
        uint32_t produced=0;double position=phase;
        for(;produced<count;++produced){
            const uint64_t i=uint64_t(position);
            if(i+1>=available)break;
            const auto p0=((r+i)%capacity)*2,p1=((r+i+1)%capacity)*2;const float t=float(position-double(i));
            left[produced]=(samples[p0]+(samples[p1]-samples[p0])*t)*scale;right[produced]=(samples[p0+1]+(samples[p1+1]-samples[p0+1])*t)*scale;
            position+=ratio;
        }
        if(produced<count){underruns.fetch_add(1,std::memory_order_relaxed);std::fill(left+produced,left+count,0);std::fill(right+produced,right+count,0);}
        const uint64_t consumed=std::min<uint64_t>(uint64_t(position),available);
        phase=position-double(consumed);if(phase<0 || phase>=1)phase=0;
        read.store(r+consumed,std::memory_order_release);
    }
};
using ReadPacingFunction=bool(*)(NW3DSPacingStats*,bool);
using ReadPrepareFunction=bool(*)(NW3DSPrepareProgress*);
ReadPacingFunction readPacingFunction(){static const auto f=reinterpret_cast<ReadPacingFunction>(dlsym(RTLD_DEFAULT,"NW3DSReadPacingStats"));return f;}
using PresentTimeFunction=void(*)(double);
PresentTimeFunction presentTimeFunction(){static const auto f=reinterpret_cast<PresentTimeFunction>(dlsym(RTLD_DEFAULT,"NW3DSSetPresentTime"));return f;}
ReadPrepareFunction readPrepareFunction(){static const auto f=reinterpret_cast<ReadPrepareFunction>(dlsym(RTLD_DEFAULT,"NW3DSReadPrepareProgress"));return f;}
using StateFileFunction=bool(*)(const char*);
using InspectStateFunction=int(*)(const char*,uint64_t,NW3DSStateInfo*);
StateFileFunction saveStateFunction(){static const auto f=reinterpret_cast<StateFileFunction>(dlsym(RTLD_DEFAULT,"NW3DSSaveState"));return f;}
StateFileFunction loadStateFunction(){static const auto f=reinterpret_cast<StateFileFunction>(dlsym(RTLD_DEFAULT,"NW3DSLoadState"));return f;}
InspectStateFunction inspectStateFunction(){static const auto f=reinterpret_cast<InspectStateFunction>(dlsym(RTLD_DEFAULT,"NW3DSInspectState"));return f;}
bool emulationThreadPreference(){id value=[NSUserDefaults.standardUserDefaults objectForKey:@"nw.3ds.emulationThread"];return value ? [value boolValue]:true;}
bool displayPacedPreference(){return ![[NSUserDefaults.standardUserDefaults stringForKey:@"nw.3ds.pacing"] isEqualToString:@"timer"];}
void appendPerfLine(NSString *line){
    static dispatch_queue_t writer=dispatch_queue_create("org.nihongowayfinder.3ds.perflog",dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_UTILITY,0));
    dispatch_async(writer,^{
        NSURL *folder=[NSURL fileURLWithPath:NWStorageLogs() isDirectory:YES];
        NSURL *file=[folder URLByAppendingPathComponent:@"3ds-perf.txt"];
        NSNumber *size=[[NSFileManager.defaultManager attributesOfItemAtPath:file.path error:nil] objectForKey:NSFileSize];
        if(size.unsignedLongLongValue>512*1024)[NSFileManager.defaultManager removeItemAtURL:file error:nil];
        NSData *data=[line dataUsingEncoding:NSUTF8StringEncoding];
        NSFileHandle *handle=[NSFileHandle fileHandleForWritingAtPath:file.path];
        if(handle){if([handle seekToEndReturningOffset:nil error:nil])[handle writeData:data error:nil];[handle closeAndReturnError:nil];}else[data writeToURL:file atomically:NO];
    });
}
NSError *cancelled(){return [NSError errorWithDomain:NSCocoaErrorDomain code:NSUserCancelledError userInfo:@{NSLocalizedDescriptionKey:NSLocalizedString(@"Avvio della sessione 3DS annullato.",nil)}];}
NSError *failure(NSString *text){return [NSError errorWithDomain:@"NW3DS" code:1 userInfo:@{NSLocalizedDescriptionKey:text?NSLocalizedString(text,nil):NSLocalizedString(@"Impossibile avviare il gioco Nintendo 3DS.",nil)}];}
void engineFailure(NSString *text){
    dispatch_async(dispatch_get_main_queue(),^{[NSNotificationCenter.defaultCenter postNotificationName:@"NWEngineFailure" object:nil userInfo:@{@"console":@"3ds",@"reason":text}];});
}
NSString *coreMessage(const char *raw){
    NSString *text=raw ? [NSString stringWithUTF8String:raw]:nil;
    if(!text.length)return nil;
    NSString *lower=text.lowercaseString;
    if([lower containsString:@"decrypt"] || [lower containsString:@"encrypt"])
        return NSLocalizedString(@"Questa versione accetta soltanto software non cifrato.",nil);
    if([lower containsString:@"system archive"])
        return NSLocalizedString(@"Questo gioco usa una funzione del sistema 3DS non ancora disponibile.",nil);
    if([lower containsString:@"shader cache"])
        return NSLocalizedString(@"La preparazione della grafica di questo gioco si era interrotta. Se si blocca di nuovo, cancella la cache grafica nelle impostazioni 3DS.",nil);
    engineFailure(text);
    if([lower containsString:@"load rom"] || [lower containsString:@"could not load this file"] || [lower containsString:@"not readable"])
        return NSLocalizedString(@"Il file non contiene un gioco che questa versione sa avviare.",nil);
    if([lower containsString:@"vulkan"] || [lower containsString:@"swapchain"] || [lower containsString:@"metal"])
        return NSLocalizedString(@"La grafica del gioco non si è avviata.",nil);
    return nil;
}
UIImage *image(const uint32_t *pixels,unsigned width,unsigned height,size_t pitch,bool rgba=false){
    if(!pixels || !width || !height || width>4096 || height>4096 || pitch<size_t(width)*4 || pitch>16384)return nil;
    NSData *data=[NSData dataWithBytes:pixels length:pitch*height];
    CGDataProviderRef provider=CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
    CGColorSpaceRef colors=CGColorSpaceCreateDeviceRGB();
    CGBitmapInfo info=rgba ? kCGBitmapByteOrder32Big|CGBitmapInfo(kCGImageAlphaPremultipliedLast):kCGBitmapByteOrder32Little|CGBitmapInfo(kCGImageAlphaNoneSkipFirst);
    CGImageRef frame=CGImageCreate(width,height,8,32,pitch,colors,info,provider,nullptr,false,kCGRenderingIntentDefault);
    UIImage *result=frame ? [UIImage imageWithCGImage:frame]:nil;
    if(frame)CGImageRelease(frame);CGColorSpaceRelease(colors);CGDataProviderRelease(provider);return result;
}
void commitLayerChanges(){[CATransaction flush];}
double cpuTime(){rusage usage{};getrusage(RUSAGE_SELF,&usage);return usage.ru_utime.tv_sec+usage.ru_utime.tv_usec/1e6+usage.ru_stime.tv_sec+usage.ru_stime.tv_usec/1e6;}
int16_t axis(float value){return static_cast<int16_t>(std::clamp(std::isfinite(value)?value:0.f,-1.f,1.f)*32767.f);}

float volumePreference(){
    id value=[NSUserDefaults.standardUserDefaults objectForKey:@"nw.3ds.volume"];
    if(![value isKindOfClass:NSNumber.class])return 1;
    return std::clamp([value floatValue],0.f,100.f)/100.f;
}
NSArray<NSString*> *engineOptionKeys(){
    return @[@"citra_cpu_clock_percentage",@"citra_is_new_3ds",@"citra_region_value",@"citra_language_value",@"citra_audio_emulation",
             @"citra_use_disk_shader_cache",@"citra_texture_filter",@"citra_texture_sampling",@"citra_shaders_accurate_mul",@"citra_custom_textures",
             @"citra_async_shader_compilation",@"nw_prepare_shaders",@"nw_planned_ticks"];
}
using SetOptionFunction=bool(*)(const char*,const char*);
SetOptionFunction setOptionFunction(){static const auto function=reinterpret_cast<SetOptionFunction>(dlsym(RTLD_DEFAULT,"NW3DSSetOption"));return function;}
void applyEngineOptions(bool coreDefaults){
    const auto set=setOptionFunction();if(!set)return;
    for(NSString *key in engineOptionKeys()){
        NSString *value=coreDefaults ? nil:[NSUserDefaults.standardUserDefaults stringForKey:[@"nw.3ds.option." stringByAppendingString:key]];
        if([key isEqualToString:@"citra_texture_filter"] && [value isEqualToString:@"xBRZ"])value=@"xBRZ freescale";
        if(!value.length && [key isEqualToString:@"nw_planned_ticks"])value=@"enabled";
        if([key isEqualToString:@"citra_async_shader_compilation"])value=@"disabled";
        if([key isEqualToString:@"nw_prepare_shaders"] || [key isEqualToString:@"citra_use_disk_shader_cache"])value=@"enabled";
        set(key.UTF8String,value.length ? value.UTF8String:nullptr);
    }
}
NSURL *configSave(NSURL *user){
    NSURL *data=[[[user URLByAppendingPathComponent:@"Azahar" isDirectory:YES] URLByAppendingPathComponent:@"nand" isDirectory:YES] URLByAppendingPathComponent:@"data" isDirectory:YES];
    for(NSURL *system in [NSFileManager.defaultManager contentsOfDirectoryAtURL:data includingPropertiesForKeys:nil options:NSDirectoryEnumerationSkipsHiddenFiles error:nil] ?: @[]){
        NSURL *file=[system URLByAppendingPathComponent:@"sysdata/00010017/00000000/config"];
        if([NSFileManager.defaultManager fileExistsAtPath:file.path])return file;
    }
    return nil;
}
struct ConfigBlock{size_t entry;uint32_t offset;uint16_t size;};
bool findBlock(const std::vector<uint8_t> &file,uint32_t id,uint16_t size,ConfigBlock &block){
    if(file.size()<0x455C)return false;
    const uint16_t count=uint16_t(file[0]|(file[1]<<8));
    for(size_t i=0;i<count && i<1479;++i){
        const size_t at=4+i*12;uint32_t blockID,offset;uint16_t blockSize;
        std::memcpy(&blockID,&file[at],4);std::memcpy(&offset,&file[at+4],4);std::memcpy(&blockSize,&file[at+8],2);
        if(blockID!=id)continue;
        if(blockSize!=size || (size>4 && (offset<0x455C || size_t(offset)+size>file.size())))return false;
        block={at,offset,blockSize};return true;
    }
    return false;
}
std::vector<uint8_t> readFile(NSURL *url){NSData *data=url?[NSData dataWithContentsOfURL:url]:nil;auto *bytes=static_cast<const uint8_t*>(data.bytes);return data.length==0x8000 ? std::vector<uint8_t>(bytes,bytes+data.length):std::vector<uint8_t>{};}
NSDictionary *readProfile(NSURL *user){
    NSURL *url=configSave(user);const auto file=readFile(url);ConfigBlock name{},birthday{};
    if(file.empty() || !findBlock(file,0x000A0000,0x1C,name) || !findBlock(file,0x000A0001,2,birthday))return nil;
    std::u16string text;
    for(size_t i=0;i<10;++i){const char16_t c=char16_t(file[name.offset+i*2]|(file[name.offset+i*2+1]<<8));if(!c)break;text.push_back(c);}
    return @{@"username":[NSString stringWithCharacters:reinterpret_cast<const unichar*>(text.data()) length:text.size()],
             @"month":@(file[birthday.entry+4]),@"day":@(file[birthday.entry+5])};
}
void applyProfile(NSURL *user){
    NSUserDefaults *defaults=NSUserDefaults.standardUserDefaults;
    NSString *username=[[defaults stringForKey:@"nw.3ds.username"] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    const NSInteger month=[defaults integerForKey:@"nw.3ds.birthday.month"],day=[defaults integerForKey:@"nw.3ds.birthday.day"];
    bool setName=username.length>0;const bool setBirthday=month>=1 && month<=12 && day>=1 && day<=31;
    NSURL *url=configSave(user);auto file=readFile(url);ConfigBlock name{},birthday{};
    if(file.empty() || !findBlock(file,0x000A0000,0x1C,name) || !findBlock(file,0x000A0001,2,birthday))return;
    if(!setName){
        std::u16string current;
        for(size_t i=0;i<10;++i){const char16_t c=char16_t(file[name.offset+i*2]|(file[name.offset+i*2+1]<<8));if(!c)break;current.push_back(c);}
        if(current==u"AZAHAR"){username=@"Emuji";setName=true;}
    }
    if(!setName && !setBirthday)return;
    const auto original=file;
    if(setName){
        std::fill_n(file.begin()+name.offset,20,0);
        NSUInteger length=std::min<NSUInteger>(username.length,10);
        if(length<username.length)length=[username rangeOfComposedCharacterSequenceAtIndex:length].location;
        for(NSUInteger i=0;i<length;++i){const unichar c=[username characterAtIndex:i];file[name.offset+i*2]=uint8_t(c);file[name.offset+i*2+1]=uint8_t(c>>8);}
    }
    if(setBirthday){file[birthday.entry+4]=uint8_t(month);file[birthday.entry+5]=uint8_t(day);}
    if(file==original)return;
    [[NSData dataWithBytes:file.data() length:file.size()] writeToURL:url atomically:YES];
}
}
@class NW3DSSession;
@interface NW3DSDisplayTick : NSObject
@property(nonatomic,weak) NW3DSSession *session;
@end
@interface NW3DSSession () {
    dispatch_queue_t _queue;
    dispatch_source_t _timer;
    std::unique_ptr<NWEmulationThread> _lane;
    BOOL _laneTimer;
    NSURL *_gameURL,*_system,*_saves;
    CAMetalLayer *_metalLayer;
    AVAudioEngine *_audioEngine;
    BOOL _resting;
    AVAudioSourceNode *_audioNode;
    NSArray *_audioObservers;
    unsigned _audioRate;
    std::shared_ptr<AudioRing> _audio;
    NSMutableSet<NSString*> *_pauses;
    NSMutableDictionary<NSString*,NSArray<NSNumber*>*> *_inputs;
    NSLock *_frameLock;
    UIImage *_latestImage;
    BOOL _deliveryPending,_open,_owned,_started;
    std::atomic<bool> _stopped;
    BOOL _touch;
    int16_t _touchX,_touchY;
    double _sampleWall,_sampleCPU;
    uint64_t _frames,_benchmarkStartVI,_benchmarkEndVI;
    BOOL _benchmarkWindowStarted,_benchmarkWindowComplete,_benchmarkAutoA;
    unsigned _volumeTick;
    uint16_t _benchmarkAMask;
    std::vector<PlannedInput> _inputPlan;
    size_t _inputPlanIndex;
    uint64_t _inputPlanStop;
    BOOL _inputPlanEnabled,_instructionFailureReported;
    NSDictionary<NSString *,id> *_storageDiagnostics;
    std::vector<FrameTrace> _trace;
    size_t _traceRows;
    uint64_t _previousTraceStart;
    BOOL _traceEnabled,_traceTruncated;
    NSDictionary *_finishedArtifacts;
    std::atomic<bool> _usingMetal;
    CADisplayLink *_link;
    NW3DSDisplayTick *_linkTarget;
    BOOL _displayPaced;
    std::atomic<bool> _tickQueued;
    std::atomic<uint32_t> _owed,_lateTicks;
    uint32_t _catchUps,_coalescedFires,_runOver25,_runOver50,_ticksLogged;
    double _runMaxMs,_perfLogTime,_cacheFlushTime;
    uint64_t _perfLogFrames,_buildsSinceFlush;
    BOOL _prepareLogged;
    std::atomic<bool> _stateReady;
    std::atomic<int> _speedMultiplier;
}
- (void)displayTick:(CADisplayLink *)link;
- (void)receivePixels:(const uint32_t *)pixels width:(unsigned)width height:(unsigned)height pitch:(size_t)pitch;
- (void)receiveAudio:(const int16_t *)samples count:(size_t)frames;
@end
static void video(void *context,const uint32_t *pixels,unsigned width,unsigned height,size_t pitch){
    [(__bridge NW3DSSession*)context receivePixels:pixels width:width height:height pitch:pitch];
}
static void audio(void *context,const int16_t *samples,size_t frames){[(__bridge NW3DSSession*)context receiveAudio:samples count:frames];}
@implementation NW3DSDisplayTick
- (void)fire:(CADisplayLink *)link {NW3DSSession *session=self.session;if(!session){[link invalidate];return;}[session displayTick:link];}
@end
@implementation NW3DSSession
+ (void)skipPreparation {
    static const auto skip=reinterpret_cast<void(*)(void)>(dlsym(RTLD_DEFAULT,"NW3DSSkipPreparation"));
    if(skip)skip();
}
- (void)setOutputFilter:(unsigned)filter flags:(unsigned)flags {
    static const auto set=reinterpret_cast<void(*)(unsigned,unsigned)>(dlsym(RTLD_DEFAULT,"NW3DSSetOutputFilter"));
    if(set)set(filter,flags);
}
+ (NSDictionary<NSString *,NSNumber *> *)prepareProgress {
    const auto read=readPrepareFunction();NW3DSPrepareProgress progress{};
    if(!read || !read(&progress))return @{};
    return @{@"prepared":@(progress.prepared),@"total":@(progress.total),@"preparing":@(progress.preparing),@"lastPrepareMs":@(progress.lastPrepareMs)};
}
+ (int64_t)pipelineBuilds {
    const auto read=readPacingFunction();NW3DSPacingStats stats{};
    if(!read || !read(&stats,false))return -1;
    return (int64_t)stats.pipelineBuilds;
}
+ (BOOL)engineOptionsAvailable{return setOptionFunction()!=nullptr;}
+ (BOOL)coreActive{return coreOwned.load(std::memory_order_acquire);}
+ (NSDictionary<NSString *,id> *)systemProfileInUserDirectory:(NSURL *)user{return readProfile(user);}
- (instancetype)initWithGameURL:(NSURL *)url systemDirectory:(NSURL *)system saveDirectory:(NSURL *)saves {
    if((self=[super init])){
        _gameURL=url;_system=system;_saves=saves;_stopped.store(false);_usingMetal.store(false);_speedMultiplier.store(1);_storageDiagnostics=@{};
        if(emulationThreadPreference()){_lane=std::make_unique<NWEmulationThread>("org.nihongowayfinder.3ds.emulation",QOS_CLASS_USER_INTERACTIVE);if(!_lane->running())_lane.reset();}
        if(!_lane)_queue=dispatch_queue_create("org.nihongowayfinder.3ds.emulation",dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_USER_INTERACTIVE,0));
        _audio=std::make_shared<AudioRing>();_pauses=[NSMutableSet set];_inputs=[NSMutableDictionary dictionary];_frameLock=[NSLock new];
    }return self;
}
- (void)onEmulation:(dispatch_block_t)block{if(_lane)_lane->async(block);else dispatch_async(_queue,block);}
- (BOOL)usingMetal{return _usingMetal.load(std::memory_order_acquire);}
- (NSDictionary<NSString *,id> *)storageDiagnostics{@synchronized(self){return _storageDiagnostics;}}
- (uint64_t)presentedFrames{@synchronized(self){return _frames;}}
- (void)startWithMetalLayer:(CAMetalLayer *)layer completion:(void (^)(NSError *))completion {
    @synchronized(self){
        if(_stopped.load(std::memory_order_acquire)){dispatch_async(dispatch_get_main_queue(),^{completion(cancelled());});return;}
        if(_started){dispatch_async(dispatch_get_main_queue(),^{completion(failure(@"Questa sessione 3DS è già stata avviata."));});return;}
        _started=YES;
    }
    const BOOL requiresMetal=self.requiresMetal,requiresStorage=self.requiresIsolatedStorage;
    [self onEmulation:^{
        if(self->_stopped.load(std::memory_order_acquire)){dispatch_async(dispatch_get_main_queue(),^{completion(cancelled());});return;}
        bool expected=false;
        if(!coreOwned.compare_exchange_strong(expected,true)){dispatch_async(dispatch_get_main_queue(),^{completion(self->_stopped.load()?cancelled():failure(@"Termina la sessione 3DS precedente prima di aprirne un'altra."));});return;}
        self->_owned=YES;self->_metalLayer=layer;
        self->_traceEnabled=self.benchmarkTracingEnabled;
        if(self->_traceEnabled){self->_trace.resize(60000);nanoseconds(0);}
        NW3DSSetGPUTimingEnabled(self->_traceEnabled);
        NSError *error=nil;
        for(NSURL *folder in @[self->_system,self->_saves]){
            if(self->_stopped.load(std::memory_order_acquire)){error=cancelled();break;}
            if(![[NSFileManager defaultManager] createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:&error])break;
        }
        if(!error && !self->_stopped.load(std::memory_order_acquire)){
            const bool attached=NW3DSAttachMetalLayer((__bridge void*)layer);
            self->_usingMetal=layer && attached;
            if(requiresMetal && !self->_usingMetal){error=failure(@"Vulkan è stato richiesto esplicitamente, ma questa build o il dispositivo non offre il backend Metal necessario. Seleziona Automatico o Software.");}
            else if(self->_stopped.load(std::memory_order_acquire)){error=cancelled();}
            else{
                if(!requiresStorage)applyProfile(self->_saves);
                self->_audio->gain.store(volumePreference(),std::memory_order_relaxed);
                applyEngineOptions(requiresStorage);
                NW3DSCallbacks callbacks{(__bridge void*)self,video,audio};
                self->_open=NW3DSOpen(self->_system.fileSystemRepresentation,self->_saves.fileSystemRepresentation,callbacks);
                NW3DSSetResolutionScale(self.initialResolutionScale>=1 && self.initialResolutionScale<=8 ? self.initialResolutionScale:1);
                if(self->_stopped.load(std::memory_order_acquire))error=cancelled();
                else if(!self->_open || !NW3DSLoad(self->_gameURL.fileSystemRepresentation))error=failure(coreMessage(NW3DSError()));
                else{
                    NSString *actualUser=[NSString stringWithUTF8String:NW3DSUserDirectory()]?:@"";
                    NSString *actualShader=[NSString stringWithUTF8String:NW3DSShaderCacheDirectory()]?:@"";
                    const BOOL valid=NW3DSStoragePathsValid() && actualUser.length && actualShader.length && NW3DSResolvedStorageIsIsolated(self->_saves,[NSURL fileURLWithPath:actualUser],[NSURL fileURLWithPath:actualShader]);
                    @synchronized(self){self->_storageDiagnostics=@{@"actualCoreUserDirectory":actualUser,@"actualCoreShaderCacheDirectory":actualShader,@"coreStoragePathsValid":@(valid),@"benchmarkStorageRequired":@(requiresStorage)};}
                    if(requiresStorage && !valid)error=failure(@"Misurazione annullata: il core 3DS non ha isolato i dati e la cache nella cartella dedicata a questa prova.");
                }
            }
        }
        commitLayerChanges();
        if(self->_stopped.load(std::memory_order_acquire))error=cancelled();
        if(error){[self closeCore];dispatch_async(dispatch_get_main_queue(),^{completion(self->_stopped.load()?cancelled():error);});return;}
        self->_stateReady.store(true,std::memory_order_release);
        self->_sampleWall=NSProcessInfo.processInfo.systemUptime;self->_sampleCPU=cpuTime();
        if(self->_benchmarkEndVI && self->_benchmarkStartVI==0){self->_benchmarkWindowStarted=YES;[self emitMetrics:@"start" now:self->_sampleWall resetWindow:YES];}
        const unsigned rate=NW3DSSampleRate();
        @synchronized(self){
            if(self->_stopped.load(std::memory_order_acquire))error=cancelled();
            else if(displayPacedPreference()){
                self->_displayPaced=YES;
                dispatch_async(dispatch_get_main_queue(),^{[self startDisplayLink];});
            }
            else if(self->_lane){
                __weak NW3DSSession *weak=self;
                self->_laneTimer=YES;
                self->_lane->setTimer(NSEC_PER_SEC/60,^{NW3DSSession *owner=weak;if(owner)[owner tickFrames];});
            }
            else{
                dispatch_source_t timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,self->_queue);self->_timer=timer;
                dispatch_source_set_timer(timer,dispatch_time(DISPATCH_TIME_NOW,0),NSEC_PER_SEC/60,NSEC_PER_MSEC);
                __weak NW3DSSession *weak=self;
                dispatch_source_set_event_handler(timer,^{NW3DSSession *owner=weak;if(owner)[owner tickFrames];});
                dispatch_resume(timer);
            }
        }
        if(error){[self closeCore];dispatch_async(dispatch_get_main_queue(),^{completion(cancelled());});return;}
        dispatch_async(dispatch_get_main_queue(),^{
            @synchronized(self){
                if(self->_stopped.load(std::memory_order_acquire)){completion(cancelled());return;}
                NSError *audioError=[self prepareAudio:rate];
                if(self->_stopped.load(std::memory_order_acquire)){[self->_audioEngine stop];completion(cancelled());return;}
                if(audioError && self.failureHandler)self.failureHandler(audioError.localizedDescription);
                completion(nil);
            }
        });
    }];
}
- (void)startDisplayLink {
    @synchronized(self){if(_stopped.load(std::memory_order_acquire) || _link)return;}
    _linkTarget=[NW3DSDisplayTick new];_linkTarget.session=self;
    CADisplayLink *link=[CADisplayLink displayLinkWithTarget:_linkTarget selector:@selector(fire:)];
    if(@available(iOS 15.0,*))link.preferredFrameRateRange=CAFrameRateRangeMake(60,60,60);else link.preferredFramesPerSecond=60;
    link.paused=_resting;
    [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];_link=link;
}
- (void)setResting:(BOOL)resting {
    if(_stopped.load(std::memory_order_acquire) || resting==_resting)return;
    _resting=resting;_link.paused=resting;
    if(resting)[_audioEngine pause];else{_audio->flush.store(true,std::memory_order_release);[self restartAudio];}
}
- (void)stopDisplayLink {[_link invalidate];_link=nil;_linkTarget=nil;}
- (void)displayTick:(CADisplayLink *)link {
    if(_stopped.load(std::memory_order_acquire)){[self stopDisplayLink];return;}
    if(_tickQueued.exchange(true,std::memory_order_acq_rel)){_lateTicks.fetch_add(1,std::memory_order_relaxed);_owed.store(uint32_t(std::max(1,_speedMultiplier.load(std::memory_order_relaxed))),std::memory_order_relaxed);return;}
    const double target=link.targetTimestamp+1.0/60.0;
    [self onEmulation:^{
        const auto present=presentTimeFunction();
        if(present)present(target);
        [self tick];
        for(int done=1;done<self->_speedMultiplier.load(std::memory_order_relaxed) && !self->_stopped.load(std::memory_order_acquire);++done){if(present)present(0);[self tick];}
        const uint32_t owed=self->_owed.exchange(0,std::memory_order_relaxed);
        for(uint32_t done=0;done<std::min(owed,uint32_t(std::max(1,self->_speedMultiplier.load(std::memory_order_relaxed)))) && !self->_stopped.load(std::memory_order_acquire);++done){++self->_catchUps;if(present)present(0);[self tick];}
        self->_tickQueued.store(false,std::memory_order_release);
    }];
}
- (void)tickFrames {
    for(int frames=std::max(1,_speedMultiplier.load(std::memory_order_relaxed));frames>0 && !_stopped.load(std::memory_order_acquire);--frames)[self tick];
}
- (void)setSpeedMultiplier:(unsigned)multiplier {
    const int frames=int(std::clamp(multiplier,1u,10u));
    if(frames>1)_audio->held.store(true,std::memory_order_release);
    _speedMultiplier.store(frames,std::memory_order_relaxed);
    if(frames==1){_audio->flush.store(true,std::memory_order_release);_audio->held.store(false,std::memory_order_release);}
}
- (NSError *)prepareAudio:(unsigned)rate {
    if(_stopped.load(std::memory_order_acquire))return cancelled();
    NSError *error=nil;AVAudioSession *session=AVAudioSession.sharedInstance;
    if(![session setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeDefault options:0 error:&error] || ![session setActive:YES error:&error])return error;
    if(_stopped.load(std::memory_order_acquire))return cancelled();
    _audioEngine=[AVAudioEngine new];auto ring=_audio;
    AVAudioFormat *format=[[AVAudioFormat alloc] initStandardFormatWithSampleRate:rate?:32768 channels:2];
    _audioNode=[[AVAudioSourceNode alloc] initWithFormat:format renderBlock:^OSStatus(BOOL *silence,const AudioTimeStamp *,AVAudioFrameCount count,AudioBufferList *list){
        if(list->mNumberBuffers<2){*silence=YES;for(unsigned i=0;i<list->mNumberBuffers;++i)memset(list->mBuffers[i].mData,0,list->mBuffers[i].mDataByteSize);return noErr;}
        ring->render(static_cast<float*>(list->mBuffers[0].mData),static_cast<float*>(list->mBuffers[1].mData),count);return noErr;
    }];
    [_audioEngine attachNode:_audioNode];[_audioEngine connect:_audioNode to:_audioEngine.mainMixerNode format:format];
    if(_stopped.load(std::memory_order_acquire))return cancelled();
    [_audioEngine startAndReturnError:&error];
    if(_stopped.load(std::memory_order_acquire)){[_audioEngine stop];return cancelled();}
    if(_resting)[_audioEngine pause];
    _audioRate=rate;
    if(!_audioObservers)[self observeAudioSession];
    return error;
}
- (void)observeAudioSession {
    __weak NW3DSSession *weak=self;NSNotificationCenter *center=NSNotificationCenter.defaultCenter;NSOperationQueue *main=NSOperationQueue.mainQueue;
    _audioObservers=@[
        [center addObserverForName:AVAudioEngineConfigurationChangeNotification object:nil queue:main usingBlock:^(NSNotification *note){
            NW3DSSession *owner=weak;if(owner && note.object==owner->_audioEngine)[owner restartAudio];
        }],
        [center addObserverForName:AVAudioSessionRouteChangeNotification object:nil queue:main usingBlock:^(NSNotification *note){
            const auto reason=AVAudioSessionRouteChangeReason([note.userInfo[AVAudioSessionRouteChangeReasonKey] unsignedIntegerValue]);
            if(reason==AVAudioSessionRouteChangeReasonNewDeviceAvailable || reason==AVAudioSessionRouteChangeReasonOldDeviceUnavailable)[weak restartAudio];
        }],
        [center addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:main usingBlock:^(NSNotification *note){
            if([note.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue]==AVAudioSessionInterruptionTypeEnded)[weak restartAudio];
        }],
        [center addObserverForName:AVAudioSessionMediaServicesWereResetNotification object:nil queue:main usingBlock:^(NSNotification *){
            NW3DSSession *owner=weak;if(!owner || owner->_stopped.load(std::memory_order_acquire) || !owner->_audioEngine)return;
            [owner->_audioEngine stop];owner->_audioNode=nil;owner->_audioEngine=nil;[owner prepareAudio:owner->_audioRate];
        }],
    ];
}
- (void)restartAudio {
    @synchronized(self){
        if(_stopped.load(std::memory_order_acquire) || _resting || !_audioEngine || _audioEngine.isRunning)return;
        [AVAudioSession.sharedInstance setActive:YES error:nil];
        [_audioEngine startAndReturnError:nil];
    }
}
- (void)removeAudioObservers {
    for(id observer in _audioObservers)[NSNotificationCenter.defaultCenter removeObserver:observer];
    _audioObservers=nil;
}
- (void)tick {
    if(_stopped || !_open || _pauses.count)return;
    _audio->audible.store(true,std::memory_order_release);
    if(++_volumeTick%30==0)_audio->gain.store(volumePreference(),std::memory_order_relaxed);
    if(_inputPlanEnabled && !_benchmarkWindowComplete){
        const uint64_t vi=self.presentedFrames;
        if(_inputPlanStop && vi>=_inputPlanStop){
            _inputPlanEnabled=NO;[_inputs removeObjectForKey:@"benchmark-plan"];[self applyInput];
        }else if(_inputPlanIndex<_inputPlan.size() && _inputPlan[_inputPlanIndex].vi<=vi){
            const PlannedInput *event=nullptr;
            while(_inputPlanIndex<_inputPlan.size() && _inputPlan[_inputPlanIndex].vi<=vi)event=&_inputPlan[_inputPlanIndex++];
            _inputs[@"benchmark-plan"]=event->packed;
            [self applyInput];
        }
    }
    if(_benchmarkAutoA && !_benchmarkWindowComplete){
        const auto phase=self.presentedFrames%120;
        const uint16_t mask=(phase>=100 && phase<=102) ? 1u<<8:0;
        if(mask!=_benchmarkAMask){
            _benchmarkAMask=mask;
            if(mask)_inputs[@"benchmark-auto-a"]=@[@(mask),@0,@0,@0,@0];else[_inputs removeObjectForKey:@"benchmark-auto-a"];
            [self applyInput];
        }
    }
    const uint64_t before=self.presentedFrames;
    const bool tracing=_traceEnabled && traceIncludesVI(before,_benchmarkStartVI,_benchmarkEndVI);
    const uint64_t started=tracing?mach_absolute_time():0;
    const uint64_t coalesced=_timer ? dispatch_source_get_data(_timer):_laneTimer ? _lane->timerFires():0;
    if(coalesced>1)_coalescedFires+=uint32_t(coalesced-1);
    const uint64_t runStart=mach_absolute_time();
    const bool running=NW3DSRunFrame();
    commitLayerChanges();
    {const double ms=nanoseconds(mach_absolute_time()-runStart)/1e6;_runMaxMs=std::max(_runMaxMs,ms);if(ms>25)++_runOver25;if(ms>50)++_runOver50;++_ticksLogged;}
    if(tracing){
        const uint64_t ended=mach_absolute_time();
        if(_traceRows<_trace.size()){
            auto &row=_trace[_traceRows++];row.viBefore=before;row.viAfter=self.presentedFrames;row.startNs=nanoseconds(started);row.gapNs=_previousTraceStart?nanoseconds(started-_previousTraceStart):0;row.runNs=nanoseconds(ended-started);row.coalesced=coalesced;NW3DSReadGPUTimings(&row.gpu);
        }else _traceTruncated=YES;
        _previousTraceStart=started;
    }
    if(!running){
        NSString *text=coreMessage(NW3DSError());if(!text.length)text=NSLocalizedString(@"Il gioco Nintendo 3DS si è fermato per un errore. Puoi riavviarlo dalla libreria.",nil);
        [_pauses addObject:@"core-error"];NW3DSPause(true);_audio->audible.store(false,std::memory_order_release);
        dispatch_async(dispatch_get_main_queue(),^{if(!self->_stopped.load() && self.failureHandler)self.failureHandler(text);});return;
    }
    if(_stopped.load(std::memory_order_acquire))return;
    const uint64_t vi=self.presentedFrames;
    const double now=NSProcessInfo.processInfo.systemUptime;
    if(_benchmarkEndVI && !_benchmarkWindowStarted && vi>=_benchmarkStartVI){
        _benchmarkWindowStarted=YES;[self emitMetrics:@"start" now:now resetWindow:YES];
    }else if(_benchmarkEndVI && _benchmarkWindowStarted && !_benchmarkWindowComplete && vi>=_benchmarkEndVI){
        _benchmarkWindowComplete=YES;[self emitMetrics:@"complete" now:now resetWindow:NO];
        _benchmarkAutoA=NO;_benchmarkAMask=0;_inputPlanEnabled=NO;[_inputs removeObjectForKey:@"benchmark-auto-a"];[_inputs removeObjectForKey:@"benchmark-plan"];
        [_pauses addObject:@"benchmark-complete"];NW3DSPause(true);_audio->audible.store(false,std::memory_order_release);
    }else if(now-_sampleWall>=1){[self emitMetrics:@"sample" now:now resetWindow:NO];}
    if(!_perfLogTime){_perfLogTime=now;_perfLogFrames=vi;const auto f=readPacingFunction();NW3DSPacingStats discard{};if(f)f(&discard,true);}
    else if(now-_perfLogTime>=5)[self writePerfLog:now vi:vi];
}
- (void)writePerfLog:(double)now vi:(uint64_t)vi {
    NW3DSPacingStats p{};const auto read=readPacingFunction();const bool pacing=read && read(&p,true);
    if(pacing)_buildsSinceFlush+=p.pipelineBuilds;
    const double wall=now-_perfLogTime;
    NSMutableString *line=[NSMutableString stringWithFormat:@"%.0f game=%@ pacing=%@ wall=%.1f vi=%llu vips=%.2f ticks=%u late=%u catchup=%u coalesced=%u run_max=%.1f run>25=%u run>50=%u",
        NSDate.date.timeIntervalSince1970,[_gameURL.lastPathComponent stringByReplacingOccurrencesOfString:@" " withString:@"_"],_displayPaced?@"display":@"timer",wall,
        (unsigned long long)(vi-_perfLogFrames),wall>0?(vi-_perfLogFrames)/wall:0,_ticksLogged,_lateTicks.exchange(0,std::memory_order_relaxed),_catchUps,_coalescedFires,_runMaxMs,_runOver25,_runOver50];
    if(pacing)[line appendFormat:@" present=%u/%u/%u/%u/%u present_max=%.1f glass=%u/%u/%u/%u/%u glass_max=%.1f glass_n=%u glass_missed=%u acquire_max=%.1f submit_max=%.1f pipe_builds=%llu pipe_build_ms=%.0f pipe_build_max=%.1f pipe_waits=%llu pipe_wait_ms=%.1f pipe_wait_max=%.1f skipped_draws=%llu",
        p.presentBuckets[0],p.presentBuckets[1],p.presentBuckets[2],p.presentBuckets[3],p.presentBuckets[4],p.presentMaxMs,p.glassBuckets[0],p.glassBuckets[1],p.glassBuckets[2],p.glassBuckets[3],p.glassBuckets[4],p.glassMaxMs,p.glassSamples,p.glassMissed,
        p.acquireMaxMs,p.submitMaxMs,(unsigned long long)p.pipelineBuilds,p.pipelineBuildMs,p.pipelineBuildMaxMs,(unsigned long long)p.pipelineWaits,p.pipelineWaitMs,p.pipelineWaitMaxMs,(unsigned long long)p.skippedDraws];
    if(pacing)[line appendFormat:@" io_reads=%llu io_mb=%.1f io_ms=%.1f io_emu_ms=%.1f io_max=%.1f",(unsigned long long)p.ioReads,p.ioBytes/1048576.0,p.ioReadMs,p.ioEmuReadMs,p.ioMaxMs];
    else [line appendString:@" present=unavailable"];
    const double rate=NW3DSSampleRate()?:32728;
    [line appendFormat:@" underruns=%u overruns=%u audio_fill_ms=%.0f drc=%.4f thermal=%ld low_power=%d",_audio->underruns.exchange(0,std::memory_order_relaxed),_audio->overruns.exchange(0,std::memory_order_relaxed),
        _audio->fillFrames.load(std::memory_order_relaxed)*1000.0/rate,_audio->lastRatio.load(std::memory_order_relaxed),(long)NSProcessInfo.processInfo.thermalState,NSProcessInfo.processInfo.lowPowerModeEnabled];
    if(!_prepareLogged){
        _prepareLogged=YES;NW3DSPrepareProgress prep{};const auto readPrep=readPrepareFunction();
        if(readPrep && readPrep(&prep))[line appendFormat:@" prepared=%u/%u prepare_ms=%.0f",prep.prepared,prep.total,prep.lastPrepareMs];
        NSString *async=@"disabled";
        NSString *prepare=@"enabled";
        [line appendFormat:@" async_shaders=%@ prepare_shaders=%@ resolution=%u",async,prepare,NW3DSResolutionScale()];
    }
    [line appendString:@"\n"];appendPerfLine(line);
    _perfLogTime=now;_perfLogFrames=vi;_catchUps=_coalescedFires=_runOver25=_runOver50=_ticksLogged=0;_runMaxMs=0;
    [self flushShaderCacheIfNeeded:now];
}
- (void)flushShaderCacheIfNeeded:(double)now {
    if(!_cacheFlushTime)_cacheFlushTime=now;
    if(!_buildsSinceFlush || now-_cacheFlushTime<30 || !_open || _pauses.count || _stopped.load(std::memory_order_acquire))return;
    _cacheFlushTime=now;_buildsSinceFlush=0;
    NW3DSPause(true);NW3DSFlushShaderCache();NW3DSPause(false);
    [self applyInput];
}
- (void)emitMetrics:(NSString *)event now:(double)now resetWindow:(BOOL)reset {
    NW3DSMetrics native{};const BOOL available=NW3DSReadMetrics(&native);
    NW3DSInstructionDiagnostics instructions{};const BOOL diagnosticsAvailable=NW3DSReadInstructionDiagnostics(&instructions);
    uint32_t pc=0,r0=0;NW3DSReadCPU(&pc,&r0);
    const double processCPU=cpuTime(),elapsed=reset ? 0:now-_sampleWall;
    task_vm_info_data_t memory{};mach_msg_type_number_t count=TASK_VM_INFO_COUNT;
    const bool memoryValid=task_info(mach_task_self(),TASK_VM_INFO,reinterpret_cast<task_info_t>(&memory),&count)==KERN_SUCCESS;
    auto finite=[](double value){return std::isfinite(value) ? value:0.;};
    NSDictionary *metrics=@{@"internalResolutionScale":@(NW3DSResolutionScale()),@"instructionDiagnosticsAvailable":@(diagnosticsAvailable),@"unsupportedInstructions":@(instructions.unsupported_instructions),@"lastUnsupportedPC":@(instructions.last_pc),@"lastUnsupportedRaw":@(instructions.last_raw_or_prefix),@"lastUnsupportedCore":@(instructions.last_core),@"lastUnsupportedThumb":@(instructions.last_thumb),@"benchmarkCPUValid":@(diagnosticsAvailable && instructions.unsupported_instructions==0),@"gameFPS":@(available?finite(native.game_fps):0),@"systemFPS":@(available?finite(native.system_fps):0),@"speed":@(available?finite(native.emulation_speed):0),@"gspGameFrames":@(native.game_frames),@"actualVI":@(self.presentedFrames),@"presentedFrames":@(self.presentedFrames),@"hostUptime":@(now),@"cpuTotalSeconds":@(processCPU),@"cpuPercent":@(elapsed>0?(processCPU-_sampleCPU)/elapsed*100:0),@"residentBytes":@(memoryValid?memory.resident_size:0),@"physicalFootprintBytes":@(memoryValid?memory.phys_footprint:0),@"thermalState":@(NSProcessInfo.processInfo.thermalState),@"lowPowerMode":@(NSProcessInfo.processInfo.lowPowerModeEnabled),@"cpuBackend":[NSString stringWithUTF8String:NW3DSCPUBackend()],@"renderer":_usingMetal?@"Vulkan / Metal":@"Software",@"pc":@(pc),@"sampleWallSeconds":@(elapsed),@"benchmarkEvent":event,@"benchmarkIncluded":@(_benchmarkEndVI ? _benchmarkWindowStarted && !reset:YES)};
    NSMutableDictionary *row=[metrics mutableCopy];[row addEntriesFromDictionary:self.storageDiagnostics];
    _sampleWall=now;_sampleCPU=processCPU;
    dispatch_async(dispatch_get_main_queue(),^{if(!self->_stopped.load() && self.metricsHandler)self.metricsHandler(row);});
    if(instructions.unsupported_instructions>0 && !_instructionFailureReported){
        _instructionFailureReported=YES;
        NSString *message=[NSString stringWithFormat:@"L'interprete ha incontrato %llu istruzioni non supportate (ultima a 0x%08x). Questa esecuzione non è una misurazione valida di compatibilità o velocità.",(unsigned long long)instructions.unsupported_instructions,instructions.last_pc];
        dispatch_async(dispatch_get_main_queue(),^{if(!self->_stopped.load() && self.failureHandler)self.failureHandler(message);});
    }
}
- (void)receivePixels:(const uint32_t *)pixels width:(unsigned)width height:(unsigned)height pitch:(size_t)pitch {
    if(_stopped.load(std::memory_order_acquire))return;
    @synchronized(self){++_frames;}
    UIImage *frame=pixels ? image(pixels,width,height,pitch):nil;
    [_frameLock lock];if(frame)_latestImage=frame;BOOL pending=_deliveryPending;_deliveryPending=YES;[_frameLock unlock];
    if(!pending)dispatch_async(dispatch_get_main_queue(),^{
        [self->_frameLock lock];UIImage *latest=self->_latestImage;self->_deliveryPending=NO;[self->_frameLock unlock];
        if(!self->_stopped && self.frameHandler)self.frameHandler(latest);
    });
}
- (void)receiveAudio:(const int16_t *)samples count:(size_t)frames {if(samples && frames)_audio->push(samples,frames);}
- (void)setPaused:(BOOL)paused reason:(NSString *)reason {
    if(paused)_audio->audible.store(false,std::memory_order_release);
    [self onEmulation:^{
        if(self->_stopped.load(std::memory_order_acquire))return;
        const BOOL wasPaused=self->_pauses.count>0;
        if(paused && [reason isEqualToString:@"benchmark-complete"]){self->_benchmarkAutoA=NO;self->_benchmarkAMask=0;self->_inputPlanEnabled=NO;}
        if(paused)[self->_pauses addObject:reason];else[self->_pauses removeObject:reason];
        const BOOL isPaused=self->_pauses.count>0;
        if(self->_open)NW3DSPause(isPaused);
        if(isPaused!=wasPaused){
            if(self->_timer)dispatch_source_set_timer(self->_timer,isPaused ? DISPATCH_TIME_FOREVER:dispatch_time(DISPATCH_TIME_NOW,0),isPaused ? DISPATCH_TIME_FOREVER:NSEC_PER_SEC/60,NSEC_PER_MSEC);
            else if(self->_laneTimer)self->_lane->pauseTimer(isPaused);
            dispatch_async(dispatch_get_main_queue(),^{[self setResting:isPaused];});
        }
        if(paused){[self->_inputs removeAllObjects];self->_touch=NO;[self applyInput];}
        else if(!isPaused){
            if(self->_inputPlanEnabled){self->_inputs[@"benchmark-plan"]=self->_inputPlanIndex ? self->_inputPlan[self->_inputPlanIndex-1].packed:@[@0,@0,@0,@0,@0];[self applyInput];}
            if(self->_benchmarkAutoA)self->_benchmarkAMask=65535;
        }
        if(self->_open && wasPaused && !isPaused){
            self->_previousTraceStart=0;
            NW3DSMetrics discarded{};NW3DSReadMetrics(&discarded);
            self->_sampleWall=NSProcessInfo.processInfo.systemUptime;self->_sampleCPU=cpuTime();
        }
    }];
}
- (void)setInputMask:(uint16_t)mask circleX:(float)x circleY:(float)y cstickX:(float)cx cstickY:(float)cy source:(NSString *)source {
    [self onEmulation:^{self->_inputs[source]=@[@(mask),@(axis(x)),@(axis(y)),@(axis(cx)),@(axis(cy))];[self applyInput];}];
}
- (void)setTouchX:(double)x y:(double)y down:(BOOL)down {
    [self onEmulation:^{self->_touch=down;self->_touchX=axis(std::clamp(x,0.,1.)*2-1);self->_touchY=axis(std::clamp(y,0.,1.)*2-1);[self applyInput];}];
}
- (void)applyInput {
    if(!_open)return;uint16_t mask=0;std::array<int16_t,4> axes{};
    if(!_pauses.count)for(NSArray<NSNumber*> *entry in _inputs.allValues){mask|=entry[0].unsignedShortValue;for(int i=0;i<4;++i)if(abs(entry[i+1].intValue)>abs(axes[i]))axes[i]=entry[i+1].shortValue;}
    NW3DSInput(mask,axes[0],axes[1],axes[2],axes[3],_touch && !_pauses.count,_touchX,_touchY);
}
- (void)releaseInputs {[self onEmulation:^{[self->_inputs removeAllObjects];self->_touch=NO;[self applyInput];}];}
- (void)setBenchmarkStartVI:(uint64_t)start endVI:(uint64_t)end {
    [self onEmulation:^{self->_benchmarkStartVI=start;self->_benchmarkEndVI=end>start?end:0;self->_benchmarkWindowStarted=NO;self->_benchmarkWindowComplete=NO;}];
}
- (void)setBenchmarkAutoA:(BOOL)enabled {
    [self onEmulation:^{self->_benchmarkAutoA=enabled;self->_benchmarkAMask=0;if(!enabled){[self->_inputs removeObjectForKey:@"benchmark-auto-a"];[self applyInput];}}];
}
- (NSString *)configureBenchmarkInputPlan:(NSArray<NSDictionary<NSString*,NSNumber*>*> *)events stopAtVI:(uint64_t)stop {
    @synchronized(self){if(_started)return @"Configura il piano di input prima di avviare il gioco.";}
    if(!events.count || events.count>1024 || stop>1000000)return @"Il piano di input supera i limiti consentiti.";
    std::vector<PlannedInput> parsed;parsed.reserve(events.count);
    for(NSDictionary<NSString*,NSNumber*> *row in events){
        if(![row isKindOfClass:NSDictionary.class])return @"Evento di input non valido.";
        for(NSString *key in @[@"vi",@"mask",@"circleX",@"circleY",@"cstickX",@"cstickY"]){
            id value=row[key];if(![value isKindOfClass:NSNumber.class] || CFGetTypeID((__bridge CFTypeRef)value)==CFBooleanGetTypeID())return @"I valori del piano devono essere numerici.";
        }
        const double vi=row[@"vi"].doubleValue,mask=row[@"mask"].doubleValue;
        if(!std::isfinite(vi) || vi<0 || vi>1000000 || std::floor(vi)!=vi || !std::isfinite(mask) || mask<0 || mask>65535 || std::floor(mask)!=mask)return @"VI o maschera non validi nel piano di input.";
        if(!parsed.empty() && vi<=parsed.back().vi)return @"Gli eventi devono avere VI unici e crescenti.";
        PlannedInput event{};event.vi=uint64_t(vi);event.mask=uint16_t(mask);
        const NSArray *axisKeys=@[@"circleX",@"circleY",@"cstickX",@"cstickY"];
        for(unsigned axis=0;axis<4;++axis){
            const double value=row[axisKeys[axis]].doubleValue;
            if(!std::isfinite(value) || value< -1 || value>1)return @"Gli assi del piano devono essere compresi fra -1 e 1.";
            event.axes[axis]=int16_t(std::lround(value*32767.));
        }
        event.packed=@[@(event.mask),@(event.axes[0]),@(event.axes[1]),@(event.axes[2]),@(event.axes[3])];
        parsed.push_back(event);
    }
    if(stop && parsed.back().vi>stop)return @"Un evento supera il VI finale dichiarato dal piano.";
    [self onEmulation:^{self->_inputPlan=parsed;self->_inputPlanIndex=0;self->_inputPlanStop=stop;self->_inputPlanEnabled=YES;self->_benchmarkAutoA=NO;self->_benchmarkAMask=0;[self->_inputs removeObjectForKey:@"benchmark-auto-a"];self->_inputs[@"benchmark-plan"]=@[@0,@0,@0,@0,@0];}];
    return nil;
}
- (void)setSideBySide:(BOOL)sideBySide {[self setSideBySide:sideBySide swapped:NO];}
- (void)setSideBySide:(BOOL)sideBySide swapped:(BOOL)swapped {[self setSideBySide:sideBySide swapped:swapped largeScreen:20];}
- (void)setSideBySide:(BOOL)sideBySide swapped:(BOOL)swapped largeScreen:(unsigned)twentieths {
    using SwapFunction=void(*)(bool);
    using LargeFunction=void(*)(unsigned);
    static const auto swap=reinterpret_cast<SwapFunction>(dlsym(RTLD_DEFAULT,"NW3DSSetLayoutSwap"));
    static const auto large=reinterpret_cast<LargeFunction>(dlsym(RTLD_DEFAULT,"NW3DSSetLargeScreen"));
    [self onEmulation:^{
        if(!self->_open)return;
        if(swap)swap(sideBySide && swapped);
        if(large)large(sideBySide ? twentieths:20);
        NW3DSSetLayout(sideBySide);
    }];
}
+ (BOOL)layoutSwapAvailable{return dlsym(RTLD_DEFAULT,"NW3DSSetLayoutSwap")!=nullptr;}
+ (BOOL)largeScreenAvailable{return dlsym(RTLD_DEFAULT,"NW3DSSetLargeScreen")!=nullptr;}
+ (unsigned)largeScreenMaximum{
    using MaximumFunction=unsigned(*)();
    static const auto maximum=reinterpret_cast<MaximumFunction>(dlsym(RTLD_DEFAULT,"NW3DSLargeScreenMaximum"));
    return maximum ? std::clamp(maximum(),40u,80u):40;
}
- (void)readTouch:(void(^)(BOOL pressed,unsigned x,unsigned y))done {
    using ReadFunction=bool(*)(unsigned*,unsigned*);
    static const auto read=reinterpret_cast<ReadFunction>(dlsym(RTLD_DEFAULT,"NW3DSReadTouch"));
    [self onEmulation:^{
        unsigned x=0,y=0;const BOOL pressed=self->_open && read && read(&x,&y);
        dispatch_async(dispatch_get_main_queue(),^{done(pressed,x,y);});
    }];
}
- (void)updateResolutionScale:(unsigned)scale {[self onEmulation:^{if(self->_open && !self->_stopped.load())NW3DSSetResolutionScale(scale);}];}
- (void)resizeMetalWidth:(unsigned)width height:(unsigned)height {[self onEmulation:^{if(self->_open && self->_usingMetal)NW3DSResizeMetalLayer(width,height);}];}
- (NSDictionary *)checkpointOnQueue {
    const uint64_t started=mach_absolute_time();const bool succeeded=_open && _pauses.count && NW3DSFlushShaderCache();
    return @{@"succeeded":@(succeeded),@"durationNs":@(nanoseconds(mach_absolute_time()-started)),@"paused":@(_pauses.count>0),@"shaderDirectory":self.storageDiagnostics[@"actualCoreShaderCacheDirectory"]?:@""};
}
- (void)checkpointShaderCache:(void (^)(NSDictionary<NSString *,id> *))completion {
    [self onEmulation:^{NSDictionary *result=[self checkpointOnQueue];dispatch_async(dispatch_get_main_queue(),^{completion(result);});}];
}
- (void)finishBenchmarkArtifacts:(void (^)(NSDictionary<NSString *,id> *))completion {
    [self onEmulation:^{
        if(self->_finishedArtifacts){NSDictionary *cached=self->_finishedArtifacts;dispatch_async(dispatch_get_main_queue(),^{completion(cached);});return;}
        NSMutableDictionary *result=[NSMutableDictionary dictionary];
        if(!self->_pauses.count){result[@"frameTraceError"]=@"Trace export requires a paused session";}
        else if(self->_traceEnabled){
            NSURL *reports=[NSURL fileURLWithPath:NWStorageDiagnostics() isDirectory:YES];
            const char *name="NW3DS-FrameTrace.csv";NSURL *file=[reports URLByAppendingPathComponent:@(name)];
            std::ofstream output(file.fileSystemRepresentation,std::ios::trunc);output<<std::setprecision(10);
            output<<"vi,viBefore,tickNs,intervalNs,runNs,timerFires,gpuFrameSerial,gspGameFrames,fenceWaitMs,acquireMs,queueLockWaitMs,queueSubmitMs,queuePresentMs,resizeMs,swapchainGeneration,presentStatus\n";
            for(size_t i=0;i<self->_traceRows;++i){const auto &r=self->_trace[i];const auto &g=r.gpu;output<<r.viAfter<<','<<r.viBefore<<','<<r.startNs<<','<<r.gapNs<<','<<r.runNs<<','<<r.coalesced<<','<<g.frameSerial<<','<<g.gameFrames<<','<<g.fenceWaitMs<<','<<g.acquireMs<<','<<g.queueLockWaitMs<<','<<g.queueSubmitMs<<','<<g.queuePresentMs<<','<<g.resizeMs<<','<<g.swapchainGeneration<<','<<g.presentStatus<<'\n';}
            output.flush();const bool okay=output.good();output.close();
            if(okay){result[@"frameTraceFile"]=@(name);result[@"frameTraceRows"]=@(self->_traceRows);result[@"frameTraceTruncated"]=@(self->_traceTruncated);result[@"frameTraceCapacity"]=@(self->_trace.size());}
            else result[@"frameTraceError"]=@"Unable to write bounded frame trace";
        }
        self->_traceEnabled=NO;NW3DSSetGPUTimingEnabled(false);
        result[@"shaderCacheCheckpoint"]=[self checkpointOnQueue];self->_finishedArtifacts=[result copy];
        dispatch_async(dispatch_get_main_queue(),^{completion(result);});
    }];
}
+ (BOOL)saveStatesAvailable{return saveStateFunction() && loadStateFunction() && inspectStateFunction();}
- (UIImage *)copyFrameOnQueue {
    unsigned width=0,height=0;
    if(!_open || !NW3DSCopyFrameRGBA(nullptr,0,&width,&height) || !width || !height || uint64_t(width)*height>4096ull*4096)return nil;
    std::vector<uint32_t> bytes(size_t(width)*height);
    return NW3DSCopyFrameRGBA(bytes.data(),bytes.size(),&width,&height) ? image(bytes.data(),width,height,width*4,true):nil;
}
- (void)inspectStatesAtURLs:(NSArray<NSURL *> *)urls completion:(void (^)(NSArray<NSNumber *> *))completion {
    const auto inspect=inspectStateFunction();
    NSArray<NSURL*> *list=[urls copy];
    void (^answer)(BOOL)=^(BOOL engine){
        NSMutableArray<NSNumber*> *statuses=[NSMutableArray arrayWithCapacity:list.count];
        for(NSURL *url in list){
            if(![NSFileManager.defaultManager fileExistsAtPath:url.path])[statuses addObject:@(NW3DS_STATE_MISSING)];
            else [statuses addObject:@(engine && inspect ? inspect(url.fileSystemRepresentation,0,nullptr):-2)];
        }
        dispatch_async(dispatch_get_main_queue(),^{completion(statuses);});
    };
    if(!inspect || !_stateReady.load(std::memory_order_acquire)){answer(NO);return;}
    [self onEmulation:^{answer(self->_open && !self->_stopped.load(std::memory_order_acquire));}];
}
- (void)saveStateToURL:(NSURL *)url previewURL:(NSURL *)preview completion:(void (^)(NSInteger))completion {
    const auto save=saveStateFunction();
    if(!save || !_stateReady.load(std::memory_order_acquire) || _stopped.load(std::memory_order_acquire)){
        const NSInteger status=save ? -2:-1;dispatch_async(dispatch_get_main_queue(),^{completion(status);});return;
    }
    [self onEmulation:^{
        NSInteger status=-1;
        if(self->_open && !self->_stopped.load(std::memory_order_acquire)){
            [NSFileManager.defaultManager createDirectoryAtURL:url.URLByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
            UIImage *picture=preview ? [self copyFrameOnQueue]:nil;
            const uint64_t started=mach_absolute_time();
            status=save(url.fileSystemRepresentation) ? 0:-1;
            appendPerfLine([NSString stringWithFormat:@"%.0f state-save ok=%d ms=%.0f error=%s\n",NSDate.date.timeIntervalSince1970,status==0,nanoseconds(mach_absolute_time()-started)/1e6,status==0 ? "-":NW3DSError()]);
            if(preview){
                NSData *png=nil;
                if(status==0 && picture){
                    const CGSize size=CGSizeMake(200,std::round(200*picture.size.height/std::max<CGFloat>(1,picture.size.width)));
                    UIGraphicsImageRendererFormat *format=[UIGraphicsImageRendererFormat preferredFormat];format.scale=1;format.opaque=YES;
                    png=[[[UIGraphicsImageRenderer alloc] initWithSize:size format:format] PNGDataWithActions:^(UIGraphicsImageRendererContext *){[picture drawInRect:CGRectMake(0,0,size.width,size.height)];}];
                }
                if(png)[png writeToURL:preview atomically:YES];else if(status==0)[NSFileManager.defaultManager removeItemAtURL:preview error:nil];
            }
        }
        dispatch_async(dispatch_get_main_queue(),^{completion(status);});
    }];
}
- (void)loadStateFromURL:(NSURL *)url completion:(void (^)(NSInteger))completion {
    const auto load=loadStateFunction();const auto inspect=inspectStateFunction();
    if(!load || !inspect || !_stateReady.load(std::memory_order_acquire) || _stopped.load(std::memory_order_acquire)){
        const NSInteger status=load ? -2:-1;dispatch_async(dispatch_get_main_queue(),^{completion(status);});return;
    }
    [self onEmulation:^{
        NSInteger status=-1;
        if(self->_open && !self->_stopped.load(std::memory_order_acquire)){
            status=inspect(url.fileSystemRepresentation,0,nullptr);
            if(status==NW3DS_STATE_OK){
                const uint64_t started=mach_absolute_time();
                status=load(url.fileSystemRepresentation) ? 0:-1;
                appendPerfLine([NSString stringWithFormat:@"%.0f state-load ok=%d ms=%.0f error=%s\n",NSDate.date.timeIntervalSince1970,status==0,nanoseconds(mach_absolute_time()-started)/1e6,status==0 ? "-":NW3DSError()]);
                if(status==0)self->_audio->flush.store(true,std::memory_order_release);
            }
        }
        dispatch_async(dispatch_get_main_queue(),^{completion(status);});
    }];
}
- (void)captureForStudy:(void (^)(UIImage *,NSError *))completion {
    _audio->audible.store(false,std::memory_order_release);
    [self onEmulation:^{
        [self->_pauses addObject:@"study"];if(self->_open)NW3DSPause(true);
        UIImage *snapshot=nil;unsigned width=0,height=0;
        if(self->_open && NW3DSCopyFrameRGBA(nullptr,0,&width,&height) && width && height && uint64_t(width)*height<=4096ull*4096){
            std::vector<uint32_t> bytes(size_t(width)*height);
            if(NW3DSCopyFrameRGBA(bytes.data(),bytes.size(),&width,&height))snapshot=image(bytes.data(),width,height,width*4,true);
        }
        if(!snapshot){[self->_frameLock lock];snapshot=self->_latestImage;[self->_frameLock unlock];}
        NSError *error=snapshot ? nil:failure(@"Il core non ha ancora prodotto un'immagine da studiare.");
        dispatch_async(dispatch_get_main_queue(),^{completion(snapshot,error);});
    }];
}
- (void)closeCore {
    if(_timer){dispatch_source_cancel(_timer);_timer=nil;}
    if(_laneTimer){_lane->cancelTimer();_laneTimer=NO;}
    if(_displayPaced){_displayPaced=NO;dispatch_async(dispatch_get_main_queue(),^{[self stopDisplayLink];});}
    if(_open){NW3DSClose();_open=NO;}
    if(_owned){NW3DSAttachMetalLayer(nullptr);_metalLayer=nil;coreOwned.store(false);_owned=NO;}
    commitLayerChanges();
}
- (void)stopWithCompletion:(void (^)(void))completion {
    @synchronized(self){_stopped.store(true,std::memory_order_release);}
    _audio->cancelled.store(true,std::memory_order_release);_audio->audible.store(false,std::memory_order_release);
    dispatch_async(dispatch_get_main_queue(),^{[self stopDisplayLink];[self removeAudioObservers];[self->_audioEngine stop];});
    [self onEmulation:^{
        [self closeCore];
        dispatch_async(dispatch_get_main_queue(),^{[self->_audioEngine stop];self->_audioNode=nil;self->_audioEngine=nil;completion();});
    }];
}

@end
