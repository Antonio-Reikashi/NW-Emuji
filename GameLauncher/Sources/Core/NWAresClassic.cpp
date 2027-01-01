#if __has_include(<TargetConditionals.h>)
#include <TargetConditionals.h>
#endif
#if __has_include(<os/proc.h>) && TARGET_OS_IPHONE
#include <os/proc.h>
#endif
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <thread>
#include <atomic>
#include <fstream>
#include <map>
#include <array>
#include <set>
#include <cmath>
#include <ws/ws.hpp>
#include <string>
#include <ares/ares.hpp>
namespace ares::SG1000 {auto load(ares::Node::System&, nall::string)->bool;}
namespace ares::MegaDrive {auto load(ares::Node::System&, nall::string)->bool; auto option(nall::string,nall::string)->bool;}
namespace ares::PCEngine {auto load(ares::Node::System&, nall::string)->bool; auto option(nall::string,nall::string)->bool;}
namespace ares::WonderSwan {auto load(ares::Node::System&, nall::string)->bool; auto option(nall::string,nall::string)->bool;}
namespace ares::MSX {auto load(ares::Node::System&, nall::string)->bool; auto option(nall::string,nall::string)->bool;}
namespace ares::Atari2600 {auto load(ares::Node::System&, nall::string)->bool; auto option(nall::string,nall::string)->bool;}
#include <ares/ares.hpp>
#include <fc/fc.hpp>
#include <ms/ms.hpp>
#include "NWAresClassic.h"
#include "NWAresOwnership.hpp"
namespace NWClassicAnalyze { struct Medium {static auto name(string location)->string{return Location::prefix(location);}}; }
#include "AresSupport/FamicomAnalyzer.inc"
#include "AresSupport/MasterSystemAnalyzer.inc"
#include "AresSupport/GameGearAnalyzer.inc"
#include "AresSupport/MegaDriveAnalyzer.inc"
#include "AresSupport/PCEngineAnalyzer.inc"
#include "AresSupport/WonderSwanAnalyzer.inc"
#include "AresSupport/MSXAnalyzer.inc"
#include "AresSupport/Atari2600Analyzer.inc"
#include "AresSupport/SG1000Analyzer.inc"
#if NW_COLLECTION_N64
#include <nall/span-helpers.hpp>
#include "N64Analyzer.inc"
namespace ares::Nintendo64 {
    auto load(ares::Node::System&, nall::string)->bool;
    auto option(nall::string,nall::string)->bool;
    auto rendererAvailable()->bool;
    auto rendererScale(unsigned)->bool;
}
#endif

static std::string nwClassicError;
const char *NWClassicLastError(void){return nwClassicError.c_str();}


extern "C" bool NWTakeMemoryROM(const char *path,uint8_t **data,size_t *size,bool take);
extern "C" unsigned NWGBResolution(void);
static std::vector<uint8_t> readFile(const char *path) {
    uint8_t *memory;size_t size;
    if(NWTakeMemoryROM(path,&memory,&size,false))return {memory,memory+size};
    std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};
}
static int writeFile(const char *path,const uint8_t *bytes,size_t size) {
    FILE *f=fopen(path,"wb");if(!f)return -1;
    bool ok=fwrite(bytes,1,size,f)==size;return fclose(f)==0 && ok ? 0:-1;
}
int NWClassicValidate(const uint8_t *d,size_t n,int system) {
    if(!d)return -1;
    if(system==14)return n>=1024 && n<=64*1024 && n%1024==0 ? 0:-1;
#if NW_COLLECTION_N64
    if(system==15) {
        if(n<4096 || n>64*1024*1024 || n%4)return -1;
        const uint8_t signatures[][4]={{0x80,0x37,0x12,0x40},{0x37,0x80,0x40,0x12},{0x40,0x12,0x37,0x80}};
        for(const auto& signature:signatures)if(!memcmp(d,signature,4))return 0;
        return -1;
    }
#endif
    if(system<0 || system>12 || system==8 || system==9)return -1;
    if(system>=3) {
        if(n>32*1024*1024)return -1;
        if(system==3){
            if(n<2048 || n%2!=0 || memcmp(d+0x100,"SEGA",4))return -1;
            if(!memcmp(d+0x100,"SEGA 32X",8) || !memcmp(d+0x100,"SEGA32X",7))return -2;
            return 0;
        }
        if(system==4 || system==5)return n>=8192 && n<=4*1024*1024 && (n%8192==0 || n%8192==512) ? 0:-1;
        if(system==6 || system==7)return n>=65536 && n<=16*1024*1024 && n%65536==0 ? 0:-1;
        if(system==10 || system==11)return n>=8192 && n<=4*1024*1024 && ((d[0]=='A'&&d[1]=='B') || (n>0x4002&&d[0x4000]=='A'&&d[0x4001]=='B')) ? 0:-1;
        if(system==12)return n>=2048 && n<=512*1024 && (n%1024==0 || n==10495 || n==10496) ? 0:-1;
    }
    if(system!=0) {
        return n>=8192 && n<=4*1024*1024 && n%1024==0 ? 0:-1;
    }
    if(n<16 || n>16*1024*1024 || memcmp(d,"NES\x1a",4))return -1;
    bool nes2=(d[7]&12)==8;
    if((d[6]&4) || (d[7]&3) || (!nes2 && (d[7]&12)))return -2;
    if(nes2 && ((d[9]&15)==15 || (d[9]>>4)==15 || (d[11]>>4)))return -2;
    size_t prg=(size_t(d[4])+(nes2?(d[9]&15)*256:0))*16384;
    size_t chr=(size_t(d[5])+(nes2?(d[9]>>4)*256:0))*8192;
    if(!prg || prg>8*1024*1024 || chr>8*1024*1024 || n!=16+prg+chr)return -1;
    unsigned mapper=(d[7]&240)|(d[6]>>4)|(nes2?(d[8]&15)<<8:0);
    switch(mapper){case 0:case 1:case 2:case 3:case 4:case 7:case 9:case 10:case 11:case 66:return 0;default:return -2;}
}
struct NWAresClassic:ares::Platform {
    std::thread worker;
    std::mutex mutex;
    std::condition_variable condition;
    std::deque<std::function<void()>> jobs;
    bool stopping=false;
    ares::Node::System root;
    std::shared_ptr<vfs::directory> systemPak,cartPak;
    std::vector<uint32_t> pixels=std::vector<uint32_t>(1024*576);
    std::vector<int16_t> samples;
    std::map<void*,std::vector<std::array<double,2>>> audioStreams;
    unsigned width=256,height=224;
    uint64_t videoCount=0;
    unsigned videoHoldFrames=0;
    double rate=60.0988;
    uint16_t keys=0;
#if NW_COLLECTION_N64
    int16_t analogX=0,analogY=0;
#endif
    int system=0;
    NWAresClassic() {
        worker=std::thread([this]{
            for(;;) {
                std::function<void()> job;
                {std::unique_lock lock(mutex);condition.wait(lock,[this]{return stopping || !jobs.empty();});
                 if(stopping && jobs.empty())break;job=std::move(jobs.front());jobs.pop_front();}
                job();
            }
        });
    }
    template<class F> auto sync(F f)->decltype(f()) {
        auto task=std::make_shared<std::packaged_task<decltype(f())()>>(std::move(f));auto result=task->get_future();
        {std::lock_guard lock(mutex);jobs.push_back([task]{(*task)();});}condition.notify_one();return result.get();
    }
    ~NWAresClassic() {
        sync([this]{if(root)root->unload();root.reset();ares::platform=nullptr;});
        {std::lock_guard lock(mutex);stopping=true;}condition.notify_one();worker.join();nwAresOccupied=false;
    }
    auto pak(ares::Node::Object node)->std::shared_ptr<vfs::directory> override {
        return node==root ? systemPak:cartPak;
    }
    auto video(ares::Node::Video::Screen screen,const u32 *data,u32 pitch,u32 w,u32 h)->void override {
        videoCount++;if(videoHoldFrames)return;
        if(system==6 || system==7){
            unsigned rotation=screen->rotation(),x0=0,y0=0,cw=224,ch=144;
            if(rotation==90){cw=144;ch=224;if(system==7)y0=13;}
            if(rotation==180){if(system==7)x0=13;else y0=13;}
            if(rotation==270){cw=144;ch=224;if(system==6)x0=13;}
            if(x0+cw>w || y0+ch>h)return;
            width=cw;height=ch;
            for(unsigned y=0;y<ch;y++)for(unsigned x=0;x<cw;x++){auto rgb=data[(y+y0)*(pitch/4)+x+x0];pixels[y*cw+x]=0xff000000u|(rgb&255)<<16|(rgb&0xff00)|(rgb>>16&255);}return;
        }
        if(system>=3){
#if NW_COLLECTION_N64
            if(system==15){
                if(!w||!h||w>2560||h>2304)return;
                const unsigned high=(w*3+2)/4;
                if(pixels.size()<size_t(w)*high)pixels.resize(size_t(w)*high);
                width=w;height=high;
                for(unsigned y=0;y<high;y++){
                    const u32 *row=data+std::min(h-1,(unsigned)((uint64_t)y*h/high))*(pitch/4);
                    uint32_t *line=pixels.data()+size_t(y)*w;
                    for(unsigned x=0;x<w;x++){const u32 rgb=row[x];line[x]=0xff000000u|(rgb&255)<<16|(rgb&0xff00)|(rgb>>16&255);}
                }
                return;
            }
#endif
            unsigned outW=std::lround(w*screen->scaleX()),outH=std::lround(h*screen->scaleY());
            if(!outW||!outH||outW>1024||outH>576||w>4096||h>1152)return;
            width=outW;height=outH;
            for(unsigned y=0;y<outH;y++)for(unsigned x=0;x<outW;x++){
                unsigned sx=std::min(w-1,(unsigned)((uint64_t)x*w/outW)),sy=std::min(h-1,(unsigned)((uint64_t)y*h/outH));
                auto rgb=data[sy*(pitch/4)+sx];pixels[y*outW+x]=0xff000000u|(rgb&255)<<16|(rgb&0xff00)|(rgb>>16&255);
            }return;
        }
        unsigned repeat=w>=512 && h<=288 ? 2:1;
        if(w>1024 || h*repeat>576)return;width=w;height=h*repeat;
        for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++) {
            auto rgb=data[y*(pitch/4)+x];auto pixel=0xff000000u | (rgb&255)<<16 | (rgb&0xff00) | (rgb>>16&255);
            for(unsigned row=0;row<repeat;row++)pixels[(y*repeat+row)*w+x]=pixel;
        }
    }
    auto refreshRateHint(double fps)->void override {if(fps>40 && fps<100)rate=fps;}
    auto attach(ares::Node::Object node)->void override {
        if(auto stream=node->cast<ares::Node::Audio::Stream>())stream->setResamplerFrequency(48000);
        if(auto screen=node->cast<ares::Node::Video::Screen>()){screen->setOverscan(false);}
    }
    auto audio(ares::Node::Audio::Stream stream)->void override {
        auto& output=audioStreams[stream.get()];double values[8]={};
        while(stream->pending()){
            auto channels=stream->read(values);
            if(output.size()<48000)output.push_back({values[0],values[channels>1?1:0]});
        }
    }
    void mixAudio() {
        size_t frames=0;for(auto& [stream,values]:audioStreams)frames=std::max(frames,values.size());
        samples.clear();samples.reserve(frames*2);
        for(size_t i=0;i<frames;i++)for(int channel=0;channel<2;channel++){
            double value=0;for(auto& [stream,values]:audioStreams)if(i<values.size())value+=values[i][channel];
            samples.push_back((int16_t)std::clamp(value*32767.0,-32768.0,32767.0));
        }
        for(auto& [stream,values]:audioStreams)values.clear();
    }
    #include "NWAresRetro.inc"
    auto input(ares::Node::Input::Input node)->void override {
#if NW_COLLECTION_N64
        if(system==15){
            if(auto axis=node->cast<ares::Node::Input::Axis>()){
                if(axis->name()=="X-Axis")axis->setValue(analogX);
                if(axis->name()=="Y-Axis")axis->setValue(analogY);
                return;
            }
        }
#endif
        if(auto button=node->cast<ares::Node::Input::Button>()) {
            const char *names[]={"Right","Left","Up","Down","A","B","Select","Start","L","R","X","Y"};
            uint16_t value=0;for(int i=0;i<12;i++)if(button->name()==names[i])value=(keys>>i)&1;
            if(button->name()=="1")value=(keys>>5)&1;
            if(button->name()=="2")value=(keys>>4)&1;
            if(button->name()=="Pause")value=(keys>>7)&1;
            if(system==3){if(button->name()=="C")value=(keys>>12)&1;if(button->name()=="Z")value=(keys>>13)&1;if(button->name()=="Mode")value=(keys>>6)&1;}
            if(system==4 || system==5){if(button->name()=="I")value=(keys>>4)&1;if(button->name()=="II")value=(keys>>5)&1;if(button->name()=="Run")value=(keys>>7)&1;}
            if(system==6 || system==7){
                bool alternate=keys&0x8000;
                const char *directions[]={"X2","X4","X1","X3","Y2","Y4","Y1","Y3"};
                for(int i=0;i<8;i++)if(button->name()==directions[i])value=i<4 ? (!alternate && ((keys>>i)&1)) : (alternate ? ((keys>>(i-4))&1):((keys>>(i==7 ? 8:i+8))&1));
            }
            if(system==10 || system==11){
                if(auto parent=node->parent().lock(); parent && parent->name()=="Japanese") {
                    std::string name=button->name().data();auto space=name.find(' ');if(space!=std::string::npos)name.resize(space);
                    if(name=="←")name="LEFT";else if(name=="→")name="RIGHT";else if(name=="↑")name="UP";else if(name=="↓")name="DOWN";
                    if(name=="CLS/HOME")name="HOME";if(name=="INS")name="INSERT";if(name=="DEL")name="DELETE";if(name=="ESC")name="ESCAPE";
                    value=keyboard.count(name)>0;
                    if(name=="RETURN")value|=(keys>>7)&1;if(name=="SPACE")value|=(keys>>6)&1;
                }
            }
            if(system==12){if(button->name()=="Fire")value=(keys&(16|32))!=0;if(button->name()=="Reset")value=(keys>>7)&1;}
#if NW_COLLECTION_N64
            if(system==15){
                if(button->name()=="Z")value=(keys>>6)&1;
                const char *camera[]={"C-Up","C-Down","C-Left","C-Right"};
                for(int index=0;index<4;++index)if(button->name()==camera[index])value=(keys>>(10+index))&1;
            }
#endif
            button->setValue(value);
        }
    }
    bool load(const char *romPath,int kind,const char *firmware=nullptr) {
        auto rom=readFile(romPath);system=kind;
        if(NWClassicValidate(rom.data(),rom.size(),kind)!=0){nwClassicError="La cartuccia è incompleta o non riconosciuta.";return false;}
        if(kind>=3)return loadRetro(rom,kind,firmware);
        systemPak=std::make_shared<vfs::directory>();cartPak=std::make_shared<vfs::directory>();
        string manifest;
        if(kind==0){NWClassicAnalyze::Famicom cart;cart.location="Cartridge.nes";manifest=cart.analyzeINES(rom);}
        if(kind==1){NWClassicAnalyze::MasterSystem cart;cart.location="Cartridge.sms";manifest=cart.analyze(rom);}
        if(kind==2){NWClassicAnalyze::GameGear cart;cart.location="Cartridge.gg";manifest=cart.analyze(rom);}
        auto doc=BML::unserialize(manifest);if(!doc)return false;
        cartPak->setAttribute("title",doc["game/title"].string());
        cartPak->setAttribute("board",doc["game/board"].string());
        cartPak->setAttribute("region",doc["game/region"].string());
        cartPak->append("manifest.bml",manifest);
        if(kind==0){
            cartPak->setAttribute("mirror",doc["game/board/mirror/mode"].string());
            cartPak->setAttribute("system",doc["game/system"].string());
            cartPak->setAttribute("chip",doc["game/board/chip/type"].string());
            size_t offset=0;
            for(auto memory:doc.find("game/board/memory")){
                auto type=memory["type"].string().downcase();
                auto name=string{memory["content"].string().downcase(),".",type};
                size_t size=memory["size"].natural();if(size>8*1024*1024)return false;
                if(type=="rom"){
                    if(offset+size>rom.size())return false;
                    cartPak->append(name,std::span<const u8>{rom.data()+offset,size});offset+=size;
                }else if(type=="ram")cartPak->append(name,size);
                else return false;
            }
        }else{
            cartPak->setAttribute("ms",(bool)doc["game/board/ms"]);
            cartPak->append("program.rom",std::span<const u8>{rom});
            if(auto memory=doc["game/board/memory(type=RAM,content=Save)"])
                cartPak->append("save.ram",memory["size"].natural());
        }
        ares::platform=this;
        bool pal=doc["game/region"].string()=="PAL";
        if(kind==0){
            pal=pal || ((rom[7]&12)!=8 && (rom[9]&1));
            if(!ares::Famicom::load(root,pal ? "[Nintendo] Famicom (PAL)":"[Nintendo] Famicom (NTSC-J)"))return false;
        }else if(!ares::MasterSystem::load(root,kind==2 ? "[Sega] Game Gear (NTSC-J)":pal ? "[Sega] Master System (PAL)":"[Sega] Master System (NTSC-J)"))return false;
        auto slot=root->find<ares::Node::Port>("Cartridge Slot");if(!slot)return false;
        slot->allocate();slot->connect();
        if(kind!=2){auto port=root->find<ares::Node::Port>("Controller Port 1");if(!port)return false;port->allocate("Gamepad");port->connect();}
        root->power();return true;
    }
};
NWAresClassic *NWClassicCreateWithFirmware(const char *rom,int system,const char *firmware) {
    nwClassicError.clear();
    bool expected=false;if(!nwAresOccupied.compare_exchange_strong(expected,true)){nwClassicError="Chiudi prima il gioco attivo.";return nullptr;}
    auto s=new NWAresClassic;
    if(!s->sync([&]{return s->load(rom,system,firmware);})){delete s;return nullptr;}return s;
}
NWAresClassic *NWClassicCreate(const char *rom,int system){return NWClassicCreateWithFirmware(rom,system,nullptr);}
int NWClassicInputValue(NWAresClassic *s,const char *name){std::string key=name;return s->sync([&]{for(auto button:s->root->find<ares::Node::Input::Button>()){if(button->name()==key.c_str()){s->input(button);return int(button->value());}}return -1;});}
void NWClassicKeyboard(NWAresClassic *s,const char *key,bool down){std::string name=key;for(char& c:name)c=std::toupper((unsigned char)c);s->sync([&]{if(name.empty())s->keyboard.clear();else if(down)s->keyboard.insert(name);else s->keyboard.erase(name);});}
void NWClassicDestroy(NWAresClassic *s){delete s;}
void NWClassicFrame(NWAresClassic *s){s->sync([s]{s->samples.clear();
#if NW_COLLECTION_N64
    s->followScale();
#endif
    s->root->run();if(s->videoHoldFrames)s->videoHoldFrames--;s->mixAudio();});}
void NWClassicKeys(NWAresClassic *s,uint16_t keys){s->sync([=]{
    s->keys=keys;
#if NW_COLLECTION_N64
    if(!keys)s->analogX=s->analogY=0;
#endif
});}
#if NW_COLLECTION_N64
void NWClassicAnalog(NWAresClassic *s,int16_t x,int16_t y){s->sync([=]{s->analogX=x;s->analogY=y;});}
#endif
uint64_t NWClassicVideoCount(NWAresClassic *s){return s->videoCount;}
unsigned NWClassicWidth(NWAresClassic *s){return s->width;}
unsigned NWClassicHeight(NWAresClassic *s){return s->height;}
double NWClassicFrameRate(NWAresClassic *s){return s->rate;}
const uint32_t *NWClassicPixels(NWAresClassic *s){return s->pixels.data();}
void NWClassicAudio(NWAresClassic *s,void (*callback)(void*,int16_t,int16_t),void *context){
    for(size_t i=0;i+1<s->samples.size();i+=2)callback(context,s->samples[i],s->samples[i+1]);s->samples.clear();
}
int NWClassicBatterySave(NWAresClassic *s,const char *path){return s->sync([&]{
    if(s->system>=3)return s->saveRetroBattery(path);
    s->root->save();auto f=s->cartPak->read("save.ram");if(!f)return 0;
    std::vector<uint8_t> bytes(f->size());f->read(bytes.data(),bytes.size());return writeFile(path,bytes.data(),bytes.size());
});}
int NWClassicBatteryLoad(NWAresClassic *s,const char *path){return s->sync([&]{
    if(s->system>=3)return s->loadRetroBattery(path);
    auto f=s->cartPak->write("save.ram");auto bytes=readFile(path);
    if(!f || bytes.size()!=f->size())return -1;
    f->write(bytes.data(),bytes.size());
    auto slot=s->root->find<ares::Node::Port>("Cartridge Slot");slot->disconnect();slot->allocate();slot->connect();s->root->power();return 0;
});}
int NWClassicStateSave(NWAresClassic *s,const char *path){return s->sync([&]{
    if(s->system>=3)return s->saveRetroState(path);
    auto state=s->root->serialize(true);return writeFile(path,state.data(),state.size());
});}
int NWClassicSystem(NWAresClassic *s){return s->system;}
int NWClassicStateCheck(NWAresClassic *s,const char *path){return s->checkRetroState(path);}
int NWClassicStateLoad(NWAresClassic *s,const char *path){return s->sync([&]{
    if(s->system>=3)return s->loadRetroState(path);
    auto bytes=readFile(path);if(bytes.size()<16 || bytes.size()>32*1024*1024)return -1;
    serializer state(bytes.data(),bytes.size());return s->root->unserialize(state)?0:-1;
});}
