#include "video_library.hpp"
#include "store.hpp"
#include "text.hpp"

#include <atomic>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <sys/stat.h>

namespace fs=std::filesystem;

namespace {
std::string line(const std::string& value,size_t limit=600) {
    auto clean=truncateUtf8(cleanText(value),limit);
    for (auto& c:clean) if (c=='\t') c=' ';
    auto first=clean.find_first_not_of(' ');
    return first==std::string::npos ? std::string{} : clean.substr(first,clean.find_last_not_of(' ')-first+1);
}

bool plainName(const std::string& name) {
    return !name.empty() && name.front()!='.' && name.find('/')==std::string::npos &&
           VideoLibrary::supported(fs::path(name).extension().string());
}

bool regular(const fs::path& file,long long& size) {
    struct stat info{};
    if (lstat(file.c_str(),&info)!=0 || !S_ISREG(info.st_mode)) return false;
    size=(long long)info.st_size;
    return true;
}
} // namespace

struct VideoLibrary::Impl {
    fs::path folder, index;
    std::mutex mutex, saving;
    std::map<int,Video> videos;
    int next=1;
    std::atomic<unsigned> changes{1};

    void load() {
        std::ifstream input(index);
        std::string row;
        if (!std::getline(input,row)) return;
        auto head=store::split(row,'\t');
        if (head.size()<3 || head[0]!="fireplace-videos" || head[1]!="1") return;
        next=std::max(1,int(store::number(head[2],1)));
        while (std::getline(input,row)) {
            auto f=store::split(row,'\t');
            if (f.size()<8) continue;
            Video v;
            v.id=int(store::number(f[0]));
            v.file=store::decode(f[1]);
            v.title=line(store::decode(f[2]));
            v.channel=line(store::decode(f[3]));
            v.duration=int(store::number(f[4],-1));
            v.added=store::number(f[5]);
            v.source=line(store::decode(f[6]));
            v.url=line(store::decode(f[7]),2000);
            if (v.id<=0 || !plainName(v.file) || !regular(folder/v.file,v.size)) continue;
            if (v.title.empty()) v.title=v.file;
            videos[v.id]=v;
            next=std::max(next,v.id+1);
        }
    }

    void save() {
        if (index.empty()) return;
        std::lock_guard<std::mutex> serial(saving);
        std::ostringstream out;
        {
            std::lock_guard<std::mutex> guard(mutex);
            out<<"fireplace-videos\t1\t"<<next<<'\n';
            for (const auto& [id,v]:videos)
                out<<id<<'\t'<<store::encode(v.file)<<'\t'<<store::encode(v.title)<<'\t'<<store::encode(v.channel)
                   <<'\t'<<v.duration<<'\t'<<v.added<<'\t'<<store::encode(v.source)<<'\t'<<store::encode(v.url)<<'\n';
        }
        if (!store::write(index,out.str()))
            std::cerr<<"Fireplace: cannot save the video library index in "<<index.parent_path()<<'\n';
    }
};

VideoLibrary::VideoLibrary(fs::path folder,const fs::path& home) : impl(new Impl) {
    impl->folder=std::move(folder);
    if (home.empty()) return;
    impl->index=home/"videos.tsv";
    impl->load();
}
VideoLibrary::~VideoLibrary()=default;

const fs::path& VideoLibrary::folder() const { return impl->folder; }
unsigned VideoLibrary::revision() const { return impl->changes.load(); }

bool VideoLibrary::supported(const std::string& extension) {
    static const std::set<std::string> known{".mp4",".mkv",".webm",".mov",".m4v",".flv",".avi",".ts",".3gp",".ogv"};
    return known.count(extension)>0;
}

std::pair<int,int> VideoLibrary::import(const fs::path& file,Video v) {
    auto extension=file.extension().string();
    if (!supported(extension) || !regular(file,v.size)) return {415,0};
    v.title=line(v.title);
    v.channel=line(v.channel);
    auto name=store::publish(file,impl->folder,safeFileName(v.title,extension),extension);
    if (name.empty()) return {500,0};
    v.file=name;
    if (v.title.empty()) v.title=name;
    v.added=store::now();
    {
        std::lock_guard<std::mutex> guard(impl->mutex);
        v.id=impl->next++;
        impl->videos[v.id]=v;
        ++impl->changes;
    }
    impl->save();
    return {204,v.id};
}

std::string VideoLibrary::json() {
    std::error_code error;
    auto space=fs::space(impl->folder,error);
    if (error) space=fs::space(impl->folder.parent_path(),error);
    std::ostringstream out;
    std::lock_guard<std::mutex> guard(impl->mutex);
    long long bytes=0;
    out<<"{\"revision\":"<<impl->changes.load()<<",\"videos\":[";
    bool first=true;
    for (const auto& [id,v]:impl->videos) {
        out<<(first ? "" : ",")<<"{\"id\":"<<id<<",\"title\":"<<jsonString(v.title)<<",\"channel\":"<<jsonString(v.channel)
           <<",\"file\":"<<jsonString(v.file)<<",\"duration\":"<<v.duration<<",\"size\":"<<v.size
           <<",\"added\":"<<v.added<<",\"url\":"<<jsonString(v.url)<<'}';
        bytes+=v.size;
        first=false;
    }
    out<<"],\"bytes\":"<<bytes<<",\"free\":";
    if (error) out<<"null";
    else out<<space.available;
    out<<'}';
    return out.str();
}

std::optional<Video> VideoLibrary::video(int id) {
    std::lock_guard<std::mutex> guard(impl->mutex);
    auto it=impl->videos.find(id);
    if (it==impl->videos.end()) return std::nullopt;
    return it->second;
}

std::vector<std::string> VideoLibrary::sources() {
    std::lock_guard<std::mutex> guard(impl->mutex);
    std::vector<std::string> keys;
    for (const auto& [id,v]:impl->videos) if (!v.source.empty()) keys.push_back(v.source);
    return keys;
}

int VideoLibrary::remove(int id) {
    auto v=video(id);
    if (!v) return 404;
    if (unlink((impl->folder/v->file).c_str())!=0 && errno!=ENOENT) return 500;
    {
        std::lock_guard<std::mutex> guard(impl->mutex);
        impl->videos.erase(id);
        ++impl->changes;
    }
    impl->save();
    return 204;
}
