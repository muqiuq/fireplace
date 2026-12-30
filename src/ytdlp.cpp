#include "ytdlp.hpp"
#include "digest.hpp"
#include "library.hpp"
#include "process.hpp"
#include "store.hpp"
#include "text.hpp"
#include "video_library.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace fs=std::filesystem;
using namespace std::chrono_literals;

namespace {
constexpr size_t queueLimit=50, historyLimit=100;
// After this time without a block, YouTube has forgotten the last one.
constexpr long long forgotten=12*3600;
// Once YouTube wants a login, this long no download is tried without it.
constexpr auto signedIn=std::chrono::hours(6);
constexpr unsigned long long assetLimit=200ull<<20, sumsLimit=64<<10;

std::string lower(std::string text) {
    for (auto& c:text) if (c>='A' && c<='Z') c=char(c-'A'+'a');
    return text;
}

bool startsWith(const std::string& text,const std::string& prefix) {
    return text.compare(0,prefix.size(),prefix)==0;
}

// Fireplace keeps an executable here. Nobody else may be able to replace it.
bool privateFolder(const fs::path& folder) {
    struct stat info{};
    return lstat(folder.c_str(),&info)==0 && S_ISDIR(info.st_mode) && info.st_uid==geteuid() &&
           !(info.st_mode&022);
}

bool ensureFolder(const fs::path& folder) {
    std::error_code error;
    fs::create_directories(folder.parent_path(),error);
    if (mkdir(folder.c_str(),0700)!=0 && errno!=EEXIST) return false;
    struct stat info{};
    if (lstat(folder.c_str(),&info)==0 && S_ISDIR(info.st_mode) && info.st_uid==geteuid() && (info.st_mode&077))
        chmod(folder.c_str(),0700);
    return privateFolder(folder);
}

bool trustedExecutable(const fs::path& file) {
    struct stat info{};
    return privateFolder(file.parent_path()) && privateFolder(file.parent_path().parent_path()) &&
           lstat(file.c_str(),&info)==0 && S_ISREG(info.st_mode) && info.st_uid==geteuid() &&
           !(info.st_mode&022) && (info.st_mode&0100);
}

bool validTag(const std::string& tag) {
    return !tag.empty() && tag.size()<=64 && tag!="." && tag!=".." &&
           tag.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-")==std::string::npos;
}

std::string readFile(const fs::path& path,size_t limit=4<<20) {
    std::ifstream input(path,std::ios::binary);
    std::string data;
    if (!input) return data;
    data.resize(limit);
    input.read(data.data(),std::streamsize(limit));
    data.resize(size_t(input.gcount()));
    return data;
}

// "deno 2.3.1 (stable…)" or "v22.3.0" → true if at least major.minor.
bool atLeast(const std::string& version,int major,int minor) {
    auto digit=version.find_first_of("0123456789");
    if (digit==std::string::npos) return false;
    int a=0, b=0;
    if (std::sscanf(version.c_str()+digit,"%d.%d",&a,&b)<1) return false;
    return a>major || (a==major && b>=minor);
}

// The ways in which YouTube says that this computer asks too often. It is never about the video.
bool blockedBy(const std::string& line) {
    if (!startsWith(line,"ERROR: [youtube")) return false;
    for (const char* reason:{"not a bot","rate-limited by YouTube","requiring a captcha","HTTP Error 429"})
        if (line.find(reason)!=std::string::npos) return true;
    return false;
}

// Keep the start and the end of very long output, like a terminal scrollback
// with the middle cut out.
struct Log {
    static constexpr size_t half=512<<10;
    std::string head, tail;
    size_t omitted=0;
    void add(const std::string& line) {
        auto text=cleanText(line)+'\n';
        if (tail.empty() && !omitted && head.size()+text.size()<=half) {
            head+=text;
            return;
        }
        tail+=text;
        if (tail.size()>half) {
            auto cut=tail.find('\n',tail.size()-half);
            cut=cut==std::string::npos ? tail.size()-half : cut+1;
            omitted+=cut;
            tail.erase(0,cut);
        }
    }
    std::string text() const {
        if (!omitted) return head+tail;
        return head+"… "+std::to_string(omitted)+" bytes omitted …\n"+tail;
    }
};

struct Job {
    int id=0;
    std::string url, title, state="queued", error;
    bool video=false;             // Saved in the video library instead of as MP3
    int track=0;                  // ID in the library it was added to
    double done=-1, total=-1;
    int eta=-1;
    long long finished=0;
    bool held=false;              // Blocked by YouTube, whatever its URL looks like
    bool youtube() const { return held || Ytdlp::youtube(url); }
    bool active() const { return state=="queued" || state=="downloading" || state=="converting"; }
};

struct Tool {
    std::string name, path, version;
    bool ok=false;
    bool operator==(const Tool& other) const {
        return name==other.name && path==other.path && version==other.version && ok==other.ok;
    }
};

double amount(const std::string& text) {
    if (text.empty() || text=="NA") return -1;
    char* end=nullptr;
    double value=std::strtod(text.c_str(),&end);
    return end && *end==0 && value>=0 ? value : -1;
}
} // namespace

struct Ytdlp::Impl {
    fs::path folder;
    Library& library;
    Options options;
    std::mutex mutex;
    std::condition_variable wake, idle;
    std::thread worker;
    bool quit=false, busy=false;
    std::atomic<unsigned> changes{1};
    std::string source;
    struct Release { std::string tag, asset, sha256, version, latest; long long checked=0; } release;
    std::string task, pending, taskError, taskMessage;
    bool toolLog=false;
    Tool ffmpeg, ffprobe, runtime;
    bool detected=false;
    std::vector<Job> jobs;
    int nextJob=1, running=0, cancel=0;
    // YouTube has blocked a download. `until` is a date, so a restart doesn't shorten the pause.
    struct Pause { long long until=0; int tries=0; bool manual=false; } pause;
    std::chrono::steady_clock::time_point spaced{}, signedUntil{};
    std::string cookieState="none", staleCookies;   // The digest of cookies that YouTube no longer accepts
    Log live;

    Impl(fs::path base,Library& music,Options settings)
        : folder(std::move(base)), library(music), options(std::move(settings)) {
        if (options.curl.empty()) options.curl="/usr/bin/curl";
        auto saved=readFile(folder/"source",4096);
        saved=saved.substr(0,saved.find('\n'));
        if (validSource(saved)) source=saved;
        for (const auto& line:store::split(readFile(folder/"release"),'\n')) {
            auto tab=line.find('\t');
            if (tab==std::string::npos) continue;
            auto key=line.substr(0,tab), value=cleanText(store::decode(line.substr(tab+1)));
            if (key=="tag" && validTag(value)) release.tag=value;
            else if (key=="asset") release.asset=value;
            else if (key=="sha256") release.sha256=value;
            else if (key=="version") release.version=value;
            else if (key=="latest" && validTag(value)) release.latest=value;
            else if (key=="checked") release.checked=store::number(value);
        }
        if (!trustedExecutable(binary())) release.tag.clear();
        toolLog=fs::exists(folder/"logs/0.log");
        loadJobs();
        // Leftovers from a crash or a killed PyInstaller bootloader.
        std::error_code error;
        fs::remove_all(folder/"work",error);
        fs::remove_all(folder/"tmp",error);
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

    fs::path binary() const { return folder/"bin"/"yt-dlp"; }

    void changed() { ++changes; }

    void loadJobs() {
        auto lines=store::split(readFile(folder/"jobs.tsv"),'\n');
        if (lines.empty()) return;
        auto head=store::split(lines[0],'\t');
        if (head.size()<3 || head[0]!="fireplace-ytdlp-jobs" || head[1]!="1") return;
        nextJob=std::max(1,int(store::number(head[2],1)));
        if (head.size()>4) {
            pause.until=store::number(head[3]);
            pause.tries=std::clamp(int(store::number(head[4])),0,int(options.pauses.size()));
        }
        for (size_t i=1; i<lines.size(); ++i) {
            auto f=store::split(lines[i],'\t');
            if (f.size()<7) continue;
            Job job;
            job.id=int(store::number(f[0]));
            job.url=store::decode(f[1]);
            job.state=f[2];
            job.title=cleanText(store::decode(f[3]));
            job.error=cleanText(store::decode(f[4]));
            job.track=int(store::number(f[5]));
            job.finished=store::number(f[6]);
            job.video=f.size()>7 && f[7]=="video";
            static const std::set<std::string> states{"queued","downloading","converting","added","duplicate","failed","canceled"};
            if (job.id<=0 || !validUrl(job.url) || !states.count(job.state)) continue;
            // Interrupted by quitting. Start again on this launch.
            if (job.state=="downloading" || job.state=="converting") job.state="queued";
            jobs.push_back(job);
            nextJob=std::max(nextJob,job.id+1);
        }
        std::sort(jobs.begin(),jobs.end(),[](const Job& a,const Job& b){ return a.id<b.id; });
    }

    // Call with the lock held.
    void saveJobs() {
        std::ostringstream out;
        out<<"fireplace-ytdlp-jobs\t1\t"<<nextJob<<'\t'<<pause.until<<'\t'<<pause.tries<<'\n';
        for (const auto& j:jobs)
            out<<j.id<<'\t'<<store::encode(j.url)<<'\t'<<j.state<<'\t'<<store::encode(j.title)<<'\t'
               <<store::encode(j.error)<<'\t'<<j.track<<'\t'<<j.finished
               <<'\t'<<(j.video ? "video" : "audio")<<'\n';
        if (ensureFolder(folder)) store::write(folder/"jobs.tsv",out.str());
    }

    // Call with the lock held.
    void saveRelease() {
        std::ostringstream out;
        out<<"tag\t"<<store::encode(release.tag)<<"\nasset\t"<<store::encode(release.asset)
           <<"\nsha256\t"<<store::encode(release.sha256)<<"\nversion\t"<<store::encode(release.version)
           <<"\nlatest\t"<<store::encode(release.latest)<<"\nchecked\t"<<release.checked<<'\n';
        if (ensureFolder(folder)) store::write(folder/"release",out.str());
    }

    std::vector<Job>::iterator find(int id) {
        return std::find_if(jobs.begin(),jobs.end(),[&](const Job& j){ return j.id==id; });
    }

    std::vector<Job>::iterator queued() {
        return std::find_if(jobs.begin(),jobs.end(),[](const Job& j){ return j.state=="queued"; });
    }

    // Seconds until YouTube is asked again, or 0. A clock that was wrong can't make it longer than planned.
    long long paused() {
        if (options.pauses.empty()) return 0;
        auto now=store::now();
        pause.until=std::min(pause.until,now+(long long)options.pauses.back().count());
        return std::max(0ll,pause.until-now);
    }

    // The next job that may start. Other sites don't wait for YouTube.
    std::vector<Job>::iterator ready() {
        bool wait=paused()>0 || std::chrono::steady_clock::now()<spaced;
        return std::find_if(jobs.begin(),jobs.end(),[&](const Job& j){ return j.state=="queued" && !(wait && j.youtube()); });
    }

    // What the end of a download says about YouTube. Call with the lock held.
    void learn(Job& job,bool blocked) {
        bool manual=std::exchange(pause.manual,false);
        if (job.state!="duplicate") {
            static thread_local std::mt19937 random{std::random_device{}()};
            auto more=std::uniform_int_distribution<long long>(0,options.spacingMore.count())(random);
            spaced=std::chrono::steady_clock::now()+options.spacing+std::chrono::milliseconds(more);
        }
        if (job.state=="added") pause={};
        if (!blocked) return;
        auto now=store::now();
        if (now-pause.until>forgotten) pause.tries=0;
        // Trying by hand doesn't use up a try.
        if (!manual || !pause.tries) ++pause.tries;
        job.held=true;
        if (pause.tries<=int(options.pauses.size())) {
            pause.until=now+options.pauses[size_t(pause.tries-1)].count();
            job.state="queued";
            job.error.clear();
            job.finished=0;
            return;
        }
        pause={};
        for (auto& j:jobs) if (j.id==job.id || (j.state=="queued" && j.youtube())) {
            j.state="failed";
            j.error="YouTube is still blocking downloads from this fireplace. Try again tomorrow.";
            j.finished=now;
        }
    }

    // The user's file stays as it is, but nobody else needs to read it.
    Cookies cookies() {
        auto file=folder/"cookies.txt";
        Cookies found;
        struct stat info{};
        if (lstat(file.c_str(),&info)!=0) found.state=errno==ENOENT ? "none" : "unreadable";
        else if (!S_ISREG(info.st_mode) || info.st_uid!=geteuid() || access(file.c_str(),R_OK)!=0) found.state="unreadable";
        else {
            if (info.st_mode&077) chmod(file.c_str(),0600);
            found=youtubeCookies(readFile(file),store::now());
        }
        auto digest=found.state=="ok" ? sha256(found.text) : std::string{};
        std::lock_guard<std::mutex> guard(mutex);
        if (!digest.empty() && digest==staleCookies) found.state="stale";
        if (cookieState!=found.state) {
            cookieState=found.state;
            changed();
        }
        return found;
    }

    void prune() {
        while (jobs.size()>historyLimit) {
            auto old=std::find_if(jobs.begin(),jobs.end(),[](const Job& j){ return !j.active(); });
            if (old==jobs.end()) return;
            std::error_code error;
            fs::remove(folder/"logs"/(std::to_string(old->id)+".log"),error);
            jobs.erase(old);
        }
    }

    std::vector<fs::path> searchPath() const {
        return options.search.empty() ? toolFolders() : options.search;
    }

    std::vector<std::string> environment() const {
        std::string path;
        for (const auto& dir:searchPath()) path+=dir.string()+":";
        path+="/usr/bin:/bin";
        std::vector<std::string> env{"PATH="+path,"TMPDIR="+(folder/"tmp").string()};
        for (const char* name:{"HOME","USER","LOGNAME","LANG","LC_ALL","LC_CTYPE","SSL_CERT_FILE","SSL_CERT_DIR",
                               "http_proxy","https_proxy","HTTP_PROXY","HTTPS_PROXY","all_proxy","ALL_PROXY",
                               "no_proxy","NO_PROXY"})
            if (auto value=std::getenv(name)) env.push_back(std::string(name)+"="+value);
        return env;
    }

    std::string version(const std::string& program,const char* flag) {
        ProcessOptions run;
        run.argv={program,flag};
        run.environment=environment();
        run.timeout=10s;
        run.niceness=0;
        std::string first;
        runProcess(run,[&](const std::string& line){
            if (first.empty() && !line.empty()) first=cleanText(line).substr(0,120);
        });
        return first;
    }

    void detect() {
        cookies();
        auto dirs=searchPath();
        Tool ff{"ffmpeg",findTool(dirs,"ffmpeg"),"",false}, probe{"ffprobe",findTool(dirs,"ffprobe"),"",false};
        ff.ok=!ff.path.empty();
        probe.ok=!probe.path.empty();
        // yt-dlp prefers Deno and needs at least 2.3. Node works from 22.
        Tool js;
        if (auto deno=findTool(dirs,"deno"); !deno.empty()) {
            js={"deno",deno,version(deno,"--version"),false};
            js.ok=atLeast(js.version,2,3);
        }
        if (!js.ok) {
            if (auto node=findTool(dirs,"node"); !node.empty()) {
                Tool n{"node",node,version(node,"--version"),false};
                n.ok=atLeast(n.version,22,0);
                if (n.ok || js.path.empty()) js=n;
            }
        }
        if (!js.ok) {
            if (auto qjs=findTool(dirs,"qjs"); !qjs.empty()) js={"quickjs",qjs,"",true};
        }
        std::lock_guard<std::mutex> guard(mutex);
        if (!detected || !(ff==ffmpeg) || !(probe==ffprobe) || !(js==runtime)) {
            ffmpeg=ff;
            ffprobe=probe;
            runtime=js;
            detected=true;
            changed();
        }
    }

    bool canceled() {
        std::lock_guard<std::mutex> guard(mutex);
        return quit;
    }

    // Run curl and add everything it prints to the log.
    ProcessResult curl(std::vector<std::string> args,Log& log,
                       const std::function<void(const std::string&)>& inspect={}) {
        ProcessOptions run;
        run.argv={options.curl.string()};
        run.argv.insert(run.argv.end(),args.begin(),args.end());
        run.environment=environment();
        run.niceness=0;
        log.add("$ "+shellQuote(run.argv));
        auto result=runProcess(run,[&](const std::string& line){
            if (inspect) inspect(line);
            log.add(line);
        },[this]{ return canceled(); });
        log.add(result.describe());
        return result;
    }

    // Resolve the newest release from the redirect of /releases/latest.
    std::string latest(const std::string& url,Log& log) {
        std::string location;
        auto result=curl({"--silent","--show-error","--proto","=https","--max-time","60","--output","/dev/null",
                          "--write-out","fireplace-redirect:%{http_code} %{redirect_url}\\n",url+"/releases/latest"},
                         log,[&](const std::string& line){
            if (startsWith(line,"fireplace-redirect:")) {
                auto space=line.find(' ');
                location=space==std::string::npos ? std::string{} : line.substr(space+1);
            }
        });
        if (!result.succeeded()) return {};
        auto prefix=lower(url)+"/releases/tag/";
        if (!startsWith(lower(location),prefix)) {
            log.add("Fireplace: GitHub did not redirect to a release of "+url+".");
            return {};
        }
        auto tag=location.substr(prefix.size());
        if (!validTag(tag)) {
            log.add("Fireplace: unexpected release tag.");
            return {};
        }
        return tag;
    }

    bool fetch(const std::string& url,const fs::path& output,unsigned long long limit,Log& log) {
        auto result=curl({"--fail","--silent","--show-error","--location","--proto","=https","--proto-redir","=https",
                          "--max-time","900","--max-filesize",std::to_string(limit),"--output",output.string(),url},log);
        std::error_code error;
        auto size=fs::file_size(output,error);
        if (result.succeeded() && !error && size>0 && size<=limit) return true;
        if (result.succeeded()) log.add("Fireplace: unexpected download size.");
        return false;
    }

    void finishTask(Log& log,const std::string& error,const std::string& message) {
        if (ensureFolder(folder) && ensureFolder(folder/"logs")) store::write(folder/"logs/0.log",log.text());
        std::lock_guard<std::mutex> guard(mutex);
        taskError=error;
        taskMessage=message;
        toolLog=true;
        changed();
    }

    void maintain(const std::string& what) {
        Log log;
        std::string url;
        {
            std::lock_guard<std::mutex> guard(mutex);
            url=source;
        }
        if (url.empty()) return finishTask(log,"Enter the yt-dlp GitHub address first.","");
        if (!ensureFolder(folder) || !ensureFolder(folder/"bin") || !ensureFolder(folder/"tmp"))
            return finishTask(log,"Fireplace can't create a private folder at "+folder.string()+".","");
        auto tag=latest(url,log);
        if (tag.empty())
            return finishTask(log,"Can't find the newest release. Check the address and the network connection.","");
        if (what=="check") {
            std::string message;
            {
                std::lock_guard<std::mutex> guard(mutex);
                release.latest=tag;
                release.checked=store::now();
                saveRelease();
                message=release.tag.empty() ? "Newest release: "+tag+"." :
                        release.tag==tag ? "yt-dlp "+tag+" is up to date." : "Update available: "+tag+".";
            }
            return finishTask(log,"",message);
        }
        auto name=asset();
        if (name.empty()) return finishTask(log,"yt-dlp has no standalone build for this computer.","");
        auto temp=[&](const char* prefix) {
            auto path=(folder/"bin"/prefix).string()+"XXXXXX";
            int fd=mkstemp(path.data());
            if (fd<0) return std::string{};
            close(fd);
            return path;
        };
        auto download=temp(".download-"), sums=temp(".sums-");
        struct Cleanup {
            std::string a, b;
            ~Cleanup() {
                if (!a.empty()) unlink(a.c_str());
                if (!b.empty()) unlink(b.c_str());
            }
        } cleanup{download,sums};
        if (download.empty() || sums.empty()) return finishTask(log,"Fireplace can't write to "+folder.string()+".","");
        auto base=url+"/releases/download/"+tag+"/";
        if (!fetch(base+name,download,assetLimit,log))
            return finishTask(log,"Can't download "+name+" from release "+tag+".","");
        if (!fetch(base+"SHA2-256SUMS",sums,sumsLimit,log))
            return finishTask(log,"Can't download the checksums for release "+tag+".","");
        std::string expected;
        for (auto line:store::split(readFile(sums,sumsLimit),'\n')) {
            if (!line.empty() && line.back()=='\r') line.pop_back();
            auto space=line.find_first_of(" \t");
            if (space!=64) continue;
            auto file=line.substr(line.find_first_not_of(" \t",space)==std::string::npos ? line.size() :
                                  line.find_first_not_of(" \t",space));
            if (!file.empty() && file[0]=='*') file.erase(0,1);
            if (file==name) expected=lower(line.substr(0,64));
        }
        if (expected.size()!=64 || expected.find_first_not_of("0123456789abcdef")!=std::string::npos)
            return finishTask(log,"The release lists no checksum for "+name+". Nothing was installed.","");
        auto actual=sha256File(download);
        log.add("SHA-256 expected "+expected);
        log.add("SHA-256 received "+actual);
        if (actual!=expected)
            return finishTask(log,"The download doesn't match its checksum. Nothing was installed.","");
        chmod(download.c_str(),0700);
        ProcessOptions run;
        run.argv={download,"--version"};
        run.environment=environment();
        run.directory=folder/"tmp";
        run.timeout=60s;
        run.niceness=0;
        std::string reported;
        log.add("$ "+shellQuote(run.argv));
        auto result=runProcess(run,[&](const std::string& line){
            log.add(line);
            if (reported.empty() && !line.empty()) reported=cleanText(line).substr(0,80);
        },[this]{ return canceled(); });
        log.add(result.describe());
        if (!result.succeeded())
            return finishTask(log,"The downloaded yt-dlp doesn't run on this computer. Nothing was installed.","");
        if (rename(download.c_str(),binary().c_str())!=0)
            return finishTask(log,"Fireplace can't install yt-dlp in "+binary().parent_path().string()+".","");
        {
            std::lock_guard<std::mutex> guard(mutex);
            release={tag,name,actual,reported,tag,store::now()};
            saveRelease();
        }
        finishTask(log,"","Installed yt-dlp "+tag+".");
    }

    void note(const std::string& line) {
        std::lock_guard<std::mutex> guard(mutex);
        live.add(line);
    }

    struct Outcome {
        std::string state, error, title;
        int track=0;
        bool blocked=false;           // By YouTube, and nothing is wrong with this download
    };

    // Check the finished file with ffprobe and move it into the video library.
    Outcome importVideo(const fs::path& work,const std::string& probe,const std::string& key,
                        const std::string& fallback,const std::string& url) {
        Outcome out;
        out.state="failed";
        fs::path file;
        std::error_code error;
        for (fs::directory_iterator it(work,error),end; !error && it!=end; it.increment(error))
            if (it->path().stem()=="video" && VideoLibrary::supported(it->path().extension().string())) file=it->path();
        if (file.empty()) {
            out.error="yt-dlp finished without a video. Live streams and videos over four hours are skipped.";
            return out;
        }
        ProcessOptions run;
        run.argv={probe,"-v","error","-select_streams","v:0","-show_entries",
                  "stream=codec_type:format=duration:format_tags=title,artist","-of","default=noprint_wrappers=1",
                  "file:"+file.string()};
        run.environment=environment();
        run.timeout=60s;
        note("$ "+shellQuote(run.argv));
        Video video;
        bool picture=false;
        auto result=runProcess(run,[&](const std::string& raw){
            auto line=cleanText(raw);
            note(line);
            auto equals=line.find('=');
            if (equals==std::string::npos) return;
            auto name=lower(line.substr(0,equals)), value=line.substr(equals+1);
            if (name=="codec_type" && value=="video") picture=true;
            else if (name=="duration" && amount(value)>0) video.duration=int(amount(value)+0.5);
            else if (name=="tag:title") video.title=value;
            else if (name=="tag:artist") video.channel=value;
        },[this]{ return canceled(); });
        note(result.describe());
        if (!result.succeeded() || !picture) {
            out.error="The downloaded file has no picture that Fireplace can play.";
            return out;
        }
        if (video.title.empty()) video.title=fallback;
        video.source=key;
        video.url=url;
        auto [status,id]=options.videos->import(file,video);
        if (status!=204) {
            out.error="Fireplace can't add the video to "+options.videos->folder().string()+".";
            return out;
        }
        out.state="added";
        out.track=id;
        out.title=options.videos->video(id)->title;
        note("Fireplace: added "+options.videos->video(id)->file+" to the video library.");
        return out;
    }

    Outcome download(const Job& job) {
        Outcome out;
        auto fail=[&](const std::string& message) {
            note("Fireplace: "+message);
            out.state="failed";
            out.error=message;
            return out;
        };
        auto work=folder/"work"/std::to_string(job.id);
        struct Cleanup {
            fs::path path;
            ~Cleanup() {
                std::error_code error;
                fs::remove_all(path,error);
            }
        } cleanup{work};
        if (!trustedExecutable(binary()))
            return fail("yt-dlp is not installed, or its folder can be changed by other users. Install it again.");
        detect();
        Tool ff, probe, js;
        {
            std::lock_guard<std::mutex> guard(mutex);
            ff=ffmpeg;
            probe=ffprobe;
            js=runtime;
        }
        if (!ff.ok || !probe.ok) return fail("ffmpeg and ffprobe are required to save music and videos. Install them and try again.");
        std::error_code error;
        const auto& target=job.video ? options.videos->folder() : library.folder();
        auto minimum=job.video ? options.minimumFreeVideo : options.minimumFree;
        auto space=fs::space(target,error);
        if (error) space=fs::space(target.parent_path(),error);
        if (!error && space.available<minimum)
            return fail("Less than "+std::to_string(minimum>>20)+" MB of disk space is free.");
        fs::remove_all(work,error);
        error.clear();
        if (!ensureFolder(folder/"tmp") || !ensureFolder(folder/"work") ||
            (fs::create_directories(work/"tmp",error),error))
            return fail("Fireplace can't create a work folder in "+folder.string()+".");
        // yt-dlp skips anything listed here and appends the key of a new download.
        auto known=job.video ? options.videos->sources() : library.sources();
        std::string archive;
        for (const auto& key:known) archive+=key+"\n";
        if (!store::write(work/"archive.txt",archive)) return fail("Fireplace can't write the download archive.");
        std::vector<std::string> argv{binary().string(),"--ignore-config","--no-plugin-dirs","--color","never",
            "--newline","--progress-delta","1",
            "--progress-template","download:[fireplace] %(progress.downloaded_bytes)s "
                "%(progress.total_bytes,progress.total_bytes_estimate)s %(progress.eta)s %(info.title)s",
            "--progress-template","postprocess:[fireplace-post] %(progress.postprocessor)s %(progress.status)s",
            "--no-playlist","--match-filters",job.video ? "!is_live & duration<=?14400" : "!is_live & duration<=?7200",
            "--socket-timeout","30","--no-mtime","--download-archive",(work/"archive.txt").string(),
            "--embed-metadata","--ffmpeg-location",fs::path(ff.path).parent_path().string()};
        if (job.video) {
            // The largest picture the display can use, in a format that decodes quickly.
            argv.insert(argv.end(),{"-f","bv*+ba/b","-S","res:"+std::to_string(options.videoHeight)+",fps:"+
                std::to_string(options.videoFps)+",vcodec:h264,acodec:aac","--merge-output-format","mp4/mkv"});
        } else argv.insert(argv.end(),{"-f","bestaudio/best","-x","--audio-format","mp3","--audio-quality","2"});
        if (js.ok) {
            argv.insert(argv.end(),{"--no-js-runtimes","--js-runtimes",js.name+":"+js.path});
        }
        argv.insert(argv.end(),{"--cache-dir",(folder/"cache").string(),"-P",work.string(),
                                "-P","temp:"+(work/"tmp").string(),"-o",job.video ? "video.%(ext)s" : "audio.%(ext)s","--",job.url});
        // Only with a login that YouTube still accepts, and only after it has asked for one.
        bool login=false, refused=false;
        std::string digest;
        auto signIn=[&] {
            auto found=cookies();
            auto file=work/"cookies.txt";
            if (login || found.state!="ok" || !store::write(file,found.text)) return false;
            // yt-dlp writes to this file, so it gets a copy.
            argv.insert(argv.end()-2,{"--cookies",file.string()});
            digest=sha256(found.text);
            return login=true;
        };
        if (job.youtube() && std::chrono::steady_clock::now()<signedUntil) signIn();
        ProcessOptions run;
        run.environment=environment();
        run.directory=work;
        run.timeout=job.video ? options.videoTimeout : options.timeout;
        std::string progress, firstError, last;
        bool archived=false, full=false, blocked=false;
        auto checked=std::chrono::steady_clock::now();
        auto read=[&](const std::string& raw) {
            auto line=cleanText(raw);
            if (startsWith(line,"[fireplace] ")) {
                std::istringstream fields(line.substr(12));
                std::string done, total, eta, title;
                fields>>done>>total>>eta;
                std::getline(fields>>std::ws,title);
                std::lock_guard<std::mutex> guard(mutex);
                auto it=find(job.id);
                if (it!=jobs.end()) {
                    it->done=amount(done);
                    it->total=amount(total);
                    it->eta=int(amount(eta));
                    if (!title.empty() && title!="NA") it->title=truncateUtf8(title,400);
                    changed();
                }
                progress=line;
                return;
            }
            std::lock_guard<std::mutex> guard(mutex);
            if (!progress.empty()) {
                live.add(progress);
                progress.clear();
            }
            if (startsWith(line,"[fireplace-post] ")) {
                auto it=find(job.id);
                if (it!=jobs.end() && it->state!="converting") {
                    it->state="converting";
                    changed();
                }
            }
            if (line.find("has already been recorded in the archive")!=std::string::npos) archived=true;
            if (firstError.empty() && startsWith(line,"ERROR:")) firstError=line;
            if (blockedBy(line)) blocked=true;
            if (login && line.find("account cookies are no longer valid")!=std::string::npos) refused=true;
            if (!line.empty()) last=line;
            live.add(line);
        };
        auto stop=[&] {
            // The size is often unknown in advance. Never fill the disk.
            auto now=std::chrono::steady_clock::now();
            if (job.video && now-checked>2s) {
                checked=now;
                std::error_code failed;
                auto left=fs::space(work,failed);
                full=!failed && left.available<options.reserve;
            }
            std::lock_guard<std::mutex> guard(mutex);
            return full || quit || cancel==job.id;
        };
        auto attempt=[&] {
            note("$ "+shellQuote(argv));
            run.argv=argv;
            return runProcess(run,read,stop);
        };
        auto result=attempt();
        if (blocked && !result.succeeded() && !result.canceled && !result.timedOut && signIn()) {
            note(result.describe());
            note("Fireplace: YouTube blocks this download. Trying again with your YouTube cookies.");
            signedUntil=std::chrono::steady_clock::now()+signedIn;
            firstError.clear();
            last.clear();
            blocked=false;
            result=attempt();
        }
        if (refused) {
            note("Fireplace: YouTube no longer accepts these cookies. Export them again.");
            {
                std::lock_guard<std::mutex> guard(mutex);
                staleCookies=digest;
            }
            cookies();
        }
        if (!progress.empty()) note(progress);
        note(result.describe());
        if (canceled()) {
            out.state="queued";
            return out;
        }
        if (full) return fail("Stopped because the disk is almost full. Delete some videos and try again.");
        if (result.canceled) {
            out.state="canceled";
            return out;
        }
        if (result.timedOut) return fail("Stopped after "+std::to_string(run.timeout.count()/60)+" minutes.");
        auto mp3=work/"audio.mp3";
        if (result.succeeded() && !archived && (job.video || fs::exists(mp3,error))) {
            std::string key;
            std::set<std::string> before(known.begin(),known.end());
            for (const auto& line:store::split(readFile(work/"archive.txt"),'\n'))
                if (!line.empty() && !before.count(line)) key=cleanText(line);
            std::string fallback;
            {
                std::lock_guard<std::mutex> guard(mutex);
                auto it=find(job.id);
                fallback=it!=jobs.end() && !it->title.empty() ? it->title : job.url;
            }
            if (job.video) return importVideo(work,probe.path,key,fallback,job.url);
            auto [status,id]=library.import(mp3,fallback,{key,job.url});
            if (status==204) {
                auto track=library.track(id);
                note("Fireplace: added "+(track ? track->file : std::string("the track"))+" to the library.");
                out.state="added";
                out.track=id;
                if (track) out.title=track->title;
                return out;
            }
            return fail(status==415 ? "Fireplace can't decode the MP3 that ffmpeg created." :
                        "Fireplace can't add the MP3 to "+library.folder().string()+".");
        }
        if (result.succeeded() && archived) {
            out.state="duplicate";
            return out;
        }
        out.state="failed";
        out.blocked=blocked;
        if (blocked) note("Fireplace: YouTube blocks downloads from this computer for now.");
        out.error=!firstError.empty() ? truncateUtf8(firstError,400) :
            result.succeeded() ? "yt-dlp finished without an MP3. Live streams and recordings over two hours are skipped." :
            "yt-dlp stopped with "+result.describe()+". "+truncateUtf8(last,300);
        return out;
    }

    void run() {
        detect();
        std::unique_lock<std::mutex> guard(mutex);
        for (;;) {
            busy=false;
            idle.notify_all();
            while (!quit && pending.empty() && ready()==jobs.end()) {
                if (queued()==jobs.end()) wake.wait(guard);
                else if (auto left=paused()) wake.wait_for(guard,std::chrono::seconds(std::min(left,30ll)));
                else wake.wait_until(guard,spaced);
            }
            if (quit) return;
            busy=true;
            if (!pending.empty()) {
                task=pending;
                pending.clear();
                taskError.clear();
                taskMessage.clear();
                changed();
                auto what=task;
                guard.unlock();
                maintain(what);
                guard.lock();
                task.clear();
                changed();
                continue;
            }
            auto it=ready();
            it->state="downloading";
            it->error.clear();
            it->done=it->total=-1;
            it->eta=-1;
            it->track=0;
            running=it->id;
            auto job=*it;
            live=Log{};
            changed();
            guard.unlock();
            std::error_code error;
            fs::remove(folder/"logs"/(std::to_string(job.id)+".log"),error);
            auto outcome=download(job);
            guard.lock();
            auto text=live.text();
            running=0;
            if (cancel==job.id) cancel=0;
            it=find(job.id);
            if (it!=jobs.end()) {
                it->state=outcome.state;
                it->error=outcome.error;
                it->track=outcome.track;
                if (!outcome.title.empty()) it->title=outcome.title;
                it->finished=outcome.state=="queued" ? 0 : store::now();
                it->done=it->total=-1;
                it->eta=-1;
                if (outcome.blocked || (it->youtube() && it->state!="queued")) learn(*it,outcome.blocked);
            }
            if (ensureFolder(folder/"logs")) store::write(folder/"logs"/(std::to_string(job.id)+".log"),text);
            saveJobs();
            changed();
        }
    }
};

Ytdlp::Ytdlp(fs::path folder,Library& library) : Ytdlp(std::move(folder),library,Options{}) {}
Ytdlp::Ytdlp(fs::path folder,Library& library,Options options)
    : impl(new Impl(std::move(folder),library,std::move(options))) {}
Ytdlp::~Ytdlp()=default;

std::string Ytdlp::asset() {
#if defined(__APPLE__)
    return "yt-dlp_macos";
#elif defined(__linux__) && defined(__aarch64__)
    return "yt-dlp_linux_aarch64";
#elif defined(__linux__) && defined(__x86_64__)
    return "yt-dlp_linux";
#else
    return {};
#endif
}

bool Ytdlp::validSource(const std::string& url) {
    const std::string prefix="https://github.com/";
    if (!startsWith(url,prefix)) return false;
    auto rest=url.substr(prefix.size());
    if (!rest.empty() && rest.back()=='/') rest.pop_back();
    auto slash=rest.find('/');
    if (slash==std::string::npos) return false;
    auto owner=rest.substr(0,slash), repo=rest.substr(slash+1);
    constexpr const char* letters="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    return !owner.empty() && owner.size()<=39 && owner[0]!='-' &&
           owner.find_first_not_of(std::string(letters)+"-")==std::string::npos &&
           !repo.empty() && repo.size()<=100 && repo!="." && repo!=".." &&
           repo.find_first_not_of(std::string(letters)+"._-")==std::string::npos;
}

bool Ytdlp::validUrl(const std::string& url) {
    if (url.size()>2000 || !visibleLength(url,2000)) return false;
    auto scheme=lower(url.substr(0,8));
    size_t host=startsWith(scheme,"https://") ? 8 : startsWith(scheme,"http://") ? 7 : 0;
    if (!host || url.size()<=host || url[host]=='/') return false;
    return url.find_first_of(" \t")==std::string::npos;
}

bool Ytdlp::youtube(const std::string& url) {
    auto start=url.find("://");
    if (start==std::string::npos) return false;
    auto host=lower(url.substr(start+3));
    host=host.substr(0,host.find_first_of("/?#\\"));
    host=host.substr(host.rfind('@')+1);
    host=host.substr(0,host.find(':'));
    for (std::string name:{"youtube.com","youtu.be","youtube-nocookie.com"})
        if (host==name || (host.size()>name.size() && host.compare(host.size()-name.size()-1,std::string::npos,"."+name)==0)) return true;
    return false;
}

Ytdlp::Cookies Ytdlp::youtubeCookies(const std::string& file,long long now) {
    Cookies found;
    found.text="# Netscape HTTP Cookie File\n";
    bool login=false, key=false, over=false;
    for (auto line:store::split(file,'\n')) {
        if (!line.empty() && line.back()=='\r') line.pop_back();
        if (startsWith(line,"#HttpOnly_")) line.erase(0,10);
        auto f=store::split(line,'\t');
        if (f.size()!=7 || line[0]=='#' || cleanText(line)!=line) continue;
        // Everything else in the file is nobody's business, and yt-dlp would print broken lines.
        auto host=f[0][0]=='.' ? f[0].substr(1) : f[0];
        auto dot=f[4].find('.');
        auto ends=f[4].substr(0,dot);
        if (!youtube("https://"+host) || ends.find_first_not_of("0123456789")!=std::string::npos || ends.size()>15) continue;
        auto until=store::number(ends);
        const auto& name=f[5];
        if (name=="LOGIN_INFO" || name=="SAPISID" || name=="__Secure-1PAPISID" || name=="__Secure-3PAPISID") {
            if (until && until<=now) { over=true; continue; }
            (name=="LOGIN_INFO" ? login : key)=true;
        }
        f[4]=ends;
        for (size_t i=0; i<f.size(); ++i) found.text+=(i ? "\t" : "")+f[i];
        found.text+='\n';
    }
    found.state=login && key ? "ok" : over ? "expired" : "incomplete";
    return found;
}

bool Ytdlp::setSource(const std::string& url) {
    if (!validSource(url)) return false;
    auto clean=url.back()=='/' ? url.substr(0,url.size()-1) : url;
    if (!ensureFolder(impl->folder) || !store::write(impl->folder/"source",clean+"\n")) return false;
    std::lock_guard<std::mutex> guard(impl->mutex);
    if (impl->source!=clean) {
        impl->source=clean;
        impl->release.latest.clear();
        impl->saveRelease();
    }
    impl->changed();
    return true;
}

void Ytdlp::detect() { impl->detect(); }
unsigned Ytdlp::revision() const { return impl->changes.load(); }

Ytdlp::Reply Ytdlp::command(const std::string& action,const std::string& idText,const std::string& url,
                            const std::string& kind) {
    auto& p=*impl;
    if (action=="detect") {
        p.detect();
        return {204,{}};
    }
    int id=int(store::number(idText));
    if (!kind.empty() && kind!="audio" && kind!="video") return {400,{}};
    bool video=kind=="video";
    if (video && !p.options.videos) return {503,{}};
    std::lock_guard<std::mutex> guard(p.mutex);
    if (action=="install" || action=="update" || action=="check") {
        if (p.source.empty() || (action=="update" && p.release.tag.empty())) return {412,{}};
        if (!p.task.empty() || !p.pending.empty()) return {409,{}};
        p.pending=action;
        p.taskError.clear();
        p.taskMessage.clear();
        p.changed();
        p.wake.notify_all();
        return {202,{}};
    }
    if (action=="uninstall") {
        if (p.busy || !p.pending.empty()) return {409,{}};
        std::error_code error;
        fs::remove(p.binary(),error);
        fs::remove(p.folder/"release",error);
        fs::remove(p.folder/"source",error);
        p.release={};
        p.source.clear();
        p.taskError.clear();
        p.taskMessage="Removed yt-dlp.";
        p.changed();
        return {204,{}};
    }
    if (action=="queue") {
        if (!validUrl(url)) return {400,{}};
        if (p.release.tag.empty()) return {412,{}};
        if (std::any_of(p.jobs.begin(),p.jobs.end(),[&](const Job& j){ return j.active() && j.url==url && j.video==video; }))
            return {409,{}};
        if (size_t(std::count_if(p.jobs.begin(),p.jobs.end(),[](const Job& j){ return j.active(); }))>=queueLimit)
            return {429,{}};
        Job job;
        job.id=p.nextJob++;
        job.url=url;
        job.video=video;
        p.jobs.push_back(job);
        p.prune();
        p.saveJobs();
        p.changed();
        p.wake.notify_all();
        return {200,"{\"id\":"+std::to_string(job.id)+"}"};
    }
    if (action=="resume") {
        // Ask YouTube again now, for example after adding cookies.
        if (p.paused()) {
            p.pause.until=store::now();
            p.pause.manual=true;
        }
        p.saveJobs();
        p.changed();
        p.wake.notify_all();
        return {204,{}};
    }
    if (action=="clear") {
        std::error_code error;
        // Without a kind, clear music and videos.
        auto finished=[&](const Job& j){ return !j.active() && (kind.empty() || j.video==video); };
        for (const auto& j:p.jobs)
            if (finished(j)) fs::remove(p.folder/"logs"/(std::to_string(j.id)+".log"),error);
        p.jobs.erase(std::remove_if(p.jobs.begin(),p.jobs.end(),finished),p.jobs.end());
        p.saveJobs();
        p.changed();
        return {204,{}};
    }
    auto it=p.find(id);
    if (action!="cancel" && action!="retry" && action!="remove") return {400,{}};
    if (it==p.jobs.end()) return {404,{}};
    if (action=="cancel") {
        if (it->id==p.running) p.cancel=it->id;
        else if (it->state=="queued") {
            it->state="canceled";
            it->finished=store::now();
        } else return {409,{}};
    } else if (action=="retry") {
        if (it->active()) return {409,{}};
        it->state="queued";
        it->error.clear();
        it->track=0;
        it->finished=0;
        p.wake.notify_all();
    } else {
        if (it->id==p.running) return {409,{}};
        std::error_code error;
        fs::remove(p.folder/"logs"/(std::to_string(it->id)+".log"),error);
        p.jobs.erase(it);
    }
    p.saveJobs();
    p.changed();
    return {204,{}};
}

std::string Ytdlp::status() {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.mutex);
    std::ostringstream out;
    auto text=[](const std::string& value){ return value.empty() ? std::string("null") : jsonString(value); };
    auto tool=[&](const Tool& t) {
        if (t.path.empty()) return std::string("null");
        return "{\"name\":"+jsonString(t.name)+",\"path\":"+jsonString(t.path)+",\"version\":"+jsonString(t.version)+
               ",\"ok\":"+(t.ok ? "true" : "false")+"}";
    };
    out<<"{\"revision\":"<<p.changes.load()<<",\"platform\":"<<text(asset())<<",\"source\":"<<text(p.source)
       <<",\"release\":";
    if (p.release.tag.empty()) out<<"null";
    else out<<"{\"tag\":"<<jsonString(p.release.tag)<<",\"asset\":"<<jsonString(p.release.asset)
            <<",\"sha256\":"<<jsonString(p.release.sha256)<<",\"version\":"<<jsonString(p.release.version)<<'}';
    out<<",\"latest\":"<<text(p.release.latest)<<",\"checked\":"<<p.release.checked
       <<",\"task\":"<<text(!p.task.empty() ? p.task : p.pending)<<",\"error\":"<<text(p.taskError)
       <<",\"message\":"<<text(p.taskMessage)<<",\"hasLog\":"<<(p.toolLog ? "true" : "false")
       <<",\"detected\":"<<(p.detected ? "true" : "false")
       <<",\"tools\":{\"ffmpeg\":"<<tool(p.ffmpeg)<<",\"ffprobe\":"<<tool(p.ffprobe)
       <<",\"runtime\":"<<tool(p.runtime)<<"},\"cookies\":{\"state\":"<<jsonString(p.cookieState)
       <<",\"path\":"<<jsonString((p.folder/"cookies.txt").string())<<"},\"pause\":"<<p.paused()<<",\"jobs\":[";
    bool first=true;
    for (const auto& j:p.jobs) {
        out<<(first ? "" : ",")<<"{\"id\":"<<j.id<<",\"url\":"<<jsonString(j.url)<<",\"title\":"<<jsonString(j.title)
           <<",\"state\":"<<jsonString(j.state)<<",\"error\":"<<jsonString(j.error)<<",\"track\":"<<j.track
           <<",\"done\":"<<(long long)j.done<<",\"total\":"<<(long long)j.total<<",\"eta\":"<<j.eta
           <<",\"finished\":"<<j.finished<<",\"waits\":"<<(j.state=="queued" && j.youtube() && p.paused() ? "true" : "false")<<",\"kind\":\""<<(j.video ? "video" : "audio")<<"\"}";
        first=false;
    }
    out<<"],\"queueLimit\":"<<queueLimit<<'}';
    return out.str();
}

std::optional<std::string> Ytdlp::log(int id) {
    auto& p=*impl;
    if (id==0) {
        std::error_code error;
        if (!fs::exists(p.folder/"logs/0.log",error)) return std::nullopt;
        return readFile(p.folder/"logs/0.log",2<<20);
    }
    {
        std::lock_guard<std::mutex> guard(p.mutex);
        if (p.find(id)==p.jobs.end()) return std::nullopt;
        if (id==p.running) return p.live.text();
    }
    return readFile(p.folder/"logs"/(std::to_string(id)+".log"),2<<20);
}

void Ytdlp::wait() {
    auto& p=*impl;
    std::unique_lock<std::mutex> guard(p.mutex);
    p.idle.wait(guard,[&]{ return !p.busy && p.pending.empty() && p.queued()==p.jobs.end(); });
}
