#include "id3.hpp"
#include "text.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstdint>
#include <fstream>

namespace {
using Bytes=const unsigned char*;
constexpr size_t tagLimit=1<<20;

uint32_t syncsafe(Bytes p) { return (p[0]&127u)<<21 | (p[1]&127u)<<14 | (p[2]&127u)<<7 | (p[3]&127u); }
uint32_t be32(Bytes p) { return uint32_t(p[0])<<24 | p[1]<<16 | p[2]<<8 | p[3]; }
uint32_t be24(Bytes p) { return uint32_t(p[0])<<16 | p[1]<<8 | p[2]; }

std::string unsync(const std::string& data) {
    std::string out;
    out.reserve(data.size());
    for (size_t i=0; i<data.size(); ++i) {
        out+=data[i];
        if (static_cast<unsigned char>(data[i])==0xff && i+1<data.size() && data[i+1]==0) ++i;
    }
    return out;
}

void append(std::string& out,uint32_t cp) {
    if (cp<0x80) out+=char(cp);
    else if (cp<0x800) {
        out+=char(0xc0|cp>>6);
        out+=char(0x80|(cp&63));
    } else if (cp<0x10000) {
        out+=char(0xe0|cp>>12);
        out+=char(0x80|(cp>>6&63));
        out+=char(0x80|(cp&63));
    } else {
        out+=char(0xf0|cp>>18);
        out+=char(0x80|(cp>>12&63));
        out+=char(0x80|(cp>>6&63));
        out+=char(0x80|(cp&63));
    }
}

std::string latin1(Bytes p,size_t n) {
    std::string out;
    for (size_t i=0; i<n && p[i]; ++i) append(out,p[i]);
    return out;
}

std::string utf16(Bytes p,size_t n,bool big) {
    std::string out;
    for (size_t i=0; i+1<n; i+=2) {
        uint32_t unit=big ? p[i]<<8 | p[i+1] : p[i+1]<<8 | p[i];
        if (!unit) break;
        if (unit>=0xd800 && unit<0xdc00 && i+3<n) {
            uint32_t low=big ? p[i+2]<<8 | p[i+3] : p[i+3]<<8 | p[i+2];
            if (low>=0xdc00 && low<0xe000) {
                append(out,0x10000+((unit-0xd800)<<10)+(low-0xdc00));
                i+=2;
                continue;
            }
        }
        append(out,unit>=0xd800 && unit<0xe000 ? 0xfffd : unit);
    }
    return out;
}

std::string text(const std::string& frame) {
    if (frame.empty()) return {};
    auto p=reinterpret_cast<Bytes>(frame.data())+1;
    size_t n=frame.size()-1;
    switch (frame[0]) {
    case 0: return latin1(p,n);
    case 1: {
        bool big=false;
        if (n>=2 && p[0]==0xfe && p[1]==0xff) big=true;
        if (n>=2 && ((p[0]==0xfe && p[1]==0xff) || (p[0]==0xff && p[1]==0xfe))) {
            p+=2;
            n-=2;
        }
        return utf16(p,n,big);
    }
    case 2: return utf16(p,n,true);
    case 3: return std::string(reinterpret_cast<const char*>(p),std::find(p,p+n,0)-p);
    default: return {};
    }
}

std::string tidy(const std::string& value) {
    auto clean=cleanText(value);
    std::replace(clean.begin(),clean.end(),'\t',' ');
    auto first=clean.find_first_not_of(' ');
    if (first==std::string::npos) return {};
    clean=clean.substr(first,clean.find_last_not_of(' ')-first+1);
    // Keep at most 200 code points.
    size_t count=0, i=0;
    for (; i<clean.size(); ++i) {
        if ((static_cast<unsigned char>(clean[i])&192)!=128 && ++count>200) break;
    }
    clean.resize(i);
    return clean;
}

void frames(const std::string& head,Tags& tags) {
    if (head.size()<10 || head.compare(0,3,"ID3")!=0) return;
    auto h=reinterpret_cast<Bytes>(head.data());
    int major=h[3];
    if (major<2 || major>4) return;
    int flags=h[5];
    size_t size=std::min<size_t>(syncsafe(h+6),head.size()-10);
    auto body=head.substr(10,size);
    if ((flags&0x80) && major<4) body=unsync(body);
    size_t pos=0;
    if ((flags&0x40) && major>=3 && body.size()>=4) {
        auto b=reinterpret_cast<Bytes>(body.data());
        pos=major==3 ? be32(b)+4 : syncsafe(b);
    }
    size_t header=major==2 ? 6 : 10;
    while (pos+header<=body.size()) {
        auto f=reinterpret_cast<Bytes>(body.data()+pos);
        if (!f[0]) break;
        std::string id(reinterpret_cast<const char*>(f),major==2 ? 3 : 4);
        size_t length=major==2 ? be24(f+3) : major==3 ? be32(f+4) : syncsafe(f+4);
        int frameFlags=major==2 ? 0 : f[8]<<8 | f[9];
        if (!length || length>body.size()-pos-header) break;
        auto data=body.substr(pos+header,length);
        pos+=header+length;
        if (major==3 && (frameFlags&0x00c0)) continue;
        if (major==4) {
            if (frameFlags&0x000c) continue;
            size_t skip=(frameFlags&0x0040 ? 1 : 0)+(frameFlags&0x0001 ? 4 : 0);
            data.erase(0,std::min(skip,data.size()));
            if ((frameFlags&0x0002) || (flags&0x80)) data=unsync(data);
        }
        std::string* field=nullptr;
        if (id=="TIT2" || id=="TT2") field=&tags.title;
        else if (id=="TPE1" || id=="TP1") field=&tags.artist;
        else if (id=="TALB" || id=="TAL") field=&tags.album;
        else if ((id=="TRCK" || id=="TRK") && !tags.number) {
            // "3" or "3/12"
            auto value=tidy(text(data));
            tags.number=std::atoi(value.c_str());
            if (tags.number<0 || tags.number>9999) tags.number=0;
        }
        if (field && field->empty()) *field=tidy(text(data));
    }
}
} // namespace

Tags parseTags(const std::string& head,const std::string& tail) {
    Tags tags;
    frames(head,tags);
    if (tail.size()==128 && tail.compare(0,3,"TAG")==0) {
        auto t=reinterpret_cast<Bytes>(tail.data());
        if (tags.title.empty()) tags.title=tidy(latin1(t+3,30));
        if (tags.artist.empty()) tags.artist=tidy(latin1(t+33,30));
        if (tags.album.empty()) tags.album=tidy(latin1(t+63,30));
        // ID3v1.1 stores the track number after a zero byte in the comment.
        if (!tags.number && !t[125] && t[126]) tags.number=t[126];
    }
    return tags;
}

Tags readTags(const std::filesystem::path& file) {
    std::ifstream input(file,std::ios::binary);
    if (!input) return {};
    std::string head(10,'\0');
    if (!input.read(head.data(),10)) return {};
    if (head.compare(0,3,"ID3")==0) {
        auto h=reinterpret_cast<Bytes>(head.data());
        size_t size=std::min<size_t>(syncsafe(h+6),tagLimit);
        head.resize(10+size);
        input.read(head.data()+10,std::streamsize(size));
        head.resize(10+size_t(input.gcount()));
        input.clear();
    }
    std::string tail;
    input.seekg(0,std::ios::end);
    auto end=input.tellg();
    if (end>=128) {
        tail.resize(128);
        input.seekg(end-std::streamoff(128));
        if (!input.read(tail.data(),128)) tail.clear();
    }
    return parseTags(head,tail);
}
