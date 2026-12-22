#include "process.hpp"
#include "video.hpp"
#include "video_library.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace fs=std::filesystem;
using namespace std::chrono_literals;

namespace {
void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
}

template<typename Test>
void waitFor(Test test,const char* message) {
    for (int i=0;i<1000;++i) {
        if (test()) return;
        std::this_thread::sleep_for(5ms);
    }
    check(false,message);
}

void write(const fs::path& path,const std::string& data) { std::ofstream(path,std::ios::binary)<<data; }

std::string read(const fs::path& path) {
    std::ifstream input(path,std::ios::binary);
    return {std::istreambuf_iterator<char>{input},{}};
}

bool contains(const std::string& text,const std::string& part) { return text.find(part)!=std::string::npos; }

void checkStream() {
    ProcessOptions run;
    run.argv={"/bin/sh","-c","printf 'a\\0b'; echo problem >&2; head -c 200000 /dev/zero >&2; echo last >&2; printf c"};
    run.environment={"PATH=/usr/bin:/bin"};
    ProcessStream stream(run);
    std::string data;
    char buffer[16];
    while (auto n=stream.read(buffer,sizeof buffer,[]{ return false; })) data.append(buffer,n);
    check(data==std::string("a\0bc",4),"binary output while stderr is busy");
    check(stream.errors().size()<=4096 && contains(stream.errors(),"last"),"keep the end of stderr");
    run.argv={"/nonexistent/ffmpeg"};
    ProcessStream missing(run);
    check(!missing.read(buffer,sizeof buffer,[]{ return false; }) && contains(missing.errors(),"Cannot start"),"missing program");
}

void checkLibrary(const fs::path& dir) {
    fs::create_directories(dir);
    write(dir/"video.mp4","one");
    write(dir/"video.webm","three");
    write(dir/"notes.txt","x");
    Video details;
    details.title="Caf\xc3\xa9: \"Tour\"\t1/2";
    details.channel="Some Channel";
    details.source="youtube abc";
    details.url="https://example.com/v?a=1";
    details.duration=61;
    int first=0;
    {
        VideoLibrary library(dir/"videos",dir);
        auto revision=library.revision();
        auto [status,id]=library.import(dir/"video.mp4",details);
        first=id;
        check(status==204 && library.revision()!=revision && library.video(id)->file=="Caf\xc3\xa9- \"Tour\" 1-2.mp4" &&
              fs::file_size(library.folder()/library.video(id)->file)==3,"import");
        check(library.import(dir/"video.mp4",details).first==204 &&
              fs::exists(library.folder()/"Caf\xc3\xa9- \"Tour\" 1-2 (2).mp4"),"never replace a file");
        check(library.import(dir/"notes.txt",details).first==415 && library.import(dir/"gone.mp4",details).first==415,
              "reject other files");
        auto [plain,untitled]=library.import(dir/"video.webm",{});
        check(plain==204 && library.video(untitled)->title=="Download.webm","fallback title");
        check(library.sources().size()==2 && contains(library.json(),R"("channel":"Some Channel")") &&
              contains(library.json(),R"("duration":61,"size":3)") && contains(library.json(),R"("bytes":11)"),"listing");
        check(library.remove(untitled)==204 && library.remove(untitled)==404 && !fs::exists(library.folder()/"Download.webm"),
              "delete");
        fs::remove(library.folder()/"Caf\xc3\xa9- \"Tour\" 1-2 (2).mp4");
    }
    VideoLibrary library(dir/"videos",dir);
    auto video=library.video(first);
    check(video && video->title=="Caf\xc3\xa9: \"Tour\" 1/2" && video->source==details.source && video->url==details.url &&
          video->duration==61 && video->size==3 && library.sources().size()==1,"index survives a restart without missing files");
    check(library.import(dir/"video.mp4",details).second>3,"IDs are never reused");
}

// Pictures of 4x2 pixels at 50 fps whose bytes count up, and a constant tone.
// The file content selects the behavior.
const char* fakeFfmpeg=R"sh(#!/bin/sh
echo "$*" >> "$(dirname "$0")/calls"
kind=picture; file=""
for arg; do
  case "$arg" in 0:a:0) kind=sound;; file:*) file=${arg#file:};; esac
done
mode=$(cat "$file")
if [ "$mode" = broken ]; then echo "Invalid data found" >&2; exit 1; fi
if [ $kind = sound ]; then
  [ "$mode" = silent ] && { echo "Stream map '0:a:0' matches no streams." >&2; exit 1; }
  if [ "$mode" = endless ]; then tr '\0' '?' < /dev/zero; else head -c 384000 /dev/zero | tr '\0' '?'; fi
  exit 0
fi
echo "YUV4MPEG2 W4 H2 F50:1 Ip A1:1 C420mpeg2 XYSCSS=420MPEG2"
i=0
while [ $i -lt 50 ] || [ "$mode" = endless ]; do printf 'FRAME\n%012d' $i; i=$((i+1)); done
)sh";

int number(const VideoFrame& frame) { return std::stoi(std::string(reinterpret_cast<const char*>(frame.data.get()),12)); }

void checkPlayer(const fs::path& dir) {
    fs::create_directories(dir/"tools");
    VideoLibrary library(dir/"videos",{});
    auto add=[&](const std::string& mode,int seconds) {
        write(dir/"video.mp4",mode);
        Video details;
        details.title=mode;
        details.duration=seconds;
        int id=library.import(dir/"video.mp4",details).second;
        fs::remove(dir/"video.mp4");
        return id;
    };
    int normal=add("normal",1), silent=add("silent",1), broken=add("broken",1), endless=add("endless",100);
    VideoPlayer::Options options;
    options.search={dir/"tools"};
    options.width=1280;
    options.height=720;
    options.fps=30;
    VideoPlayer player(library,options);
    auto has=[&](const std::string& part){ return contains(player.status(),part); };
    auto loaded=[&]{ return has("\"loading\":0"); };
    check(player.play(99)==404 && player.play(normal)==412 && !player.active() && !player.control("pause"),"validation");
    write(dir/"tools/ffmpeg",fakeFfmpeg);
    chmod((dir/"tools/ffmpeg").c_str(),0700);

    // Without a sound device the steady clock runs the picture.
    auto start=std::chrono::steady_clock::now();
    check(player.play(silent)==204 && player.active() && player.current()==silent,"play");
    int last=-1, seen=0;
    while (player.active()) {
        if (auto frame=player.frame()) {
            int n=number(*frame);
            check(frame->width==4 && frame->height==2 && n>=last,"pictures in order");
            seen+=n!=last;
            last=n;
        }
        check(std::chrono::steady_clock::now()-start<10s,"end of the video");
        std::this_thread::sleep_for(2ms);
    }
    check(seen>=25 && last>=47 && std::chrono::steady_clock::now()-start>900ms && !player.frame() && has(R"("error":"")"),
          "full playback in real time");
    // It also ends while nobody asks for pictures, as with a sleeping display.
    check(player.play(silent)==204,"play unseen");
    waitFor([&]{ return !player.active(); },"end without drawing");

    check(player.play(broken)==204,"start a broken file");
    waitFor([&]{ return !player.active(); },"stop after an error");
    check(has(R"("error":"Invalid data found")") && has(R"("title":"broken")"),"report the ffmpeg error");

    // With sound, only the samples taken move the clock.
    player.output(true);
    std::array<float,960> buffer{};
    auto mix=[&](int blocks) {
        for (int i=0;i<blocks;++i) {
            buffer.fill(0);
            // The callback may skip a contended lock once. Retry like the next callback would.
            for (int n=0; n<200 && buffer[0]==0; ++n) {
                player.mix(buffer.data(),480);
                if (buffer[0]==0) std::this_thread::sleep_for(1ms);
            }
            player.frame();
        }
    };
    player.volume(50);
    check(player.play(normal)==204 && has(R"("error":"")"),"play with sound");
    waitFor(loaded,"fill the buffers");
    std::this_thread::sleep_for(100ms);
    check(number(*player.frame())<=2,"wait for the audio device");
    mix(50);
    check(std::abs(buffer[0]-0.5f*0.747f)<0.01f && std::abs(buffer[959]-buffer[0])<0.001f,"mix at the video volume");
    waitFor([&]{ return number(*player.frame())>=24; },"decode up to the sound");
    auto frame=player.frame();
    check(number(*frame)<=27 && has(R"("elapsed":0.5)"),"picture follows the sound");
    check(player.control("pause") && has(R"("playing":0,"paused":1)"),"pause");
    buffer.fill(0);
    player.mix(buffer.data(),480);
    std::this_thread::sleep_for(60ms);
    check(buffer[0]==0 && number(*player.frame())<=27 && has(R"("elapsed":0.5)"),"silent and still while paused");
    check(player.control("resume"),"resume");
    mix(50);
    waitFor([&]{ return !player.active(); },"end after the last sample");

    // Seeking restarts ffmpeg there. A paused video shows the new picture.
    check(player.play(endless)==204,"play a long video");
    waitFor(loaded,"load");
    check(player.control("pause") && !player.control("seek","x") && !player.control("seek","-1") && !player.control("jump") &&
          player.control("seek","42500"),"seek");
    waitFor([&]{ auto f=player.frame(); return f && f->time>=42.5; },"picture at the new position");
    check(player.frame()->time==42.5 && has(R"("paused":1)") && has(R"("elapsed":42.5)"),"stay paused at the position");
    auto calls=read(dir/"tools/calls");
    check(contains(calls,"-ss 42.500 -i file:") && contains(calls,"min(1280/(iw*sar),720/ih)") &&
          contains(calls,"min(source_fps,30)"),"ffmpeg arguments");
    check(player.control("toggle") && has(R"("playing":1)"),"toggle");
    // Changing the video and stopping work at any time.
    for (int i=0;i<20;++i) check(player.play(i%2 ? endless : normal)==204,"switch quickly");
    waitFor(loaded,"load after switching");
    check(player.current()==endless && player.control("stop") && !player.active() && !player.current() && !player.frame(),
          "stop");
    check(player.play(endless)==204,"quit while playing");
    waitFor(loaded,"playing before quitting");
}
} // namespace

int main() {
    auto dir=(fs::temp_directory_path()/"fireplace-video-XXXXXX").string();
    check(mkdtemp(dir.data())!=nullptr,"test directory");
    struct Cleanup {
        std::string path;
        ~Cleanup() { fs::remove_all(path); }
    } cleanup{dir};
    try {
        checkStream();
        checkLibrary(fs::path(dir)/"library");
        checkPlayer(fs::path(dir)/"player");
    } catch (const std::exception& e) {
        std::cerr<<"Video test failed: "<<e.what()<<'\n';
        return 1;
    }
    std::cout<<"Video tests passed.\n";
}
