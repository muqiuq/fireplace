#include "music.hpp"
#include "audio.hpp"
#include "library.hpp"
#include "text.hpp"

#define DR_MP3_ONLY_MP3
#define DR_MP3_IMPLEMENTATION
#include "vendor/dr_mp3.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <condition_variable>
#include <iomanip>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <sys/stat.h>
#include <thread>
#include <vector>

namespace fs=std::filesystem;

namespace {
struct Decoder {
    drmp3 source{};
    bool opened=false;
    bool open(const fs::path& file) {
        struct stat info{};
        return lstat(file.c_str(),&info)==0 && S_ISREG(info.st_mode) &&
               (opened=drmp3_init_file(&source,file.c_str(),nullptr));
    }
    ~Decoder() { if (opened) drmp3_uninit(&source); }
};

int parseId(const std::string& value) {
    int id=0;
    auto end=value.data()+value.size();
    auto parsed=std::from_chars(value.data(),end,id);
    return parsed.ec==std::errc{} && parsed.ptr==end && id>0 ? id : 0;
}
} // namespace

struct Music::Impl {
    Library& library;
    // The play order holds track IDs from the current source, shuffled if requested.
    std::vector<int> order;
    size_t position=0;
    int current=0;
    std::string source="library", repeat="off";
    bool shuffle=false;
    bool active=false, paused=false, failed=false, quit=false;
    int level=35;
    unsigned seen=0;
    size_t played=0;
    // Seconds into the current track where the next decode starts.
    double startAt=0;
    // Built on the first seek within a track and kept for later seeks.
    // Only the decoder thread touches it.
    std::vector<drmp3_seek_point> seekPoints;
    int seekTrack=0;
    uintmax_t seekSize=0;
    std::mt19937 random;
    std::mutex mutex;
    std::condition_variable changed;
    std::thread worker;

    // Only decoded stereo samples cross into the real-time audio callback.
    std::array<float,32768> samples{};
    size_t head=0, count=0;
    unsigned revision=0;

    Impl(Library& music,unsigned seed) : library(music), random(seed ? seed : std::random_device{}()) {
        sync();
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
        played=0;
        startAt=0;
        changed.notify_all();
    }
    std::vector<int> shuffled(std::vector<int> list,int first) {
        std::shuffle(list.begin(),list.end(),random);
        auto it=std::find(list.begin(),list.end(),first);
        if (it!=list.end()) std::iter_swap(list.begin(),it);
        return list;
    }
    // Keep the shuffled order of the tracks that remain and add new ones at random.
    std::vector<int> merge(const std::vector<int>& list) {
        std::map<int,int> left;
        for (int id:list) ++left[id];
        std::vector<int> result, added;
        for (int id:order) {
            auto it=left.find(id);
            if (it!=left.end() && it->second>0) {
                --it->second;
                result.push_back(id);
            }
        }
        for (int id:list) {
            auto& n=left[id];
            if (n>0) {
                --n;
                added.push_back(id);
            }
        }
        std::shuffle(added.begin(),added.end(),random);
        result.insert(result.end(),added.begin(),added.end());
        return result;
    }
    // Call with the lock held after the library or the source changed.
    void apply(std::vector<int> list,unsigned version) {
        seen=version;
        order=shuffle ? merge(list) : std::move(list);
        if (position<order.size() && order[position]==current) return;
        auto it=std::find(order.begin(),order.end(),current);
        if (it!=order.end()) {
            position=size_t(it-order.begin());
            return;
        }
        // The current track was deleted or removed from the playlist.
        if (order.empty()) {
            position=0;
            current=0;
            reset(false);
            return;
        }
        bool had=current!=0;
        position=std::min(position,order.size()-1);
        current=order[position];
        if (had && active) reset(!paused);
    }
    // Call without the lock. The audio callback only try-locks this mutex,
    // so it must never be held while waiting for the library.
    void sync() {
        bool force=false;
        for (int attempt=0; attempt<4; ++attempt) {
            auto version=library.revision();
            std::string from;
            {
                std::lock_guard<std::mutex> guard(mutex);
                if (!force && version==seen) return;
                from=source;
            }
            auto list=library.order(from);
            std::lock_guard<std::mutex> guard(mutex);
            if (source!=from) continue;
            if (!list) {
                // The playlist was deleted. Fall back to the whole library.
                source="library";
                force=true;
                continue;
            }
            apply(std::move(*list),version);
            return;
        }
    }
    // Jump without decoding everything before the target. The seek table
    // comes from a scan of the frame headers, which needs no audio decoding.
    bool seek(drmp3& mp3,int track,const fs::path& path,double seconds) {
        std::error_code error;
        auto size=fs::file_size(path,error);
        if (seekTrack!=track || seekSize!=size) {
            drmp3_uint32 points=1024;
            seekPoints.resize(points);
            if (drmp3_calculate_seek_points(&mp3,&points,seekPoints.data())) seekPoints.resize(points);
            else seekPoints.clear();
            seekTrack=track;
            seekSize=size;
        }
        if (!seekPoints.empty()) drmp3_bind_seek_table(&mp3,drmp3_uint32(seekPoints.size()),seekPoints.data());
        return drmp3_seek_to_pcm_frame(&mp3,drmp3_uint64(seconds*mp3.sampleRate));
    }
    bool decode(const fs::path& path,unsigned id,int track,double from) {
        Decoder decoder;
        if (!decoder.open(path)) return false;
        auto& mp3=decoder.source;
        std::unique_ptr<SDL_AudioStream,decltype(&SDL_FreeAudioStream)> stream(
            SDL_NewAudioStream(AUDIO_F32SYS,mp3.channels,mp3.sampleRate,
                               AUDIO_F32SYS,2,Crackle::sampleRate),SDL_FreeAudioStream);
        if (!stream) return false;
        bool decoded=false;
        if (from>0) {
            // A position past the end finishes the track.
            if (!seek(mp3,track,path,from)) return true;
            decoded=true;
        }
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
    // Call with the lock held when a track finished.
    void advance() {
        if (order.empty()) {
            reset(false);
            return;
        }
        if (position+1<order.size()) {
            current=order[++position];
            return;
        }
        if (shuffle && order.size()>1) order=shuffled(order,0);
        position=0;
        current=order[0];
        if (repeat!="all") reset(false);
    }
    void run() {
        std::unique_lock<std::mutex> guard(mutex);
        for (;;) {
            changed.wait(guard,[&]{return quit || active;});
            if (quit) return;
            guard.unlock();
            sync();
            guard.lock();
            if (quit) return;
            if (!active) continue;
            auto id=revision;
            int track=current;
            double from=startAt;
            startAt=0;
            played=size_t(from*Crackle::sampleRate)*2;
            guard.unlock();
            auto path=library.path(track);
            bool ok=!path.empty() && decode(path,id,track,from);
            guard.lock();
            // Drain the last samples before changing the title or looping.
            changed.wait(guard,[&]{return quit || revision!=id || !count;});
            if (quit) return;
            if (revision!=id) continue;
            if (!ok) {
                reset(false);
                failed=true;
            } else if (repeat!="one") advance();
        }
    }
};

Music::Music(Library& library,unsigned seed) : impl(new Impl(library,seed)) {}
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
    p.played+=n;
    p.changed.notify_one();
}

void Music::volume(int percent) {
    std::lock_guard<std::mutex> guard(impl->mutex);
    impl->level=std::clamp(percent,0,100);
}

bool Music::control(const std::string& action,const std::string& value) {
    auto& p=*impl;
    p.sync();
    if (action=="source") {
        // The whole library, a playlist ID, or every track of an artist or album.
        bool group=(value.rfind("artist:",0)==0 || value.rfind("album:",0)==0) && value.size()<=420;
        auto from=value=="library" || group ? value : std::to_string(parseId(value));
        if (from=="0") return false;
        auto version=p.library.revision();
        auto list=p.library.order(from);
        if (!list) return false;
        std::lock_guard<std::mutex> guard(p.mutex);
        p.source=from;
        p.seen=version;
        p.order=p.shuffle ? p.shuffled(std::move(*list),0) : std::move(*list);
        p.position=0;
        p.current=p.order.empty() ? 0 : p.order[0];
        p.reset(p.active && !p.paused && p.current);
        return true;
    }
    if (action=="seek") {
        // Milliseconds into the current track. Playing continues, a paused
        // track stays paused, and a stopped track pauses at the new position.
        long long ms=-1;
        auto end=value.data()+value.size();
        auto parsed=std::from_chars(value.data(),end,ms);
        if (parsed.ec!=std::errc{} || parsed.ptr!=end || ms<0 || ms>86400000) return false;
        int id;
        {
            std::lock_guard<std::mutex> guard(p.mutex);
            id=p.current;
        }
        auto track=p.library.track(id);
        if (!track) return false;
        double seconds=ms/1000.0;
        if (track->duration>0) seconds=std::min(seconds,double(track->duration));
        std::lock_guard<std::mutex> guard(p.mutex);
        if (p.current!=id || p.order.empty()) return false;
        bool hold=!p.active || p.paused;
        p.reset(true);
        p.paused=hold;
        p.startAt=seconds;
        p.played=size_t(seconds*Crackle::sampleRate)*2;
        return true;
    }
    if (action=="shuffle") {
        if (value!="0" && value!="1") return false;
        std::string from;
        {
            std::lock_guard<std::mutex> guard(p.mutex);
            from=p.source;
        }
        auto version=p.library.revision();
        auto list=p.library.order(from);
        std::lock_guard<std::mutex> guard(p.mutex);
        if (!list || from!=p.source) return false;
        p.shuffle=value=="1";
        p.seen=version;
        p.order=p.shuffle ? p.shuffled(std::move(*list),p.current) : std::move(*list);
        auto it=std::find(p.order.begin(),p.order.end(),p.current);
        p.position=it==p.order.end() ? 0 : size_t(it-p.order.begin());
        if (it==p.order.end()) p.current=p.order.empty() ? 0 : p.order[0];
        return true;
    }
    if (action=="select" || (action=="play" && !value.empty())) {
        // Older remotes select by filename.
        int id=parseId(value);
        if (!id) id=p.library.findFile(value);
        if (!id || !p.library.track(id)) return false;
        bool listed;
        {
            std::lock_guard<std::mutex> guard(p.mutex);
            listed=std::find(p.order.begin(),p.order.end(),id)!=p.order.end();
        }
        // A track outside the current playlist switches playback to the library.
        std::optional<std::vector<int>> all;
        unsigned version=0;
        if (!listed) {
            version=p.library.revision();
            all=p.library.order("library");
        }
        std::lock_guard<std::mutex> guard(p.mutex);
        if (all) {
            p.source="library";
            p.seen=version;
            p.order=p.shuffle ? p.shuffled(std::move(*all),id) : std::move(*all);
        }
        auto it=std::find(p.order.begin(),p.order.end(),id);
        if (it==p.order.end()) return false;
        p.position=size_t(it-p.order.begin());
        p.current=id;
        p.reset(action=="play" || (p.active && !p.paused));
        return true;
    }
    std::lock_guard<std::mutex> guard(p.mutex);
    if (action=="repeat" && (value=="off" || value=="one" || value=="all")) p.repeat=value;
    else if (p.order.empty()) return false;
    else if (action=="play") {
        if (!p.active) p.reset(true);
        p.paused=false;
    } else if (action=="pause" && p.active) p.paused=true;
    else if (action=="stop") p.reset(false);
    else if (action=="next" || action=="previous") {
        if (action=="previous") p.position=p.position ? p.position-1 : p.order.size()-1;
        else p.position=(p.position+1)%p.order.size();
        p.current=p.order[p.position];
        p.reset(p.active && !p.paused);
    } else return false;
    return true;
}

std::string Music::status() {
    auto& p=*impl;
    p.sync();
    int id;
    std::vector<int> upcoming;
    {
        std::lock_guard<std::mutex> guard(p.mutex);
        id=p.current;
        // A preview of what follows. A shuffled order is reshuffled when it
        // wraps, so stop at its end.
        auto n=p.order.size();
        for (size_t i=1; i<=5 && i<n; ++i) {
            size_t k=p.position+i;
            if (k>=n && (p.repeat!="all" || p.shuffle)) break;
            upcoming.push_back(p.order[k%n]);
        }
    }
    auto track=p.library.track(id);
    auto version=p.library.revision();
    std::ostringstream out;
    std::lock_guard<std::mutex> guard(p.mutex);
    double elapsed=double(p.played)/2/Crackle::sampleRate;
    out<<"{\"playing\":"<<(p.active && !p.paused)<<",\"paused\":"<<p.paused
       <<",\"failed\":"<<p.failed<<",\"volume\":"<<p.level<<",\"repeat\":"<<jsonString(p.repeat)
       <<",\"shuffle\":"<<p.shuffle<<",\"source\":"<<jsonString(p.source)
       <<",\"current\":"<<id<<",\"position\":"<<p.position<<",\"count\":"<<p.order.size()
       <<",\"title\":"<<jsonString(track ? track->title : "")
       <<",\"artist\":"<<jsonString(track ? track->artist : "")
       <<",\"duration\":"<<(track ? track->duration : -1)
       <<",\"elapsed\":"<<std::fixed<<std::setprecision(1)<<elapsed
       <<",\"libraryRevision\":"<<version
       <<",\"track\":"<<jsonString(track ? track->file : "")<<",\"next\":[";
    for (size_t i=0; i<upcoming.size(); ++i) out<<(i ? "," : "")<<upcoming[i];
    out<<"]}";
    return out.str();
}
