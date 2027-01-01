// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <vector>
#include <unistd.h>
namespace nwvita::graphics {
using Bytes = std::vector<uint8_t>;
constexpr size_t max_file = 64 * 1024 * 1024, max_record = 2 * 1024 * 1024;
struct Writer {
    Bytes data;
    void u32(uint32_t v) { for(int i=0;i<4;++i) data.push_back(uint8_t(v>>(8*i))); }
    void blob(const void *p,size_t n) { if(n>max_record) throw std::runtime_error("graphics record too large"); u32(uint32_t(n)); if(n) {auto b=static_cast<const uint8_t*>(p);data.insert(data.end(),b,b+n);} }
};
struct Reader {
    const Bytes &data; size_t pos=0;
    uint32_t u32() { if(data.size()-pos<4) throw std::runtime_error("truncated graphics key");uint32_t v=0;for(int i=0;i<4;++i)v|=uint32_t(data[pos++])<<(8*i);return v; }
    Bytes blob() {size_t n=u32();if(n>max_record || n>data.size()-pos)throw std::runtime_error("bad graphics blob");Bytes b(data.begin()+pos,data.begin()+pos+n);pos+=n;return b;}
    void end() const {if(pos!=data.size())throw std::runtime_error("trailing graphics data");}
};
inline uint64_t checksum(const Bytes &b) {uint64_t h=14695981039346656037ULL;for(auto v:b){h^=v;h*=1099511628211ULL;}return h;}
inline void atomic_write(const std::filesystem::path &path,const Bytes &bytes) {
    static std::mutex mutex;const std::lock_guard lock(mutex);
    std::filesystem::create_directories(path.parent_path());
    auto pattern=path.string()+".pending-XXXXXX";std::vector<char> name(pattern.begin(),pattern.end());name.push_back(0);
    int fd=mkstemp(name.data());if(fd<0)throw std::runtime_error("graphics cache create failed");
    bool ok=true;size_t n=0;while(n<bytes.size()){auto w=::write(fd,bytes.data()+n,bytes.size()-n);if(w<=0){ok=false;break;}n+=w;}
    if(ok)ok=fsync(fd)==0; if(close(fd)!=0)ok=false;
    if(!ok || ::rename(name.data(),path.c_str())!=0){::unlink(name.data());throw std::runtime_error("graphics cache replace failed");}
}
inline void save(const std::filesystem::path &path,const Bytes &version,const std::vector<Bytes> &records) {
    if(records.size()>65536)throw std::runtime_error("too many graphics records");
    Writer w;w.u32(0x374b504e);w.u32(1);w.blob(version.data(),version.size());w.u32(uint32_t(records.size()));
    for(const auto &r:records){w.blob(r.data(),r.size());if(w.data.size()>max_file-8)throw std::runtime_error("graphics cache limit");}
    auto h=checksum(w.data);w.u32(uint32_t(h));w.u32(uint32_t(h>>32));atomic_write(path,w.data);
}
inline std::vector<Bytes> load(const std::filesystem::path &path,const Bytes &version) noexcept {
    try {
        std::error_code ec;auto size=std::filesystem::file_size(path,ec);if(ec||size<24||size>max_file)return {};
        Bytes b(size);std::ifstream in(path,std::ios::binary);if(!in.read(reinterpret_cast<char*>(b.data()),size))return {};
        Reader tail{b,size_t(size)-8};uint64_t h=tail.u32();h|=uint64_t(tail.u32())<<32;b.resize(size-8);if(checksum(b)!=h)return {};
        Reader r{b};if(r.u32()!=0x374b504e||r.u32()!=1||r.blob()!=version)return {};
        auto count=r.u32();if(count>65536)return {};std::vector<Bytes> out;out.reserve(count);
        while(count--)out.push_back(r.blob());r.end();return out;
    }catch(...){return {};}
}
}
