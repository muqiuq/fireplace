#include "library.hpp"
#include "id3.hpp"
#include "store.hpp"
#include "text.hpp"
#include "vendor/dr_mp3.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <thread>
#include <tuple>
#include <unistd.h>
#ifdef __linux__
#include <sys/resource.h>
#include <sys/syscall.h>
#endif

namespace fs=std::filesystem;
using store::now;
using store::encode;
using store::decode;
using store::split;

namespace {
bool validName(const std::string& name) {
    if (name.size()<5 || name.size()>240 || name.front()=='.' ||
        name.find_first_of("/\\")!=std::string::npos || !visibleLength(name,240)) return false;
    auto ext=name.substr(name.size()-4);
    return ext==".mp3" || ext==".Mp3" || ext==".mP3" || ext==".MP3";
}

// Clean free text from the remote or a tag. Empty if it exceeds the limit.
std::string field(const std::string& value,int limit) {
    auto clean=cleanText(value);
    std::replace(clean.begin(),clean.end(),'\t',' ');
    auto first=clean.find_first_not_of(' ');
    if (first==std::string::npos) return {};
    clean=clean.substr(first,clean.find_last_not_of(' ')-first+1);
    return visibleLength(clean,limit) ? clean : std::string{};
}

std::string lower(std::string text) {
    for (auto& c:text) if (c>='A' && c<='Z') c=char(c-'A'+'a');
    return text;
}

std::string stem(const std::string& file) {
    return file.size()>4 ? file.substr(0,file.size()-4) : file;
}

// A filename for a downloaded title. The result passes validName with ".mp3".
std::string safeName(const std::string& title) {
    auto name=cleanText(title);
    for (auto& c:name) {
        if (c=='/' || c=='\\' || c==':') c='-';
        else if (c=='\t') c=' ';
    }
    auto first=name.find_first_not_of(" .");
    name=first==std::string::npos ? std::string{} : name.substr(first);
    while (!name.empty() && name.back()==' ') name.pop_back();
    name=truncateUtf8(name,200);
    while (!name.empty() && name.back()==' ') name.pop_back();
    if (name.empty() || !visibleLength(name+".mp3",240)) name="Download";
    return name;
}

struct Entry { std::string name; long long size, mtime; };

std::vector<Entry> listFolder(const fs::path& folder) {
    std::vector<Entry> found;
    std::error_code ec;
    for (fs::directory_iterator it(folder,ec),end; !ec && it!=end; it.increment(ec)) {
        auto name=it->path().filename().string();
        struct stat info{};
        if (validName(name) && lstat(it->path().c_str(),&info)==0 && S_ISREG(info.st_mode))
            found.push_back({name,(long long)info.st_size,(long long)info.st_mtime});
    }
    return found;
}

bool decodable(const fs::path& file) {
    struct stat info{};
    if (lstat(file.c_str(),&info)!=0 || !S_ISREG(info.st_mode)) return false;
    drmp3 mp3;
    if (!drmp3_init_file(&mp3,file.c_str(),nullptr)) return false;
    float pcm[1152*2];
    bool ok=drmp3_read_pcm_frames_f32(&mp3,1152,pcm)>0;
    drmp3_uninit(&mp3);
    return ok;
}

int measure(const fs::path& file) {
    struct stat info{};
    if (lstat(file.c_str(),&info)!=0 || !S_ISREG(info.st_mode)) return -2;
    drmp3 mp3;
    if (!drmp3_init_file(&mp3,file.c_str(),nullptr)) return -2;
    auto frames=drmp3_get_pcm_frame_count(&mp3);
    auto rate=mp3.sampleRate;
    drmp3_uninit(&mp3);
    return rate && frames ? int((frames+rate/2)/rate) : -2;
}

void describe(Track& track,const Tags& tags) {
    track.number=tags.number;
    track.title=tags.title.empty() ? field(stem(track.file),200) : tags.title;
    if (track.title.empty()) track.title=stem(track.file);
    track.artist=tags.artist;
    track.album=tags.album;
}
} // namespace

struct Library::Impl {
    fs::path folder, index, lists;
    std::mutex mutex, saving, scanning;
    std::condition_variable wake, measured;
    std::map<int,Track> tracks;
    std::map<int,Playlist> playlists;
    int nextTrack=1, nextList=1;
    std::atomic<unsigned> changes{1};
    bool quit=false, busy=false, unsaved=false;
    // Version 1 indexes have no track numbers. Read the tags again once.
    bool retag=false;
    int measuredSinceChange=0;
    std::thread worker;

    Impl(fs::path music,const fs::path& home) : folder(std::move(music)) {
        if (!home.empty()) {
            index=home/"library.tsv";
            lists=home/"playlists.tsv";
        }
        reconcile(!load());
        worker=std::thread([this]{ run(); });
    }

    ~Impl() {
        {
            std::lock_guard<std::mutex> guard(mutex);
            quit=true;
        }
        wake.notify_all();
        worker.join();
    }

    bool load() {
        if (index.empty()) return false;
        std::ifstream input(index);
        std::string line;
        if (!std::getline(input,line)) return false;
        auto head=split(line,'\t');
        if (head.size()<3 || head[0]!="fireplace-library" || (head[1]!="1" && head[1]!="2")) return false;
        retag=head[1]=="1";
        nextTrack=std::max(1,int(store::number(head[2],1)));
        while (std::getline(input,line)) {
            auto f=split(line,'\t');
            if (f.size()<12) continue;
            Track t;
            t.id=int(store::number(f[0]));
            t.file=decode(f[1]);
            if (t.id<=0 || !validName(t.file)) continue;
            t.title=field(decode(f[2]),200);
            if (t.title.empty()) t.title=stem(t.file);
            t.artist=field(decode(f[3]),200);
            t.album=field(decode(f[4]),200);
            t.duration=int(store::number(f[5],-1));
            t.size=store::number(f[6]);
            t.mtime=store::number(f[7]);
            t.added=store::number(f[8]);
            t.source=cleanText(decode(f[9]));
            t.url=cleanText(decode(f[10]));
            t.edited=f[11]=="1";
            if (f.size()>12) t.number=int(store::number(f[12]));
            tracks[t.id]=t;
            nextTrack=std::max(nextTrack,t.id+1);
        }
        std::ifstream saved(lists);
        if (std::getline(saved,line)) {
            head=split(line,'\t');
            if (head.size()>=3 && head[0]=="fireplace-playlists" && head[1]=="1") {
                nextList=std::max(1,int(store::number(head[2],1)));
                while (std::getline(saved,line) && playlists.size()<playlistLimit) {
                    auto f=split(line,'\t');
                    if (f.size()<3) continue;
                    Playlist p;
                    p.id=int(store::number(f[0]));
                    p.name=field(decode(f[1]),60);
                    if (p.id<=0 || p.name.empty()) continue;
                    if (!f[2].empty())
                        for (const auto& item:split(f[2],',')) {
                            int id=int(store::number(item));
                            if (id>0 && p.tracks.size()<entryLimit) p.tracks.push_back(id);
                        }
                    playlists[p.id]=p;
                    nextList=std::max(nextList,p.id+1);
                }
            }
        }
        return true;
    }

    void save() {
        if (index.empty()) return;
        std::lock_guard<std::mutex> serial(saving);
        std::ostringstream a, b;
        {
            std::lock_guard<std::mutex> guard(mutex);
            unsaved=false;
            a<<"fireplace-library\t2\t"<<nextTrack<<'\n';
            for (const auto& [id,t]:tracks) {
                a<<id<<'\t'<<encode(t.file)<<'\t'<<encode(t.title)<<'\t'<<encode(t.artist)<<'\t'
                 <<encode(t.album)<<'\t'<<t.duration<<'\t'<<t.size<<'\t'<<t.mtime<<'\t'<<t.added<<'\t'
                 <<encode(t.source)<<'\t'<<encode(t.url)<<'\t'<<(t.edited ? 1 : 0)<<'\t'<<t.number<<'\n';
            }
            b<<"fireplace-playlists\t1\t"<<nextList<<'\n';
            for (const auto& [id,p]:playlists) {
                b<<id<<'\t'<<encode(p.name)<<'\t';
                for (size_t i=0; i<p.tracks.size(); ++i) b<<(i ? "," : "")<<p.tracks[i];
                b<<'\n';
            }
        }
        if (!store::write(index,a.str()) || !store::write(lists,b.str()))
            std::cerr<<"Fireplace: cannot save the music library index in "<<index.parent_path()<<'\n';
    }

    // Call with the lock held.
    void forget(int id) {
        tracks.erase(id);
        for (auto& [key,p]:playlists) p.tracks.erase(std::remove(p.tracks.begin(),p.tracks.end(),id),p.tracks.end());
    }

    void reconcile(bool first) {
        std::lock_guard<std::mutex> serial(scanning);
        auto found=listFolder(folder);
        std::vector<std::string> fresh;
        std::set<int> known;
        {
            std::lock_guard<std::mutex> guard(mutex);
            std::map<std::string,const Track*> byFile;
            for (const auto& [id,t]:tracks) {
                byFile[t.file]=&t;
                known.insert(id);
            }
            for (const auto& e:found) {
                auto it=byFile.find(e.name);
                if (it==byFile.end() || retag || (!it->second->edited &&
                    (it->second->size!=e.size || it->second->mtime!=e.mtime))) fresh.push_back(e.name);
            }
        }
        // Read tags without the lock. A large folder can take a while on the Pi.
        std::map<std::string,Tags> tags;
        for (const auto& name:fresh) tags[name]=readTags(folder/name);
        bool dirty=false;
        {
            std::lock_guard<std::mutex> guard(mutex);
            std::map<std::string,int> byFile;
            for (const auto& [id,t]:tracks) byFile[t.file]=id;
            std::set<std::string> present;
            for (const auto& e:found) {
                present.insert(e.name);
                auto tag=tags.find(e.name);
                auto it=byFile.find(e.name);
                if (it!=byFile.end()) {
                    auto& t=tracks[it->second];
                    bool same=t.size==e.size && t.mtime==e.mtime;
                    if (same && !retag) continue;
                    if (!same) t.duration=-1;
                    t.size=e.size;
                    t.mtime=e.mtime;
                    if (tag!=tags.end()) {
                        // Edited details stay. The track number always comes from the file.
                        if (t.edited) t.number=tag->second.number;
                        else describe(t,tag->second);
                    }
                } else {
                    Track t;
                    t.id=nextTrack++;
                    t.file=e.name;
                    t.size=e.size;
                    t.mtime=e.mtime;
                    t.added=first ? e.mtime : now();
                    describe(t,tag!=tags.end() ? tag->second : Tags{});
                    tracks[t.id]=t;
                }
                dirty=true;
            }
            // Only drop entries that existed before listing. An upload that
            // finished during the scan is not missing.
            for (int id:known) {
                auto it=tracks.find(id);
                if (it!=tracks.end() && !present.count(it->second.file)) {
                    forget(id);
                    dirty=true;
                }
            }
            for (auto& [key,p]:playlists) {
                auto size=p.tracks.size();
                p.tracks.erase(std::remove_if(p.tracks.begin(),p.tracks.end(),
                    [&](int id){ return !tracks.count(id); }),p.tracks.end());
                dirty|=size!=p.tracks.size();
            }
            dirty|=retag;
            retag=false;
            if (dirty) ++changes;
        }
        if (dirty) save();
        wake.notify_all();
    }

    int adopt(const std::string& name,const Tags& tags,const Origin& origin) {
        struct stat info{};
        lstat((folder/name).c_str(),&info);
        int id;
        {
            std::lock_guard<std::mutex> guard(mutex);
            auto it=std::find_if(tracks.begin(),tracks.end(),[&](const auto& item){ return item.second.file==name; });
            if (it==tracks.end()) {
                Track t;
                t.id=nextTrack++;
                t.file=name;
                it=tracks.emplace(t.id,t).first;
            }
            auto& t=it->second;
            t.size=info.st_size;
            t.mtime=info.st_mtime;
            t.added=now();
            t.duration=-1;
            t.edited=false;
            if (!origin.source.empty()) t.source=origin.source;
            if (!origin.url.empty()) t.url=origin.url;
            describe(t,tags);
            id=t.id;
            ++changes;
        }
        save();
        wake.notify_all();
        return id;
    }

    void run() {
#ifdef __linux__
        // Measuring durations is background work. Leave the CPU to the fire.
        setpriority(PRIO_PROCESS,static_cast<id_t>(syscall(SYS_gettid)),10);
#endif
        std::unique_lock<std::mutex> guard(mutex);
        for (;;) {
            if (quit) return;
            auto next=std::find_if(tracks.begin(),tracks.end(),[](const auto& item){ return item.second.duration==-1; });
            if (next==tracks.end()) {
                busy=false;
                if (measuredSinceChange) {
                    measuredSinceChange=0;
                    ++changes;
                }
                if (unsaved) {
                    guard.unlock();
                    save();
                    guard.lock();
                    continue;
                }
                measured.notify_all();
                wake.wait(guard);
                continue;
            }
            busy=true;
            auto copy=next->second;
            guard.unlock();
            int seconds=measure(folder/copy.file);
            guard.lock();
            auto it=tracks.find(copy.id);
            if (it!=tracks.end() && it->second.duration==-1 && it->second.file==copy.file &&
                it->second.size==copy.size && it->second.mtime==copy.mtime) {
                it->second.duration=seconds;
                unsaved=true;
                // Remotes download the whole library after each change. Report
                // durations in batches while a large folder is measured.
                if (++measuredSinceChange>=100) {
                    measuredSinceChange=0;
                    ++changes;
                }
            }
        }
    }
};

Library::Library(fs::path folder,fs::path home) : impl(new Impl(std::move(folder),home)) {}
Library::~Library()=default;

const fs::path& Library::folder() const { return impl->folder; }
unsigned Library::revision() const { return impl->changes.load(); }

int Library::upload(const std::string& name,size_t bytes,const std::function<bool(const Sink&)>& read) {
    if (!validName(name) || !bytes) return 400;
    if (bytes>uploadLimit) return 413;
    std::error_code ec;
    const auto& folder=impl->folder;
    fs::create_directories(folder,ec);
    if (ec) return 500;
    auto temp=(folder/".upload-XXXXXX").string();
    int fd=mkstemp(temp.data());
    if (fd<0) return 500;
    struct Cleanup {
        const char* path;
        ~Cleanup() { unlink(path); }
    } cleanup{temp.c_str()};
    std::unique_ptr<FILE,decltype(&fclose)> file(fdopen(fd,"wb"),fclose);
    if (!file) { close(fd); return 500; }
    size_t remaining=bytes;
    bool ok=read([&](const char* data,size_t n){
        if (n>remaining || fwrite(data,1,n,file.get())!=n) return false;
        remaining-=n;
        return true;
    });
    if (ferror(file.get()) || fclose(file.release())!=0) return 500;
    if (!ok || remaining) return 400;
    if (!decodable(temp)) return 415;
    // Publish only complete files. A concurrent upload can never overwrite one.
    if (link(temp.c_str(),(folder/name).c_str())!=0) return errno==EEXIST ? 409 : 500;
    impl->adopt(name,readTags(folder/name),{});
    return 204;
}

std::pair<int,int> Library::import(const fs::path& file,const std::string& fallbackTitle,const Origin& origin) {
    if (!decodable(file)) return {415,0};
    auto tags=readTags(file);
    auto base=safeName(tags.title.empty() ? fallbackTitle : tags.title);
    if (tags.title.empty()) tags.title=field(fallbackTitle,200);
    std::error_code ec;
    const auto& folder=impl->folder;
    fs::create_directories(folder,ec);
    if (ec) return {500,0};
    std::string source=file.string(), copy;
    struct Cleanup {
        std::string& path;
        ~Cleanup() { if (!path.empty()) unlink(path.c_str()); }
    } cleanup{copy};
    for (int n=1; n<1000; ++n) {
        auto name=n==1 ? base+".mp3" : base+" ("+std::to_string(n)+").mp3";
        if (!validName(name)) return {500,0};
        if (link(source.c_str(),(folder/name).c_str())==0) return {204,impl->adopt(name,tags,origin)};
        if (errno==EXDEV && copy.empty()) {
            // The download folder is on another file system. Copy next to the library first.
            copy=(folder/".import-XXXXXX").string();
            int fd=mkstemp(copy.data());
            if (fd<0) {
                copy.clear();
                return {500,0};
            }
            close(fd);
            fs::copy_file(file,copy,fs::copy_options::overwrite_existing,ec);
            if (ec) return {500,0};
            source=copy;
            --n;
            continue;
        }
        if (errno!=EEXIST) return {500,0};
    }
    return {409,0};
}

std::string Library::json() {
    std::error_code ec;
    auto space=fs::space(impl->folder,ec);
    if (ec) space=fs::space(impl->folder.parent_path(),ec);
    std::ostringstream out;
    std::lock_guard<std::mutex> guard(impl->mutex);
    long long bytes=0;
    out<<"{\"revision\":"<<impl->changes.load()<<",\"tracks\":[";
    bool first=true;
    for (const auto& [id,t]:impl->tracks) {
        out<<(first ? "" : ",")<<"{\"id\":"<<id<<",\"file\":"<<jsonString(t.file)<<",\"title\":"<<jsonString(t.title)
           <<",\"artist\":"<<jsonString(t.artist)<<",\"album\":"<<jsonString(t.album)
           <<",\"number\":"<<t.number<<",\"duration\":"<<t.duration<<",\"size\":"<<t.size<<",\"added\":"<<t.added
           <<",\"source\":"<<jsonString(t.source)<<",\"url\":"<<jsonString(t.url)<<'}';
        bytes+=t.size;
        first=false;
    }
    out<<"],\"playlists\":[";
    first=true;
    for (const auto& [id,p]:impl->playlists) {
        out<<(first ? "" : ",")<<"{\"id\":"<<id<<",\"name\":"<<jsonString(p.name)<<",\"tracks\":[";
        for (size_t i=0; i<p.tracks.size(); ++i) out<<(i ? "," : "")<<p.tracks[i];
        out<<"]}";
        first=false;
    }
    out<<"],\"bytes\":"<<bytes<<",\"free\":";
    if (ec) out<<"null";
    else out<<space.available;
    out<<",\"playlistLimit\":"<<playlistLimit<<",\"entryLimit\":"<<entryLimit<<'}';
    return out.str();
}

std::optional<Track> Library::track(int id) {
    std::lock_guard<std::mutex> guard(impl->mutex);
    auto it=impl->tracks.find(id);
    if (it==impl->tracks.end()) return std::nullopt;
    return it->second;
}

fs::path Library::path(int id) {
    std::lock_guard<std::mutex> guard(impl->mutex);
    auto it=impl->tracks.find(id);
    return it==impl->tracks.end() ? fs::path{} : impl->folder/it->second.file;
}

int Library::findFile(const std::string& name) {
    std::lock_guard<std::mutex> guard(impl->mutex);
    for (const auto& [id,t]:impl->tracks) if (t.file==name) return id;
    return 0;
}

std::vector<std::string> Library::sources() {
    std::lock_guard<std::mutex> guard(impl->mutex);
    std::vector<std::string> keys;
    for (const auto& [id,t]:impl->tracks) if (!t.source.empty()) keys.push_back(t.source);
    return keys;
}

std::optional<std::vector<int>> Library::order(const std::string& source) {
    std::lock_guard<std::mutex> guard(impl->mutex);
    std::vector<int> ids;
    if (source=="library") {
        std::vector<std::pair<std::string,const Track*>> sorted;
        for (const auto& [id,t]:impl->tracks) sorted.emplace_back(lower(t.title),&t);
        std::sort(sorted.begin(),sorted.end(),[](const auto& a,const auto& b){
            return a.first!=b.first ? a.first<b.first : a.second->file<b.second->file;
        });
        for (const auto& item:sorted) ids.push_back(item.second->id);
        return ids;
    }
    auto collect=[&](const std::string& prefix,std::string Track::*field) {
        auto name=source.substr(prefix.size());
        std::vector<const Track*> matches;
        for (const auto& [id,t]:impl->tracks) if (t.*field==name) matches.push_back(&t);
        std::sort(matches.begin(),matches.end(),[](const Track* a,const Track* b){
            auto key=[](const Track* t){
                return std::make_tuple(lower(t->album),t->number ? t->number : 1<<30,lower(t->title),t->file);
            };
            return key(a)<key(b);
        });
        for (const auto* t:matches) ids.push_back(t->id);
    };
    if (source.rfind("artist:",0)==0) collect("artist:",&Track::artist);
    else if (source.rfind("album:",0)==0) collect("album:",&Track::album);
    if (source.rfind("artist:",0)==0 || source.rfind("album:",0)==0) {
        if (ids.empty()) return std::nullopt;
        return ids;
    }
    auto it=impl->playlists.find(int(store::number(source)));
    if (source.empty() || it==impl->playlists.end()) return std::nullopt;
    for (int id:it->second.tracks) if (impl->tracks.count(id)) ids.push_back(id);
    return ids;
}

int Library::edit(int id,const std::string& title,const std::string& artist,const std::string& album) {
    auto name=field(title,200);
    auto by=field(artist,200), from=field(album,200);
    // An empty result for visible input means the text was too long.
    auto tooLong=[](const std::string& value,const std::string& kept) {
        return kept.empty() && !field(value,1<<20).empty();
    };
    if (name.empty() || tooLong(artist,by) || tooLong(album,from)) return 400;
    {
        std::lock_guard<std::mutex> guard(impl->mutex);
        auto it=impl->tracks.find(id);
        if (it==impl->tracks.end()) return 404;
        auto& t=it->second;
        t.title=name;
        t.artist=by;
        t.album=from;
        t.edited=true;
        ++impl->changes;
    }
    impl->save();
    return 204;
}

int Library::remove(int id) { return remove(std::vector<int>{id}); }

int Library::remove(const std::vector<int>& ids) {
    std::vector<std::pair<int,std::string>> files;
    {
        std::lock_guard<std::mutex> guard(impl->mutex);
        for (int id:ids) {
            auto it=impl->tracks.find(id);
            if (it!=impl->tracks.end()) files.emplace_back(id,it->second.file);
        }
    }
    if (files.empty()) return 404;
    std::vector<int> gone;
    for (const auto& [id,file]:files)
        if (unlink((impl->folder/file).c_str())==0 || errno==ENOENT) gone.push_back(id);
    if (!gone.empty()) {
        {
            std::lock_guard<std::mutex> guard(impl->mutex);
            for (int id:gone) impl->forget(id);
            ++impl->changes;
        }
        impl->save();
    }
    return gone.size()==files.size() ? 204 : 500;
}

void Library::rescan() { impl->reconcile(false); }

void Library::waitForDurations() {
    std::unique_lock<std::mutex> guard(impl->mutex);
    impl->wake.notify_all();
    impl->measured.wait(guard,[&]{
        return !impl->busy && !impl->unsaved && std::none_of(impl->tracks.begin(),impl->tracks.end(),
            [](const auto& item){ return item.second.duration==-1; });
    });
}

std::pair<int,int> Library::createPlaylist(const std::string& name) {
    auto title=field(name,60);
    if (title.empty()) return {400,0};
    int id;
    {
        std::lock_guard<std::mutex> guard(impl->mutex);
        if (impl->playlists.size()>=playlistLimit) return {409,0};
        id=impl->nextList++;
        impl->playlists[id]={id,title,{}};
        ++impl->changes;
    }
    impl->save();
    return {200,id};
}

namespace {
template<typename Change>
int changePlaylist(std::mutex& mutex,std::map<int,Playlist>& playlists,std::atomic<unsigned>& changes,
                   int id,Change change) {
    std::lock_guard<std::mutex> guard(mutex);
    auto it=playlists.find(id);
    if (it==playlists.end()) return 404;
    int status=change(it);
    if (status==204) ++changes;
    return status;
}
} // namespace

int Library::renamePlaylist(int id,const std::string& name) {
    auto title=field(name,60);
    if (title.empty()) return 400;
    int status=changePlaylist(impl->mutex,impl->playlists,impl->changes,id,[&](auto it){
        it->second.name=title;
        return 204;
    });
    if (status==204) impl->save();
    return status;
}

int Library::deletePlaylist(int id) {
    int status=changePlaylist(impl->mutex,impl->playlists,impl->changes,id,[&](auto it){
        impl->playlists.erase(it);
        return 204;
    });
    if (status==204) impl->save();
    return status;
}

int Library::addToPlaylist(int id,const std::vector<int>& add) {
    if (add.empty()) return 400;
    int status=changePlaylist(impl->mutex,impl->playlists,impl->changes,id,[&](auto it){
        for (int track:add) if (!impl->tracks.count(track)) return 400;
        if (it->second.tracks.size()+add.size()>entryLimit) return 409;
        it->second.tracks.insert(it->second.tracks.end(),add.begin(),add.end());
        return 204;
    });
    if (status==204) impl->save();
    return status;
}

int Library::removeFromPlaylist(int id,size_t index) {
    int status=changePlaylist(impl->mutex,impl->playlists,impl->changes,id,[&](auto it){
        auto& list=it->second.tracks;
        if (index>=list.size()) return 400;
        list.erase(list.begin()+long(index));
        return 204;
    });
    if (status==204) impl->save();
    return status;
}

int Library::moveInPlaylist(int id,size_t from,size_t to) {
    int status=changePlaylist(impl->mutex,impl->playlists,impl->changes,id,[&](auto it){
        auto& list=it->second.tracks;
        if (from>=list.size() || to>=list.size()) return 400;
        int item=list[from];
        list.erase(list.begin()+long(from));
        list.insert(list.begin()+long(to),item);
        return 204;
    });
    if (status==204) impl->save();
    return status;
}
