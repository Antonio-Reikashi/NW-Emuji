#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <thread>
#include <atomic>
#include <fstream>
#include <ares/ares.hpp>
#include <sfc/sfc.hpp>
#include "NWAresSNES.h"
#include "NWAresOwnership.hpp"
#include "AresSupport/MIAAnalyzer.inc"

extern "C" bool NWTakeMemoryROM(const char *path,uint8_t **data,size_t *size,bool take);
static std::vector<uint8_t> readFile(const char *path) {
    uint8_t *memory;size_t size;
    if(NWTakeMemoryROM(path,&memory,&size,false))return {memory,memory+size};
    std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};
}
static int writeFile(const char *path,const uint8_t *bytes,size_t size) {
    FILE *f=fopen(path,"wb");if(!f)return -1;
    bool ok=fwrite(bytes,1,size,f)==size;return fclose(f)==0 && ok ? 0:-1;
}
static int analyze(NWAnalyze::SuperFamicom& cart,const uint8_t *data,size_t size,string& manifest) {
    if(!data || size<32768 || size>8*1024*1024+512)return -1;
    cart.rom.assign(data,data+size);cart.location="Cartridge.sfc";
    manifest=cart.analyze(cart.rom);
    if(!manifest || !cart.scoreHeader(cart.headerAddress))return -1;
    auto board=cart.board();
    for(auto prefix:{"NEC-","EXNEC-","ARM-","HITACHI-","GB-","BS-","ST-"})
        if(board.beginsWith(prefix))return -2;
    return 0;
}
int NWSNESValidate(const uint8_t *data,size_t size) {
    NWAnalyze::SuperFamicom cart;string manifest;return analyze(cart,data,size,manifest);
}

struct NWAresSNES:ares::Platform {
    std::thread worker;
    std::mutex mutex;
    std::condition_variable condition;
    std::deque<std::function<void()>> jobs;
    bool stopping=false;
    ares::Node::System root;
    std::shared_ptr<vfs::directory> systemPak,cartPak;
    std::vector<uint32_t> pixels=std::vector<uint32_t>(1024*576);
    std::vector<int16_t> samples;
    unsigned width=256,height=224;
    double rate=60.0988;
    uint16_t keys=0;
    NWAresSNES() {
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
    ~NWAresSNES() {
        sync([this]{if(root)root->unload();root.reset();ares::platform=nullptr;});
        {std::lock_guard lock(mutex);stopping=true;}condition.notify_one();worker.join();nwAresOccupied=false;
    }
    auto pak(ares::Node::Object node)->std::shared_ptr<vfs::directory> override {
        return node->name()=="Super Famicom" ? systemPak:cartPak;
    }
    auto video(ares::Node::Video::Screen,const u32 *data,u32 pitch,u32 w,u32 h)->void override {
        unsigned repeat=w>=512 && h<=288 ? 2:1;
        if(w>1024 || h*repeat>576)return;width=w;height=h*repeat;
        for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++) {
            auto rgb=data[y*(pitch/4)+x];auto pixel=0xff000000u | (rgb&255)<<16 | (rgb&0xff00) | (rgb>>16&255);
            for(unsigned row=0;row<repeat;row++)pixels[(y*repeat+row)*w+x]=pixel;
        }
    }
    auto refreshRateHint(double fps)->void override {if(fps>40 && fps<70)rate=fps;}
    auto attach(ares::Node::Object node)->void override {
        if(auto stream=node->cast<ares::Node::Audio::Stream>())stream->setResamplerFrequency(48000);
        if(auto screen=node->cast<ares::Node::Video::Screen>())screen->setOverscan(false);
    }
    auto audio(ares::Node::Audio::Stream stream)->void override {
        double values[8]={};while(stream->pending()) {
            auto channels=stream->read(values);if(samples.size()>96000)continue;
            for(int c=0;c<2;c++)samples.push_back((int16_t)std::clamp(values[channels>1?c:0]*32767.0,-32768.0,32767.0));
        }
    }
    auto input(ares::Node::Input::Input node)->void override {
        if(auto button=node->cast<ares::Node::Input::Button>()) {
            const char *names[]={"Right","Left","Up","Down","A","B","Select","Start","L","R","X","Y"};
            uint16_t value=0;for(int i=0;i<12;i++)if(button->name()==names[i])value=(keys>>i)&1;
            button->setValue(value);
        }
    }
    bool load(const char *romPath,const char *boardsPath) {
        auto rom=readFile(romPath),boards=readFile(boardsPath);
        NWAnalyze::SuperFamicom cart;string manifest;
        if(analyze(cart,rom.data(),rom.size(),manifest)!=0 || boards.empty())return false;
        systemPak=std::make_shared<vfs::directory>();cartPak=std::make_shared<vfs::directory>();
        const uint8_t ipl[]={
            #include "../../Vendor/romdev-spc700/romdev_iplrom.h"
        };
        static_assert(sizeof(ipl)==64);
        systemPak->append("ipl.rom",std::span<const u8>{ipl});
        systemPak->append("boards.bml",std::span<const u8>{boards});
        auto doc=BML::unserialize(manifest);auto region=cart.videoRegion();
        cartPak->setAttribute("title",cart.label());cartPak->setAttribute("board",cart.board());
        cartPak->setAttribute("region",region);cartPak->append("manifest.bml",manifest);
        size_t offset=0;
        for(auto memory:doc.find("game/board/memory")) {
            auto kind=memory["type"].string();string name;
            if(auto arch=memory["architecture"].string())name.append(arch.downcase(),".");
            name.append(memory["content"].string().downcase(),".",kind.downcase());
            auto size=memory["size"].natural();if(size>16*1024*1024)return false;
            if(kind=="rom") {
                if(offset+size>cart.rom.size())return false;
                cartPak->append(name,std::span<const u8>{cart.rom.data()+offset,(size_t)size});offset+=size;
            } else if(kind=="ram" || kind=="rtc")cartPak->append(name,size);
        }
        if(auto oscillator=doc["game/board/oscillator/frequency"])cartPak->setAttribute("oscillator",oscillator.string());
        ares::platform=this;
        ares::SuperFamicom::option("Pixel Accuracy","false");
        ares::SuperFamicom::option("Deterministic Entropy","true");
        if(!ares::SuperFamicom::load(root,region=="PAL" ? "[Nintendo] Super Famicom (PAL)":"[Nintendo] Super Famicom (NTSC)"))return false;
        auto slot=root->find<ares::Node::Port>("Cartridge Slot");if(!slot)return false;
        slot->allocate();slot->connect();
        auto port=root->find<ares::Node::Port>("Controller Port 1");if(!port)return false;
        port->allocate("Gamepad");port->connect();root->power();return true;
    }
};
NWAresSNES *NWSNESCreate(const char *rom,const char *boards) {
    bool expected=false;if(!nwAresOccupied.compare_exchange_strong(expected,true))return nullptr;
    auto s=new NWAresSNES;
    if(!s->sync([&]{return s->load(rom,boards);})){delete s;return nullptr;}return s;
}
void NWSNESDestroy(NWAresSNES *s){delete s;}
void NWSNESFrame(NWAresSNES *s){s->sync([s]{s->samples.clear();s->root->run();
#if defined(NW_SNES_DIAGNOSTICS)
    static unsigned frame=0;if(++frame%120==0)fprintf(stderr,"cpu=%x smp=%x ports=%02x/%02x cpuports=%02x/%02x rom=%u blank=%u brightness=%u\n",(unsigned)ares::SuperFamicom::cpu.r.pc.d,(unsigned)ares::SuperFamicom::smp.r.pc.w,(unsigned)ares::SuperFamicom::smp.portRead(0),(unsigned)ares::SuperFamicom::smp.portRead(1),(unsigned)ares::SuperFamicom::dsp.apuram[0xf4],(unsigned)ares::SuperFamicom::dsp.apuram[0xf5],(unsigned)ares::SuperFamicom::cartridge.rom.size(),(unsigned)ares::SuperFamicom::ppuPerformanceImpl.io.displayDisable,(unsigned)ares::SuperFamicom::ppuPerformanceImpl.io.displayBrightness);
#endif
});}
void NWSNESKeys(NWAresSNES *s,uint16_t keys){s->sync([=]{s->keys=keys;});}
unsigned NWSNESWidth(NWAresSNES *s){return s->width;}
unsigned NWSNESHeight(NWAresSNES *s){return s->height;}
double NWSNESFrameRate(NWAresSNES *s){return s->rate;}
const uint32_t *NWSNESPixels(NWAresSNES *s){return s->pixels.data();}
void NWSNESAudio(NWAresSNES *s,void (*callback)(void*,int16_t,int16_t),void *context){
    for(size_t i=0;i+1<s->samples.size();i+=2)callback(context,s->samples[i],s->samples[i+1]);s->samples.clear();
}
int NWSNESBatterySave(NWAresSNES *s,const char *path){return s->sync([&]{
    s->root->save();auto f=s->cartPak->read("save.ram");if(!f)return 0;
    std::vector<uint8_t> bytes(f->size());f->read(bytes.data(),bytes.size());return writeFile(path,bytes.data(),bytes.size());
});}
int NWSNESBatteryLoad(NWAresSNES *s,const char *path){return s->sync([&]{
    auto f=s->cartPak->write("save.ram");auto bytes=readFile(path);
    if(!f || bytes.size()!=f->size())return -1;
    f->write(bytes.data(),bytes.size());
    auto slot=s->root->find<ares::Node::Port>("Cartridge Slot");slot->disconnect();slot->allocate();slot->connect();s->root->power();return 0;
});}
int NWSNESStateSave(NWAresSNES *s,const char *path){return s->sync([&]{
    auto state=s->root->serialize(true);return writeFile(path,state.data(),state.size());
});}
int NWSNESStateLoad(NWAresSNES *s,const char *path){return s->sync([&]{
    auto bytes=readFile(path);if(bytes.size()<550 || bytes.size()>32*1024*1024)return -1;
    serializer state(bytes.data(),bytes.size());return s->root->unserialize(state)?0:-1;
});}
