#include "digest.hpp"
#include "library.hpp"
#include "process.hpp"
#include "video_library.hpp"
#include "ytdlp.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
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
        std::this_thread::sleep_for(10ms);
    }
    check(false,message);
}

void write(const fs::path& path,const std::string& data,bool executable=false) {
    std::ofstream(path,std::ios::binary)<<data;
    if (executable) chmod(path.c_str(),0700);
}

std::string read(const fs::path& path) {
    std::ifstream input(path,std::ios::binary);
    return {std::istreambuf_iterator<char>{input},{}};
}

bool contains(const std::string& text,const std::string& part) { return text.find(part)!=std::string::npos; }

bool alive(pid_t pid) { return kill(pid,0)==0; }

void checkValidation() {
    for (auto url:{"https://github.com/yt-dlp/yt-dlp","https://github.com/a/b/","https://github.com/a-b/c.d_e"})
        check(Ytdlp::validSource(url),"accept GitHub repositories");
    for (auto url:{"http://github.com/a/b","https://github.com/a","https://github.com/a/b/c","https://github.com/-a/b",
                   "https://github.com/a/..","https://github.com.evil.example/a/b","https://github.com/a/b?x=1",
                   "https://github.com/a/b#x","","https://github.com/a/b%2F","https://github.com/ a/b"})
        check(!Ytdlp::validSource(url),"reject other sources");
    check(!Ytdlp::validSource("https://github.com/"+std::string(40,'a')+"/b"),"owner length");
    for (auto url:{"https://www.youtube.com/watch?v=x","http://example.com","https://soundcloud.com/a/b",
                   "HTTPS://Example.com/caf\xc3\xa9"})
        check(Ytdlp::validUrl(url),"accept any http or https URL");
    for (auto url:{"ftp://x","https://","https:///x","javascript:alert(1)","https://a b","https://x\n","-https://x",
                   "file:///etc/passwd","https://x\x7f"})
        check(!Ytdlp::validUrl(url),"reject other URLs");
    check(!Ytdlp::validUrl("https://x/"+std::string(2000,'a')),"URL length");
}

void checkProcess(const fs::path& dir) {
    std::vector<std::string> lines;
    auto collect=[&](const std::string& line){ lines.push_back(line); };
    ProcessOptions run;
    run.argv={"/bin/sh","-c","echo one; printf 'two\\r\\nthree'; echo; echo err >&2; echo \"$FOO\"; exit 3"};
    run.environment={"FOO=bar","PATH=/usr/bin:/bin"};
    auto result=runProcess(run,collect);
    check(result.started && result.status==3 && !result.succeeded() && result.describe()=="exit status 3",
          "exit status");
    check(lines==std::vector<std::string>({"one","two","three","err","bar"}),"combined output lines");
    check(shellQuote({"/bin/echo","a b","it's","plain-1.0"})=="/bin/echo 'a b' 'it'\\''s' plain-1.0","shell quoting");

    // Descriptors without close-on-exec stay out of the child.
    int leak=open("/dev/null",O_RDONLY);
    lines.clear();
    run.argv={"/bin/sh","-c","if [ -e /dev/fd/"+std::to_string(leak)+" ]; then echo leaked; else echo closed; fi"};
    runProcess(run,collect);
    close(leak);
    check(lines==std::vector<std::string>({"closed"}),"close inherited descriptors");

    lines.clear();
    run.argv={(dir/"missing").string()};
    result=runProcess(run,collect);
    check(result.status==127 && !lines.empty() && contains(lines[0],"Cannot start"),"missing program");
    run.argv={"relative"};
    check(!runProcess(run,collect).started,"absolute paths only");

    // Cancelling stops the whole process group, including helpers.
    lines.clear();
    std::atomic<bool> stop{false};
    run.argv={"/bin/sh","-c","sleep 30 & echo $!; wait"};
    auto start=std::chrono::steady_clock::now();
    std::thread canceler([&]{ std::this_thread::sleep_for(300ms); stop=true; });
    result=runProcess(run,collect,[&]{ return stop.load(); });
    canceler.join();
    check(result.canceled && !result.succeeded() && result.describe()=="canceled" &&
          std::chrono::steady_clock::now()-start<5s,"cancel");
    check(lines.size()==1,"helper PID");
    pid_t helper=std::stoi(lines[0]);
    waitFor([&]{ return !alive(helper); },"cancel stops helpers");

    run.argv={"/bin/sh","-c","sleep 30"};
    run.timeout=1s;
    start=std::chrono::steady_clock::now();
    result=runProcess(run,collect);
    check(result.timedOut && std::chrono::steady_clock::now()-start<5s,"timeout");

    // A finished child must not leave helpers behind that hold the pipe.
    lines.clear();
    run.timeout=0s;
    run.argv={"/bin/sh","-c","sleep 30 & echo $!; exit 0"};
    start=std::chrono::steady_clock::now();
    result=runProcess(run,collect);
    check(result.succeeded() && std::chrono::steady_clock::now()-start<5s,"exit with a helper running");
    helper=std::stoi(lines.at(0));
    waitFor([&]{ return !alive(helper); },"stop leftover helpers");
}

void checkYoutube() {
    for (auto url:{"https://www.youtube.com/watch?v=x","http://YOUTUBE.com","https://youtu.be/x","https://music.youtube.com:443/a","https://www.youtube-nocookie.com/embed/x"})
        check(Ytdlp::youtube(url),"YouTube addresses");
    for (auto url:{"https://example.com/youtube.com","https://notyoutube.com/x","https://youtube.com.example.com/","https://youtube.com@example.com/","https://example.com?youtube.com",""})
        check(!Ytdlp::youtube(url),"other addresses");
    auto line=[](const char* host,const char* name,const char* until="0") {
        return std::string(host)+"\tTRUE\t/\tTRUE\t"+until+"\t"+name+"\tvalue\n"; };
    auto login=line("#HttpOnly_.youtube.com","LOGIN_INFO","2000"), key=line(".youtube.com","SAPISID","2000.5");
    auto all=Ytdlp::youtubeCookies("# Netscape HTTP Cookie File\n\n"+login+key+line(".mybank.example","session")+line(".google.com","SID")+
                                   ".youtube.com\tsecret broken line\n"+line("youtube.com.evil.example","x")+line(".youtube.com","PREF"),1000);
    check(all.state=="ok","a login");
    check(all.text=="# Netscape HTTP Cookie File\n"+line(".youtube.com","LOGIN_INFO","2000")+line(".youtube.com","SAPISID","2000")+line(".youtube.com","PREF"),
          "only whole lines of YouTube");
    auto windows=login+key;
    for (size_t at=0; (at=windows.find('\n',at))!=std::string::npos; at+=2) windows.replace(at,1,"\r\n");
    check(Ytdlp::youtubeCookies(windows,1000).state=="ok","Windows line ends");
    check(Ytdlp::youtubeCookies(login+key,3000).state=="expired","expired cookies");
    check(Ytdlp::youtubeCookies(line(".youtube.com","PREF"),1000).state=="incomplete" && Ytdlp::youtubeCookies(login,1000).state=="incomplete" &&
          Ytdlp::youtubeCookies("",1000).state=="incomplete" && Ytdlp::youtubeCookies("[{\"domain\":\".youtube.com\"}]",1000).state=="incomplete","no login");
}

struct Fixture {
    fs::path dir, fake, tools, home, music;
    std::string script;
};

std::string fakeYtdlp(const fs::path& tone) {
    return R"sh(#!/bin/sh
if [ "$1" = "--version" ]; then echo "2099.01.01 (fake)"; exit 0; fi
work=""; archive=""; url=""; name=audio.mp3; cookies=""
while [ $# -gt 0 ]; do
  case "$1" in
    --cookies) cookies="$2"; shift 2;;
    --merge-output-format) name=video.mp4; shift 2;;
    -P) case "$2" in temp:*) ;; *) work="$2";; esac; shift 2;;
    --download-archive) archive="$2"; shift 2;;
    --) url="$2"; break;;
    *) shift;;
  esac
done
echo "args $*" >/dev/null
id=${url##*=}
case "$id" in
  fail) echo "[generic] Extracting URL: $url"; echo "ERROR: [generic] Unsupported URL: $url" >&2; exit 1;;
  tube*|embedded)
    here="$work/../.."
    echo "$id $([ -n "$cookies" ] && echo login) $(date +%s)" >> "$here/asked"
    if [ -n "$cookies" ]; then cp "$cookies" "$here/seen"; echo changed >> "$cookies"; fi
    if [ -n "$cookies" ] && [ -e "$here/refuse" ]; then
      echo "WARNING: [youtube] The provided YouTube account cookies are no longer valid. They have likely been rotated." >&2; cookies=""; fi
    if [ -e "$here/blocked" ] && { [ -z "$cookies" ] || [ -e "$here/hard" ]; }; then
      echo "ERROR: [youtube] $id: Sign in to confirm you’re not a bot. This helps protect our community. Use --cookies" >&2; exit 1; fi;;
  empty) echo "[download] Nothing to do"; exit 0;;
  hang) sleep 30 & echo $! > "$work/../../helper"; echo "[download] waiting"; wait; exit 0;;
esac
if grep -qx "fake $id" "$archive"; then echo "[download] $id: has already been recorded in the archive"; exit 0; fi
echo "[info] $id: Downloading"
echo "[fireplace] 1000 4000.5 3 Song $id"
echo "[fireplace] 4000 4000 0 Song $id"
echo "[fireplace-post] ExtractAudio started"
cp ")sh"+tone.string()+R"sh(" "$work/$name"
[ "$id" = sound ] && echo sound > "$work/$name"
echo "fake $id" >> "$archive"
printf '\033[0;32mdone\033[0m\n'
)sh";
}

void serve(const Fixture& f,const std::string& sums) {
    write(f.fake/"files/SHA2-256SUMS",sums);
}

void checkDownloads(const fs::path& dir) {
    Fixture f{dir,dir/"fake",dir/"tools",dir/"home",dir/"home/music",""};
    fs::create_directories(f.fake/"files");
    fs::create_directories(f.tools);
    auto asset=Ytdlp::asset();
    check(!asset.empty(),"this platform has a yt-dlp build");
    f.script=fakeYtdlp(fs::absolute("tests/tone.mp3"));
    write(f.fake/"files"/asset,f.script);
    auto good=sha256(f.script)+"  "+asset+"\n"+std::string(64,'0')+"  other.exe\n";
    serve(f,good);
    write(f.fake/"redirect","https://github.com/owner/repo/releases/tag/2099.01.01");
    write(f.fake/"curl",R"sh(#!/bin/sh
here=$(dirname "$0")
out=""; url=""; format=""
while [ $# -gt 0 ]; do
  case "$1" in
    --output) out="$2"; shift 2;;
    --write-out) format="$2"; shift 2;;
    --max-time|--max-filesize|--proto|--proto-redir) shift 2;;
    -*) shift;;
    *) url="$1"; shift;;
  esac
done
echo "$url" >> "$here/requests"
if [ -n "$format" ]; then echo "fireplace-redirect:302 $(cat "$here/redirect")"; exit 0; fi
name=${url##*/}
if [ ! -f "$here/files/$name" ]; then echo "curl: (22) The requested URL returned error: 404" >&2; exit 22; fi
cp "$here/files/$name" "$out"
)sh",true);
    Library library(f.music,f.home);
    Ytdlp::Options options;
    options.curl=f.fake/"curl";
    options.search={f.tools};
    options.minimumFree=1;
    options.timeout=60s;
    auto folder=f.home/"yt-dlp";
    pid_t helper=0;
    {
        Ytdlp ytdlp(folder,library,options);
        ytdlp.detect();
        auto status=ytdlp.status();
        check(contains(status,R"("ffmpeg":null)") && contains(status,R"("runtime":null)") &&
              contains(status,R"("source":null)") && contains(status,"\"platform\":\""+asset+"\""),"initial status");
        write(f.tools/"ffmpeg","#!/bin/sh\n",true);
        write(f.tools/"ffprobe","#!/bin/sh\n",true);
        write(f.tools/"deno","#!/bin/sh\necho 'deno 2.0.1 (stable)'\n",true);
        write(f.tools/"node","#!/bin/sh\necho v22.11.0\n",true);
        auto before=ytdlp.revision();
        ytdlp.detect();
        status=ytdlp.status();
        check(ytdlp.revision()!=before && contains(status,"\"ffmpeg\":{\"name\":\"ffmpeg\",\"path\":\""+(f.tools/"ffmpeg").string()) &&
              contains(status,R"("runtime":{"name":"node")") && contains(status,R"("version":"v22.11.0","ok":true)"),
              "detect tools and prefer a supported runtime");
        write(f.tools/"deno","#!/bin/sh\necho 'deno 2.5.0 (stable)'\n",true);
        ytdlp.detect();
        check(contains(ytdlp.status(),R"("runtime":{"name":"deno")"),"Deno 2.3 or later first");

        check(ytdlp.command("queue","","https://example.com/watch?v=one").status==412,"queue needs yt-dlp");
        check(ytdlp.command("install","","").status==412,"install needs a source");
        check(!ytdlp.setSource("https://example.com/owner/repo") && ytdlp.setSource("https://github.com/Owner/Repo/"),
              "set source");
        check(contains(ytdlp.status(),R"("source":"https://github.com/Owner/Repo")"),"normalized source");
        struct stat info{};
        check(stat(folder.c_str(),&info)==0 && (info.st_mode&0777)==0700,"private folder");

        check(ytdlp.command("check","","").status==202,"check for updates");
        ytdlp.wait();
        status=ytdlp.status();
        check(contains(status,R"("latest":"2099.01.01")") && contains(status,R"("message":"Newest release: 2099.01.01.")") &&
              contains(status,R"("release":null)"),"latest release");
        check(ytdlp.command("update","","").status==412,"update needs an installed release");

        serve(f,std::string(64,'1')+"  "+asset+"\n");
        check(ytdlp.command("install","","").status==202,"install");
        ytdlp.wait();
        status=ytdlp.status();
        check(contains(status,R"("error":"The download doesn't match its checksum. Nothing was installed.")") &&
              contains(status,R"("release":null)") && !fs::exists(folder/"bin/yt-dlp"),"checksum mismatch");
        check(fs::directory_iterator(folder/"bin")==fs::directory_iterator{},"no partial download left");
        check(contains(*ytdlp.log(0),"SHA-256 expected 1111"),"checksum output");

        serve(f,good);
        check(ytdlp.command("install","","").status==202 && ytdlp.command("check","","").status==409,"one task at a time");
        ytdlp.wait();
        status=ytdlp.status();
        check(contains(status,R"("tag":"2099.01.01")") && contains(status,"\"version\":\"2099.01.01 (fake)\"") &&
              contains(status,"\"sha256\":\""+sha256(f.script)+"\"") && contains(status,R"("error":null)") &&
              contains(status,R"("message":"Installed yt-dlp 2099.01.01.")"),"install release");
        check(stat((folder/"bin/yt-dlp").c_str(),&info)==0 && (info.st_mode&0777)==0700,"private executable");
        auto requests=read(f.fake/"requests");
        check(contains(requests,"https://github.com/Owner/Repo/releases/latest\n") &&
              contains(requests,"https://github.com/Owner/Repo/releases/download/2099.01.01/"+asset+"\n") &&
              contains(requests,"https://github.com/Owner/Repo/releases/download/2099.01.01/SHA2-256SUMS\n"),
              "release URLs");
        auto output=*ytdlp.log(0);
        check(contains(output,"$ "+(f.fake/"curl").string()+" --fail") && contains(output,"--version") &&
              contains(output,"2099.01.01 (fake)"),"install output");

        write(f.fake/"redirect","https://github.com/someone/else/releases/tag/2100.01.01");
        check(ytdlp.command("check","","").status==202,"check another redirect");
        ytdlp.wait();
        check(contains(ytdlp.status(),R"("error":"Can't find the newest release.)") &&
              contains(*ytdlp.log(0),"did not redirect to a release"),"reject redirects to other repositories");
        write(f.fake/"redirect","https://github.com/owner/repo/releases/tag/2099.01.01");

        auto queue=[&](const std::string& url){ return ytdlp.command("queue","",url); };
        auto added=queue("https://example.com/watch?v=one");
        check(added.status==200 && added.body==R"({"id":1})","queue a URL");
        ytdlp.wait();
        status=ytdlp.status();
        check(contains(status,R"("state":"added")") && contains(status,R"("title":"Song one")"),"download and add");
        int track=library.findFile("Song one.mp3");
        check(track && library.track(track)->source=="fake one" &&
              library.track(track)->url=="https://example.com/watch?v=one","library entry from a download");
        output=*ytdlp.log(1);
        check(contains(output,"$ "+(folder/"bin/yt-dlp").string()+" --ignore-config") &&
              contains(output,"--download-archive") && contains(output,"--js-runtimes deno:") &&
              contains(output,"'download:[fireplace] %(progress.downloaded_bytes)s") &&
              contains(output,"[fireplace] 4000 4000 0 Song one") && !contains(output,"[fireplace] 1000") &&
              contains(output,"\ndone\n") && contains(output,"exit status 0") && contains(output,"Fireplace: added"),
              "complete output with the last progress line");
        check(!fs::exists(folder/"work/1"),"remove the work folder");

        check(queue("https://example.com/watch?v=one").status==200,"queue again");
        ytdlp.wait();
        check(contains(ytdlp.status(),R"("state":"duplicate")"),"skip a download already in the library");
        check(library.order("library")->size()==1,"no duplicate track");

        check(queue("https://example.com/watch?v=fail").status==200,"queue a failure");
        ytdlp.wait();
        status=ytdlp.status();
        check(contains(status,R"("state":"failed","error":"ERROR: [generic] Unsupported URL: https://example.com/watch?v=fail")"),
              "first error line");
        check(contains(*ytdlp.log(3),"[generic] Extracting URL") && contains(*ytdlp.log(3),"exit status 1"),"failure output");
        check(queue("https://example.com/watch?v=empty").status==200,"queue a run without a file");
        ytdlp.wait();
        check(contains(ytdlp.status(),"yt-dlp finished without an MP3."),"exit 0 without an MP3 fails");

        check(ytdlp.command("retry","3","").status==204,"retry");
        ytdlp.wait();
        check(contains(ytdlp.status(),R"("id":3,"url":"https://example.com/watch?v=fail","title":"","state":"failed")"),
              "retried job fails again");
        check(ytdlp.command("retry","1","").status==204,"retry an added job");
        ytdlp.wait();
        check(contains(ytdlp.status(),R"("id":1,"url":"https://example.com/watch?v=one","title":"Song one","state":"duplicate")"),
              "retry of a download in the library");

        check(queue("https://example.com/watch?v=hang").status==200,"queue a long job");
        waitFor([&]{ return contains(ytdlp.status(),R"("state":"downloading")") && fs::exists(folder/"helper"); },
                "running job");
        check(queue("https://example.com/watch?v=hang").status==409,"no duplicate while active");
        check(queue("not a url").status==400 && ytdlp.command("remove","5","").status==409,"queue validation");
        waitFor([&]{ return contains(*ytdlp.log(5),"[download] waiting"); },"live output");
        helper=std::stoi(read(folder/"helper"));
        check(ytdlp.command("cancel","5","").status==204,"cancel");
        ytdlp.wait();
        check(contains(ytdlp.status(),R"("id":5,"url":"https://example.com/watch?v=hang","title":"","state":"canceled")"),
              "canceled job");
        waitFor([&]{ return !alive(helper); },"cancel stops yt-dlp's helpers");
        fs::remove(folder/"helper");

        check(ytdlp.command("remove","4","").status==204 && !ytdlp.log(4) && ytdlp.command("remove","4","").status==404,
              "remove a job");
        check(queue("https://example.com/watch?v=hang").status==200,"queue before quitting");
        waitFor([&]{ return fs::exists(folder/"helper"); },"running before quitting");
        helper=std::stoi(read(folder/"helper"));
    }
    // Quitting returns the running job to the queue. It runs again on the next launch.
    waitFor([&]{ return !alive(helper); },"quitting stops yt-dlp");
    fs::remove(folder/"helper");
    check(contains(read(folder/"jobs.tsv"),"6\thttps://example.com/watch?v=hang\tqueued"),"saved queue");
    {
        Ytdlp ytdlp(folder,library,options);
        waitFor([&]{ return contains(ytdlp.status(),R"("id":6,"url":"https://example.com/watch?v=hang","title":"","state":"downloading")"); },
                "resume the queue");
        waitFor([&]{ return fs::exists(folder/"helper"); },"resumed job running");
        check(ytdlp.command("cancel","6","").status==204,"cancel resumed job");
        ytdlp.wait();
        check(ytdlp.command("clear","","").status==204 && contains(ytdlp.status(),R"("jobs":[])"),"clear finished jobs");
        check(contains(ytdlp.status(),R"("tag":"2099.01.01")"),"installed release persists");

        // An executable others could replace is never run.
        chmod((folder/"bin").c_str(),0777);
        check(ytdlp.command("queue","","https://example.com/watch?v=two").status==200,"queue with an unsafe folder");
        ytdlp.wait();
        check(contains(ytdlp.status(),"its folder can be changed by other users"),"refuse an unsafe executable");
        chmod((folder/"bin").c_str(),0700);

        // Videos use the same queue and a library of their own.
        check(ytdlp.command("queue","","https://example.com/watch?v=one","video").status==503,"no video library");
        fs::remove(f.tools/"ffmpeg");
        check(ytdlp.command("retry","7","").status==204,"retry without ffmpeg");
        ytdlp.wait();
        check(contains(ytdlp.status(),"ffmpeg and ffprobe are required"),"ffmpeg is required");

        check(ytdlp.command("uninstall","","").status==204 && !fs::exists(folder/"bin/yt-dlp") &&
              contains(ytdlp.status(),R"("release":null)") && contains(ytdlp.status(),R"("source":null)"),"remove yt-dlp");
        check(ytdlp.command("queue","","https://example.com/watch?v=three").status==412,"removed");
    }
    // Reinstall and download videos.
    write(f.tools/"ffmpeg","#!/bin/sh\n",true);
    write(f.tools/"ffprobe",R"sh(#!/bin/sh
for file; do :; done
if grep -q sound "${file#file:}"; then exit 0; fi
printf 'codec_type=video\nduration=61.6\nTAG:title=A Movie\nTAG:ARTIST=Some Channel\n'
)sh",true);
    VideoLibrary videos(f.home/"videos",f.home);
    options.videos=&videos;
    options.minimumFreeVideo=options.reserve=1;
    options.videoHeight=720;
    options.videoFps=30;
    {
        Ytdlp ytdlp(folder,library,options);
        check(ytdlp.setSource("https://github.com/owner/repo") && ytdlp.command("install","","").status==202,"reinstall");
        ytdlp.wait();
        ytdlp.command("clear","","");
        auto url="https://example.com/watch?v=one";
        check(ytdlp.command("queue","",url,"film").status==400,"unknown kind");
        auto queued=ytdlp.command("queue","",url,"video");
        check(queued.status==200 && ytdlp.command("queue","",url,"audio").status==200,"one URL as video and as music");
        ytdlp.wait();
        auto status=ytdlp.status();
        auto id=queued.body.substr(6,queued.body.size()-7);
        check(contains(status,"\"id\":"+id+",\"url\":\"https://example.com/watch?v=one\",\"title\":\"A Movie\",\"state\":\"added\"") &&
              contains(status,R"("kind":"video")") && contains(status,R"("state":"duplicate")"),"separate archives");
        auto video=videos.video(1);
        check(video && video->title=="A Movie" && video->channel=="Some Channel" && video->duration==62 &&
              video->source=="fake one" && video->file=="A Movie.mp4" && library.order("library")->size()==1,"video entry");
        auto output=*ytdlp.log(std::stoi(id));
        check(contains(output,"-S res:720,fps:30,vcodec:h264,acodec:aac") && !contains(output,"--audio-format") &&
              contains(output,"duration<=?14400") && contains(output,"to the video library."),"video arguments");
        check(ytdlp.command("retry",id,"").status==204,"retry a video");
        ytdlp.wait();
        check(!contains(ytdlp.status(),R"("state":"added")") && videos.sources().size()==1,"video already in the library");
        check(ytdlp.command("queue","","https://example.com/watch?v=sound","video").status==200,"file without a picture");
        ytdlp.wait();
        check(contains(ytdlp.status(),"has no picture that Fireplace can play"),"reject files without a picture");
        check(ytdlp.command("queue","","https://example.com/watch?v=empty","video").status==200,"no file");
        ytdlp.wait();
        check(contains(ytdlp.status(),"yt-dlp finished without a video."),"exit 0 without a video fails");
        check(ytdlp.command("clear","","","audio").status==204 && !contains(ytdlp.status(),R"("kind":"audio")") &&
              contains(ytdlp.status(),R"("kind":"video")"),"clear one kind");
    }
    {
        Ytdlp ytdlp(folder,library,options);
        check(contains(ytdlp.status(),R"("kind":"video")") && !contains(ytdlp.status(),R"("kind":"audio")"),"kind persists");
    }
    options.reserve=~0ull;
    {
        Ytdlp ytdlp(folder,library,options);
        check(ytdlp.command("queue","","https://example.com/watch?v=hang","video").status==200,"queue with a full disk");
        ytdlp.wait();
        check(contains(ytdlp.status(),"the disk is almost full"),"stop before the disk is full");
    }
}
// YouTube blocks computers that ask too often.
void checkBlocks(const fs::path& dir) {
    auto folder=dir/"yt-dlp", tools=dir/"tools";
    fs::create_directories(tools);
    for (auto part:{folder,folder/"bin"}) { fs::create_directories(part); chmod(part.c_str(),0700); }
    write(folder/"bin/yt-dlp",fakeYtdlp(fs::absolute("tests/tone.mp3")),true);
    write(folder/"release","tag\t2099.01.01\n");
    for (auto name:{"ffmpeg","ffprobe"}) write(tools/name,"#!/bin/sh\n",true);
    Library library(dir/"music",dir);
    Ytdlp::Options options;
    options.search={tools};
    options.minimumFree=1;
    options.timeout=60s;
    options.spacing=options.spacingMore=0ms;
    options.pauses={3600s,7200s,10800s};
    std::unique_ptr<Ytdlp> ytdlp;
    auto start=[&]{ ytdlp.reset(); ytdlp=std::make_unique<Ytdlp>(folder,library,options); };
    auto queue=[&](const std::string& id,bool tube=true) {
        check(ytdlp->command("queue","",(tube ? "https://www.youtube.com/watch?v=" : "https://example.com/watch?v=")+id).status==200,"queue"); };
    auto job=[&](const std::string& id) {
        auto all=ytdlp->status();
        auto at=all.find("v="+id+"\"");
        return at==std::string::npos ? std::string{} : all.substr(at,all.find('}',at)-at);
    };
    auto asked=[&](const std::string& id) {
        std::istringstream lines(read(folder/"asked"));
        std::vector<std::string> how;
        for (std::string line; std::getline(lines,line);) if (line.rfind(id+" ",0)==0) how.push_back(contains(line,"login") ? "login" : "plain");
        return how;
    };
    auto pause=[&] {
        auto all=ytdlp->status();
        return std::stoll(all.substr(all.find("\"pause\":")+8));
    };
    using How=std::vector<std::string>;
    auto waits=[&](const std::string& id) { return contains(job(id),R"("state":"queued","error":"")") && contains(job(id),R"("waits":true)"); };
    write(folder/"blocked","");
    start();
    queue("tube1");
    queue("tube2");
    waitFor([&]{ return waits("tube1"); },"a blocked download waits");
    check(pause()>3590 && pause()<=3600 && waits("tube2") && asked("tube2").empty(),"all of YouTube waits an hour");
    check(contains(*ytdlp->log(1),"not a bot") && contains(*ytdlp->log(1),"YouTube blocks downloads from this computer"),"the output says why");
    queue("other",false);
    waitFor([&]{ return contains(job("other"),R"("state":"added")"); },"other sites go on");

    // The pause survives a restart, but a wrong clock can't make it endless.
    start();
    std::this_thread::sleep_for(200ms);
    check(waits("tube1") && pause()>3500 && asked("tube1").size()==1,"a restart changes nothing");
    ytdlp.reset();
    auto saved=read(folder/"jobs.tsv");
    auto line=saved.find('\n');
    write(folder/"jobs.tsv","fireplace-ytdlp-jobs\t1\t4\t99999999999\t1"+saved.substr(line));
    start();
    check(pause()<=10800,"never longer than the longest pause");

    // By hand, it asks at once. That doesn't use up a try.
    check(ytdlp->command("resume","","").status==204,"try now");
    waitFor([&]{ return asked("tube1").size()==2 && waits("tube1"); },"asked again");
    check(pause()>3590 && pause()<=3600,"the same pause again");
    check(ytdlp->command("cancel","2","").status==204 && contains(job("tube2"),"canceled"),"cancel while it waits");
    fs::remove(folder/"blocked");
    check(ytdlp->command("resume","","").status==204,"try again");
    ytdlp->wait();
    check(contains(job("tube1"),R"("state":"added")") && pause()==0,"it works again");

    // It tries by itself, waits longer every time and then gives up on all of them.
    write(folder/"blocked","");
    options.pauses={1s,2s};
    start();
    queue("tube3");
    queue("tube4");
    ytdlp->wait();
    check(asked("tube3").size()==3 && asked("tube4").empty(),"three tries, always with the same one");
    for (auto id:{"tube3","tube4"}) check(contains(job(id),R"("state":"failed","error":"YouTube is still blocking downloads)"),"give up");
    check(pause()==0,"and start from the beginning later");
    // A page elsewhere with a video from YouTube
    options.pauses={3600s};
    start();
    queue("embedded",false);
    waitFor([&]{ return waits("embedded"); },"an embedded video waits too");
    ytdlp->command("cancel","6","");

    // Cookies help, but they are only used when YouTube has blocked a download.
    auto cookie=[](const char* name) { return std::string(".youtube.com\tTRUE\t/\tTRUE\t0\t")+name+"\tmine\n"; };
    auto file=cookie("LOGIN_INFO")+cookie("SAPISID")+".mybank.example\tTRUE\t/\tTRUE\t0\tsession\tprivate\n";
    write(folder/"cookies.txt",cookie("PREF"));
    chmod((folder/"cookies.txt").c_str(),0644);
    ytdlp->detect();
    check(contains(ytdlp->status(),R"("cookies":{"state":"incomplete")"),"cookies without a login");
    struct stat info{};
    check(stat((folder/"cookies.txt").c_str(),&info)==0 && (info.st_mode&0777)==0600,"nobody else can read them");
    write(folder/"cookies.txt",file);
    fs::remove(folder/"blocked");
    ytdlp->command("resume","","");
    queue("tube5");
    ytdlp->wait();
    check(contains(job("tube5"),R"("state":"added")") && asked("tube5")==How{"plain"} && contains(ytdlp->status(),R"("cookies":{"state":"ok")"),"no cookies without need");
    write(folder/"blocked","");
    queue("tube6");
    queue("tube7");
    ytdlp->wait();
    check(contains(job("tube6"),R"("state":"added")") && asked("tube6")==How{"plain","login"},"with the cookies at the second try");
    check(contains(job("tube7"),R"("state":"added")") && asked("tube7")==How{"login"},"and at once for the next ones");
    check(read(folder/"cookies.txt")==file && contains(read(folder/"seen"),"LOGIN_INFO") && !contains(read(folder/"seen"),"mybank"),"yt-dlp gets a copy with YouTube only");
    check(!contains(*ytdlp->log(8),"mine") && fs::is_empty(folder/"work"),"no trace of them");
    // Blocked in spite of the login
    write(folder/"hard","");
    queue("tube8");
    waitFor([&]{ return waits("tube8"); },"wait in spite of the cookies");
    check(asked("tube8")==How{"login"},"one try is enough");
    fs::remove(folder/"hard");
    // YouTube has ended this login
    write(folder/"refuse","");
    ytdlp->command("resume","","");
    waitFor([&]{ return asked("tube8").size()==2 && waits("tube8"); },"refused cookies");
    check(contains(ytdlp->status(),R"("cookies":{"state":"stale")"),"say that they are old");
    ytdlp->command("resume","","");
    waitFor([&]{ return asked("tube8").size()==3 && waits("tube8"); },"without them");
    check(asked("tube8").back()=="plain","never use them again");
    fs::remove(folder/"refuse");
    write(folder/"cookies.txt",file+cookie("NEW"));
    ytdlp->command("resume","","");
    ytdlp->wait();
    check(contains(job("tube8"),R"("state":"added")") && asked("tube8").back()=="login","new cookies work at once");
    fs::remove(folder/"cookies.txt");
    fs::create_symlink(folder/"seen",folder/"cookies.txt");
    ytdlp->detect();
    check(contains(ytdlp->status(),R"("cookies":{"state":"unreadable")"),"no links");

    // A little time between two of them, but not for other sites
    fs::remove(folder/"blocked");
    options.spacing=1500ms;
    start();
    queue("tube9");
    queue("tube10");
    queue("last",false);
    waitFor([&]{ return contains(job("last"),R"("state":"added")"); },"others don't wait");
    check(contains(job("tube10"),R"("state":"queued")") && contains(job("tube10"),R"("waits":false)"),"the next one waits a little");
    auto begin=std::chrono::steady_clock::now();
    ytdlp->wait();
    check(contains(job("tube10"),R"("state":"added")") && std::chrono::steady_clock::now()-begin>500ms,"then it goes on");
}
} // namespace

int main() {
    signal(SIGPIPE,SIG_IGN);
    auto dir=(fs::temp_directory_path()/"fireplace-ytdlp-XXXXXX").string();
    check(mkdtemp(dir.data())!=nullptr,"test directory");
    struct Cleanup {
        std::string path;
        ~Cleanup() { fs::remove_all(path); }
    } cleanup{dir};
    try {
        checkValidation();
        checkProcess(dir);
        checkYoutube();
        checkDownloads(fs::path(dir)/"downloads");
        checkBlocks(fs::path(dir)/"blocks");
    } catch (const std::exception& e) {
        std::cerr<<"yt-dlp test failed: "<<e.what()<<'\n';
        return 1;
    }
    std::cout<<"yt-dlp download tests passed.\n";
}
