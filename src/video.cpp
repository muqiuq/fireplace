#include "video.hpp"
#include "process.hpp"
#include "text.hpp"
#include "video_library.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>

namespace fs=std::filesystem;
using namespace std::chrono_literals;

namespace {
using Clock=std::chrono::steady_clock;
constexpr int sampleRate=48000;
constexpr size_t frameLimit=6, sampleLimit=2*sampleRate;
// How far the picture may fall behind before playback waits for it.
constexpr double tolerance=0.75;

// "YUV4MPEG2 W1280 H720 F30000:1001 …"
bool parseHeader(const std::string& header,int& width,int& height,double& seconds) {
    std::istringstream fields(header);
    std::string field;
    if (!(fields>>field) || field!="YUV4MPEG2") return false;
    int rate=0, scale=0;
    while (fields>>field) {
        if (field[0]=='W') width=std::atoi(field.c_str()+1);
        else if (field[0]=='H') height=std::atoi(field.c_str()+1);
        else if (field[0]=='F') std::sscanf(field.c_str(),"F%d:%d",&rate,&scale);
        else if (field[0]=='C' && field.rfind("C420",0)!=0) return false;
    }
    if (width<2 || height<2 || width>8192 || height>8192 || width%2 || height%2 || rate<=0 || scale<=0) return false;
    seconds=double(scale)/rate;
    return true;
}
} // namespace

struct VideoPlayer::Impl {
    VideoLibrary& library;
    Options options;
    std::mutex mutex;
    std::condition_variable changed;
    std::thread picture, sound;
    bool quit=false;
    unsigned long serials=0;                // Only the picture thread uses it

    // Everything below belongs to the lock, except the two atomics for quick checks.
    std::atomic<bool> open{false};
    std::atomic<int> id{0};
    unsigned revision=0;                    // Changes with every play, seek and stop
    bool paused=false, device=false, failed=false;
    int level=60, duration=-1;
    std::string title, error, program;
    fs::path file;
    double startAt=0;

    // `base` is the position at `stamp`. It advances with the samples taken,
    // or with the steady clock when there is no sound (left).
    double base=0;
    Clock::time_point stamp{};
    bool ready=false;                       // Both buffers were filled once
    std::deque<std::shared_ptr<const VideoFrame>> frames;
    std::shared_ptr<const VideoFrame> shown;
    bool fresh=false;                       // Show the next picture even while paused
    bool pictureEnded=false, soundEnded=false;
    double end=0;                           // When the last picture is over
    std::vector<float> samples=std::vector<float>(sampleLimit);
    size_t head=0, count=0;

    Impl(VideoLibrary& videos,Options settings) : library(videos), options(std::move(settings)) {
        picture=std::thread([this]{ run(&Impl::decodePicture); });
        sound=std::thread([this]{ run(&Impl::decodeSound); });
    }
    ~Impl() {
        {
            std::lock_guard<std::mutex> guard(mutex);
            quit=true;
            ++revision;
        }
        changed.notify_all();
        picture.join();
        sound.join();
    }

    // The functions down to reset() need the lock.
    bool soundLeft() const { return device && !(soundEnded && !count); }
    double position(Clock::time_point now) const {
        if (!open || paused || !ready) return base;
        double since=std::chrono::duration<double>(now-stamp).count();
        // Smooth the steps between audio callbacks without running ahead of them.
        return base+(soundLeft() ? std::min(since,0.03) : since);
    }
    void hold() {
        auto now=Clock::now();
        base=position(now);
        stamp=now;
    }
    void settle() {
        if (ready || !open) return;
        bool picture=pictureEnded || (frames.size()>=frameLimit && frames.back()->time>=base);
        if (!picture || (device && !soundEnded && count<sampleLimit/2)) return;
        ready=true;
        stamp=Clock::now();
    }
    void reset(bool play,double from) {
        ++revision;
        open=play;
        if (!play) {
            id=0;
            shown.reset();
            paused=false;
        }
        startAt=base=end=from;
        stamp=Clock::now();
        ready=pictureEnded=soundEnded=false;
        fresh=play;
        frames.clear();
        head=count=0;
        changed.notify_all();
    }

    void run(void (Impl::*decode)(unsigned,const std::string&,const fs::path&,double)) {
        unsigned done=0;
        std::unique_lock<std::mutex> guard(mutex);
        for (;;) {
            changed.wait(guard,[&]{ return quit || (open && revision!=done); });
            if (quit) return;
            done=revision;
            auto run=program;
            auto path=file;
            double from=startAt;
            guard.unlock();
            (this->*decode)(done,run,path,from);
            guard.lock();
        }
    }

    ProcessOptions command(const std::string& run,const fs::path& path,double from,
                           const std::vector<std::string>& output) const {
        std::ostringstream start;
        start<<std::fixed<<std::setprecision(3)<<from;
        ProcessOptions child;
        child.argv={run,"-nostdin","-v","error","-ss",start.str(),"-i","file:"+path.string()};
        child.argv.insert(child.argv.end(),output.begin(),output.end());
        child.argv.push_back("pipe:1");
        child.environment={"PATH=/usr/bin:/bin"};
        child.niceness=0;
        return child;
    }

    void decodePicture(unsigned version,const std::string& run,const fs::path& path,double from) {
        auto stale=[&]{
            std::lock_guard<std::mutex> guard(mutex);
            return quit || revision!=version;
        };
        // Fit into the limits without enlarging, square up the pixels and
        // convert to one color space at a constant rate starting at zero.
        auto w=std::to_string(options.width), h=std::to_string(options.height), rate=std::to_string(options.fps);
        auto fit="min(1,min("+w+"/(iw*sar),"+h+"/ih))";
        auto filter="fps=fps='if(gt(source_fps,1),min(source_fps,"+rate+"),"+std::to_string(std::min(options.fps,30))+
            ")':start_time=0,scale=w='max(2,trunc("+fit+"*iw*sar/2)*2)':h='max(2,trunc("+fit+
            "*ih/2)*2)':out_color_matrix=bt709:out_range=tv,setsar=1,format=yuv420p";
        ProcessStream stream(command(run,path,from,{"-map","0:v:0","-an","-sn","-vf",filter,"-f","yuv4mpegpipe","-strict","-1"}));
        std::string pending;
        // Header lines are short. Read them byte-wise from a small buffer and
        // the pictures straight into their own memory.
        auto fill=[&](std::uint8_t* target,size_t size) {
            size_t have=std::min(size,pending.size());
            std::memcpy(target,pending.data(),have);
            pending.erase(0,have);
            while (have<size) {
                auto n=stream.read(target+have,size-have,stale);
                if (!n) return false;
                have+=n;
            }
            return true;
        };
        auto line=[&](std::string& text) {
            for (;;) {
                auto stop=pending.find('\n');
                if (stop!=std::string::npos) {
                    text=pending.substr(0,stop);
                    pending.erase(0,stop+1);
                    return true;
                }
                char buffer[256];
                auto n=pending.size()<4096 ? stream.read(buffer,sizeof buffer,stale) : 0;
                if (!n) return false;
                pending.append(buffer,n);
            }
        };
        std::string text;
        int width=0, height=0;
        double step=0;
        long long index=0;
        if (line(text) && parseHeader(text,width,height,step)) {
            size_t bytes=size_t(width)*height*3/2;
            while (line(text) && text.rfind("FRAME",0)==0) {
                auto next=std::make_shared<VideoFrame>();
                next->width=width;
                next->height=height;
                next->time=from+index++*step;
                next->serial=++serials;
                next->data.reset(new std::uint8_t[bytes]);
                if (!fill(next->data.get(),bytes) || !queue(version,std::move(next),step)) break;
            }
        }
        finish(version,index>0,stream.errors());
    }

    bool queue(unsigned version,std::shared_ptr<const VideoFrame> next,double step) {
        std::unique_lock<std::mutex> guard(mutex);
        for (;;) {
            if (quit || revision!=version) return false;
            if (frames.size()<frameLimit) break;
            // Nobody takes pictures while the display sleeps. Drop those that are over.
            if (frames[1]->time<=position(Clock::now())) {
                frames.pop_front();
                continue;
            }
            changed.wait_for(guard,20ms);
        }
        end=next->time+step;
        if (ready && next->time<position(Clock::now())-tolerance) {
            hold();
            ready=false;
        }
        frames.push_back(std::move(next));
        settle();
        return true;
    }

    // Wait for the end of playback, then return to the fire.
    void finish(unsigned version,bool any,const std::string& errors) {
        std::unique_lock<std::mutex> guard(mutex);
        if (quit || revision!=version) return;
        // Seeking to the very end leaves no picture. That is a normal end.
        if (!any && startAt<=0) {
            auto message=cleanText(errors.substr(0,errors.find('\n')));
            error=message.empty() ? "ffmpeg found no picture in this file." : truncateUtf8(message,300);
            failed=true;
            reset(false,0);
            return;
        }
        pictureEnded=true;
        settle();
        for (;;) {
            if (quit || revision!=version) return;
            if (ready && !paused && !soundLeft() && position(Clock::now())>=end) {
                reset(false,0);
                return;
            }
            changed.wait_for(guard,20ms);
        }
    }

    void decodeSound(unsigned version,const std::string& run,const fs::path& path,double from) {
        {
            std::lock_guard<std::mutex> guard(mutex);
            if (!device) return;
        }
        auto stale=[&]{
            std::lock_guard<std::mutex> guard(mutex);
            return quit || revision!=version;
        };
        // A video without sound makes ffmpeg fail at once, which ends the sound here.
        ProcessStream stream(command(run,path,from,{"-map","0:a:0","-vn","-sn","-af","aresample=async=1:first_pts=0",
                                                    "-ac","2","-ar",std::to_string(sampleRate),"-f","f32le"}));
        float pcm[4096];
        size_t have=0;
        while (auto n=stream.read(reinterpret_cast<char*>(pcm)+have,sizeof pcm-have,stale)) {
            have+=n;
            size_t whole=have/(2*sizeof(float))*2;
            std::unique_lock<std::mutex> guard(mutex);
            changed.wait(guard,[&]{ return quit || revision!=version || count+whole<=samples.size(); });
            if (quit || revision!=version) return;
            for (size_t i=0; i<whole; ++i) samples[(head+count+i)%samples.size()]=pcm[i];
            count+=whole;
            settle();
            guard.unlock();
            have-=whole*sizeof(float);
            std::memmove(pcm,pcm+whole,have);
        }
        std::lock_guard<std::mutex> guard(mutex);
        if (quit || revision!=version) return;
        soundEnded=true;
        settle();
    }
};

VideoPlayer::VideoPlayer(VideoLibrary& library) : VideoPlayer(library,Options{}) {}
VideoPlayer::VideoPlayer(VideoLibrary& library,Options options) : impl(new Impl(library,std::move(options))) {}
VideoPlayer::~VideoPlayer()=default;

bool VideoPlayer::active() const { return impl->open; }
int VideoPlayer::current() const { return impl->id; }

void VideoPlayer::output(bool available) {
    std::lock_guard<std::mutex> guard(impl->mutex);
    impl->device=available;
}

void VideoPlayer::volume(int percent) {
    std::lock_guard<std::mutex> guard(impl->mutex);
    impl->level=std::clamp(percent,0,100);
}

int VideoPlayer::play(int id) {
    auto& p=*impl;
    auto video=p.library.video(id);
    if (!video) return 404;
    auto program=findTool(p.options.search.empty() ? toolFolders() : p.options.search,"ffmpeg");
    if (program.empty()) return 412;
    std::lock_guard<std::mutex> guard(p.mutex);
    p.program=program;
    p.file=p.library.folder()/video->file;
    p.title=video->title;
    p.duration=video->duration;
    p.error.clear();
    p.failed=p.paused=false;
    p.shown.reset();
    p.reset(true,0);
    p.id=id;
    return 204;
}

bool VideoPlayer::control(const std::string& action,const std::string& value) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.mutex);
    if (!p.open) return false;
    if (action=="stop") p.reset(false,0);
    else if (action=="pause" || action=="resume" || action=="toggle") {
        p.hold();
        p.paused=action=="toggle" ? !p.paused : action=="pause";
        p.changed.notify_all();
    } else if (action=="seek") {
        long long ms=-1;
        auto end=value.data()+value.size();
        auto parsed=std::from_chars(value.data(),end,ms);
        if (parsed.ec!=std::errc{} || parsed.ptr!=end || ms<0 || ms>86400000) return false;
        double seconds=ms/1000.0;
        if (p.duration>0) seconds=std::min(seconds,double(p.duration));
        p.reset(true,seconds);
    } else return false;
    return true;
}

std::shared_ptr<const VideoFrame> VideoPlayer::frame() {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.mutex);
    if (!p.open) return nullptr;
    double now=p.position(Clock::now());
    bool taken=false;
    while (!p.frames.empty() && (p.fresh || p.frames.front()->time<=now)) {
        p.shown=std::move(p.frames.front());
        p.frames.pop_front();
        p.fresh=false;
        taken=true;
    }
    if (taken) p.changed.notify_all();
    return p.shown;
}

void VideoPlayer::mix(float* stereo,int frames) {
    auto& p=*impl;
    std::unique_lock<std::mutex> guard(p.mutex,std::try_to_lock);
    if (!guard || !p.open || p.paused || !p.ready || !p.soundLeft()) return;
    size_t n=std::min(p.count,size_t(2*frames));
    float gain=p.level*0.01f;
    for (size_t i=0; i<n; ++i) {
        stereo[i]=std::clamp(stereo[i]+gain*p.samples[p.head],-1.f,1.f);
        p.head=(p.head+1)%p.samples.size();
    }
    p.count-=n;
    p.base+=double(n/2)/sampleRate;
    p.stamp=Clock::now();
    p.changed.notify_all();
}

std::string VideoPlayer::status() {
    auto& p=*impl;
    auto revision=p.library.revision();
    std::ostringstream out;
    std::lock_guard<std::mutex> guard(p.mutex);
    bool open=p.open;
    double elapsed=open ? p.position(Clock::now()) : 0;
    if (p.duration>0) elapsed=std::min(elapsed,double(p.duration));
    out<<"{\"active\":"<<open<<",\"playing\":"<<(open && !p.paused)<<",\"paused\":"<<p.paused
       <<",\"loading\":"<<(open && !p.ready)<<",\"current\":"<<p.id.load()
       <<",\"title\":"<<jsonString(open || p.failed ? p.title : "")<<",\"error\":"<<jsonString(p.error)
       <<",\"volume\":"<<p.level<<",\"duration\":"<<(open ? p.duration : -1)
       <<",\"elapsed\":"<<std::fixed<<std::setprecision(1)<<elapsed
       <<",\"libraryRevision\":"<<revision<<'}';
    return out.str();
}
