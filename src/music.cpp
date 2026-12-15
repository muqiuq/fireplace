#include "music.hpp"
#include "audio.hpp"
#include "text.hpp"

#define DR_MP3_ONLY_MP3
#define DR_MP3_IMPLEMENTATION
#include "vendor/dr_mp3.h"

#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <iomanip>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <unistd.h>

namespace fs=std::filesystem;

namespace {
bool validName(const std::string& name) {
    if (name.size()<5 || name.size()>240 || name.front()=='.' ||
        name.find_first_of("/\\")!=std::string::npos || !visibleLength(name,240)) return false;
    auto ext=name.substr(name.size()-4);
    return ext==".mp3" || ext==".Mp3" || ext==".mP3" || ext==".MP3";
}

struct Decoder {
    drmp3 source{};
    bool opened=false;
    bool open(const fs::path& file) {
        std::error_code ec;
        return fs::is_regular_file(fs::symlink_status(file,ec)) &&
               (opened=drmp3_init_file(&source,file.c_str(),nullptr));
    }
    ~Decoder() { if (opened) drmp3_uninit(&source); }
};
} // namespace

struct Music::Impl {
    fs::path folder;
    std::set<std::string> tracks;
    std::string current, repeat="off";
    bool active=false, paused=false, failed=false, quit=false;
    int level=35;
    std::mutex mutex;
    std::condition_variable changed;
    std::thread worker;

    // Only decoded stereo samples cross into the real-time audio callback.
    std::array<float,32768> samples{};
    size_t head=0, count=0;
    unsigned revision=0;

    explicit Impl(fs::path path) : folder(std::move(path)) {
        std::error_code ec;
        for (fs::directory_iterator it(folder,ec),end; !ec && it!=end; it.increment(ec)) {
            auto name=it->path().filename().string();
            std::error_code error;
            if (validName(name) && fs::is_regular_file(it->symlink_status(error))) tracks.insert(name);
        }
        if (!tracks.empty()) current=*tracks.begin();
        worker=std::thread([this]{ run(); });
    }
    ~Impl() {
        {
            std::lock_guard<std::mutex> guard(mutex);
            quit=true;
            changed.notify_all();
        }
        worker.join();
    }
    void reset(bool play) {
        active=play;
        paused=failed=false;
        ++revision;
        head=count=0;
        changed.notify_all();
    }
    bool decode(const fs::path& path,unsigned id) {
        Decoder decoder;
        if (!decoder.open(path)) return false;
        auto& mp3=decoder.source;
        std::unique_ptr<SDL_AudioStream,decltype(&SDL_FreeAudioStream)> stream(
            SDL_NewAudioStream(AUDIO_F32SYS,mp3.channels,mp3.sampleRate,
                               AUDIO_F32SYS,2,Crackle::sampleRate),SDL_FreeAudioStream);
        if (!stream) return false;
        bool decoded=false;
        for (;;) {
            float pcm[1152*2];
            auto frames=drmp3_read_pcm_frames_f32(&mp3,1152,pcm);
            if (frames) {
                decoded=true;
                if (SDL_AudioStreamPut(stream.get(),pcm,frames*mp3.channels*sizeof(float))<0) return false;
            } else if (SDL_AudioStreamFlush(stream.get())<0) return false;
            for (;;) {
                int bytes=SDL_AudioStreamGet(stream.get(),pcm,sizeof pcm);
                if (bytes<0) return false;
                if (!bytes) break;
                size_t n=bytes/sizeof(float);
                std::unique_lock<std::mutex> guard(mutex);
                changed.wait(guard,[&]{ return quit || revision!=id || count+n<=samples.size(); });
                if (quit || revision!=id) return false;
                size_t tail=(head+count)%samples.size();
                size_t first=std::min(n,samples.size()-tail);
                std::copy_n(pcm,first,samples.data()+tail);
                std::copy_n(pcm+first,n-first,samples.data());
                count+=n;
            }
            if (!frames) return decoded;
        }
    }
    void run() {
        std::unique_lock<std::mutex> guard(mutex);
        for (;;) {
            changed.wait(guard,[&]{return quit || active;});
            if (quit) return;
            auto id=revision;
            auto path=folder/current;
            guard.unlock();
            bool ok=decode(path,id);
            guard.lock();
            // Drain the last samples before changing the title or looping.
            changed.wait(guard,[&]{return quit || revision!=id || !count;});
            if (quit) return;
            if (revision!=id) continue;
            if (!ok) {
                reset(false);
                failed=true;
            } else if (repeat!="one") {
                auto next=tracks.upper_bound(current);
                if (next==tracks.end()) {
                    current=*tracks.begin();
                    if (repeat!="all") reset(false);
                } else current=*next;
            }
        }
    }
};

Music::Music(fs::path folder) : impl(new Impl(std::move(folder))) {}
Music::~Music()=default;

void Music::mix(float* stereo,int frames) {
    auto& p=*impl;
    std::unique_lock<std::mutex> guard(p.mutex,std::try_to_lock);
    if (!guard || !p.active || p.paused) return;
    size_t n=std::min(p.count,size_t(2*frames));
    float gain=p.level*0.01f;
    for (size_t i=0;i<n;++i) {
        stereo[i]=std::clamp(stereo[i]+gain*p.samples[p.head],-1.f,1.f);
        p.head=(p.head+1)%p.samples.size();
    }
    p.count-=n;
    p.changed.notify_one();
}

void Music::volume(int percent) {
    std::lock_guard<std::mutex> guard(impl->mutex);
    impl->level=std::clamp(percent,0,100);
}

bool Music::control(const std::string& action,const std::string& value) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.mutex);
    if (action=="repeat" && (value=="off" || value=="one" || value=="all")) p.repeat=value;
    else if (p.tracks.empty()) return false;
    else if (action=="play") {
        if (!p.active) p.reset(true);
        p.paused=false;
    } else if (action=="pause" && p.active) p.paused=true;
    else if (action=="stop") p.reset(false);
    else if (action=="select" && p.tracks.count(value)) {
        p.current=value;
        p.reset(p.active && !p.paused);
    } else if (action=="next" || action=="previous") {
        auto it=p.tracks.find(p.current);
        if (action=="previous") {
            if (it==p.tracks.begin()) it=p.tracks.end();
            --it;
        } else if (++it==p.tracks.end()) it=p.tracks.begin();
        p.current=*it;
        p.reset(p.active && !p.paused);
    } else return false;
    return true;
}

std::string Music::status() {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.mutex);
    std::ostringstream out;
    out<<"{\"playing\":"<<(p.active && !p.paused)<<",\"paused\":"<<p.paused
       <<",\"failed\":"<<p.failed<<",\"volume\":"<<p.level<<",\"repeat\":"<<std::quoted(p.repeat)
       <<",\"track\":"<<std::quoted(p.current)<<",\"tracks\":[";
    bool first=true;
    for (const auto& name:p.tracks) {
        if (!first) out<<',';
        out<<std::quoted(name);
        first=false;
    }
    out<<"]}";
    return out.str();
}

int Music::upload(const std::string& name,size_t bytes,const std::function<bool(const Sink&)>& read) {
    if (!validName(name) || !bytes) return 400;
    if (bytes>uploadLimit) return 413;
    std::error_code ec;
    auto& folder=impl->folder;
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
    Decoder decoder;
    float pcm[1152*2];
    if (!decoder.open(temp) || !drmp3_read_pcm_frames_f32(&decoder.source,1152,pcm)) return 415;
    // Publish only complete files. A concurrent upload can never overwrite one.
    if (link(temp.c_str(),(folder/name).c_str())!=0) return errno==EEXIST ? 409 : 500;
    std::lock_guard<std::mutex> guard(impl->mutex);
    impl->tracks.insert(name);
    if (impl->current.empty()) impl->current=name;
    return 204;
}
