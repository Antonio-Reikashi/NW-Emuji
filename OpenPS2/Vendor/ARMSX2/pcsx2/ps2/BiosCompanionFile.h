// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <filesystem>
#include <initializer_list>
#include <string>
#include <vector>

namespace BiosCompanionFile {
enum class Status { Exact, UniqueCaseInsensitive, Missing, Ambiguous, Error };
struct Result { Status status;std::filesystem::path path;std::string error; };
inline std::string UTF8(const std::filesystem::path& path) {
    const auto bytes=path.u8string();return std::string(bytes.begin(),bytes.end());
}
inline std::string FoldName(const std::filesystem::path& path) {
    auto text=UTF8(path.filename());
    for(char& c:text)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
    return text;
}
struct NativeFilesystem {
    bool fileExists(const std::filesystem::path& path,std::error_code& ec) {return std::filesystem::is_regular_file(path,ec);}
    std::vector<std::filesystem::path> listDirectory(const std::filesystem::path& directory,std::error_code& ec) {
        namespace fs=std::filesystem;
        std::vector<fs::path> files;
        fs::directory_iterator at(directory,ec),end;
        if(ec)return files;
        for(;at!=end;at.increment(ec)) {
            if(ec)return {};
            const auto kind=at->symlink_status(ec);
            if(ec)return {};
            if(fs::is_regular_file(kind))files.push_back(at->path());
        }
        return files;
    }
};
template<class Filesystem> Result ResolveWith(std::initializer_list<std::filesystem::path> names,Filesystem& files) {
    namespace fs=std::filesystem;
    if(names.size()==0)return {Status::Error,{},"No BIOS companion filename was supplied"};
    std::error_code ec;
    const auto directory=names.begin()->parent_path();
    for(const auto& name:names)if(name.parent_path()!=directory)return {Status::Error,{},"BIOS companion lookup must remain in one directory"};
    for(const auto& name:names) {
        if(files.fileExists(name,ec))return {Status::Exact,name,{}};
        if(ec&&ec!=std::errc::no_such_file_or_directory&&ec!=std::errc::not_a_directory)return {Status::Error,{},ec.message()};
        ec.clear();
    }
    fs::path match;
    const auto candidates=files.listDirectory(directory,ec);
    if(ec) {
        if(ec==std::errc::no_such_file_or_directory)return {Status::Missing,{},{}};
        return {Status::Error,{},ec.message()};
    }
    for(const auto& candidate:candidates) {
        if(candidate.parent_path()!=directory)return {Status::Error,{},"BIOS companion fallback returned a different directory"};
        bool same=false;
        for(const auto& name:names)if(FoldName(candidate)==FoldName(name)){same=true;break;}
        if(!same)continue;
        if(!match.empty())return {Status::Ambiguous,{},"More than one BIOS companion filename matches without regard to case"};
        match=candidate;
    }
    if(ec)return {Status::Error,{},ec.message()};
    return match.empty()?Result{Status::Missing,{},{}}:Result{Status::UniqueCaseInsensitive,match,{}};
}
inline Result Resolve(std::initializer_list<std::filesystem::path> names) {
    NativeFilesystem files;return ResolveWith(names,files);
}
}
