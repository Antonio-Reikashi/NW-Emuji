// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWPS1Chd.h"
#include "NWPS1Chd.hpp"
#include <sys/stat.h>
#include <zlib.h>
#include <filesystem>
#include <string>

static uint32_t le16(const uint8_t *p){ return uint32_t(p[0])|uint32_t(p[1])<<8; }
static uint32_t le32(const uint8_t *p){ return le16(p)|le16(p+2)<<16; }
static bool readAt(int fd,uint64_t offset,uint8_t *to,size_t count){
  while(count){
    const ssize_t got=pread(fd,to,count,off_t(offset));
    if(got<0 && errno==EINTR) continue;
    if(got<=0) return false;
    to+=got; offset+=uint64_t(got); count-=size_t(got);
  }
  return true;
}

extern "C" int NWPS1SetDisc(const char *path,uint32_t number,uint64_t *offset,uint64_t *size){
  const int fd=::open(path,O_RDONLY|O_NOFOLLOW);
  if(fd<0) return -1;
  struct Closer { int fd; ~Closer(){ ::close(fd); } } closer{fd};
  struct stat info{};
  if(fstat(fd,&info)<0 || !S_ISREG(info.st_mode) || info.st_size<22) return -1;
  const uint64_t length=uint64_t(info.st_size);
  const uint64_t tail=std::min<uint64_t>(length,65536+22);
  std::vector<uint8_t> end(tail);
  if(!readAt(fd,length-tail,end.data(),tail)) return -1;
  int64_t at=-1;
  for(int64_t i=int64_t(tail)-22;i>=0;i--)
    if(le32(&end[size_t(i)])==0x06054b50 && uint64_t(i)+22+le16(&end[size_t(i)+20])==tail){ at=i; break; }
  if(at<0) return -1;
  const uint8_t *record=&end[size_t(at)];
  const uint32_t entries=le16(record+10),directorySize=le32(record+12),directoryOffset=le32(record+16);
  if(entries==0xffff || directoryOffset==0xffffffffu || uint64_t(directoryOffset)+directorySize>length) return -1;
  std::vector<uint8_t> directory(directorySize);
  if(!readAt(fd,directoryOffset,directory.data(),directorySize)) return -1;
  const std::string want="disc"+std::to_string(number)+".chd";
  for(size_t p=0,n=0;n<entries;n++){
    if(p+46>directory.size() || le32(&directory[p])!=0x02014b50) return -1;
    const uint8_t *e=&directory[p];
    const uint32_t method=le16(e+10),packed=le32(e+20),unpacked=le32(e+24),nameLength=le16(e+28);
    const uint32_t extra=le16(e+30),comment=le16(e+32),local=le32(e+42),flags=le16(e+8);
    if(p+46+nameLength>directory.size()) return -1;
    const std::string name(reinterpret_cast<const char*>(e+46),nameLength);
    p+=46+nameLength+extra+comment;
    if(name!=want) continue;
    if(method!=0 || (flags&1) || packed!=unpacked || packed==0xffffffffu || local==0xffffffffu) return -1;
    uint8_t header[30];
    if(!readAt(fd,local,header,sizeof(header)) || le32(header)!=0x04034b50) return -1;
    const uint64_t data=uint64_t(local)+30+le16(header+26)+le16(header+28);
    if(data+packed>directoryOffset) return -1;
    *offset=data; *size=packed;
    return 0;
  }
  return -1;
}

struct NWPS1Chd {
  ChdDisc disc;
};

static void put16(std::vector<uint8_t> &out,uint32_t v){ out.push_back(uint8_t(v)); out.push_back(uint8_t(v>>8)); }
static void put32(std::vector<uint8_t> &out,uint32_t v){ put16(out,v&0xffff); put16(out,v>>16); }
static bool writeAll(int fd,const uint8_t *from,size_t count){
  while(count){
    const ssize_t done=write(fd,from,count);
    if(done<0 && errno==EINTR) continue;
    if(done<=0) return false;
    from+=done; count-=size_t(done);
  }
  return true;
}

extern "C" int NWPS1WriteSet(const char *const *discs,uint32_t count,const char *comment,const char *destination){
  const size_t commentLength=comment ? std::strlen(comment) : 0;
  if(!count || count>9 || commentLength>0xffff) return -1;
  const int out=::open(destination,O_WRONLY|O_CREAT|O_EXCL,0644);
  if(out<0) return -1;
  struct Entry { std::string name; uint32_t crc,size,offset; };
  std::vector<Entry> entries;
  std::vector<uint8_t> buffer(1<<20);
  uint64_t position=0;
  bool ok=true;
  for(uint32_t i=0;i<count && ok;i++){
    const int in=::open(discs[i],O_RDONLY|O_NOFOLLOW);
    struct stat info{};
    if(in<0 || fstat(in,&info)<0 || !S_ISREG(info.st_mode) || info.st_size<=0 ||
       position+30+16+uint64_t(info.st_size)>=0xffffffffull){ if(in>=0) ::close(in); ok=false; break; }
    Entry entry{"disc"+std::to_string(i+1)+".chd",0,uint32_t(info.st_size),uint32_t(position)};
    std::vector<uint8_t> header;
    put32(header,0x04034b50); put16(header,10); put16(header,0); put16(header,0); put16(header,0); put16(header,0x21);
    put32(header,0); put32(header,entry.size); put32(header,entry.size); put16(header,uint32_t(entry.name.size())); put16(header,0);
    header.insert(header.end(),entry.name.begin(),entry.name.end());
    ok=writeAll(out,header.data(),header.size());
    uLong crc=crc32(0,nullptr,0);
    for(uint64_t left=entry.size;ok && left;){
      const ssize_t got=read(in,buffer.data(),size_t(std::min<uint64_t>(left,buffer.size())));
      if(got<0 && errno==EINTR) continue;
      if(got<=0){ ok=false; break; }
      crc=crc32(crc,buffer.data(),uInt(got));
      ok=writeAll(out,buffer.data(),size_t(got));
      left-=uint64_t(got);
    }
    ::close(in);
    entry.crc=uint32_t(crc);
    uint8_t value[4]={uint8_t(crc),uint8_t(crc>>8),uint8_t(crc>>16),uint8_t(crc>>24)};
    ok=ok && pwrite(out,value,4,off_t(position+14))==4;
    position+=header.size()+entry.size;
    entries.push_back(entry);
  }
  if(ok){
    std::vector<uint8_t> directory;
    for(const auto &e:entries){
      put32(directory,0x02014b50); put16(directory,0x031e); put16(directory,10); put16(directory,0); put16(directory,0);
      put16(directory,0); put16(directory,0x21); put32(directory,e.crc); put32(directory,e.size); put32(directory,e.size);
      put16(directory,uint32_t(e.name.size())); put16(directory,0); put16(directory,0); put16(directory,0); put16(directory,0);
      put32(directory,0100644u<<16); put32(directory,e.offset);
      directory.insert(directory.end(),e.name.begin(),e.name.end());
    }
    std::vector<uint8_t> end;
    put32(end,0x06054b50); put16(end,0); put16(end,0); put16(end,uint32_t(entries.size())); put16(end,uint32_t(entries.size()));
    put32(end,uint32_t(directory.size())); put32(end,uint32_t(position)); put16(end,uint32_t(commentLength));
    if(commentLength) end.insert(end.end(),comment,comment+commentLength);
    ok=position+directory.size()+end.size()<0xffffffffull && writeAll(out,directory.data(),directory.size()) &&
       writeAll(out,end.data(),end.size()) && fsync(out)==0;
  }
  if(::close(out)!=0) ok=false;
  if(!ok) unlink(destination);
  return ok ? 0 : -1;
}

extern "C" NWPS1Chd *NWPS1ChdOpen(const char *path){ return NWPS1ChdOpenAt(path,0,0); }
extern "C" NWPS1Chd *NWPS1ChdOpenAt(const char *path,uint64_t offset,uint64_t size){
  auto *chd=new NWPS1Chd;
  if(!chd->disc.open(path,offset,size)){ delete chd; return nullptr; }
  return chd;
}
extern "C" void NWPS1ChdClose(NWPS1Chd *chd){ delete chd; }
extern "C" uint32_t NWPS1ChdSectorBytes(const NWPS1Chd *chd){ return chd->disc.sectorBytes; }
extern "C" uint64_t NWPS1ChdSectors(const NWPS1Chd *chd){ return chd->disc.sectors; }
extern "C" uint32_t NWPS1ChdTrackCount(const NWPS1Chd *chd){ return uint32_t(chd->disc.spans.size()); }
extern "C" int NWPS1ChdTrackAt(const NWPS1Chd *chd,uint32_t index,NWPS1ChdTrack *track){
  if(index>=chd->disc.spans.size()) return -1;
  const auto &s=chd->disc.spans[index];
  *track={s.number,s.audio ? 1 : 0,s.firstSector,uint32_t(s.count),s.pregap};
  return 0;
}
extern "C" int NWPS1ChdRead(NWPS1Chd *chd,uint64_t first,uint32_t count,uint8_t *to){
  for(uint32_t i=0;i<count;i++,to+=chd->disc.sectorBytes)
    if(!chd->disc.read(first+i,to)) return -1;
  return 0;
}
extern "C" int NWPS1ChdNote(const char *path,char *to,uint32_t capacity){ return NWPS1ChdNoteAt(path,0,0,to,capacity); }
extern "C" int NWPS1ChdNoteAt(const char *path,uint64_t offset,uint64_t size,char *to,uint32_t capacity){
  chd_file *chd=nullptr;
  if(!capacity || ChdWindow::open(path,offset,size,&chd)!=CHDERR_NONE || !chd) return -1;
  uint32_t length=0;
  const chd_error error=chd_get_metadata(chd,CHD_MAKE_TAG('N','W','E','J'),0,to,capacity-1,&length,nullptr,nullptr);
  chd_close(chd);
  if(error!=CHDERR_NONE || length>=capacity) return -1;
  to[length]=0;
  return int(length);
}
extern "C" int64_t NWPS1DiscBytes(const char *folder){
  auto path=std::filesystem::path(folder);
  if(std::filesystem::exists(path/"discs.nwdiscs")){
    const auto set=(path/"discs.nwdiscs").string();
    uint64_t offset=0,size=0;
    ChdDisc disc;
    if(NWPS1SetDisc(set.c_str(),1,&offset,&size) || !disc.open(set.c_str(),offset,size)) return -1;
    return int64_t(disc.sectors*disc.sectorBytes);
  }
  if(std::filesystem::exists(path/"disc.chd")){
    ChdDisc disc;
    return disc.open((path/"disc.chd").c_str()) ? int64_t(disc.sectors*disc.sectorBytes) : -1;
  }
  int64_t total=0;
  for(uint32_t i=0;i<99;i++){
    std::error_code error;
    auto size=std::filesystem::file_size(path/("part"+std::to_string(i)),error);
    if(error) return i ? total : -1;
    total+=int64_t(size);
  }
  return total;
}
