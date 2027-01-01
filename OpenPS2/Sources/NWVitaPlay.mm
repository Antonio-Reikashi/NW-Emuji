// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWVitaPlay.h"
#import "NWVitaMetalView.h"
#import "NWOfficialApple.h"
#import "NWOfficialTouchSurface.h"
#include "NWOfficialVitaInternal.h"
#include "NWOfficialGraphics.h"
#include <algorithm>
#include <cmath>
#include <dlfcn.h>

namespace nwvita { bool request_capture(const renderer::FrameHost *, NWOfficialCaptureCallback, void *context); }

#import "NWStorageLayout.h"
#import "NWTurbo.h"

#include <mach/mach.h>
#include <unordered_map>
#include <vector>
#include <cstdio>

namespace {
struct NWVitaPerfLog {
    double lastWall = 0;
    uint64_t lastFrames = 0, lastPresents = 0;
    std::unordered_map<uint64_t, double> lastCPU;
    NWOfficialFrameTimes lastTimes{};
    bool haveTimes = false;
    FILE *file = nullptr;

    static double Seconds(time_value_t t) { return double(t.seconds) + double(t.microseconds) * 1e-6; }

    void open() {
        if (file) return;
        NSString *dir = NWStorageLogs();
        NSString *path = [dir stringByAppendingPathComponent:@"vita-perf.txt"];
        NSDictionary *attributes = [NSFileManager.defaultManager attributesOfItemAtPath:path error:nil];
        const bool reset = attributes && [attributes fileSize] > 2 * 1024 * 1024;
        file = std::fopen(path.fileSystemRepresentation, reset ? "w" : "a");
    }

    void reset() { lastWall = 0; lastCPU.clear(); haveTimes = false; }

    void printFrameTimes(NWOfficialVita *host) {
        using FrameTimes = NWOfficialResult (*)(NWOfficialVita *, NWOfficialFrameTimes *);
        static const auto read = reinterpret_cast<FrameTimes>(dlsym(RTLD_DEFAULT, "NWOfficialVitaGetFrameTimes"));
        NWOfficialFrameTimes t{}; t.struct_size = sizeof(t);
        if (!read || read(host, &t) != NW_OFFICIAL_OK) { haveTimes = false; return; }
        const NWOfficialFrameTimes p = lastTimes;
        lastTimes = t;
        const bool had = haveTimes;
        haveTimes = true;
        if (!had || t.frames <= p.frames || !file) return;
        const double f = double(t.frames - p.frames);
        const auto ms = [f](uint64_t now, uint64_t before) { return now >= before ? double(now - before) / 1000.0 / f : 0.0; };
        const auto per = [f](uint64_t now, uint64_t before) { return now >= before ? double(now - before) / f : 0.0; };
        const uint64_t buffers = t.command_buffers >= p.command_buffers ? t.command_buffers - p.command_buffers : 0;
        std::fprintf(file, " gpu_cb_ms=%.2f gpu_cbs=%.1f wait_slot_ms=%.2f wait_slot_max_ms=%.1f wait_sync_ms=%.2f wait_syncs=%llu wait_guest_ms=%.2f wait_drawable_ms=%.2f scenes=%.1f passes=%.1f splits=%.1f",
            buffers ? double(t.command_buffer_us - p.command_buffer_us) / 1000.0 / double(buffers) : 0.0, per(t.command_buffers, p.command_buffers),
            ms(t.frame_slot_wait_us, p.frame_slot_wait_us), double(t.frame_slot_wait_max_us) / 1000.0,
            ms(t.gpu_sync_wait_us, p.gpu_sync_wait_us), (unsigned long long)(t.gpu_sync_waits - p.gpu_sync_waits),
            ms(t.guest_gpu_wait_us, p.guest_gpu_wait_us), ms(t.drawable_wait_us, p.drawable_wait_us),
            per(t.scenes, p.scenes), per(t.render_passes, p.render_passes), per(t.pass_splits, p.pass_splits));
    }

    void sample(NWOfficialVita *host, NSString *title) {
        const double now = CACurrentMediaTime();
        if (lastWall && now - lastWall < 5.0) return;
        NWOfficialRuntimeMetrics m{}; m.struct_size = sizeof(m);
        if (NWOfficialVitaGetRuntimeMetrics(host, &m) != NW_OFFICIAL_OK) return;

        struct Row { double share; char name[64]; };
        std::vector<Row> rows;
        std::unordered_map<uint64_t, double> current;
        double total = 0;
        thread_act_array_t threads = nullptr;
        mach_msg_type_number_t count = 0;
        if (task_threads(mach_task_self(), &threads, &count) == KERN_SUCCESS) {
            for (mach_msg_type_number_t i = 0; i < count; ++i) {
                thread_identifier_info_data_t ident{}; mach_msg_type_number_t n = THREAD_IDENTIFIER_INFO_COUNT;
                thread_extended_info_data_t ext{}; mach_msg_type_number_t e = THREAD_EXTENDED_INFO_COUNT;
                if (thread_info(threads[i], THREAD_IDENTIFIER_INFO, (thread_info_t)&ident, &n) == KERN_SUCCESS &&
                    thread_info(threads[i], THREAD_EXTENDED_INFO, (thread_info_t)&ext, &e) == KERN_SUCCESS) {
                    const double cpu = double(ext.pth_user_time + ext.pth_system_time) * 1e-9;
                    current[ident.thread_id] = cpu;
                    const auto it = lastCPU.find(ident.thread_id);
                    if (lastWall && it != lastCPU.end() && cpu >= it->second) {
                        const double share = (cpu - it->second) / (now - lastWall);
                        total += share;
                        if (share >= 0.03) {
                            Row row{share, {}};
                            std::snprintf(row.name, sizeof(row.name), "%s", ext.pth_name[0] ? ext.pth_name : "?");
                            for (char *c = row.name; *c; ++c) if (*c == ' ' || *c == ',') *c = '_';
                            rows.push_back(row);
                        }
                    }
                }
                mach_port_deallocate(mach_task_self(), threads[i]);
            }
            vm_deallocate(mach_task_self(), (vm_address_t)threads, count * sizeof(thread_act_t));
        }

        if (lastWall) {
            open();
            if (file) {
                const double dt = now - lastWall;
                std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.share > b.share; });
                std::fprintf(file, "[%.1f] @@NW_VITA_PERF@@ title=%s fps=%.2f window_fps=%.2f present_fps=%.2f backend_cores=%.2f thermal=%d low_power=%d paused=%d process_cores=%.2f",
                    now, title.UTF8String ?: "?", m.guest_submission_fps,
                    m.guest_frame_submissions >= lastFrames ? double(m.guest_frame_submissions - lastFrames) / dt : 0.0,
                    m.host_present_fps, m.cpu_backend_cores, int(NSProcessInfo.processInfo.thermalState),
                    NSProcessInfo.processInfo.isLowPowerModeEnabled ? 1 : 0, int(m.paused), total);
                printFrameTimes(host);
                std::fputs(" top=", file);
                for (size_t i = 0; i < rows.size() && i < 8; ++i)
                    std::fprintf(file, "%s%s:%.0f%%", i ? "," : "", rows[i].name, rows[i].share * 100.0);
                std::fputc('\n', file);
                std::fflush(file);
            }
        }
        if (!lastWall) printFrameTimes(host);
        lastWall = now;
        lastFrames = m.guest_frame_submissions;
        lastPresents = m.host_presents;
        lastCPU.swap(current);
    }
};
NWVitaPerfLog g_nwVitaPerf;
}

@interface NWVitaPlayCapture : NSObject
@property(nonatomic, copy) void (^completion)(UIImage *_Nullable);
@end
@implementation NWVitaPlayCapture
@end

static void NWVitaPlayCaptured(void *context, const uint8_t *rgba, uint32_t width, uint32_t height, size_t rowBytes) {
    NWVitaPlayCapture *capture = (__bridge_transfer NWVitaPlayCapture *)context;
    UIImage *image = nil;
    if (rgba && width && height && rowBytes >= size_t(width) * 4) {
        NSData *pixels = [NSData dataWithBytes:rgba length:rowBytes * height];
        CGDataProviderRef provider = CGDataProviderCreateWithCFData((__bridge CFDataRef)pixels);
        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        CGImageRef cg = CGImageCreate(width, height, 8, 32, rowBytes, space,
            CGBitmapInfo(kCGBitmapByteOrderDefault) | CGBitmapInfo(kCGImageAlphaNoneSkipLast), provider, NULL, false, kCGRenderingIntentDefault);
        if (cg) { image = [UIImage imageWithCGImage:cg]; CGImageRelease(cg); }
        CGColorSpaceRelease(space);
        CGDataProviderRelease(provider);
    }
    void (^completion)(UIImage *) = capture.completion;
    if (NSThread.isMainThread) completion(image);
    else dispatch_async(dispatch_get_main_queue(), ^{ completion(image); });
}


@implementation NWVitaPlayHost {
    NWOfficialVita *_host;
    NWVitaMetalView *_view;
    NWOfficialTouchSurface *_touch;
    NWOfficialHostLifecycle *_lifecycle;
    CADisplayLink *_input;
    NWTurbo _turbo;
    double _turboPoll;
    NSTimer *_timer;
    bool _thermalProtection;
    bool _thermalLimited;
    bool _thermalApplied;
    uint32_t _touchButtons;
    CGPoint _left, _right;
    double _analogGain;
    NSString *_title;
    id _sessionObserver;
}

+ (instancetype)shared {
    static NWVitaPlayHost *shared;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ shared = [NWVitaPlayHost new]; });
    return shared;
}
+ (NSNotificationName)sessionEndedNotification { return @"NWVitaPlaySessionEnded"; }

static NSString *const NWVitaAutomaticConfirmKey = @"nw.vita.confirm-by-region";
+ (BOOL)automaticConfirmButton {
    NSNumber *value = [NSUserDefaults.standardUserDefaults objectForKey:NWVitaAutomaticConfirmKey];
    return value ? value.boolValue : YES;
}
+ (void)setAutomaticConfirmButton:(BOOL)automaticConfirmButton {
    [NSUserDefaults.standardUserDefaults setBool:automaticConfirmButton forKey:NWVitaAutomaticConfirmKey];
}
+ (int)regionConfirmButtonForTitle:(NSString *)titleID {
    static NSSet<NSString *> *circle = [NSSet setWithArray:@[@"PCSC", @"PCSG", @"VCJS", @"VLJM", @"VLJS",
                                                             @"PCSD", @"PCSH", @"VCAS", @"VLAS"]];
    return titleID.length >= 4 && [circle containsObject:[titleID substringToIndex:4].uppercaseString] ? 0 : 1;
}

- (void)applyRegionConfirmButton:(NSString *)titleID {
    if (!_host || !NWVitaPlayHost.automaticConfirmButton) return;
    NWOfficialConfigValues values{}; values.struct_size = sizeof(values);
    char message[256]{};
    if (NWOfficialConfigGet(_host, titleID.UTF8String, &values, message, sizeof(message)) != 0 || values.has_game_override) return;
    const double wanted = [NWVitaPlayHost regionConfirmButtonForTitle:titleID];
    if (values.values[NWConfigConfirmButton] != wanted)
        NWOfficialConfigSet(_host, "", NWConfigConfirmButton, wanted, message, sizeof(message));
}

- (NSString *)storageRoot { return NWStorageEngine(@"Vita"); }
- (NSString *)vitaRoot { return [self.storageRoot stringByAppendingPathComponent:@"vita"]; }
- (BOOL)ready { return _host != nullptr; }
- (NWOfficialVita *)handle { return _host; }

static void NWRemoveFormerBundledVitaPatches(NSString *storageRoot) {
    NSString *folder = [storageRoot stringByAppendingPathComponent:@"patch"];
    NSString *listPath = [folder stringByAppendingPathComponent:@"patchlist.xml"];
    NSString *list = [NSString stringWithContentsOfFile:listPath encoding:NSUTF8StringEncoding error:nil];
    if (![list containsString:@"Author=\"NW-Emuji\""]) return;
    NSRegularExpression *entry = [NSRegularExpression regularExpressionWithPattern:@"[ \\t]*<TitleID>\\s*<ID>([^<]*)</ID>\\s*</TitleID>\\s*<Metadata\\b[^>]*>.*?</Metadata>[ \\t]*\\n?"
        options:NSRegularExpressionDotMatchesLineSeparators error:nil];
    NSRegularExpression *name = [NSRegularExpression regularExpressionWithPattern:@"<Metadata\\b[^>]*\\sName=\"([^\"]*)\"" options:0 error:nil];
    NSMutableString *kept = [list mutableCopy];
    NSMutableArray<NSString *> *removedKeys = [NSMutableArray array];
    NSArray<NSTextCheckingResult *> *matches = [entry matchesInString:list options:0 range:NSMakeRange(0, list.length)];
    for (NSTextCheckingResult *match in matches.reverseObjectEnumerator) {
        NSString *block = [list substringWithRange:match.range];
        NSRange metadata = [block rangeOfString:@"<Metadata"];
        NSRange tagEnd = [block rangeOfString:@">" options:0 range:NSMakeRange(metadata.location, block.length - metadata.location)];
        NSString *tag = [block substringWithRange:NSMakeRange(metadata.location, NSMaxRange(tagEnd) - metadata.location)];
        if (![tag containsString:@" Author=\"NW-Emuji\""]) continue;
        NSTextCheckingResult *named = [name firstMatchInString:tag options:0 range:NSMakeRange(0, tag.length)];
        if (named) {
            NSString *title = [[list substringWithRange:[match rangeAtIndex:1]] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
            [removedKeys addObject:[NSString stringWithFormat:@"%@|%@", title, [tag substringWithRange:[named rangeAtIndex:1]]]];
        }
        [kept deleteCharactersInRange:match.range];
    }
    if ([kept isEqualToString:list]) return;
    NSString *configPath = [folder stringByAppendingPathComponent:@"patch_config.xml"];
    NSFileManager *fm = NSFileManager.defaultManager;
    if (![kept containsString:@"<Metadata"]) {
        [fm removeItemAtPath:listPath error:nil];
        [fm removeItemAtPath:configPath error:nil];
        return;
    }
    [kept writeToFile:listPath atomically:YES encoding:NSUTF8StringEncoding error:nil];
    NSString *config = [NSString stringWithContentsOfFile:configPath encoding:NSUTF8StringEncoding error:nil];
    if (!config) return;
    NSMutableArray<NSString *> *lines = [NSMutableArray array];
    for (NSString *line in [config componentsSeparatedByString:@"\n"]) {
        BOOL removed = NO;
        for (NSString *key in removedKeys) {
            NSArray<NSString *> *parts = [key componentsSeparatedByString:@"|"];
            if ([line containsString:[NSString stringWithFormat:@"Key=\"%@|", parts.firstObject]] &&
                [line containsString:[NSString stringWithFormat:@"|%@\"", parts.lastObject]]) { removed = YES; break; }
        }
        if (!removed) [lines addObject:line];
    }
    NSString *cleaned = [lines componentsJoinedByString:@"\n"];
    if (![cleaned isEqualToString:config]) [cleaned writeToFile:configPath atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

static NSString *const NWVitaDefaultUserName = @"Emuji";
static NSString *const NWVitaFormerDefaultUserName = @"Vita3K";
static void NWPrepareVitaUser(NSString *vitaRoot) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *users = [vitaRoot stringByAppendingPathComponent:@"ux0/user"];
    BOOL any = NO;
    for (NSString *entry in [fm contentsOfDirectoryAtPath:users error:nil] ?: @[]) {
        NSString *path = [[users stringByAppendingPathComponent:entry] stringByAppendingPathComponent:@"user.xml"];
        NSString *xml = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
        if (!xml) continue;
        any = YES;
        NSString *former = [NSString stringWithFormat:@" name=\"%@\"", NWVitaFormerDefaultUserName];
        if ([xml containsString:former]) {
            NSString *renamed = [xml stringByReplacingOccurrencesOfString:former
                withString:[NSString stringWithFormat:@" name=\"%@\"", NWVitaDefaultUserName]];
            [renamed writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:nil];
        }
    }
    if (any) return;
    NSString *folder = [users stringByAppendingPathComponent:@"00"];
    [fm createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];
    NSString *xml = [NSString stringWithFormat:@"<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
        "<user id=\"00\" name=\"%@\">\n\t<theme use-background=\"true\">\n\t\t<content-id>default</content-id>\n\t</theme>\n"
        "\t<start-screen type=\"default\">\n\t\t<path />\n\t</start-screen>\n\t<backgrounds />\n</user>\n", NWVitaDefaultUserName];
    [xml writeToFile:[folder stringByAppendingPathComponent:@"user.xml"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

- (BOOL)prepare:(NSString **)error {
    if (_host) return YES;
    NWRemoveFormerBundledVitaPatches(self.storageRoot);
    NWPrepareVitaUser(self.vitaRoot);
    NSAssert(NSThread.isMainThread, @"The Vita engine belongs to the main thread");
    NSString *assets = [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Vita"];
    [NSFileManager.defaultManager createDirectoryAtPath:self.vitaRoot withIntermediateDirectories:YES attributes:nil error:nil];
    NWOfficialCreateInfo info{sizeof(info), NW_OFFICIAL_ABI_VERSION,
        self.storageRoot.fileSystemRepresentation, self.vitaRoot.fileSystemRepresentation, assets.fileSystemRepresentation};
    char message[2048]{};
    NWOfficialVita *created = nullptr;
    const NWOfficialResult result = NWOfficialVitaCreate(&info, &created, message, sizeof(message));
    if (result != NW_OFFICIAL_OK || !created) {
        if (error) *error = @(message).length ? @(message) : @"NWOfficialVitaCreate";
        return NO;
    }
    _host = created;
    _view = [NWVitaMetalView new];
    _view.backgroundColor = UIColor.blackColor;
    nwvita::official::attach_frame_host(_host, [_view frameHost]);
    renderer::FrameHost *frame = [_view frameHost];
    nwvita::official::set_capture_dispatch(_host, [frame](NWOfficialCaptureCallback callback, void *context) {
        return nwvita::request_capture(frame, callback, context);
    });
    _touch = [[NWOfficialTouchSurface alloc] initWithFrame:_view.bounds host:_host];
    _touch.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    _touch.viewportRect = CGRectNull;
    [_view addSubview:_touch];
    _lifecycle = [[NWOfficialHostLifecycle alloc] initWithHost:_host gameView:_view];
    __weak NWVitaPlayHost *weakSelf = self;
    _sessionObserver = [NSNotificationCenter.defaultCenter addObserverForName:NWOfficialSessionEventNotification object:_lifecycle
        queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) {
            NWVitaPlayHost *strong = weakSelf;
            if (!strong || !strong->_host) return;
            if ([note.userInfo[@"type"] intValue] == NW_OFFICIAL_SESSION_RELAUNCH_REQUIRED) {
                [strong releaseInput];
                if (NWOfficialVitaRelaunch(strong->_host) == NW_OFFICIAL_OK) return;
            }
            [strong stop];
            [NSNotificationCenter.defaultCenter postNotificationName:NWVitaPlayHost.sessionEndedNotification object:strong userInfo:note.userInfo];
        }];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(releaseInput)
        name:UIApplicationWillResignActiveNotification object:nil];
    [self reloadPreferences];
    return YES;
}

- (NWOfficialStatus)status {
    NWOfficialStatus status{}; status.struct_size = sizeof(status);
    if (_host) NWOfficialVitaGetStatus(_host, &status);
    return status;
}
- (BOOL)mainFirmware { return self.status.main_firmware != 0; }
- (BOOL)firmwareHLEAvailable {
    using Availability = int (*)();
    static const auto available = reinterpret_cast<Availability>(dlsym(RTLD_DEFAULT, "NWOfficialVitaFirmwareHLEAvailable"));
    return available && available() != 0;
}
- (BOOL)fontFirmware { return self.status.font_firmware != 0; }
- (BOOL)cpuAvailable { return self.status.cpu_execution_available != 0; }
- (BOOL)running { return self.status.running != 0; }
- (BOOL)paused { return self.status.paused != 0; }
- (BOOL)importing { return _host && NWOfficialVitaIsImporting(_host) > 0; }
- (NSString *)runningTitleID { return self.running ? _title : nil; }
- (UIView *)gameView { return _view; }

typedef NWOfficialResult (*NWVitaStateCall)(NWOfficialVita *, const char *);
static NWVitaStateCall NWVitaStateFunction(const char *name) { return reinterpret_cast<NWVitaStateCall>(dlsym(RTLD_DEFAULT, name)); }

- (NSString *)stateRevision {
    typedef const char *(*Revision)(void);
    const auto revision = reinterpret_cast<Revision>(dlsym(RTLD_DEFAULT, "NWOfficialVitaStateRevision"));
    if (!revision || !NWVitaStateFunction("NWOfficialVitaSaveState") || !NWVitaStateFunction("NWOfficialVitaLoadState")) return nil;
    const char *text = revision();
    return text && *text ? @(text) : nil;
}

- (BOOL)runState:(const char *)name path:(NSString *)path incompatible:(BOOL *)incompatible error:(NSString **)error {
    if (incompatible) *incompatible = NO;
    const NWVitaStateCall call = NWVitaStateFunction(name);
    if (!_host || !call) { _lastStateResult = NW_OFFICIAL_UNSUPPORTED; if (error) *error = @"PS Vita states are not available in this engine"; return NO; }
    const NWOfficialResult result = call(_host, path.fileSystemRepresentation);
    _lastStateResult = NSInteger(result);
    if (result == NW_OFFICIAL_OK) return YES;
    if (incompatible) *incompatible = result == NW_OFFICIAL_UNSUPPORTED;
    if (error) *error = [self lastError] ?: @"PS Vita state failed";
    return NO;
}
- (BOOL)saveState:(NSString *)path error:(NSString **)error {
    return [self runState:"NWOfficialVitaSaveState" path:path incompatible:nil error:error];
}
- (BOOL)loadState:(NSString *)path incompatible:(BOOL *)incompatible error:(NSString **)error {
    return [self runState:"NWOfficialVitaLoadState" path:path incompatible:incompatible error:error];
}

- (NSString *)lastError {
    char message[2048]{};
    if (_host) NWOfficialVitaCopyLastError(_host, message, sizeof(message));
    return @(message).length ? @(message) : nil;
}

- (void)reloadPreferences {
    _analogGain = 1;
    _thermalProtection = true;
    if (!_host) return;
    NWOfficialConfigValues values{}; values.struct_size = sizeof(values);
    char message[256]{};
    if (NWOfficialConfigGet(_host, _title.UTF8String ?: "", &values, message, sizeof(message)) == 0) {
        const double gain = values.values[NWConfigAnalogMultiplier];
        _analogGain = std::isfinite(gain) && gain > 0 ? gain : 1;
        _touch.touchMode = NSInteger(values.values[NWConfigTouchMode]);
        _thermalProtection = values.values[NWConfigThermalProtection] != 0;
    }
}

- (BOOL)startTitle:(NSString *)titleID error:(NSString **)error {
    if (![self prepare:error]) return NO;
    if (self.running) { if (error) *error = @"running"; return NO; }
    _title = [titleID copy];
    [self applyRegionConfirmButton:titleID];
    [self reloadPreferences];
    using SetResolution = void (*)(float);
    static const auto setResolution = reinterpret_cast<SetResolution>(dlsym(RTLD_DEFAULT, "NWOfficialVitaSetSessionResolution"));
    if (setResolution) setResolution(float(self.sessionResolution));
    const NWOfficialResult result = NWOfficialVitaStart(_host, titleID.UTF8String);
    if (result != NW_OFFICIAL_OK) {
        if (error) *error = [self lastError] ?: [NSString stringWithFormat:@"NWOfficialVitaStart %d", int(result)];
        if (int(result) == 7 && error) *error = NSLocalizedString(@"Questa versione accetta soltanto software non cifrato.", nil);
        _title = nil;
        return NO;
    }
    [_lifecycle synchronizeSession];
    [self releaseInput];
    if (!_input) {
        _input = [CADisplayLink displayLinkWithTarget:self selector:@selector(pollInput:)];
        _input.preferredFrameRateRange = CAFrameRateRangeMake(30, 60, 60);
        [_input addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    }
    _input.paused = NO;
    [_timer invalidate];
    __weak NWVitaPlayHost *weakSelf = self;
    _timer = [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *) { [weakSelf tick]; }];
    return YES;
}

- (void)tick {
    if (!_host) return;
    [_lifecycle synchronizeSession];
    const bool limited = NSProcessInfo.processInfo.thermalState >= NSProcessInfoThermalStateSerious;
    if (limited != _thermalLimited || _thermalProtection != _thermalApplied) {
        _thermalLimited = limited; _thermalApplied = _thermalProtection;
        nwvita::graphics::set_thermal_limit(limited && _thermalProtection, _thermalProtection);
    }
    const NWOfficialStatus status = self.status;
    _input.paused = !status.running || status.paused || UIApplication.sharedApplication.applicationState != UIApplicationStateActive;
    if (status.running && !status.paused) g_nwVitaPerf.sample(_host, _title);
    else g_nwVitaPerf.reset();
}

- (void)stop {
    if (!_host) return;
    [self releaseInput];
    _input.paused = YES;
    [_timer invalidate]; _timer = nil;
    NWOfficialVitaStop(_host);
    [_lifecycle synchronizeSession];
    _title = nil;
}

typedef NWOfficialResult (*NWVitaSpeedCall)(NWOfficialVita *, uint32_t);
static NWVitaSpeedCall NWVitaSetSpeed(void) {
    static const auto call = reinterpret_cast<NWVitaSpeedCall>(dlsym(RTLD_DEFAULT, "NWOfficialVitaSetSpeed"));
    return call;
}

+ (BOOL)canSetSpeed { return NWVitaSetSpeed() != nullptr; }
- (void)setSpeed:(NSInteger)times {
    if (_host && NWVitaSetSpeed()) NWVitaSetSpeed()(_host, uint32_t(MIN(MAX(times, 1), 10)));
}

- (void)setPaused:(BOOL)paused reason:(NWVitaPlayPause)reason {
    if (!_host) return;
    [self releaseInput];
    NWOfficialVitaSetPause(_host, reason == NWVitaPlayPauseUser ? NW_OFFICIAL_PAUSE_USER : NW_OFFICIAL_PAUSE_MENU, paused);
    if (!paused) [_lifecycle reconcileForPlayerResume];
    [self tick];
}

- (void)setTouchButtons:(uint32_t)buttons left:(CGPoint)left right:(CGPoint)right {
    _touchButtons = buttons; _left = left; _right = right;
}
- (void)releaseInput {
    _touchButtons = 0; _left = _right = CGPointZero;
    [_touch cancelAllTouches];
}

- (void)repeatTurboButtons:(NWOfficialInput &)input {
    constexpr uint32_t faces = 0xF000, l = 0x100, r = 0x200;
    const double now = CACurrentMediaTime(), due = NWTurboNext(&_turbo);
    const double rate = due > 0 && now >= due ? [self metrics][@"fps"].doubleValue : 0;
    const uint32_t turned = input.buttons ^ uint32_t(NWTurboFilter(&_turbo, input.buttons, faces | l | r, now, rate, 0));
    input.buttons ^= turned;
    input.buttons_extended ^= (turned & faces) | (turned & l ? 0x400u : 0) | (turned & r ? 0x800u : 0);
    const double next = NWTurboNext(&_turbo);
    if (next <= 0 || next == _turboPoll || next - now > 0.1) return;
    _turboPoll = next;
    __weak NWVitaPlayHost *weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, int64_t(std::max(0., next - now) * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        NWVitaPlayHost *host = weakSelf;
        if (host && !host->_input.paused) [host pollInput:nil];
    });
}

- (void)pollInput:(CADisplayLink *)link {
    if (!_host || UIApplication.sharedApplication.applicationState != UIApplicationStateActive) return;
    NWOfficialInput input = NWOfficialReadControllerInput();
    [self repeatTurboButtons:input];
    const double gain = _analogGain;
    const auto squareGate = [gain](float &x, float &y) {
        const double length = std::hypot(double(x), double(y)) * gain;
        const double longest = std::max(std::fabs(double(x)), std::fabs(double(y)));
        if (length < 0.06 || longest <= 0) { x = y = 0; return; }
        const double scale = std::min(1., (length - 0.06) / 0.86) / longest;
        x = float(std::clamp(x * scale, -1., 1.)); y = float(std::clamp(y * scale, -1., 1.));
    };
    squareGate(input.left_x, input.left_y);
    squareGate(input.right_x, input.right_y);
    const uint32_t buttons = _touchButtons;
    input.buttons |= buttons;
    if (_left.x || _left.y) { input.left_x = std::clamp(_left.x * gain, -1., 1.); input.left_y = std::clamp(_left.y * gain, -1., 1.); }
    if (_right.x || _right.y) { input.right_x = std::clamp(_right.x * gain, -1., 1.); input.right_y = std::clamp(_right.y * gain, -1., 1.); }
    input.buttons_extended |= buttons & ~(0x100u | 0x200u);
    if (buttons & 0x100u) input.buttons_extended |= 0x400u;
    if (buttons & 0x200u) input.buttons_extended |= 0x800u;
    NWOfficialVitaSubmitInput(_host, &input);
}

- (void)captureFrame:(void (^)(UIImage *))completion {
    if (!_host || !self.running) { completion(nil); return; }
    NWVitaPlayCapture *capture = [NWVitaPlayCapture new];
    capture.completion = completion;
    void *context = (__bridge_retained void *)capture;
    if (NWOfficialVitaRequestCapture(_host, NWVitaPlayCaptured, context) != NW_OFFICIAL_OK) {
        (void)(__bridge_transfer NWVitaPlayCapture *)context;
        completion(nil);
    }
}

- (NSDictionary<NSString *, NSNumber *> *)metrics {
    NSMutableDictionary *values = [NSMutableDictionary dictionary];
    if (!_host) return values;
    NWOfficialRuntimeMetrics metrics{}; metrics.struct_size = sizeof(metrics);
    if (NWOfficialVitaGetRuntimeMetrics(_host, &metrics) == NW_OFFICIAL_OK) {
        if (metrics.sample_interval_ns) {
            values[@"fps"] = @(metrics.guest_submission_fps);
            values[@"hostFPS"] = @(metrics.host_present_fps);
            values[@"cpuCores"] = @(metrics.cpu_backend_cores);
        }
        values[@"frames"] = @(metrics.guest_frame_submissions);
        values[@"presents"] = @(metrics.host_presents);
        if (metrics.system_speed_available) values[@"speed"] = @(metrics.system_speed_percent);
        values[@"paused"] = @(metrics.paused != 0);
    }
    using PacingCall = NWOfficialResult (*)(NWOfficialVita *, NWOfficialPacing *);
    static const auto pacingCall = reinterpret_cast<PacingCall>(dlsym(RTLD_DEFAULT, "NWOfficialVitaGetPacing"));
    NWOfficialPacing pacing{}; pacing.struct_size = sizeof(pacing);
    if (pacingCall && pacingCall(_host, &pacing) == NW_OFFICIAL_OK) {
        values[@"paceShown"] = @(pacing.shown);
        values[@"paceEven"] = @(pacing.even);
        values[@"paceUneven"] = @(pacing.uneven);
        values[@"paceLate"] = @(pacing.late);
        values[@"paceLocked"] = @(pacing.display_locked);
        values[@"guestFrames"] = @(pacing.guest_frames);
        values[@"guestOnTime"] = @(pacing.guest_on_time);
        values[@"guestVblanks"] = @(pacing.guest_vblanks);
        for (int hold = 0; hold < 8; ++hold) values[[NSString stringWithFormat:@"paceHold%d", hold + 1]] = @(pacing.holds[hold]);
    }
    NWOfficialGraphicsMetrics graphics{};
    if (NWOfficialGetGraphicsMetrics(_host, &graphics) == NW_OFFICIAL_OK) {
        values[@"preparing"] = @(graphics.preparing != 0);
        values[@"prepared"] = @(graphics.completed);
        values[@"prepareTotal"] = @(graphics.total);
        values[@"pipelineSkips"] = @(graphics.pipelineSkipsTotal);
    }
    NWOfficialAudioMetrics audio{};
    if (NWOfficialGetAudioMetrics(_host, &audio) == NW_OFFICIAL_OK) {
        values[@"audioUnderruns"] = @(audio.underrunFrames);
        values[@"audioFailures"] = @(audio.failures);
        values[@"audioStatus"] = @(audio.lastStatus);
        values[@"audioQueueFrames"] = @(audio.queueFrames);
        values[@"audioSessionActive"] = @(audio.sessionActive);
        values[@"audioCategory"] = @(audio.sessionPlayback);
    }
    return values;
}

- (void)skipGraphicsPreparation {
    if (_host) NWOfficialSkipGraphicsPreparation(_host);
}

@end
