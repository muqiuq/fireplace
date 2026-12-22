#pragma once

// Small helpers for the tab-separated state files under ~/.fireplace.

#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>
#include <unistd.h>

namespace store {
inline long long now() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

inline long long number(const std::string& text,long long fallback=0) {
    long long value;
    auto end=text.data()+text.size();
    auto parsed=std::from_chars(text.data(),end,value);
    return parsed.ec==std::errc{} && parsed.ptr==end ? value : fallback;
}

// Fields may contain anything except tabs and line breaks. Encode those.
inline std::string encode(const std::string& value) {
    constexpr char hex[]="0123456789ABCDEF";
    std::string out;
    for (unsigned char c:value) {
        if (c=='%' || c<32 || c==127) {
            out+='%';
            out+=hex[c>>4];
            out+=hex[c&15];
        } else out+=char(c);
    }
    return out;
}

inline std::string decode(const std::string& value) {
    std::string out;
    for (size_t i=0; i<value.size(); ++i) {
        if (value[i]=='%' && i+2<value.size()) {
            int byte=0;
            auto start=value.data()+i+1;
            if (std::from_chars(start,start+2,byte,16).ptr==start+2) {
                out+=char(byte);
                i+=2;
                continue;
            }
        }
        out+=value[i];
    }
    return out;
}

inline std::vector<std::string> split(const std::string& text,char separator) {
    std::vector<std::string> parts;
    size_t start=0;
    for (;;) {
        auto end=text.find(separator,start);
        parts.push_back(text.substr(start,end==std::string::npos ? end : end-start));
        if (end==std::string::npos) return parts;
        start=end+1;
    }
}

// Replace the file atomically so a crash never leaves a partial copy.
inline bool write(const std::filesystem::path& path,const std::string& data) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(),error);
    if (error) return false;
    auto tmp=path.string()+".XXXXXX";
    int fd=mkstemp(tmp.data());
    if (fd<0) return false;
    bool ok=::write(fd,data.data(),data.size())==ssize_t(data.size());
    if (close(fd)==0 && ok && rename(tmp.c_str(),path.c_str())==0) return true;
    unlink(tmp.c_str());
    return false;
}

// Link a finished file into a folder as "base.ext", or "base (2).ext" if that
// name is taken, without ever replacing a file. Copies across file systems.
// Returns the chosen name, or empty on failure.
inline std::string publish(const std::filesystem::path& file,const std::filesystem::path& folder,
                           const std::string& base,const std::string& extension) {
    std::error_code error;
    std::filesystem::create_directories(folder,error);
    if (error) return {};
    std::string source=file.string(), copy;
    struct Cleanup {
        std::string& path;
        ~Cleanup() { if (!path.empty()) unlink(path.c_str()); }
    } cleanup{copy};
    for (int n=1; n<1000; ++n) {
        auto name=n==1 ? base+extension : base+" ("+std::to_string(n)+")"+extension;
        if (link(source.c_str(),(folder/name).c_str())==0) return name;
        if (errno==EXDEV && copy.empty()) {
            // The download folder is on another file system. Copy next to the target first.
            copy=(folder/".import-XXXXXX").string();
            int fd=mkstemp(copy.data());
            if (fd<0) {
                copy.clear();
                return {};
            }
            close(fd);
            std::filesystem::copy_file(file,copy,std::filesystem::copy_options::overwrite_existing,error);
            if (error) return {};
            source=copy;
            --n;
            continue;
        }
        if (errno!=EEXIST) return {};
    }
    return {};
}
} // namespace store
