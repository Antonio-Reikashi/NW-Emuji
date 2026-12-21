// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <libchdr/chd.h>
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <utility>
#include <vector>

struct ChdWindow {
  int fd; uint64_t offset,size,position=0;
  static uint64_t length(core_file *f){ return static_cast<ChdWindow*>(f->argp)->size; }
  static size_t read(void *to,size_t size,size_t count,core_file *f){
    auto *w=static_cast<ChdWindow*>(f->argp);
    if(!size || w->position>=w->size) return 0;
    uint64_t want=std::min<uint64_t>(uint64_t(size)*count,w->size-w->position),done=0;
    while(done<want){
      const ssize_t got=pread(w->fd,static_cast<uint8_t*>(to)+done,size_t(want-done),off_t(w->offset+w->position+done));
      if(got<0 && errno==EINTR) continue;
      if(got<=0) break;
      done+=uint64_t(got);
    }
    w->position+=done;
    return size_t(done/size);
  }
  static int seek(core_file *f,int64_t offset,int whence){
    auto *w=static_cast<ChdWindow*>(f->argp);
    const int64_t base=whence==SEEK_SET ? 0 : whence==SEEK_CUR ? int64_t(w->position) : int64_t(w->size);
    if(base+offset<0) return -1;
    w->position=uint64_t(base+offset);
    return 0;
  }
  static int close(core_file *f){
    auto *w=static_cast<ChdWindow*>(f->argp);
    ::close(w->fd); delete w; delete f;
    return 0;
  }
  static chd_error open(const char *path,uint64_t offset,uint64_t size,chd_file **chd){
    if(!size) return chd_open(path,CHD_OPEN_READ,nullptr,chd);
    const int fd=::open(path,O_RDONLY|O_NOFOLLOW);
    if(fd<0) return CHDERR_FILE_NOT_FOUND;
    auto *file=new core_file{new ChdWindow{fd,offset,size},length,read,close,seek};
    return chd_open_core_file(file,CHD_OPEN_READ,nullptr,chd);
  }
};

struct ChdDisc {
  chd_file *chd=nullptr;
  uint32_t hunkBytes=0,sectorBytes=2352; int64_t hunkIndex=-1; std::vector<uint8_t> hunk;
  struct Span { uint64_t firstSector,count,firstFrame; bool audio; uint32_t number,pregap; };
  std::vector<Span> spans; uint64_t sectors=0;
  ChdDisc()=default;
  ChdDisc(const ChdDisc&)=delete;
  ~ChdDisc(){ if(chd) chd_close(chd); }
  bool open(const char *path,uint64_t offset=0,uint64_t size=0){
    if(ChdWindow::open(path,offset,size,&chd)!=CHDERR_NONE || !chd) return false;
    const chd_header *h=chd_get_header(chd);
    if(!h || h->unitbytes!=2448 || !h->hunkbytes || h->hunkbytes%2448) return false;
    hunkBytes=h->hunkbytes; hunk.resize(hunkBytes);
    uint64_t frame=0;
    for(uint32_t i=0;i<99;i++){
      char text[256]={}; uint32_t length=0;
      if(chd_get_metadata(chd,CDROM_TRACK_METADATA2_TAG,i,text,sizeof(text)-1,&length,nullptr,nullptr)!=CHDERR_NONE) break;
      int number=0,frames=0,pregap=0,postgap=0; char type[32]={},subtype[32]={},pgtype[32]={},pgsub[32]={};
      if(std::sscanf(text,"TRACK:%d TYPE:%31s SUBTYPE:%31s FRAMES:%d PREGAP:%d PGTYPE:%31s PGSUB:%31s POSTGAP:%d",&number,type,subtype,&frames,&pregap,pgtype,pgsub,&postgap)!=8 || frames<=0) return false;
      const bool audio=!std::strcmp(type,"AUDIO");
      const uint32_t bytes=!std::strcmp(type,"MODE1") || !std::strcmp(type,"MODE2_FORM1") ? 2048 : 2352;
      if(i==0) sectorBytes=bytes;
      else if(bytes!=sectorBytes) return false;
      const uint32_t stored=pgtype[0]=='V' && pregap>0 && pregap<frames ? uint32_t(pregap) : 0;
      spans.push_back({sectors,uint64_t(frames),frame,audio,uint32_t(number),stored});
      sectors+=frames; frame+=frames; frame=(frame+3)/4*4;
    }
    return !spans.empty() && frame*2448<=h->logicalbytes;
  }
  bool read(uint64_t index,uint8_t *to){
    size_t span=0;
    while(span+1<spans.size() && index>=spans[span+1].firstSector) span++;
    const Span &s=spans[span];
    if(index<s.firstSector || index>=s.firstSector+s.count) return false;
    const uint64_t frame=s.firstFrame+(index-s.firstSector);
    const int64_t want=int64_t(frame*2448/hunkBytes);
    if(want!=hunkIndex){
      if(chd_read(chd,uint32_t(want),hunk.data())!=CHDERR_NONE){ hunkIndex=-1; return false; }
      hunkIndex=want;
    }
    const uint8_t *from=hunk.data()+(frame*2448)%hunkBytes;
    memcpy(to,from,sectorBytes);
    if(s.audio) for(uint32_t b=0;b+1<sectorBytes;b+=2) std::swap(to[b],to[b+1]);
    return true;
  }
};

