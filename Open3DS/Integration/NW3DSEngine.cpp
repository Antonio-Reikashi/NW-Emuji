// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NW3DSEngine.h"
#include <libretro.h>
#include "common/settings.h"
#include "core/core.h"
#include "core/3ds.h"
#include "core/frontend/input.h"
#include "core/arm/fastinterp/fastinterp.h"
#include "core/file_sys/nw_io_stats.h"
#include "common/file_util.h"
#include "common/scm_rev.h"
#include "core/loader/loader.h"
#include "common/logging/backend.h"
#include "common/logging/filter.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>
#include <cstring>
#include "NWVulkanPresenter.h"
#include "video_core/gpu.h"
#include "core/frontend/emu_window.h"
#include "core/savestate.h"
#include "video_core/renderer_base.h"
#ifdef ENABLE_VULKAN
#include "video_core/renderer_vulkan/vk_rasterizer.h"
#include "video_core/renderer_vulkan/nw_pacing_stats.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#endif

namespace {
#if NW_SIDELOAD_JIT
extern "C" bool NW3DSJITUsable(void);
#endif
struct Session {
    bool initialized=false, loaded=false, paused=false, stopped=false, variablesUpdated=false;
#if NW_SIDELOAD_JIT
    bool jit=false;
#endif
    unsigned videoWidth=0,videoHeight=0;
    uint64_t lastGameFrames=0;
    std::vector<uint32_t> lastSoftwareFrame;
    std::vector<uint32_t> keptPicture;
    std::string system, saves, error;
    NW3DSCallbacks callbacks{};
    uint16_t buttons=0;
    std::array<int16_t,4> axes{};
    bool touch=false;
    int16_t touchX=0,touchY=0;
    unsigned sampleRate=32768;
    std::unordered_map<std::string,std::string> defaults;
} session;
bool requestedSideBySide=false;
bool requestedSwap=false;
constexpr unsigned largeScreenMaximum=80;
std::atomic<unsigned> requestedProportion{20};
const std::array<std::array<char,8>,largeScreenMaximum-19> proportionText=[]{
    std::array<std::array<char,8>,largeScreenMaximum-19> text{};
    for(unsigned t=20;t<=largeScreenMaximum;++t)std::snprintf(text[t-20].data(),text[t-20].size(),"%u.%02u",t/20,t%20*5);
    return text;
}();
unsigned requestedResolutionScale=1;
std::unordered_map<std::string,std::string> requestedOptions;
bool optionAllowed(const char *key){
    static constexpr const char *allowed[]={"citra_cpu_clock_percentage","citra_is_new_3ds","citra_region_value","citra_language_value",
        "citra_audio_emulation","citra_use_disk_shader_cache","citra_texture_filter","citra_texture_sampling","citra_shaders_accurate_mul",
        "citra_custom_textures","citra_async_shader_compilation","nw_prepare_shaders","nw_keep_unchanged","nw_planned_ticks"};
    for(const char *name:allowed)if(std::strcmp(key,name)==0)return true;
    return false;
}
std::atomic<bool> diagnosticsEnabled{false};
std::atomic<unsigned> diagnosticMessages{0};
void log(enum retro_log_level level, const char *format, ...) {
    if(!diagnosticsEnabled.load(std::memory_order_relaxed) || level<RETRO_LOG_WARN || !format)return;
    if(diagnosticMessages.fetch_add(1,std::memory_order_relaxed)>=64)return;
    char line[512];va_list args;va_start(args,format);std::vsnprintf(line,sizeof(line),format,args);va_end(args);
    std::fprintf(stderr,"[NW3DS diagnostic] %s\n",line);
}
bool environment(unsigned command, void *data) {
    switch(command) {
    case RETRO_ENVIRONMENT_GET_JIT_CAPABLE: *static_cast<bool*>(data)=false; return true;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *static_cast<const char**>(data)=session.system.c_str(); return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *static_cast<const char**>(data)=session.saves.c_str(); return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: static_cast<retro_log_callback*>(data)->log=log; return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: *static_cast<unsigned*>(data)=2; return true;
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2: {
        const auto *options=static_cast<const retro_core_options_v2*>(data);
        for(auto *p=options->definitions;p && p->key;++p)
            session.defaults[p->key]=p->default_value ? p->default_value:p->values[0].value;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        auto *p=static_cast<retro_variable*>(data);
        if(std::strcmp(p->key,"citra_resolution_factor")==0){
            static constexpr const char *scales[]={"1","2","3","4","5","6","7","8"};
            p->value=scales[requestedResolutionScale-1];return true;
        }
        if(auto it=requestedOptions.find(p->key);it!=requestedOptions.end()){p->value=it->second.c_str();return true;}
        const unsigned proportion=requestedProportion.load(std::memory_order_relaxed);
        const bool largeScreen=requestedSideBySide && proportion>20;
        if(std::strcmp(p->key,"citra_layout_option")==0){
            Settings::values.small_screen_position.SetValue(requestedSwap ? Settings::SmallScreenPosition::BottomLeft
                                                                          : Settings::SmallScreenPosition::BottomRight);
            p->value=!requestedSideBySide ? "default" : largeScreen ? "large_screen" : "side_by_side";return true;
        }
        if(std::strcmp(p->key,"citra_swap_screen")==0){p->value=requestedSideBySide && requestedSwap && !largeScreen ? "Bottom":"Top";return true;}
        if(std::strcmp(p->key,"citra_large_screen_proportion")==0){p->value=proportionText[std::min(proportion,largeScreenMaximum)-20].data();return true;}
        const std::unordered_map<std::string,const char*> policy={
#if NW_SIDELOAD_JIT
            {"citra_use_cpu_jit",session.jit ? "enabled":"disabled"},{"citra_use_shader_jit",session.jit ? "enabled":"disabled"},
#else
            {"citra_use_cpu_jit","disabled"},{"citra_use_shader_jit","disabled"},
#endif
            {"citra_use_fastinterp","enabled"},{"citra_graphics_api",NWVKAttached() ? "Vulkan":"Software"},
            {"citra_audio_emulation","hle"},{"citra_use_libretro_save_path","LibRetro Default"},
            {"citra_enable_motion","disabled"},{"citra_language_value","Japanese"},{"citra_region_value","Auto"},{"citra_analog_function","c_stick"}};
        if(auto it=policy.find(p->key);it!=policy.end()){p->value=it->second;return true;}
        if(auto it=session.defaults.find(p->key);it!=session.defaults.end()){p->value=it->second.c_str();return true;}
        p->value=nullptr;return false;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *static_cast<bool*>(data)=session.variablesUpdated;session.variablesUpdated=false;return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return *static_cast<retro_pixel_format*>(data)==RETRO_PIXEL_FORMAT_XRGB8888;
    case RETRO_ENVIRONMENT_SET_MESSAGE: session.error=static_cast<retro_message*>(data)->msg; return true;
    case RETRO_ENVIRONMENT_SHUTDOWN: session.stopped=true; return true;
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME: return true;
    default: return NWVKEnvironment(command,data);
    }
}
void video(const void *pixels,unsigned width,unsigned height,size_t pitch) {
    session.videoWidth=width;session.videoHeight=height;
    if(pixels==RETRO_HW_FRAME_BUFFER_VALID){
        auto &system=Core::System::GetInstance();
        const uint64_t gameFrames=system.perf_stats ? system.perf_stats->GetGameFrameCount():0;
        const auto &layout=system.GPU().Renderer().GetRenderWindow().GetFramebufferLayout();
        const auto screen=[](bool shown,const Common::Rectangle<u32> &r){return shown ? NWVKScreen{r.left,r.top,r.GetWidth(),r.GetHeight()}:NWVKScreen{};};
        NWVKSetFrameInfo(gameFrames!=session.lastGameFrames,screen(layout.top_screen_enabled,layout.top_screen),screen(layout.bottom_screen_enabled,layout.bottom_screen),
#ifdef ENABLE_VULKAN
            Vulkan::NWPacing::counters.unchanged.load(std::memory_order_relaxed));
#else
            false);
#endif
        session.lastGameFrames=gameFrames;
        if(!session.keptPicture.empty() && NWVKHasImage())session.keptPicture={};
        if(!NWVKPresent(width,height)){session.error=NWVKError();session.stopped=true;return;}
        if(session.callbacks.video)session.callbacks.video(session.callbacks.context,nullptr,width,height,0);
    }else if(pixels && width && height){
        session.lastSoftwareFrame.resize(size_t(width)*height);
        for(unsigned row=0;row<height;++row)std::memcpy(session.lastSoftwareFrame.data()+size_t(row)*width,static_cast<const uint8_t*>(pixels)+row*pitch,size_t(width)*4);
        if(session.callbacks.video)session.callbacks.video(session.callbacks.context,static_cast<const uint32_t*>(pixels),width,height,pitch);
    }
}
size_t audio(const int16_t *samples,size_t frames) {
    if(session.callbacks.audio) session.callbacks.audio(session.callbacks.context,samples,frames);
    return frames;
}
void sample(int16_t left,int16_t right){const int16_t pair[]={left,right};audio(pair,1);}
void poll(){}
int16_t input(unsigned port,unsigned device,unsigned index,unsigned id) {
    if(port)return 0;
    if(device==RETRO_DEVICE_JOYPAD && id<16)return (session.buttons>>id)&1;
    if(device==RETRO_DEVICE_ANALOG && index<2 && id<2)return session.axes[index*2+id];
    if(device==RETRO_DEVICE_POINTER){
        if(id==RETRO_DEVICE_ID_POINTER_PRESSED)return session.touch;
        if(id==RETRO_DEVICE_ID_POINTER_X)return session.touchX;
        if(id==RETRO_DEVICE_ID_POINTER_Y)return session.touchY;
    }
    return 0;
}
}
extern "C" {
bool NW3DSOpen(const char *system,const char *saves,NW3DSCallbacks callbacks) {
    if(session.initialized){session.error="A 3DS session is already open";return false;}
    session=Session{};
    if(!system || !saves || !std::filesystem::is_directory(system) || !std::filesystem::is_directory(saves)){
        session.error="3DS system/save directories must exist";return false;
    }
    session.system=system;session.saves=saves;session.callbacks=callbacks;
    const char *diagnostics=std::getenv("NW_3DS_DIAGNOSTICS");
    diagnosticMessages.store(0,std::memory_order_relaxed);
    diagnosticsEnabled.store(diagnostics && std::strcmp(diagnostics,"1")==0,std::memory_order_relaxed);
    retro_set_environment(environment);retro_set_video_refresh(video);
    retro_set_audio_sample_batch(audio);retro_set_audio_sample(sample);
    retro_set_input_poll(poll);retro_set_input_state(input);
    retro_init();
    Common::Log::SetGlobalFilter(Common::Log::Filter{Common::Log::Level::Warning});
    session.initialized=true;return true;
}
bool NW3DSLoad(const char *path) {
    try {
    if(!session.initialized || session.loaded){session.error="3DS session is not ready to load";return false;}
    if(!path || !std::filesystem::is_regular_file(path)){session.error="3DS file is not readable";return false;}
    session.error.clear();retro_game_info game{};game.path=path;
    auto option=[](const char *key,bool fallback){auto it=requestedOptions.find(key);return it==requestedOptions.end() ? fallback:it->second=="enabled";};
    Settings::values.async_shader_compilation=option("citra_async_shader_compilation",true);
    Core::FastInterp::SetPlannedTicks(option("nw_planned_ticks",false));
#ifdef ENABLE_VULKAN
    Vulkan::NWPacing::counters.prepare_blocking.store(option("nw_prepare_shaders",true),std::memory_order_relaxed);
    Vulkan::NWPacing::counters.prepare_skip.store(false,std::memory_order_relaxed);
    Vulkan::NWPacing::counters.keep_unchanged.store(option("nw_keep_unchanged",true),std::memory_order_relaxed);
#endif
#if NW_SIDELOAD_JIT
    session.jit=NW3DSJITUsable();
#endif
    session.loaded=retro_load_game(&game);
    if(session.loaded && NWVKAttached()){
        if(!NWVKInitialize()){session.error=NWVKError();session.loaded=false;return false;}
        NWVKResetCoreContext();
        session.loaded=Core::System::GetInstance().IsPoweredOn();
        if(!session.loaded && session.error.empty())session.error="Vulkan context initialized but game load failed";
    }
    if(session.loaded){retro_system_av_info av{};retro_get_system_av_info(&av);session.sampleRate=av.timing.sample_rate;}
    else if(session.error.empty())session.error="The 3DS engine could not load this file";
    return session.loaded;
    }catch(const std::exception &e){session.error=e.what();session.stopped=true;return false;}
}
bool NW3DSRunFrame(){
    try {
    if(!session.loaded || session.stopped)return false;
    FileSys::NWIO::counters.emu_thread.store(FileSys::NWIO::ThreadKey(),std::memory_order_relaxed);
    if(!session.paused){NWVKBeginFrame();retro_run();}
    return !session.stopped;
    }catch(const std::exception &e){session.error=e.what();session.stopped=true;return false;}
}
void NW3DSInput(uint16_t buttons,int16_t x,int16_t y,int16_t cx,int16_t cy,bool touch,int16_t tx,int16_t ty){
    session.buttons=buttons;session.axes={x,y,cx,cy};session.touch=touch;session.touchX=tx;session.touchY=ty;
}
void NW3DSPause(bool paused){session.paused=paused;if(paused)NW3DSInput(0,0,0,0,0,false,0,0);else NWVKForgetShown();}
void NW3DSClose(){if(session.loaded)retro_unload_game();NWVKDestroyCoreContext();if(session.initialized)retro_deinit();NWVKClose();session=Session{};}
const char *NW3DSError(){return session.error.c_str();}
const char *NW3DSUserDirectory(){return session.initialized ? FileUtil::GetUserPath(FileUtil::UserPath::UserDir).c_str():"";}
const char *NW3DSShaderCacheDirectory(){return session.initialized ? FileUtil::GetUserPath(FileUtil::UserPath::ShaderDir).c_str():"";}
bool NW3DSStoragePathsValid(){
    if(!session.loaded)return false;
    std::error_code error;
    const auto expected=std::filesystem::weakly_canonical(std::filesystem::path(session.saves)/"Azahar",error);
    if(error || expected.empty())return false;
    for(auto key:{FileUtil::UserPath::UserDir,FileUtil::UserPath::ShaderDir,FileUtil::UserPath::CacheDir,FileUtil::UserPath::ConfigDir,FileUtil::UserPath::NANDDir,FileUtil::UserPath::SDMCDir}){
        const auto actual=std::filesystem::weakly_canonical(FileUtil::GetUserPath(key),error);
        if(error || actual.empty())return false;
        if(key==FileUtil::UserPath::UserDir){if(actual!=expected)return false;}
        else{
            auto prefix=std::mismatch(expected.begin(),expected.end(),actual.begin(),actual.end());
            if(prefix.first!=expected.end() || prefix.second==actual.end())return false;
        }
    }
    return true;
}
#if NW_SIDELOAD_JIT
extern "C" __attribute__((visibility("default"))) bool NW3DSUsesJIT(void){return session.loaded && Settings::values.use_cpu_jit;}
#endif
const char *NW3DSCPUBackend(){
    if(!session.loaded)return "Not running";
#if NW_SIDELOAD_JIT
    if(Settings::values.use_cpu_jit)return "JIT";
#else
    if(Settings::values.use_cpu_jit || Settings::values.use_shader_jit)return "Unexpected JIT policy";
#endif
    return dynamic_cast<Core::FastInterp::ARM_FastInterp*>(&Core::System::GetInstance().GetCore(0)) ? "FastInterp":"Unexpected interpreter";
}
bool NW3DSReadCPU(uint32_t *pc,uint32_t *r0){
    if(!session.loaded || !pc || !r0)return false;
    auto &cpu=Core::System::GetInstance().GetCore(0);*pc=cpu.GetReg(15);*r0=cpu.GetReg(0);return true;
}
unsigned NW3DSSampleRate(){return session.sampleRate;}
void NW3DSSetLayout(bool sideBySide){requestedSideBySide=sideBySide;session.variablesUpdated=true;}
void NW3DSSetLayoutSwap(bool swapped){requestedSwap=swapped;session.variablesUpdated=true;}
unsigned NW3DSLargeScreenMaximum(){return largeScreenMaximum;}
bool NW3DSReadTouch(unsigned *x,unsigned *y){
    if(!session.loaded || !x || !y)return false;
    const auto device=Input::CreateDevice<Input::TouchDevice>(Settings::values.current_input_profile.touch_device);
    if(!device)return false;
    const auto [tx,ty,pressed]=device->GetStatus();
    *x=static_cast<unsigned>(tx*Core::kScreenBottomWidth);*y=static_cast<unsigned>(ty*Core::kScreenBottomHeight);
    return pressed;
}
void NW3DSSetLargeScreen(unsigned twentieths){
    const unsigned value=std::clamp(twentieths,20u,largeScreenMaximum);
    if(requestedProportion.exchange(value)!=value)session.variablesUpdated=true;
}
bool NW3DSSetResolutionScale(unsigned scale){
    if(scale<1 || scale>8)return false;
    if(requestedResolutionScale!=scale){requestedResolutionScale=scale;session.variablesUpdated=true;}
    return true;
}
bool NW3DSSetOption(const char *key,const char *value){
    if(!key || !optionAllowed(key))return false;
    if(value)requestedOptions[key]=value;else requestedOptions.erase(key);
    session.variablesUpdated=true;return true;
}
unsigned NW3DSResolutionScale(){return session.loaded ? Core::System::GetInstance().GPU().Renderer().GetResolutionScaleFactor():0;}
bool NW3DSReadMetrics(NW3DSMetrics *metrics){
    if(!metrics || !session.loaded)return false;
    auto &system=Core::System::GetInstance();auto stats=system.GetAndResetPerfStats();
    *metrics={stats.game_fps,stats.system_fps,stats.emulation_speed,system.perf_stats ? system.perf_stats->GetGameFrameCount():0};
    return true;
}
void NW3DSSetGPUTimingEnabled(bool enabled){NWVKSetTimingEnabled(enabled);}
bool NW3DSReadGPUTimings(NW3DSGPUTimings *timings){
    if(!session.loaded || !NWVKReadTimings(timings))return false;
    auto &system=Core::System::GetInstance();
    timings->gameFrames=system.perf_stats ? system.perf_stats->GetGameFrameCount():0;
    return true;
}
bool NW3DSFlushShaderCache(){
    if(!session.loaded || !session.paused || !NWVKAttached())return false;
#ifdef ENABLE_VULKAN
    try{
        auto *rasterizer=dynamic_cast<Vulkan::RasterizerVulkan*>(Core::System::GetInstance().GPU().Renderer().Rasterizer());
        return rasterizer && rasterizer->FlushDiskCache();
    }catch(const std::exception &e){log(RETRO_LOG_ERROR,"Shader-cache checkpoint failed: %s",e.what());return false;}
#else
    return false;
#endif
}
bool NW3DSReadInstructionDiagnostics(NW3DSInstructionDiagnostics *out){
    if(!out || !session.loaded)return false;*out={};
    auto &system=Core::System::GetInstance();
    for(u32 i=0;i<system.GetNumCores();++i){
        if(auto *cpu=dynamic_cast<Core::FastInterp::ARM_FastInterp*>(&system.GetCore(i))){
            auto d=cpu->GetUnsupportedInstructionDiagnostics();out->unsupported_instructions+=d.count;
            if(d.count){out->last_pc=d.last_pc;out->last_raw_or_prefix=d.last_raw;out->last_core=i;out->last_thumb=d.last_thumb;}
        }
    }
    return true;
}
void NW3DSSetPresentTime(double hostSeconds){NWVKSetPresentTime(hostSeconds);}
void NW3DSSetOutputFilter(unsigned filter,unsigned flags){NWVKSetOutputFilter(filter,flags);}
bool NW3DSReadPacingStats(NW3DSPacingStats *stats,bool reset){
    if(!stats)return false;*stats={};
    NWVKReadPacing(stats,reset);
#ifdef ENABLE_VULKAN
    auto &c=Vulkan::NWPacing::counters;
    auto take=[reset](std::atomic<u64> &v){return reset ? v.exchange(0,std::memory_order_relaxed):v.load(std::memory_order_relaxed);};
    stats->pipelineBuilds=take(c.pipeline_builds);stats->pipelineBuildMs=take(c.pipeline_build_us)/1000.0;stats->pipelineBuildMaxMs=take(c.pipeline_build_max_us)/1000.0;
    stats->pipelineWaits=take(c.pipeline_waits);stats->pipelineWaitMs=take(c.pipeline_wait_us)/1000.0;stats->pipelineWaitMaxMs=take(c.pipeline_wait_max_us)/1000.0;
    stats->skippedDraws=take(c.skipped_draws);
#endif
    auto &io=FileSys::NWIO::counters;
    auto get=[reset](std::atomic<u64> &v){return reset ? v.exchange(0,std::memory_order_relaxed):v.load(std::memory_order_relaxed);};
    stats->ioReads=get(io.reads);stats->ioBytes=get(io.bytes);stats->ioReadMs=get(io.read_us)/1000.0;stats->ioMaxMs=get(io.max_us)/1000.0;
    stats->ioEmuReads=get(io.emu_reads);stats->ioEmuReadMs=get(io.emu_read_us)/1000.0;
    return true;
}
void NW3DSSkipPreparation(void){
#ifdef ENABLE_VULKAN
    Vulkan::NWPacing::counters.prepare_skip.store(true,std::memory_order_relaxed);
#endif
}
bool NW3DSReadPrepareProgress(NW3DSPrepareProgress *progress){
    if(!progress)return false;*progress={};
#ifdef ENABLE_VULKAN
    auto &c=Vulkan::NWPacing::counters;
    progress->prepared=c.prepare_done.load(std::memory_order_relaxed);progress->total=c.prepare_total.load(std::memory_order_relaxed);
    progress->preparing=c.preparing.load(std::memory_order_acquire);progress->lastPrepareMs=c.prepare_us.load(std::memory_order_relaxed)/1000.0;
    return true;
#else
    return false;
#endif
}
bool NW3DSCopyFrameRGBA(uint32_t *pixels,size_t capacity,unsigned *width,unsigned *height){
    if(!session.loaded || !width || !height)return false;
    *width=session.videoWidth;*height=session.videoHeight;
    if(NWVKAttached() && !NWVKHasImage() && session.keptPicture.size()!=size_t(*width)*(*height))return false;
    if(!pixels)return *width && *height;
    if(capacity<size_t(*width)*(*height))return false;
    if(NWVKAttached() && !NWVKHasImage()){std::copy(session.keptPicture.begin(),session.keptPicture.end(),pixels);return true;}
    if(NWVKAttached())return NWVKCopyRGBA(pixels,capacity,*width,*height);
    if(session.lastSoftwareFrame.size()!=size_t(*width)*(*height))return false;
    for(size_t i=0;i<session.lastSoftwareFrame.size();++i){uint32_t p=session.lastSoftwareFrame[i];pixels[i]=((p>>16)&255)|(p&0xff00)|((p&255)<<16)|0xff000000;}
    return true;
}
bool NW3DSAttachMetalLayer(void *layer){if(session.initialized)return false;return NWVKAttach(layer);}
void NW3DSResizeMetalLayer(unsigned w,unsigned h){NWVKResize(w,h);}
const char *NW3DSRenderer(){return NWVKAttached() ? "Vulkan / MoltenVK":"Software";}
}
#ifdef ENABLE_VULKAN
std::vector<uint32_t> NWCompileComputeGLSL(const char *source){
    try{return Vulkan::CompileGLSL(source,vk::ShaderStageFlagBits::eCompute);}catch(...){return {};}
}
#endif
namespace {
struct CSTFileHeader {uint8_t magic[4];uint64_t program;uint8_t revision[20];uint64_t time;uint8_t buildName[20];uint32_t zero;
    uint8_t buildVersion[20];uint32_t zero2;std::array<uint8_t,32> contentHash;uint8_t reserved[136];} __attribute__((packed));
static_assert(sizeof(CSTFileHeader)==256,"CST header layout");
void keepPicture(){
    if(!NWVKAttached() || !NWVKHasImage() || !session.videoWidth || !session.videoHeight)return;
    std::vector<uint32_t> picture(size_t(session.videoWidth)*session.videoHeight);
    if(NWVKCopyRGBA(picture.data(),picture.size(),session.videoWidth,session.videoHeight))session.keptPicture=std::move(picture);
}
bool replaceState(const std::vector<uint8_t> &data){
    keepPicture();
    const bool done=retro_unserialize(data.data(),data.size());
    if(NWVKAttached())NWVKForgetImage();
    return done;
}
std::string hex(const uint8_t *bytes,size_t count){static const char *d="0123456789abcdef";std::string out;for(size_t i=0;i<count;++i){out+=d[bytes[i]>>4];out+=d[bytes[i]&15];}return out;}
uint64_t loadedTitle(){
    uint64_t id=0;if(session.loaded && Core::System::GetInstance().IsPoweredOn())Core::System::GetInstance().GetAppLoader().ReadProgramId(id);return id;
}
int inspect(const std::vector<uint8_t> &data,uint64_t expected,NW3DSStateInfo *info){
    if(data.size()<sizeof(CSTFileHeader))return NW3DS_STATE_CORRUPT;
    CSTFileHeader h;std::memcpy(&h,data.data(),sizeof h);
    if(std::memcmp(h.magic,"CST\x1B",4)!=0)return NW3DS_STATE_CORRUPT;
    const std::string revision=hex(h.revision,20);
    if(info){*info={};info->titleID=h.program;info->createdUnix=h.time;info->bytes=data.size();
        std::snprintf(info->revision,sizeof info->revision,"%s",revision.c_str());
        std::memcpy(info->build,h.zero==0 ? h.buildName:(const uint8_t*)"",h.zero==0 ? 20:0);info->build[20]=0;}
    if(expected && h.program!=expected)return NW3DS_STATE_OTHER_GAME;
    if(revision!=Common::g_scm_rev)return NW3DS_STATE_INCOMPATIBLE;
    if(expected && expected==loadedTitle() && !Core::IsStateOfCurrentTitle(h.contentHash))return NW3DS_STATE_OTHER_VERSION;
    return NW3DS_STATE_OK;
}
bool readAll(const char *path,std::vector<uint8_t> &data){
    FILE *f=path ? std::fopen(path,"rb"):nullptr;if(!f)return false;
    std::fseek(f,0,SEEK_END);const long n=std::ftell(f);std::fseek(f,0,SEEK_SET);
    if(n<0){std::fclose(f);return false;}
    data.resize(size_t(n));const bool ok=std::fread(data.data(),1,data.size(),f)==data.size();std::fclose(f);return ok;
}
}
extern "C" {
int NW3DSInspectState(const char *path,uint64_t expectedTitle,NW3DSStateInfo *info){
    std::vector<uint8_t> header(sizeof(CSTFileHeader));
    FILE *f=path ? std::fopen(path,"rb"):nullptr;if(!f)return NW3DS_STATE_MISSING;
    const size_t got=std::fread(header.data(),1,header.size(),f);std::fseek(f,0,SEEK_END);const long size=std::ftell(f);std::fclose(f);
    header.resize(got);
    const int status=inspect(header,expectedTitle ? expectedTitle:loadedTitle(),info);
    if(info && status!=NW3DS_STATE_CORRUPT)info->bytes=uint64_t(std::max(0L,size));
    return status;
}
bool NW3DSSaveState(const char *path){
    try{
        if(!session.loaded || session.stopped || !path){session.error="Nessun gioco 3DS in esecuzione";return false;}
        const size_t size=retro_serialize_size();
        std::vector<uint8_t> data(size);
        if(!size || !retro_serialize(data.data(),size)){session.error="Il core 3DS non ha potuto creare lo stato (operazioni in corso)";return false;}
        const std::string temp=std::string(path)+".partial";
        FILE *f=std::fopen(temp.c_str(),"wb");if(!f){session.error="Impossibile scrivere il file dello stato";return false;}
        const bool written=std::fwrite(data.data(),1,data.size(),f)==data.size();const bool closed=std::fclose(f)==0;
        if(!written || !closed || std::rename(temp.c_str(),path)!=0){std::remove(temp.c_str());session.error="Impossibile scrivere il file dello stato";return false;}
        if(!replaceState(data)){session.error="Lo stato è stato salvato ma la ripresa non è riuscita";session.stopped=true;return false;}
        return true;
    }catch(const std::exception &e){session.error=e.what();return false;}
}
bool NW3DSLoadState(const char *path){
    try{
        if(!session.loaded || session.stopped){session.error="Nessun gioco 3DS in esecuzione";return false;}
        std::vector<uint8_t> data;
        if(!readAll(path,data)){session.error="Stato non trovato";return false;}
        switch(inspect(data,loadedTitle(),nullptr)){
        case NW3DS_STATE_OK:break;
        case NW3DS_STATE_OTHER_GAME:session.error="Questo stato appartiene a un altro gioco";return false;
        case NW3DS_STATE_OTHER_VERSION:session.error="Questo stato appartiene a un'altra versione del gioco";return false;
        case NW3DS_STATE_INCOMPATIBLE:session.error="Stato creato da una versione del motore 3DS con un formato diverso: non si può caricare";return false;
        default:session.error="File di stato danneggiato";return false;
        }
        if(!replaceState(data)){session.error="Caricamento dello stato non riuscito";return false;}
        session.keptPicture={};
        return true;
    }catch(const std::exception &e){
        session.error=e.what();
        if(!Core::System::GetInstance().IsPoweredOn())session.stopped=true;
        return false;
    }
}
const char *NW3DSStateRevision(void){return Common::g_scm_rev;}
const char *NW3DSBuildTag(void){return Common::g_build_fullname;}
}
