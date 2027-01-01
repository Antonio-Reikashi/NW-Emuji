#include <ps1/ps1.hpp>
#include <nall/cd.hpp>
#include "NWAresPS1.h"
#include "NWPS1Chd.hpp"
#include "NWPS1Chd.h"
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <future>
#include <thread>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <functional>
#include <fstream>
#include <map>
#include <array>
#include <cmath>
namespace ares::PlayStation {auto load(Node::System&, string)->bool; auto option(string,string)->bool;}

static std::vector<uint8_t> readFile(const char *path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static int writeFile(const char *path,const uint8_t *bytes,size_t size){FILE *f=fopen(path,"wb");if(!f)return -1;bool ok=fwrite(bytes,1,size,f)==size;return fclose(f)==0&&ok?0:-1;}

static constexpr u32 ChunkSectors=256,ChunkSlots=24;
struct HostTrack { u8 number, audio; s32 index0, index1; };

struct DiscFile {
  int fd;
  u64 length;
  DiscFile(int fd, u64 length): fd(fd), length(length) {}
  DiscFile(const DiscFile&) = delete;
  ~DiscFile() { close(fd); }
};

struct LazyDisc : vfs::file {
  std::vector<std::unique_ptr<DiscFile>> files;
  std::unique_ptr<ChdDisc> chd;
  u32 sectorSize=2352,dataSectors=0; u64 total=0,position=0; s64 cached=-1; bool cachedData=false;
  std::vector<u8> subchannel,chunkBytes; s32 owner[ChunkSlots]; u32 used[ChunkSlots]; u32 tick=0; u8 sector[2448];
  static constexpr u64 DiscLimit=100ull*60*75*2352;
  bool open(const char *layoutPath){
    std::ifstream layout(layoutPath);
    u32 size=0, partCount=0, trackCount=0;
    if(!(layout>>size>>partCount>>trackCount) || !partCount || partCount>99 || trackCount>99 ||
       (size!=2048 && size!=2352)) return false;
    auto folder=std::filesystem::path(layoutPath).parent_path();
    u64 bytes=0;
    const auto set=folder/"discs.nwdiscs";
    if(std::filesystem::exists(set)){
      const std::string name=std::filesystem::path(layoutPath).filename().string();
      const uint32_t number=name=="layout.txt" ? 1 : uint32_t(std::atoi(name.c_str()+std::min<size_t>(6,name.size())));
      uint64_t offset=0,length=0;
      if(!number || NWPS1SetDisc(set.c_str(),number,&offset,&length)) return false;
      chd=std::make_unique<ChdDisc>();
      if(!chd->open(set.c_str(),offset,length) || chd->sectorBytes!=size || chd->sectors*size>DiscLimit) return false;
      bytes=chd->sectors*size;
      partCount=0;
    }
    else if(std::filesystem::exists(folder/"disc.chd")){
      chd=std::make_unique<ChdDisc>();
      if(!chd->open((folder/"disc.chd").c_str()) || chd->sectorBytes!=size || chd->sectors*size>DiscLimit) return false;
      bytes=chd->sectors*size;
      partCount=0;
    }
    for(u32 i=0;i<partCount;i++){
      auto path=folder/("part"+std::to_string(i));
      int fd=::open(path.c_str(),O_RDONLY|O_NOFOLLOW);
      if(fd<0) return false;
      struct stat info{};
      if(fstat(fd,&info)<0 || !S_ISREG(info.st_mode) || info.st_size<=0 || info.st_size%size ||
         u64(info.st_size)>DiscLimit-bytes){ close(fd); return false; }
      files.push_back(std::make_unique<DiscFile>(fd,info.st_size));
      bytes+=info.st_size;
    }
    std::vector<HostTrack> tracks;
    int previousNumber=0,previousIndex=-1;
    for(u32 i=0;i<trackCount;i++){
      int number,audio,index0,index1;
      if(!(layout>>number>>audio>>index0>>index1) || number<=previousNumber || number>99 ||
         (audio!=0 && audio!=1) || (!i && (audio || index1!=0)) ||
         index0<=previousIndex || index1<index0 || u64(index1)>=bytes/size) return false;
      tracks.push_back({u8(number),u8(audio),index0,index1});
      previousNumber=number; previousIndex=index1;
    }
    sectorSize=size;if(sectorSize!=2352&&sectorSize!=2048)return false;
    if(!bytes||bytes%sectorSize)return false;dataSectors=bytes/sectorSize;
    chunkBytes.resize((size_t)ChunkSectors*sectorSize*ChunkSlots);for(auto& o:owner)o=-1;for(auto& u:used)u=0;
    CD::Session session;
    session.leadIn.lba=-(CD::LeadInSectors+CD::Track1Pregap);session.leadIn.end=-CD::Track1Pregap-1;
    if(tracks.empty()||sectorSize==2048){tracks.clear();tracks.push_back({1,0,0,0});}
    for(size_t t=0;t<tracks.size();t++){
      auto& h=tracks[t];if(h.number<1||h.number>99)return false;
      s32 end=(t+1<tracks.size()?tracks[t+1].index0:(s32)dataSectors)-1;
      auto& track=session.tracks[h.number];track.control=h.audio?0b0000:0b0100;
      if(t==0){track.indices[0].lba=-CD::Track1Pregap;track.indices[0].end=-1;}
      else if(h.index0<h.index1){track.indices[0].lba=h.index0;track.indices[0].end=h.index1-1;}
      track.indices[1].lba=h.index1;track.indices[1].end=end;
      track.firstIndex=track.indices[0]?0:1;track.lastIndex=1;
    }
    session.firstTrack=tracks.front().number;session.lastTrack=tracks.back().number;
    session.leadOut.lba=dataSectors;session.leadOut.end=dataSectors+CD::LeadOutSectors-1;
    u32 sectors=CD::LeadInSectors+CD::LBAtoABA(dataSectors)+CD::LeadOutSectors;
    subchannel=session.encode(sectors);if(subchannel.empty())return false;
    total=2448ull*sectors;return true;
  }
  auto data() const -> const u8* override {return nullptr;}
  auto data() -> u8* override {return nullptr;}
  auto size() const -> u64 override {return total;}
  auto offset() const -> u64 override {return position;}
  auto resize(u64) -> bool override {return false;}
  auto seek(s64 offset,vfs::index mode) -> void override {if(mode==vfs::index::absolute)position=offset;else position+=offset;}
  auto write(u8) -> void override {}
  void fill(u64 offset,u8 *target,size_t count) {
    memset(target,0,count);
    if(chd){
      for(u64 index=offset/sectorSize;count>=sectorSize;index++,target+=sectorSize,count-=sectorSize)
        if(!chd->read(index,target)) return;
      return;
    }
    for(auto& file:files){
      if(offset>=file->length){offset-=file->length;continue;}
      size_t remaining=std::min<u64>(count,file->length-offset);
      while(remaining){
        ssize_t got=pread(file->fd,target,remaining,offset);
        if(got<0 && errno==EINTR) continue;
        if(got<=0) return;
        offset+=got; target+=got; count-=got; remaining-=got;
      }
      if(!count) return;
      offset=0;
    }
  }
  void loadData(s64 index){
    memset(sector,0,2352);
    s64 lba=index-CD::LeadInSectors-CD::Track1Pregap;
    if(lba<0 || lba>=dataSectors)return;
    s32 chunk=lba/ChunkSectors;s32 slot=-1;
    for(u32 i=0;i<ChunkSlots;i++)if(owner[i]==chunk){slot=i;break;}
    if(slot<0){
      slot=0;for(u32 i=1;i<ChunkSlots;i++)if(used[i]<used[slot])slot=i;
      owner[slot]=chunk;
      u64 first=(u64)chunk*ChunkSectors;u32 count=std::min<u64>(ChunkSectors,dataSectors-first);
      fill(first*sectorSize,chunkBytes.data()+(size_t)slot*ChunkSectors*sectorSize,count*sectorSize);
    }
    used[slot]=++tick;
    const u8 *raw=chunkBytes.data()+(size_t)slot*ChunkSectors*sectorSize+(size_t)(lba%ChunkSectors)*sectorSize;
    if(sectorSize==2352){memcpy(sector,raw,2352);return;}
    for(u32 n=0;n<10;n++)sector[1+n]=255;
    auto msf=CD::MSF::fromLBA(lba);
    sector[12]=BCD::encode(msf.minute);sector[13]=BCD::encode(msf.second);sector[14]=BCD::encode(msf.frame);sector[15]=2;
    sector[18]=sector[22]=8;
    memcpy(sector+24,raw,2048);
    CD::EDC::create({sector+16,2056},{sector+2072,4});
    u8 header[4];memcpy(header,sector+12,4);memset(sector+12,0,4);
    CD::RSPC::encodeMode1({sector,2352});
    memcpy(sector+12,header,4);
  }
  void readSpan(u64 offset,std::span<u8> bytes){
    position=offset;size_t done=0;
    while(done<bytes.size()){
      if(position>=total){memset(bytes.data()+done,0,bytes.size()-done);return;}
      s64 index=position/2448;u32 at=position%2448;
      if(index!=cached){cached=index;cachedData=false;memcpy(sector+2352,subchannel.data()+index*96,96);}
      if(at<2352 && !cachedData){loadData(index);cachedData=true;}
      size_t n=std::min<size_t>(bytes.size()-done,2448-at);
      memcpy(bytes.data()+done,sector+at,n);done+=n;position+=n;
    }
  }
  auto read() -> u8 override {
    u8 byte;readSpan(position,{&byte,1});return byte;
  }
  string region(){
    u8 raw[2448];readSpan(2448ull*(CD::LeadInSectors+CD::Track1Pregap+4),{raw,2448});cached=-1;
    string text;text.resize(2352);memory::copy(text.get(),raw,2352);
    if(text.find("Sony Computer Entertainment Inc."))return "NTSC-J";
    if(text.find("Sony Computer Entertainment Amer"))return "NTSC-U";
    if(text.find("Sony Computer Entertainment of America"))return "NTSC-U";
    if(text.find("Sony Computer Entertainment Euro"))return "PAL";
    return "NTSC-U";
  }
};

static LazyDisc *currentDisc;

namespace ares::PlayStation {
auto nwDiscRead(VFS::File& file,u64 offset,std::span<u8> bytes)->void{
  if(currentDisc && file.get()==currentDisc)return currentDisc->readSpan(offset,bytes);
  file->seek(offset);file->read(bytes);
}
}

struct NWAresPS1 : ares::Platform {
  ares::Node::System root;
  std::shared_ptr<vfs::directory> systemPak,discPak,cardPak,emptyPak;
  std::shared_ptr<LazyDisc> disc;
  string region;
  std::vector<uint32_t> pixels=std::vector<uint32_t>(1024*576);
  std::vector<int16_t> samples;
  std::map<void*,std::vector<std::array<double,2>>> audioStreams;
  unsigned width=320,height=240;double rate=59.94;uint32_t keys=0;
  int16_t sticks[4]={};
  std::atomic<int> analog{0};
  std::mutex mutex;
  std::condition_variable ready;
  std::function<void()> pending;
  bool stopping=false;
  std::thread worker{[this] {
    for(;;) {
      std::unique_lock lock(mutex);
      ready.wait(lock,[this]{ return stopping || pending; });
      if(stopping) return;
      std::function<void()> job;
      job.swap(pending);
      lock.unlock();
      job();
    }
  }};
  template<class F> auto sync(F f) -> decltype(f()) {
    auto task=std::make_shared<std::packaged_task<decltype(f())()>>(std::move(f));
    auto result=task->get_future();
    { std::lock_guard lock(mutex); pending=[task]{ (*task)(); }; }
    ready.notify_one();
    return result.get();
  }
  ~NWAresPS1(){
    sync([this]{ if(root) root->unload(); root.reset(); currentDisc=nullptr; ares::platform=nullptr; });
    { std::lock_guard lock(mutex); stopping=true; }
    ready.notify_one();
    worker.join();
  }
  auto pak(ares::Node::Object node)->std::shared_ptr<vfs::directory> override {
    if(node==root)return systemPak;
    if(node->name()=="PlayStation Disc")return discPak;
    if(node->name()=="Memory Card")return cardPak;
    return emptyPak;
  }
  auto video(ares::Node::Video::Screen screen,const u32 *data,u32 pitch,u32 w,u32 h)->void override {
    if(!w||!h||w>1024||h>576)return;width=w;height=h;
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){auto rgb=data[y*(pitch/4)+x];pixels[y*w+x]=0xff000000u|(rgb&255)<<16|(rgb&0xff00)|(rgb>>16&255);}
  }
  auto refreshRateHint(double fps)->void override {if(fps>40&&fps<100)rate=fps;}
  auto attach(ares::Node::Object node)->void override {
    if(auto stream=node->cast<ares::Node::Audio::Stream>())stream->setResamplerFrequency(48000);
    if(auto screen=node->cast<ares::Node::Video::Screen>())screen->setOverscan(false);
  }
  auto audio(ares::Node::Audio::Stream stream)->void override {
    auto& output=audioStreams[stream.get()];double values[8]={};
    while(stream->pending()){auto channels=stream->read(values);if(output.size()<48000)output.push_back({values[0],values[channels>1?1:0]});}
  }
  void mixAudio(){
    size_t frames=0;for(auto& [stream,values]:audioStreams)frames=std::max(frames,values.size());
    samples.clear();samples.reserve(frames*2);
    for(size_t i=0;i<frames;i++)for(int channel=0;channel<2;channel++){
      double value=0;for(auto& [stream,values]:audioStreams)if(i<values.size())value+=values[i][channel];
      samples.push_back((int16_t)std::clamp(value*32767.0,-32768.0,32767.0));
    }
    for(auto& [stream,values]:audioStreams)values.clear();
  }
  auto input(ares::Node::Input::Input node)->void override {
    if(auto button=node->cast<ares::Node::Input::Button>()){
      static const char *names[]={"Right","Left","Up","Down","Cross","Circle","Select","Start","L1","R1","Square","Triangle","R2","L2","L3","R3"};
      bool value=false;for(int i=0;i<16;i++)if(button->name()==names[i])value=(keys>>i)&1;
      button->setValue(value);
    }else if(auto axis=node->cast<ares::Node::Input::Axis>()){
      static const char *names[]={"L-Stick X","L-Stick Y","R-Stick X","R-Stick Y"};
      for(int i=0;i<4;i++)if(axis->name()==names[i])axis->setValue(std::max<int>(-32767,sticks[i]));
    }
  }
  auto controller() -> ares::PlayStation::DualShock* {
    return dynamic_cast<ares::PlayStation::DualShock*>(ares::PlayStation::controllerPort1.device.get());
  }
  void insert(std::shared_ptr<LazyDisc> next){
    discPak=std::make_shared<vfs::directory>();
    discPak->setAttribute("title","Disc");discPak->setAttribute("region",region);
    discPak->append("cd.rom",next);
  }
  bool load(const char *layout,const char *firmware){
    auto bios=readFile(firmware);if(bios.size()!=512*1024)return false;
    disc=std::make_shared<LazyDisc>();if(!disc->open(layout))return false;
    currentDisc=disc.get();
    region=disc->region();
    systemPak=std::make_shared<vfs::directory>();
    cardPak=std::make_shared<vfs::directory>();emptyPak=std::make_shared<vfs::directory>();
    systemPak->append("bios.rom",std::span<const u8>{bios});
    insert(disc);
    cardPak->append("save.card",128*1024);
    ares::platform=this;
    ares::PlayStation::option("Homebrew Mode","true");
    if(!ares::PlayStation::load(root,{"[Sony] PlayStation (",region,")"}))return false;
    if(auto port=root->find<ares::Node::Port>("PlayStation/Disc Tray")){port->allocate();port->connect();}else return false;
    if(auto port=root->find<ares::Node::Port>("Controller Port 1")){port->allocate("DualShock");port->connect();}
    if(auto port=root->find<ares::Node::Port>("Memory Card Port 1")){port->allocate("Memory Card");port->connect();}
    root->power();
    std::memset(ares::PlayStation::gpu.vram.data,0,ares::PlayStation::gpu.vram.size);
    return true;
  }
};

static NWAresPS1 *ps1;
static std::atomic_flag occupied;
#if NW_FRAME_ONCE
static u32 nwColor15[32768];static bool nwColor15Ready;
extern "C" unsigned NWGBResolution(void);
namespace ares::PlayStation {
auto nwFineScale()->u32{return NWGBResolution();}
auto nwPresentPicture(const u32* input,u32 pitch,u32 viewX,u32 viewY,u32 w,u32 h)->void{
  if(!ps1||!w||!h||w>4096||h>4096)return;
  if(ps1->pixels.size()<size_t(w)*h)ps1->pixels.resize(size_t(w)*h);
  ps1->width=w;ps1->height=h;
  u32 *out=ps1->pixels.data();
  for(u32 y=0;y<h;y++){
    const u32 *row=input+(viewY+y)*pitch+viewX;
    for(u32 x=0;x<w;x++)out[y*w+x]=0xff000000u|row[x];
  }
}
auto nwPresentFrame(ares::Core::Video::Screen& screen,const u32* input,u32 pitch,u32 viewX,u32 viewY,u32 w,u32 h)->void{
  if(!ps1||!w||!h||w>1024||h>576)return;
  if(!nwColor15Ready){
    for(u32 i=0;i<32768;i++){u32 rgb=screen.lookupPalette((1<<24)|i);nwColor15[i]=0xff000000u|(rgb&255)<<16|(rgb&0xff00)|(rgb>>16&255);}
    nwColor15Ready=true;
  }
  ps1->width=w;ps1->height=h;
  u32 *out=ps1->pixels.data();
  for(u32 y=0;y<h;y++){
    const u32 *row=input+((viewY+y)&~1u)*pitch+viewX;
    for(u32 x=0;x<w;x++){u32 c=row[x];out[y*w+x]=c<(1u<<24)?0xff000000u|c:nwColor15[c&0x7fff];}
  }
}
}
#endif

NWAresPS1 *NWPS1Create(const char *layout,const char *firmware){
  if(occupied.test_and_set()) return nullptr;
  auto session=std::make_unique<NWAresPS1>();
  ps1=session.get();
  if(!session->sync([&]{return session->load(layout,firmware);})){
    session.reset(); ps1=nullptr; occupied.clear(); return nullptr;
  }
  return session.release();
}
void NWPS1Destroy(NWAresPS1 *session) {
  delete session; ps1=nullptr; occupied.clear();
}
void NWPS1Frame(NWAresPS1 *session,void (*sample)(void *,int16_t,int16_t),void *context){
  session->sync([&]{session->root->run();session->mixAudio();if(auto pad=session->controller())session->analog=pad->analogMode?1:0;});
  for(size_t i=0;i+1<session->samples.size();i+=2)
    sample(context,session->samples[i],session->samples[i+1]);
}
int NWPS1OpenTray(NWAresPS1 *s){
  return s->sync([&]{
    auto port=s->root->find<ares::Node::Port>("PlayStation/Disc Tray");
    if(!port)return -1;
    if(port->connected())port->disconnect();
    currentDisc=nullptr;
    return 0;
  });
}
int NWPS1CloseTray(NWAresPS1 *s,const char *layout){
  return s->sync([&]{
    auto port=s->root->find<ares::Node::Port>("PlayStation/Disc Tray");
    if(!port)return -1;
    if(port->connected())return 0;
    auto next=s->disc;
    bool changed=!layout;
    if(layout){
      auto other=std::make_shared<LazyDisc>();
      if(other->open(layout)){next=other;changed=true;}
    }
    s->disc=next;
    currentDisc=next.get();
    s->insert(next);
    port->allocate();
    port->connect();
    return changed?0:-1;
  });
}
int NWPS1TrayOpen(NWAresPS1 *s){
  return s->sync([&]{
    auto port=s->root->find<ares::Node::Port>("PlayStation/Disc Tray");
    return port && !port->connected() ? 1 : 0;
  });
}
void NWPS1Keys(NWAresPS1 *s,uint16_t keys){s->keys=keys;}
void NWPS1Sticks(NWAresPS1 *s,int right,int16_t x,int16_t y){s->sticks[right?2:0]=x;s->sticks[right?3:1]=y;}
int NWPS1Analog(NWAresPS1 *s){return s->analog;}
int NWPS1SetAnalog(NWAresPS1 *s,int analog){
  return s->sync([&]{
    auto pad=s->controller();
    if(!pad)return -1;
    if(bool(pad->analogMode)!=bool(analog) && !pad->toggleAnalog())return -1;
    s->analog=pad->analogMode?1:0;
    return 0;
  });
}
struct PadTrailer { char mark[4]; u8 version,analog,locked,config,rumble,map[6],end; };
static_assert(sizeof(PadTrailer)==16);
unsigned NWPS1Width(NWAresPS1 *s){return s->width;}
unsigned NWPS1Height(NWAresPS1 *s){return s->height;}
double NWPS1Rate(NWAresPS1 *s){return s->rate;}
const uint32_t *NWPS1Pixels(NWAresPS1 *s){return s->pixels.data();}
int NWPS1Save(NWAresPS1 *s,const char *path,int state){
  return s->sync([&]{
    if(state){
      if(ares::PlayStation::mdec.io.mode!=ares::PlayStation::MDEC::Mode::Idle)return -2;
      auto data=s->root->serialize(true);
      std::vector<u8> bytes(data.data(),data.data()+data.size());
      if(auto pad=s->controller()){
        PadTrailer t{{'N','W','D','S'},1,(u8)pad->analogMode,(u8)pad->analogLocked,(u8)pad->configMode,(u8)pad->newRumbleMode,{},0};
        for(u32 i=0;i<6;i++)t.map[i]=pad->rumbleConfig[i];
        auto from=(const u8*)&t;
        bytes.insert(bytes.end(),from,from+sizeof(t));
      }
      return writeFile(path,bytes.data(),bytes.size());
    }
    s->root->save();
    auto card=s->cardPak->read("save.card");
    if(!card)return -1;
    std::vector<uint8_t> data(card->size());
    card->read(data.data(),data.size());
    return writeFile(path,data.data(),data.size());
  });
}
int NWPS1Load(NWAresPS1 *s,const char *path,int state){
  return s->sync([&]{
    auto bytes=readFile(path);
    if(state){
      if(bytes.size()<16 || bytes.size()>32*1024*1024)return -1;
      serializer data(bytes.data(),bytes.size());
      if(!s->root->unserialize(data))return -1;
      if(auto pad=s->controller()){
        PadTrailer t;
        memcpy(&t,bytes.data()+bytes.size()-sizeof(t),sizeof(t));
        bool known=!memcmp(t.mark,"NWDS",4) && t.version==1;
        pad->reset();
        pad->analogMode=known && t.analog;pad->analogLocked=known && t.locked;
        pad->configMode=known && t.config;pad->newRumbleMode=known && t.rumble;
        for(u32 i=0;i<6;i++)pad->rumbleConfig[i]=known?t.map[i]:0xff;
        s->analog=pad->analogMode?1:0;
      }
      return 0;
    }
    auto port=s->root->find<ares::Node::Port>("Memory Card Port 1");
    if(!port || bytes.size()!=128*1024)return -1;
    if(port->connected())port->disconnect();
    auto card=s->cardPak->write("save.card");
    if(!card || bytes.size()!=card->size())return -1;
    card->write(bytes.data(),bytes.size());
    card->setAttribute("loaded",true);
    port->allocate("Memory Card");
    port->connect();
    return 0;
  });
}
