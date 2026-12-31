#include "remote.hpp"
#include "autostart.hpp"
#include "digest.hpp"
#include "library.hpp"
#include "music.hpp"
#include "pairings.hpp"
#include "process.hpp"
#include "screen.hpp"
#include "slot.hpp"
#include "cashier.hpp"
#include "purses.hpp"
#include "store.hpp"
#include "text.hpp"
#include "video.hpp"
#include "video_library.hpp"
#include "visits.hpp"
#include "ytdlp.hpp"
#include "vendor/httplib.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/random.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>

extern char** environ;

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using Request = httplib::Request;
using Response = httplib::Response;

bool localNetwork(const std::string& address) {
    in_addr addr{};
    if (inet_pton(AF_INET,address.c_str(),&addr)!=1) return false;
    uint32_t ip = ntohl(addr.s_addr);
    return ip>>24==127 || ip>>24==10 || ip>>20==0xac1 ||
           ip>>16==0xc0a8 || ip>>16==0xa9fe;
}

std::string lanAddress() {
    ifaddrs* list = nullptr;
    std::string result = "127.0.0.1";
    if (getifaddrs(&list)==0) {
        for (auto* p=list; p; p=p->ifa_next) {
            if (!p->ifa_addr || p->ifa_addr->sa_family!=AF_INET) continue;
            auto& ip = reinterpret_cast<sockaddr_in*>(p->ifa_addr)->sin_addr;
            char addr[INET_ADDRSTRLEN];
            if (inet_ntop(AF_INET,&ip,addr,sizeof(addr)) && localNetwork(addr)
                && (ntohl(ip.s_addr)>>24)!=127) {
                result=addr;
                break;
            }
        }
        freeifaddrs(list);
    }
    return result;
}

std::string randomSecret(bool digits) {
    unsigned char bytes[32];
    if (getentropy(bytes,sizeof(bytes))!=0) throw std::runtime_error("No system entropy");
    std::string value;
    for (unsigned char c : bytes) {
        if (digits) {
            if (c<250) value += char('0'+c%10);
            if (value.size()==6) return value;
        } else {
            constexpr char hex[]="0123456789abcdef";
            value += hex[c>>4];
            value += hex[c&15];
        }
    }
    if (digits) throw std::runtime_error("PIN generation failed");
    return value;
}

// Each URL grants one action. Keep the original add-log file for existing buttons.
constexpr const char* controls[]={"add-log","fire-on","fire-off","music-on","music-off",
                                 "music-next","music-volume","screen-on","screen-off",
                                 "chemicals-clear","status","message",
                                 "slot-main","slot-1","slot-2","slot-3","slot-4","slot-credit"};

// These URLs end with a number that anybody may change. This is the suggested one.
std::string suggestedLevel(const std::string& control) {
    return control=="music-volume" ? "/50" : control=="slot-credit" ? "/1000" : "";
}

// "/35" as 35, or -1. Six digits are enough for all of them.
int level(const std::string& suffix) {
    if (suffix.size()<2 || suffix.size()>7 || suffix.find_first_not_of("0123456789",1)!=std::string::npos) return -1;
    return std::stoi(suffix.substr(1));
}

std::filesystem::path buttonFile(const std::filesystem::path& home,const std::string& control) {
    if (home.empty() || std::find(std::begin(controls),std::end(controls),control)==std::end(controls))
        return {};
    return home/(control=="add-log" ? "button.token" : "button-"+control+".token");
}

// Keep the URL stable through restarts. Publish a complete file atomically.
std::string buttonToken(const std::filesystem::path& file,bool create=false,bool rotate=false) {
    if (file.empty()) return {};
    if (!rotate) {
        int fd=open(file.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
        if (fd>=0) {
            struct stat info{};
            std::string value(64,' ');
            bool ok=fstat(fd,&info)==0 && S_ISREG(info.st_mode) && info.st_uid==geteuid()
                && !(info.st_mode&0077) && info.st_size==64 && read(fd,value.data(),64)==64
                && value.find_first_not_of("0123456789abcdef")==std::string::npos;
            close(fd);
            return ok ? value : std::string{};
        }
        if (!create || errno!=ENOENT) return {};
    }
    auto home=file.parent_path();
    std::error_code error;
    std::filesystem::create_directories(home,error);
    if (error) return {};
    auto value=randomSecret(false);
    auto tmp=(home/".button-XXXXXX").string();
    int fd=mkstemp(tmp.data());
    if (fd<0) return {};
    bool written=write(fd,value.data(),64)==64;
    if (close(fd)==0 && written) {
        if (rotate && rename(tmp.c_str(),file.c_str())==0) return value;
        if (!rotate && link(tmp.c_str(),file.c_str())==0) {
            unlink(tmp.c_str());
            return value;
        }
    }
    unlink(tmp.c_str());
    return {};
}

// An update replaces the file, so another inode, size or time means another build.
std::string fingerprint(const std::filesystem::path& path) {
    struct stat info{};
    if (path.empty() || stat(path.c_str(),&info)!=0) return {};
    return std::to_string(info.st_ino)+' '+std::to_string(info.st_size)+' '+std::to_string(info.st_mtime);
}

// Ask the installed program for its version. This also proves that it starts.
std::string installedVersion(const std::filesystem::path& path) {
    ProcessOptions run;
    run.argv={path.string(),"--version"};
    for (char** item=environ; *item; ++item) run.environment.push_back(*item);
    run.timeout=std::chrono::seconds(4);
    std::string version;
    auto result=runProcess(run,[&](const std::string& line) {
        if (line.rfind("Fireplace ",0)==0) version=line.substr(10);
    });
    bool plain=!version.empty() && version.size()<32 && version.find_first_not_of("0123456789.")==std::string::npos;
    return result.succeeded() && plain ? version : std::string{};
}

int number(const Request& req, const std::string& key, int low, int high) {
    auto v=req.get_param_value(key);
    int result;
    auto end=v.data()+v.size();
    auto parsed=std::from_chars(v.data(),end,result);
    if (parsed.ec!=std::errc{} || parsed.ptr!=end || result<low || result>high) return -1;
    return result;
}

// A whole amount of credits, or -1. Nobody can bet with less than nothing.
int balance(const Request& req) {
    auto v=req.get_param_value("balance");
    long long result;
    auto end=v.data()+v.size();
    auto parsed=std::from_chars(v.data(),end,result);
    if (parsed.ec!=std::errc{} || parsed.ptr!=end) return -1;
    return int(std::clamp(result,0LL,2000000000LL));
}

// Always takes the same time for a wrong key. An empty key fits nothing.
bool same(const std::string& key,const std::string& supplied) {
    if (key.empty() || key.size()!=supplied.size()) return false;
    unsigned mismatch=0;
    for (size_t i=0; i<key.size(); ++i) mismatch|=unsigned(key[i]^supplied[i]);
    return !mismatch;
}

// Three workers are enough for a few phones. In the controller mode, up to eight players ask often,
// one request of the game master always waits here, and a bet has only three seconds. Then there
// are more, as soon as they are needed.
class Workers : public httplib::TaskQueue {
public:
    explicit Workers(std::function<bool()> crowded) : crowded(std::move(crowded)) {
        for (size_t i=0; i<few; ++i) threads.emplace_back([this]{ work(); });
    }
    bool enqueue(std::function<void()> job) override {
        const size_t most=crowded() ? many : few;
        std::lock_guard<std::mutex> guard(lock);
        if (jobs.size()>=queue) return false;
        jobs.push_back(std::move(job));
        if (jobs.size()>idle && threads.size()<most) threads.emplace_back([this]{ work(); });
        wake.notify_one();
        return true;
    }
    void shutdown() override {
        {
            std::lock_guard<std::mutex> guard(lock);
            ending=true;
        }
        wake.notify_all();
        for (auto& t:threads) t.join();
    }
private:
    static constexpr size_t few=3, many=24, queue=12;
    void work() {
        std::unique_lock<std::mutex> guard(lock);
        for (;;) {
            ++idle;
            wake.wait(guard,[this]{ return !jobs.empty() || ending; });
            --idle;
            if (jobs.empty()) return;
            auto job=std::move(jobs.front());
            jobs.pop_front();
            guard.unlock();
            job();
            job=nullptr;
            guard.lock();
        }
    }
    std::function<bool()> crowded;
    std::mutex lock;
    std::condition_variable wake;
    std::deque<std::function<void()>> jobs;
    std::vector<std::thread> threads;
    size_t idle=0;
    bool ending=false;
};

// A browser may send the same name more than once, if it has an old cookie for another path.
std::vector<std::string> readCookies(const Request& req,const std::string& name) {
    const std::string prefix=name+"=";
    std::vector<std::string> found;
    std::istringstream cookies(req.get_header_value("Cookie"));
    std::string item;
    while (std::getline(cookies>>std::ws,item,';')) {
        if (item.compare(0,prefix.size(),prefix)==0) found.push_back(item.substr(prefix.size()));
    }
    return found;
}

std::string pairingCookie(const Request& req) {
    auto found=readCookies(req,"fireplace_pairing");
    return found.empty() ? std::string{} : found.front();
}

// A player of the game master. It is worth nothing after the visit.
void setPlayCookie(Response& res,const std::string& secret) {
    res.set_header("Set-Cookie","fireplace_play="+secret+"; Path=/api/; HttpOnly; SameSite=Strict"+(secret.empty() ? "; Max-Age=0" : ""));
}

void setPairingCookie(Response& res,const std::string& secret) {
    // Plain HTTP on the LAN requires omitting Secure. Renew on visits so
    // an active browser stays paired within the browser's cookie lifetime.
    res.set_header("Set-Cookie","fireplace_pairing="+secret+
        "; Path=/api/; HttpOnly; SameSite=Strict; Max-Age="+(secret.empty() ? "0" : "34560000"));
}

void json(Response& res,const std::string& data) {
    res.set_content(data,"application/json");
}

// "1,2,3" into IDs. An empty list is valid.
bool parseIds(const std::string& text,std::vector<int>& ids) {
    std::istringstream list(text);
    std::string item;
    while (std::getline(list,item,',')) {
        int id=0;
        auto end=item.data()+item.size();
        auto parsed=std::from_chars(item.data(),end,id);
        if (parsed.ec!=std::errc{} || parsed.ptr!=end || id<=0) return false;
        ids.push_back(id);
    }
    return true;
}

// An attachment name with an ASCII fallback for older browsers.
std::string disposition(const std::string& title) {
    auto name=cleanText(title);
    for (auto& c:name) if (c=='/' || c=='\\' || c=='\t') c='-';
    auto first=name.find_first_not_of(" .");
    name=first==std::string::npos ? "Track" : truncateUtf8(name.substr(first),200);
    name+=".mp3";
    std::string ascii, encoded;
    constexpr char hex[]="0123456789ABCDEF";
    for (unsigned char c:name) {
        if (c>=0x80) {
            if ((c&0xc0)!=0x80) ascii+='_';
        } else ascii+=c<32 || c=='"' || c==';' ? '_' : char(c);
        if (std::isalnum(c) || c=='-' || c=='.' || c=='_' || c=='~') encoded+=char(c);
        else {
            encoded+='%';
            encoded+=hex[c>>4];
            encoded+=hex[c&15];
        }
    }
    return "attachment; filename=\""+ascii+"\"; filename*=UTF-8''"+encoded;
}
} // namespace

struct Remote::Impl {
    std::mutex lock;
    DisplayState display;
    bool fullscreenPending=false;
    Messages messages;
    Music* music=nullptr;
    ScreenPower* screen=nullptr;
    const Autostart* autostart=nullptr;
    Library* library=nullptr;
    Ytdlp* ytdlp=nullptr;
    VideoLibrary* videos=nullptr;
    VideoPlayer* video=nullptr;
    SlotMachine* slot=nullptr;
    Program program;
    std::string build;                      // The file this process was started from
    const std::string launch=randomSecret(false).substr(0,16); // Tells phones that a new process answers
    Clock::time_point restartAt{};
    Clock::time_point pinUntil{}, blockedUntil{}, last=Clock::now();
    // A separate on-screen code confirms a new yt-dlp source. It never pairs a browser.
    std::string code;
    Clock::time_point codeUntil{}, codeBlocked{};
    int codeFailures=0;
    std::atomic<int> downloads{0};
    // Wrong admin PINs. Everybody waits together, or a new pairing would allow more guesses.
    Clock::time_point adminBlocked{};
    int adminFailures=0;
    int failures=0, nextMessage=1, nextOwner=1;
    int crackleQuietMs=0;
    unsigned crackleRecoveries=0;
    struct Session { Clock::time_point expires; int owner; std::string admin; };
    std::map<std::string,Session> sessions;
    Pairings pairings;
    Admins admins;
    Cashier cashier;
    std::mutex cashing;                             // One code at a time is on its way
    std::mutex stage;                               // A video and a player never start together
    std::atomic<int> waiting{0};                    // Requests of the game master that wait for news
    std::atomic<bool> ending{false};
    std::filesystem::path home;
    std::map<std::string,int> pairedOwners;
    std::string url;
    httplib::Server server;
    std::thread worker;

    explicit Impl(const std::filesystem::path& home) : pairings(home),admins(home),cashier(home),home(home) {}

    ~Impl() {
        cashier.stop();
        ending=true;
        if (worker.joinable()) {
            server.stop();
            worker.join();
        }
    }

    void expire(Clock::time_point now) {
        if (now>=pinUntil) display.pin.clear();
        if (now>=codeUntil) code.clear();
        double dt=std::chrono::duration<double>(now-last).count();
        last=now;
        // A video or the slot machine hides the fire. Hold the wood, colors and message timers.
        if ((video && video->active()) || (slot && slot->active())) return;
        // Chemicals burn only while the fire does. Message timers continue during a pause.
        bool burning=display.burn.power && !display.paused;
        double active=display.burn.advance(dt,display.heat,display.speed,display.paused);
        messages.advance(active);
        if (burning) display.chemistry.advance(active*display.speed*0.01,display.heat);
        // They burn away with the last of the wood.
        if (!display.burn.power && display.burn.fuel<=0) display.chemistry.clear();
    }

    // Call with lock held. Browser pairings survive app restarts. Existing
    // API clients can still use their short-lived Authorization header.
    // The key belongs to this browser alone. With it, the slot machine finds the account.
    // `visit` is the seat of a player whom the game master has sent. The rights come from the
    // pairing if there is one. `guest` has only the visit, and never becomes an admin.
    struct Identity { int owner=0; std::string pairing, key, visit; bool guest=false; };
    struct Player { std::string visit; int serial=0; };
    Player visiting(const Request& req) {
        Player player;
        if (slot) for (const auto& secret:readCookies(req,"fireplace_play"))
            if (player.visit.empty() && !secret.empty()) player.visit=slot->visitor(sha256(secret),&player.serial);
        return player;
    }
    Identity authenticate(const Request& req,Response& res,Clock::time_point now) {
        auto player=visiting(req);
        if (req.has_header("Authorization")) {
            auto it=sessions.find(req.get_header_value("Authorization"));
            if (it==sessions.end() || it->second.expires<=now) return {};
            return {it->second.owner,{},sha256(it->first),player.visit};
        }
        auto secret=pairingCookie(req);
        auto digest=pairings.identify(secret);
        if (digest.empty()) {
            if (player.visit.empty()) return {};
            // Owners of pairings are positive, so these are never the same.
            return {-player.serial,{},player.visit,player.visit,true};
        }
        auto [it,added]=pairedOwners.try_emplace(digest,nextOwner);
        if (added) ++nextOwner;
        if (req.path=="/api/messages" && req.get_header_value("X-Fireplace-Renew")=="1")
            setPairingCookie(res,secret);
        return {it->second,digest,digest,player.visit};
    }

    bool isAdmin(const Request& req,const Identity& who) {
        if (who.guest) return false;
        if (!who.pairing.empty()) return admins.includes(who.pairing);
        auto it=sessions.find(req.get_header_value("Authorization"));
        return it!=sessions.end() && !it->second.admin.empty() && it->second.admin==admins.ticket();
    }
    // Without a PIN, everybody who is paired may do everything.
    bool trusted(const Request& req,const Identity& who) { return !who.guest && (!admins.active() || isAdmin(req,who)); }

    void administer(const Request& req,Response& res,const Identity& who,Clock::time_point now) {
        auto action=req.get_param_value("action"), pin=req.get_param_value("pin");
        auto enter=[&](bool in) {
            if (!who.pairing.empty()) return admins.enter(who.pairing,in);
            sessions[req.get_header_value("Authorization")].admin=in ? admins.ticket() : std::string{};
            return true;
        };
        if (action=="login") {
            if (!admins.active()) { res.status=409; return; }
            if (now<adminBlocked) { res.status=429; return; }
            if (!admins.matches(pin)) {
                res.status=403;
                if (++adminFailures>=5) {
                    adminFailures=0;
                    adminBlocked=now+30s;
                    res.status=429;
                }
                return;
            }
            adminFailures=0;
            res.status=enter(true) ? 204 : 500;
            // All admins share one account, until a browser is told not to.
            if (slot) slot->separate(who.key,false);
        } else if (action=="logout") {
            res.status=enter(false) ? 204 : 500;
        } else if (action=="activate") {
            // The first PIN, or a new one from an admin
            if (!trusted(req,who)) { res.status=403; return; }
            if (!Admins::valid(pin)) { res.status=400; return; }
            res.status=admins.activate(pin,randomSecret(false)) && enter(true) ? 204 : 500;
        } else if (action=="deactivate") {
            if (!trusted(req,who)) { res.status=403; return; }
            // Codes are worth something, so they need an admin to look after them.
            res.status=cashier.forget() && admins.deactivate() ? 204 : 500;
        } else res.status=400;
    }

    void addLog(Response* res=nullptr) {
        bool added=display.burn.addWood();
        display.paused=false;
        if (res) json(*res,std::string("{\"effect\":\"")+(added ? "log" : "sawdust")+
                      "\",\"logs\":"+std::to_string(display.burn.count())+"}");
    }

    int addChemical(int kind,int scoops) {
        if (!display.burn.power || display.burn.fuel<=0) return 0;
        int added=display.chemistry.add(kind,scoops);
        if (added) display.paused=false;
        return added;
    }

    void chemicals(const Request& req,Response& res) {
        auto action=req.get_param_value("action");
        if (action=="clear") {
            display.chemistry.clear();
            res.status=204;
            return;
        }
        int kind=Chemistry::find(req.get_param_value("chemical"));
        int scoops=number(req,"scoops",1,int(Chemistry::capacity));
        if (action!="add" || kind<0 || scoops<0) { res.status=400; return; }
        int added=addChemical(kind,scoops);
        if (!added) { res.status=409; return; }
        json(res,std::string("{\"chemical\":\"")+Chemistry::table[kind].key+"\",\"added\":"+
                 std::to_string(added)+",\"load\":"+std::to_string(display.chemistry.used())+
                 ",\"capacity\":"+std::to_string(int(Chemistry::capacity))+"}");
    }

    void firePower(bool on,Response& res) {
        if (on && !display.burn.fuel) { res.status=409; return; }
        display.burn.power=on;
        if (on) display.paused=false;
        res.status=204;
    }

    bool supported(const std::string& control) const {
        if (control.rfind("screen-",0)==0) return screen!=nullptr;
        if (control.rfind("music-",0)==0) return music!=nullptr;
        if (control.rfind("slot-",0)==0) return slot!=nullptr;
        return true;
    }

    // The address that this client has used itself
    std::string origin(const Request& req) const {
        return req.local_addr=="127.0.0.1" ? url : "http://"+req.local_addr+":"+std::to_string(req.local_port);
    }

    void manageButton(const Request& req,Response& res) {
        auto action=req.get_param_value("action");
        auto buttonUrl=[&](const std::string& control,const std::string& key) {
            return origin(req)+"/button/"+control+"/"+key+suggestedLevel(control);
        };
        if (action=="list" || action=="export") {
            // Listing never exposes credentials. Export only creates URLs on
            // explicit request, so a preview cannot reactivate a revoked URL.
            bool create=action=="export" && req.get_param_value("create")=="1";
            std::ostringstream out;
            out<<'{';
            bool first=true;
            for (auto name:controls) {
                if (!first) out<<',';
                first=false;
                out<<jsonString(name)<<':';
                if (!supported(name)) { out<<"null"; continue; }
                auto key=buttonToken(buttonFile(home,name),create);
                if (create && key.empty()) { res.status=500; return; }
                if (action=="list") out<<!key.empty();
                else out<<jsonString(key.empty() ? "" : buttonUrl(name,key));
            }
            json(res,out.str()+"}");
            return;
        }
        auto control=req.has_param("control") ? req.get_param_value("control") : "add-log";
        auto file=buttonFile(home,control);
        if (file.empty()) { res.status=home.empty() ? 500 : 400; return; }
        if (!supported(control)) { res.status=503; return; }
        if (action=="revoke") {
            res.status=unlink(file.c_str())==0 || errno==ENOENT ? 204 : 500;
            return;
        }
        if (action!="show" && action!="rotate") { res.status=400; return; }
        auto key=buttonToken(file,true,action=="rotate");
        if (key.empty()) { res.status=500; return; }
        json(res,"{\"url\":"+jsonString(buttonUrl(control,key))+"}");
    }

    // Only a paired viewer may receive a message list or see their own text.
    void status(Response& res) { status(res,Identity{},false); }
    void status(Response& res,const Identity& who,bool admin) {
        const int viewer=who.owner;
        std::ostringstream out;
        const auto& burn=display.burn;
        out<<"{\"heat\":"<<display.heat<<",\"speed\":"<<display.speed
           <<",\"brightness\":"<<display.brightness<<",\"sparks\":"<<display.sparks
           <<",\"volume\":"<<display.volume<<",\"crackle\":"<<display.crackle
           <<",\"crackleActivity\":"<<display.crackleActivity()
           <<",\"crackleQuietMs\":"<<crackleQuietMs<<",\"crackleRecoveries\":"<<crackleRecoveries
           <<",\"audioAvailable\":"<<display.audioAvailable<<",\"fullscreen\":"<<display.fullscreen
           <<",\"paused\":"<<display.paused
           <<",\"power\":"<<burn.power<<",\"manual\":"<<burn.manual
           <<",\"logs\":"<<burn.count()<<",\"logLimit\":"<<Burn::capacity
           <<",\"burnMinutes\":"<<burn.minutes<<",\"fuel\":"<<burn.fuel*100
           <<",\"woodRemaining\":"<<std::ceil(burn.fuel*burn.fullSeconds(display.heat,display.speed));
        const auto& chemistry=display.chemistry;
        out<<",\"chemicals\":{\"capacity\":"<<int(Chemistry::capacity)<<",\"load\":"<<chemistry.used()
           <<",\"items\":[";
        bool listed=false;
        for (int k=0; k<Chemistry::kinds; ++k) {
            double scoops=chemistry.charges[k].scoops;
            if (scoops<=0) continue;
            if (listed) out<<',';
            listed=true;
            out<<"{\"name\":\""<<Chemistry::table[k].key<<"\",\"scoops\":"<<std::ceil(scoops*100)/100
               <<",\"seconds\":"<<std::ceil(chemistry.secondsLeft(k,display.heat,display.speed))<<'}';
        }
        out<<"]}";
        if (screen) out<<",\"screen\":"<<screen->status();
        if (autostart) {
            auto enabled=autostart->enabled();
            out<<",\"autostart\":"<<(!enabled ? "null" : *enabled ? "1" : "0");
        }
        if (music) out<<",\"music\":"<<music->status();
        if (video) out<<",\"video\":"<<video->status();
        if (slot) out<<",\"slot\":"<<slot->status(who.visit.empty() ? slot->account(who.key,admin) : who.visit,admin ? who.key : std::string{});
        if (!program.path.empty()) {
            auto now=fingerprint(program.path);
            out<<",\"app\":{\"version\":\""<<program.version<<"\",\"launch\":\""<<launch
               <<"\",\"updated\":"<<(!now.empty() && now!=build)<<'}';
        }
        if (ytdlp) out<<",\"ytdlp\":{\"revision\":"<<ytdlp->revision()<<'}';
        if (!viewer) {
            // Keep the original status response free of message text.
            auto last=messages.items.empty() ? nullptr : &messages.items.back();
            out<<",\"messageCount\":"<<messages.items.size()
               <<",\"remaining\":"<<(last ? std::ceil(last->schedule.seconds-last->elapsed) : 0)
               <<",\"frequency\":"<<(last ? last->schedule.frequency : 100)<<"}";
        } else {
            out<<",\"paired\":"<<!who.guest<<",\"admin\":{\"active\":"<<admins.active()<<",\"me\":"<<admin<<'}'
               <<",\"cashier\":"<<(admins.active() && cashier.ready());
            out<<",\"messages\":[";
            bool first=true;
            for (const auto& m:messages.items) {
                if (!first) out<<',';
                first=false;
                const char* style=m.effect==Effect::Flames ? "flames" :
                                  m.effect==Effect::Embers ? "embers" : "smoke";
                out<<"{\"id\":"<<m.id<<",\"effect\":\""<<style<<"\",\"status\":\""<<m.status()
                   <<"\",\"seconds\":"<<m.schedule.seconds<<",\"frequency\":"<<m.schedule.frequency
                   <<",\"remaining\":"<<std::ceil(m.schedule.seconds-m.elapsed);
                // Other paired devices can operate the timer without
                // receiving the sender's secret text or its session key.
                if (m.owner==viewer) out<<",\"text\":"<<std::quoted(m.text);
                out<<'}';
            }
            out<<"]}";
        }
        json(res,out.str());
    }

    // Owner zero is reserved for write-only automation messages. No browser
    // can claim their text, and the URL cannot edit existing messages.
    void submitMessage(const Request& req,Response& res,int owner) {
        auto text=req.get_param_value("text");
        auto effect=req.get_param_value("effect");
        if (!owner && !req.has_param("effect")) effect="flames";
        int seconds=60;
        if (req.has_param("minutes")) {
            if (req.has_param("seconds")) { res.status=400; return; }
            seconds=60*number(req,"minutes",1,240);
        } else if (owner || req.has_param("seconds")) seconds=number(req,"seconds",1,14400);
        int frequency=req.has_param("frequency") ? number(req,"frequency",1,100) : 100;
        int characters=visibleLength(text,40);
        if (seconds<=0 || frequency<=0 || !characters) { res.status=400; return; }
        Effect style;
        if (effect=="flames") style=Effect::Flames;
        else if (effect=="embers") style=Effect::Embers;
        else if (effect=="smoke") style=Effect::Smoke;
        else { res.status=400; return; }
        int id;
        if (req.has_param("id")) {
            if (!owner) { res.status=400; return; }
            id=number(req,"id",1,std::numeric_limits<int>::max());
            auto item=messages.find(id);
            if (!item) { res.status=404; return; }
            if (item->owner!=owner) { res.status=403; return; }
        } else {
            if (messages.items.size()>=Messages::limit) { res.status=409; return; }
            id=nextMessage++;
        }
        messages.put({id,owner,std::move(text),style,characters,seconds,frequency});
        if (owner) res.status=204;
        else {
            res.status=201;
            json(res,"{\"id\":"+std::to_string(id)+"}");
        }
    }

    void press(const Request& req,Response& res) {
        if ((req.method!="GET" && req.method!="POST") || req.target!=req.path ||
            req.has_header("Purpose") || req.has_header("Sec-Purpose")) {
            res.status=403;
            return;
        }
        auto control=req.matches[1].str();
        auto supplied=req.matches[2].str();
        auto suffix=req.matches[3].str();
        std::unique_lock<std::mutex> guard(lock);
        auto key=buttonToken(buttonFile(home,control));
        if (key.empty()) { res.status=403; return; }
        if (!same(key,supplied)) { res.status=403; return; }
        if (!supported(control)) { res.status=503; return; }
        if (suggestedLevel(control).empty() && !suffix.empty()) { res.status=400; return; }
        expire(Clock::now());
        if (control=="status" || control=="message") {
            const char* method=control=="status" ? "GET" : "POST";
            if (req.method!=method) {
                res.status=405;
                res.set_header("Allow",method);
                return;
            }
            if (control=="status") { status(res); return; }
            auto type=req.get_header_value("Content-Type");
            if (type.substr(0,type.find(';'))!="application/x-www-form-urlencoded") {
                res.status=415;
                return;
            }
            for (const auto& field:req.params) {
                const auto& name=field.first;
                if ((name!="text" && name!="effect" && name!="minutes" && name!="seconds" && name!="frequency")
                    || req.get_param_value_count(name)!=1) { res.status=400; return; }
            }
            submitMessage(req,res,0);
            return;
        }
        if (control=="add-log") { addLog(&res); return; }
        if (control=="fire-on" || control=="fire-off") { firePower(control=="fire-on",res); return; }
        if (control=="chemicals-clear") {
            display.chemistry.clear();
            res.status=204;
            return;
        }
        if (control=="screen-on" || control=="screen-off") {
            screen->power(control=="screen-on");
            res.status=202;
            return;
        }
        bool available=display.audioAvailable;
        guard.unlock(); // Music may need to refresh its queue, and the slot machine writes its file.
        if (control=="slot-credit") {
            res.status=slot->credit(level(suffix));
            return;
        }
        if (control.rfind("slot-",0)==0) {
            bool open=slot->active();
            // A video keeps its place. Close it first.
            if (!open && video && video->active()) { res.status=409; return; }
            res.status=slot->button(control=="slot-main" ? 0 : control.back()-'0');
            if (!open && res.status==204 && screen && screen->asleep()) screen->power(true);
            return;
        }
        if (control=="music-volume") {
            int percent=level(suffix);
            if (percent<0 || percent>100) { res.status=400; return; }
            music->volume(percent);
        } else if (control=="music-off") {
            music->control("stop",""); // Already stopped if the queue is empty.
        } else if (control=="music-on" || control=="music-next") {
            if (control=="music-on" && !available) { res.status=503; return; }
            if (!music->control(control=="music-on" ? "play" : "next","")) { res.status=409; return; }
        } else { res.status=403; return; }
        res.status=204;
    }

    // What the slot machine has to do afterwards. It may wait for the disk, so the lock must be free again.
    struct Later { std::string leaving, last; };    // A browser that has signed out, and the last admin
    void api(const Request& req,Response& res,Later& later) {
        std::lock_guard<std::mutex> guard(lock);
        auto now=Clock::now();
        expire(now);
        for (auto it=sessions.begin(); it!=sessions.end();)
            if (it->second.expires<=now) it=sessions.erase(it); else ++it;

        if (req.path=="/api/pin" || req.path=="/api/login") {
            if (now<blockedUntil) { res.status=429; return; }
            if (req.path=="/api/pin") {
                // Repeated requests never replace or extend an active PIN.
                if (display.pin.empty()) {
                    display.pin=randomSecret(true);
                    if (screen) screen->pairing(true);
                    pinUntil=now+60s;
                    failures=0;
                }
                auto left=std::chrono::ceil<std::chrono::seconds>(pinUntil-now).count();
                json(res,"{\"seconds\":"+std::to_string(left)+"}");
                return;
            }
            if (display.pin.empty()) { res.status=410; return; }
            if (req.get_param_value("pin")!=display.pin) {
                res.status=401;
                if (++failures>=5) {
                    display.pin.clear();
                    if (screen) screen->pairing(false);
                    blockedUntil=now+30s;
                    res.status=429;
                }
                return;
            }
            auto token=randomSecret(false);
            bool remember=req.get_param_value("remember")=="1";
            if (remember && !pairings.remember(token)) { res.status=500; return; }
            display.pin.clear();
            if (screen) screen->pairing(false);
            if (remember) {
                setPairingCookie(res,token);
                res.status=204;
                return;
            }
            if (sessions.size()>=16) sessions.erase(std::min_element(sessions.begin(),sessions.end(),
                [](const auto& a,const auto& b){return a.second.expires<b.second.expires;}));
            sessions["Bearer "+token]={now+12h,nextOwner++,{}};
            json(res,"{\"token\":\""+token+"\"}");
            return;
        }

        auto who=authenticate(req,res,now);
        const auto& owner=who.owner;
        const auto& pairing=who.pairing;
        if (!owner) { res.status=401; return; }
        // Only a pairing can become an admin or end here. A visit has "I'm done" instead.
        if (who.guest && (req.path=="/api/admin" || req.path=="/api/logout")) { res.status=403; return; }
        if (req.path=="/api/admin") {
            administer(req,res,who,now);
            if (res.status==204 && req.get_param_value("action")=="deactivate") later.last=who.key;
            return;
        } else if (req.path=="/api/button") {
            if (!trusted(req,who)) { res.status=403; return; }
            manageButton(req,res);
            return;
        } else if (req.path=="/api/add-log") {
            addLog(&res);
            return;
        } else if (req.path=="/api/chemicals") {
            chemicals(req,res);
            return;
        } else if (req.path=="/api/logout") {
            if (pairing.empty()) sessions.erase(req.get_header_value("Authorization"));
            else {
                if (!pairings.revoke(pairing)) { res.status=500; return; }
                pairedOwners.erase(pairing);
                later.leaving=pairing;
                setPairingCookie(res,{});
            }
        } else if (req.path=="/api/settings") {
            auto name=req.get_param_value("name");
            int v=number(req,"value",0,200);
            if (name=="heat" && v>=50 && v<=140) display.heat=v;
            else if (name=="speed" && v>=50 && v<=150) display.speed=v;
            else if (name=="brightness" && v>=30 && v<=125) display.brightness=v;
            else if (name=="sparks" && v>=0) display.sparks=v;
            else if (name=="crackle" && v>=0 && v<=100) display.crackle=v;
            else if (name=="musicVolume" && v>=0 && v<=100 && music) music->volume(v);
            else if (name=="videoVolume" && v>=0 && v<=100 && video) video->volume(v);
            else if (name=="slotVolume" && v>=0 && v<=100 && slot) slot->volume(v);
            else if (name=="volume" && v>=0 && v<=100) display.volume=v;
            else if (name=="power" && v>=0 && v<=1) {
                firePower(v==1,res);
                return;
            } else if (name=="manual" && v>=0 && v<=1) {
                display.burn.manual=v;
            } else if (name=="burnMinutes" && v>=1 && v<=120) display.burn.minutes=v;
            else if (name=="addWood" && v==1) {
                addLog();
            } else if (name=="autostart" && v>=0 && v<=1) {
                if (!autostart) { res.status=403; return; }
                if (!autostart->set(v==1)) { res.status=500; return; }
            } else if (name=="fullscreen" && v>=0 && v<=1) {
                display.fullscreen=v;
                fullscreenPending=true;
            }
            else if (name=="paused" && v>=0 && v<=1) display.paused=v;
            else { res.status=400; return; }
        } else if (req.path=="/api/screen") {
            if (!screen) { res.status=403; return; }
            auto action=req.get_param_value("action");
            if (action=="power") {
                int value=number(req,"value",0,1);
                if (value<0) { res.status=400; return; }
                screen->power(value);
            } else if (action=="schedule") {
                int enabled=number(req,"enabled",0,1);
                int on=ScreenSchedule::parse(req.get_param_value("on"));
                int off=ScreenSchedule::parse(req.get_param_value("off"));
                if (enabled<0 || on<0 || off<0 || on==off) { res.status=400; return; }
                if (!screen->configure({enabled==1,on,off})) { res.status=500; return; }
            } else { res.status=400; return; }
        } else if (req.path=="/api/message") {
            submitMessage(req,res,owner);
            return;
        } else if (req.path=="/api/manage") {
            int id=number(req,"id",1,std::numeric_limits<int>::max());
            auto item=messages.find(id);
            if (!item) { res.status=404; return; }
            auto action=req.get_param_value("action");
            if (action=="remove") messages.remove(id);
            else if (action=="pause" || action=="resume") messages.pause(*item,action=="pause");
            else { res.status=400; return; }
        } else if (req.path=="/api/clear") {
            messages.items.clear();
        } else if (req.path=="/api/state" || req.path=="/api/messages") {
            bool list=req.path=="/api/messages";
            status(res,list ? who : Identity{},list && admins.active() && isAdmin(req,who));
            return;
        } else { res.status=404; return; }
        res.status=204;
    }

    void restart(const Request& req,Response& res) {
        {
            std::lock_guard<std::mutex> guard(lock);
            auto now=Clock::now();
            expire(now);
            auto who=authenticate(req,res,now);
            if (!who.owner) { res.status=401; return; }
            if (slot && slot->occupied() && !(admins.active() && isAdmin(req,who))) { res.status=423; return; }
            if (program.path.empty()) { res.status=503; return; }
        }
        // Keep the running fire if the installed program is missing or broken.
        auto version=installedVersion(program.path);
        if (version.empty()) { res.status=500; return; }
        json(res,"{\"version\":\""+version+"\"}");
        std::lock_guard<std::mutex> guard(lock);
        if (restartAt==Clock::time_point{}) restartAt=Clock::now()+400ms; // Time for this answer to leave
    }

    // Library, playlist, download and yt-dlp routes read files or wait for
    // worker threads. They never hold the lock the render loop needs each frame.
    void media(const Request& req,Response& res) {
        auto action=req.get_param_value("action");
        bool available, chief, guards;
        std::string key, browser;
        {
            std::lock_guard<std::mutex> guard(lock);
            auto now=Clock::now();
            expire(now);
            auto who=authenticate(req,res,now);
            if (!who.owner) { res.status=401; return; }
            bool guarded=req.method=="POST" && ((req.path=="/api/library" && action=="delete") ||
                                                (req.path=="/api/slot" && (action=="credit" || action=="reset")));
            if (guarded && !trusted(req,who)) { res.status=403; return; }
            // Only for a real admin. Without a PIN there are none.
            chief=admins.active() && isAdmin(req,who);
            bool reserved=req.path=="/api/accounts" || (req.path=="/api/slot" &&
                (action=="trigger" || action=="personal" || action=="separate" || action=="absorb" || action=="remove" || action=="refund" || req.has_param("account"))) ||
                req.path=="/api/cashier" || req.path=="/api/controller";
            if (reserved && !chief) { res.status=403; return; }
            browser=who.key;
            // In the casino, a player always acts for the visit.
            key=!who.visit.empty() ? who.visit : slot ? slot->account(browser,chief) : browser;
            available=display.audioAvailable;
            guards=admins.active();
        }
        if (req.path=="/api/controller") {
            regulate(req,res,action);
            return;
        }
        if (slot && slot->controlled()) {
            // Nothing here has money of its own. Phones that are only paired watch and cheer.
            bool off=req.path=="/api/accounts" || req.path=="/api/vouchers" || req.path=="/api/cashier" ||
                (req.path=="/api/slot" && req.method=="POST" && action!="push" && action!="close");
            if (off) { res.status=409; return; }
        }
        if (req.path=="/api/cashier") {
            collect(req,res,action);
            return;
        }
        if (req.path=="/api/vouchers") {
            if (slot) json(res,slot->vouchers(key));
            else res.status=503;
            return;
        }
        if (req.path=="/api/music") {
            if (!music || (action=="play" && !available)) { res.status=503; return; }
            res.status=music->control(action,req.get_param_value("value")) ? 204 : 400;
            return;
        }
        if (req.path.rfind("/api/ytdlp",0)==0) {
            downloader(req,res,action);
            return;
        }
        if (req.path=="/api/videos" || req.path=="/api/video") {
            movies(req,res,action,chief);
            return;
        }
        if (req.path=="/api/accounts") {
            if (slot) json(res,slot->accounts(key));
            else res.status=503;
            return;
        }
        if (req.path=="/api/slot") {
            if (action=="cash") cashOut(res,key,guards);
            else if (action=="link" || action=="inspect" || action=="offer" || action=="unlink") join(req,res,action,key);
            else gamble(req,res,action,key,chief ? browser : std::string{});
            return;
        }
        if (!library) { res.status=503; return; }
        int id=number(req,"id",1,std::numeric_limits<int>::max());
        if (req.path=="/api/download") {
            download(req,res);
        } else if (req.path=="/api/library") {
            if (req.method=="GET") json(res,library->json());
            else if (action=="edit")
                res.status=library->edit(id,req.get_param_value("title"),req.get_param_value("artist"),
                                         req.get_param_value("album"));
            else if (action=="delete") {
                // One ID, or a comma-separated list for bulk deletion.
                std::vector<int> ids;
                if (!parseIds(req.get_param_value("ids"),ids)) { res.status=400; return; }
                if (ids.empty()) ids.push_back(id);
                res.status=library->remove(ids);
            }
            else if (action=="rescan") {
                library->rescan();
                res.status=204;
            } else res.status=400;
        } else if (req.path=="/api/playlist") {
            auto name=req.get_param_value("name");
            if (action=="create") {
                auto [status,created]=library->createPlaylist(name);
                if (status==200) json(res,"{\"id\":"+std::to_string(created)+"}");
                else res.status=status;
            } else if (action=="rename") res.status=library->renamePlaylist(id,name);
            else if (action=="delete") res.status=library->deletePlaylist(id);
            else if (action=="add") {
                std::vector<int> tracks;
                if (!parseIds(req.get_param_value("tracks"),tracks)) { res.status=400; return; }
                res.status=library->addToPlaylist(id,tracks);
            } else if (action=="remove") {
                int index=number(req,"index",0,std::numeric_limits<int>::max());
                res.status=index<0 ? 400 : library->removeFromPlaylist(id,size_t(index));
            } else if (action=="move") {
                int from=number(req,"from",0,std::numeric_limits<int>::max());
                int to=number(req,"to",0,std::numeric_limits<int>::max());
                res.status=from<0 || to<0 ? 400 : library->moveInPlaylist(id,size_t(from),size_t(to));
            } else res.status=400;
        }
    }

    // The switch of the controller mode, for admins. Only they ever see its token.
    std::filesystem::path controllerFile() const { return home.empty() ? home : home/"controller.token"; }
    void regulate(const Request& req,Response& res,const std::string& action) {
        if (!slot) { res.status=503; return; }
        if (req.method=="GET") {
            auto key=slot->controlled() ? buttonToken(controllerFile(),true) : std::string{};
            json(res,"{\"url\":"+jsonString(origin(req))+",\"token\":"+jsonString(key)+","+slot->books().substr(1));
            return;
        }
        std::lock_guard<std::mutex> turn(stage);
        bool on=slot->controlled();
        if (action=="on") {
            // A token of an earlier time never works again.
            if (on) { res.status=204; return; }
            if (buttonToken(controllerFile(),true,true).empty()) { res.status=500; return; }
            res.status=slot->control(true);
            if (res.status!=204) unlink(controllerFile().c_str());
        } else if (action=="off") {
            res.status=release(req);
        } else if (action=="token") {
            res.status=!on ? 409 : buttonToken(controllerFile(),true,true).empty() ? 500 : 204;
        } else res.status=400;
    }
    // Ends the mode. `lose` are the games that the admin gives up.
    int release(const Request& req) {
        int result=slot->control(false,store::split(req.get_param_value("lose"),','));
        if (result==204 && !home.empty()) unlink(controllerFile().c_str());
        return result;
    }
    // Without a PIN there are no admins, and only they can look after the mode.
    bool dismantle(const Request& req,Response& res) {
        if (!slot || !slot->controlled() || req.path!="/api/admin" || req.get_param_value("action")!="deactivate") return true;
        {
            std::lock_guard<std::mutex> guard(lock);
            auto who=authenticate(req,res,Clock::now());
            if (!who.owner || !trusted(req,who)) { res.status=who.owner ? 403 : 401; return false; }
        }
        std::lock_guard<std::mutex> turn(stage);
        res.status=release(req);
        return res.status==204;
    }

    // The game master. Everything it may do is behind its token: /v1/<token>/…
    void master(const Request& req,Response& res) {
        auto part=store::split(req.path,'/');       // "", "v1", token, what, id, action
        if (part.size()<3 || !slot || !slot->controlled() || !same(buttonToken(controllerFile()),part[2])) { res.status=403; return; }
        slot->hear();
        const bool post=req.method=="POST";
        if (!post && req.method!="GET") { res.status=404; return; }
        const size_t depth=part.size();
        if (!post && depth==4 && part[3]=="casino") { report(req,res); return; }
        if (!post || depth<5) { res.status=404; return; }
        const auto &what=part[3], &id=part[4], &action=part.back();
        int credit=balance(req);
        if (what=="visit" && depth==5) res.status=seat(req,id,credit);
        else if (what=="visit" && depth==6 && action=="link") {
            auto code=visits::secret(32);
            res.status=slot->invite(id,code);
            if (res.status!=200) return;
            json(res,"{\"url\":"+jsonString(origin(req)+"/#play="+code)+"}");
            return;
        } else if (what=="visit" && depth==6 && action=="end") res.status=slot->depart(id,req.get_param_value("now")=="1");
        else if (what!="game" || depth!=6 || (action!="accept" && action!="refuse" && action!="settled")) res.status=404;
        else if (credit<0) res.status=400;
        else if (action=="accept") res.status=slot->accept(id,credit);
        else if (action=="settled") res.status=slot->settled(id,credit);
        else {
            auto reason=req.get_param_value("reason");
            res.status=reason=="balance" || reason=="closed" ? slot->refuse(id,reason,credit) : 400;
        }
        if (res.status==200) json(res,"{}");
    }
    int seat(const Request& req,const std::string& id,int credit) {
        SlotMachine::Arrival a;
        a.id=id;
        a.name=req.get_param_value("name");
        a.back=req.get_param_value("back");
        a.balance=credit;
        a.unit.price=number(req,"price",1,1000000000);
        a.unit.symbol=req.get_param_value("symbol");
        auto machine=req.get_param_value("game"), position=req.get_param_value("position");
        a.machine=machine=="roulette" ? SlotMachine::Machine::Roulette : SlotMachine::Machine::Slot;
        a.unit.before=position=="before";
        if (!visits::uuid(id) || !visibleLength(a.name,40) || credit<0 || a.unit.price<0 || !visits::address(a.back) ||
            (machine!="slot" && machine!="roulette") || (position!="before" && position!="after") ||
            !req.has_param("symbol") || (!a.unit.symbol.empty() && !visibleLength(a.unit.symbol,20))) return 400;
        std::lock_guard<std::mutex> turn(stage);
        // A video keeps its place.
        if (video && video->active()) return 409;
        int result=slot->arrive(a);
        if (result==200 && screen && screen->asleep()) screen->power(true);
        return result;
    }
    // Waits up to two seconds for a change. It holds no lock meanwhile, and only a few may wait.
    void report(const Request& req,Response& res) {
        const auto until=Clock::now()+2s;
        const auto after=req.get_param_value("after");
        struct Turn {
            std::atomic<int>& all;
            const int mine=++all;
            ~Turn() { --all; }
        } turn{waiting};
        const bool waits=!after.empty() && turn.mine<=4;
        for (;;) {
            auto seen=slot->pulse();
            auto state=slot->report(video && video->active(),program.version);
            auto left=std::chrono::duration_cast<std::chrono::milliseconds>(until-Clock::now());
            if (!waits || after!=std::to_string(state.change) || left<=0ms || ending) { json(res,state.json); return; }
            slot->await(seen,std::min(left,100ms));   // Some changes only come with the time
        }
    }

    // The casino of a player whom the game master has sent: the seat, the balance and the moves.
    void playing(const Request& req,Response& res) {
        if (!slot) { res.status=503; return; }
        auto action=req.get_param_value("action");
        if (req.method=="POST" && action=="enter") {
            auto secret=randomSecret(false);
            bool in=slot->enter(req.get_param_value("code"),sha256(secret));
            if (in) setPlayCookie(res,secret);
            res.status=in ? 204 : 410;
            return;
        }
        auto who=visiting(req).visit;
        if (who.empty()) {
            if (!readCookies(req,"fireplace_play").empty()) setPlayCookie(res,{});
            res.status=401;
        } else if (req.method=="GET") json(res,slot->status(who));
        else if (action=="leave") res.status=slot->depart(who,false)==200 ? 204 : 401;
        else moves(req,res,action,who);
    }

    void movies(const Request& req,Response& res,const std::string& action,bool chief) {
        if (!videos || !video) { res.status=503; return; }
        if (req.method=="GET") { json(res,videos->json()); return; }
        int id=number(req,"id",1,std::numeric_limits<int>::max());
        if (action=="play") {
            std::lock_guard<std::mutex> turn(stage);
            if (!chief && slot && slot->occupied()) { res.status=423; return; }
            res.status=video->play(id);
            if (res.status==204 && slot) slot->close();
            if (res.status==204 && screen && screen->asleep()) screen->power(true);
        } else if (action=="delete") {
            if (id>0 && video->current()==id) video->control("stop");
            res.status=videos->remove(id);
        } else if (action=="pause" || action=="resume" || action=="stop" || action=="seek") {
            res.status=video->control(action,req.get_param_value("value")) ? 204 : video->active() ? 400 : 409;
        } else res.status=400;
    }

    // The settings of the cashier, for admins. The key never leaves again.
    void collect(const Request& req,Response& res,const std::string& action) {
        if (req.method=="GET") {
            auto now=cashier.settings();
            json(res,"{\"url\":"+jsonString(now.url)+",\"method\":\""+(now.post ? "POST" : "GET")+"\",\"key\":"+(now.key.empty() ? "0" : "1")+"}");
        } else if (action=="save") {
            auto method=req.get_param_value("method");
            if (method!="GET" && method!="POST") { res.status=400; return; }
            res.status=cashier.save({req.get_param_value("url"),req.get_param_value("key"),method=="POST"});
        } else if (action=="off") res.status=cashier.forget() ? 204 : 500;
        else res.status=400;
    }

    // Credits become a code, and the other system hears about it first.
    void cashOut(Response& res,const std::string& who,bool guards) {
        if (!slot) { res.status=503; return; }
        auto to=cashier.settings();
        if (!guards || to.url.empty()) { res.status=412; return; }
        std::unique_lock<std::mutex> turn(cashing,std::try_to_lock);
        if (!turn) { res.status=429; return; }
        Voucher v;
        res.status=slot->cash(who,Cashier::serials,[&](int amount,int serial) { return Cashier::code(amount,serial,to.key); },Cashier::date(),v);
        bool again=res.status==200;
        if (res.status!=204 && !again) return;
        auto answer=cashier.send(to,v.code,v.amount,v.date);
        bool paid=answer==Cashier::Answer::Paid;
        // The code may have arrived. After an earlier try, only an OK or an admin can decide.
        if (answer==Cashier::Answer::Unknown || (again && !paid)) { res.status=504; return; }
        if (int done=slot->settle(v.code,paid); done!=204) { res.status=done; return; }
        if (!paid) { res.status=answer==Cashier::Answer::Refused ? 422 : 502; return; }
        res.status=200;
        json(res,"{\"code\":"+jsonString(v.code)+",\"amount\":"+std::to_string(v.amount)+",\"date\":"+jsonString(v.date)+"}");
    }

    // Two browsers become one player. The address goes into a QR code, and phones open it.
    void join(const Request& req,Response& res,const std::string& action,const std::string& who) {
        if (!slot) { res.status=503; return; }
        auto code=req.get_param_value("code");
        if (action=="offer") {
            code=slot->offer(who);
            json(res,"{\"code\":\""+code+"\",\"url\":"+jsonString(origin(req)+"/#"+code)+",\"seconds\":"+std::to_string(int(SlotMachine::linkSeconds))+"}");
        } else if (action=="inspect") {
            std::string name;
            res.status=slot->inspect(who,code,name);
            if (res.status!=204) return;
            res.status=200;
            json(res,"{\"name\":"+jsonString(name)+"}");
        } else res.status=action=="link" ? slot->link(who,code) : slot->unlink(who);
    }

    // `chief` is the browser's own key if it belongs to an admin.
    void gamble(const Request& req,Response& res,const std::string& action,const std::string& who,const std::string& chief) {
        if (!slot) { res.status=503; return; }
        // Phones ask often while a game runs, so this is much smaller than the whole state.
        if (req.method=="GET") { json(res,slot->status(who,chief)); return; }
        // Money and seats
        if (action=="open") {
            auto machine=req.get_param_value("machine");
            if (!machine.empty() && machine!="slot" && machine!="roulette") { res.status=400; return; }
            // A video keeps its place. Close it first.
            if (video && video->active()) { res.status=409; return; }
            res.status=slot->play(machine=="roulette" ? SlotMachine::Machine::Roulette : SlotMachine::Machine::Slot,who);
            if (res.status==204 && screen && screen->asleep()) screen->power(true);
            return;
        }
        if (action=="close") {
            if (chief.empty() && !slot->mayClose(who)) { res.status=423; return; }
            slot->close();
            res.status=204;
            return;
        }
        int account=req.has_param("account") ? number(req,"account",1,std::numeric_limits<int>::max()) : 0;
        if (account<0) { res.status=400; return; }
        if (action=="leave") { res.status=slot->leave(who,!chief.empty()); return; }
        if (action=="payout") { res.status=slot->payOut(who); return; }
        if (action=="payin") { res.status=slot->payIn(who); return; }
        if (action=="name") { res.status=slot->rename(who,req.get_param_value("name")); return; }
        if (action=="credit") { res.status=slot->credit(number(req,"amount",1,SlotMachine::limit),account); return; }
        if (action=="reset") { res.status=slot->reset(account); return; }
        if (action=="remove") { res.status=slot->remove(account); return; }
        if (action=="refund") {
            std::unique_lock<std::mutex> turn(cashing,std::try_to_lock);
            res.status=turn ? slot->settle(slot->waiting(account),false) : 429;
            return;
        }
        if (action=="absorb") { res.status=slot->absorb(chief); return; }
        if (action=="separate") {
            int on=number(req,"on",0,1);
            if (on>=0) slot->separate(chief,on==1);
            res.status=on<0 ? 400 : 204;
            return;
        }
        if (action=="personal") {
            int on=number(req,"on",0,1);
            res.status=on<0 ? 400 : slot->personalise(on==1,who);
            return;
        }
        if (action=="trigger") {
            if (video && video->active()) { res.status=409; return; }
            res.status=slot->trigger(req.get_param_value("event"),who);
            if (res.status==204 && screen && screen->asleep()) screen->power(true);
            return;
        }
        moves(req,res,action,who);
    }

    // The game itself belongs to the player.
    void moves(const Request& req,Response& res,const std::string& action,const std::string& who) {
        if (int may=slot->allowed(who,action=="push"); may!=204) { res.status=may; return; }
        if (action=="select" || action=="spin") {
            int picks=SlotMachine::parse(req.get_param_value("fruits"));
            int stake=number(req,"stake",1,5);
            if (picks<0 || stake<0) { res.status=400; return; }
            res.status=action=="spin" ? slot->spin(unsigned(picks),stake,who) : slot->select(unsigned(picks),stake);
        } else if (action=="bet") {
            res.status=slot->bet(roulette::find(req.get_param_value("spot")),number(req,"amount",0,SlotMachine::tableLimit),who);
        } else if (action=="wipe") {
            res.status=slot->wipe(who);
        } else if (action=="again") {
            res.status=slot->again(who);
        } else if (action=="roll") {
            res.status=slot->roll(who);
        } else if (action=="hold") {
            int on=number(req,"on",0,1);
            res.status=on<0 ? 400 : slot->hold(number(req,"reel",0,2),on==1);
        } else if (action=="shoo") {
            res.status=slot->shoo();
        } else if (action=="take") {
            res.status=slot->take();
        } else if (action=="aim" || action=="throw") {
            int power=number(req,"power",0,100), angle=number(req,"angle",10,80);
            res.status=action=="aim" ? slot->aim(power,angle) : slot->launch(power,angle);
        } else if (action=="push") {
            res.status=slot->push(number(req,"taps",1,20));
        } else if (action=="hop") {
            res.status=slot->hop();
        } else if (action=="move") {
            res.status=slot->move(number(req,"lane",0,SlotMachine::lanes-1));
        } else res.status=400;
    }

    void download(const Request& req,Response& res) {
        int id=number(req,"id",1,std::numeric_limits<int>::max());
        auto track=id>0 ? library->track(id) : std::nullopt;
        if (!track) { res.status=404; return; }
        auto path=library->folder()/track->file;
        int fd=open(path.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
        struct stat info{};
        if (fd<0 || fstat(fd,&info)!=0 || !S_ISREG(info.st_mode)) {
            if (fd>=0) close(fd);
            res.status=404;
            return;
        }
        // Long transfers occupy a worker. Keep most of the pool for the remote.
        if (++downloads>2) {
            --downloads;
            close(fd);
            res.status=503;
            res.set_header("Retry-After","5");
            return;
        }
        struct File {
            int fd;
            std::atomic<int>& count;
            ~File() {
                close(fd);
                --count;
            }
        };
        std::shared_ptr<File> file(new File{fd,downloads});
        res.set_header("Content-Disposition",disposition(track->artist.empty() ? track->title :
                                                         track->artist+" - "+track->title));
        res.set_content_provider(size_t(info.st_size),"audio/mpeg",
            [file](size_t offset,size_t length,httplib::DataSink& sink) {
                char buffer[65536];
                auto n=pread(file->fd,buffer,std::min(length,sizeof buffer),off_t(offset));
                return n>0 && sink.write(buffer,size_t(n));
            });
    }

    void downloader(const Request& req,Response& res,const std::string& action) {
        if (!ytdlp) { res.status=503; return; }
        if (req.path=="/api/ytdlp/log") {
            int id=number(req,"id",0,std::numeric_limits<int>::max());
            auto text=id<0 ? std::nullopt : ytdlp->log(id);
            if (!text) { res.status=404; return; }
            res.set_content(*text,"text/plain; charset=utf-8");
            return;
        }
        if (req.method=="GET") {
            long long left=0;
            {
                std::lock_guard<std::mutex> guard(lock);
                auto now=Clock::now();
                expire(now);
                if (!code.empty()) left=std::chrono::ceil<std::chrono::seconds>(codeUntil-now).count();
            }
            json(res,"{\"code\":"+std::to_string(left)+","+ytdlp->status().substr(1));
            return;
        }
        if (action=="code" || action=="source") {
            auto source=req.get_param_value("url");
            if (action=="source" && !Ytdlp::validSource(source)) { res.status=400; return; }
            {
                std::lock_guard<std::mutex> guard(lock);
                auto now=Clock::now();
                expire(now);
                if (now<codeBlocked) { res.status=429; return; }
                if (action=="code") {
                    // Repeated requests never replace or extend an active code.
                    if (code.empty()) {
                        code=randomSecret(true);
                        codeUntil=now+60s;
                        codeFailures=0;
                        if (screen) screen->pairing(true);
                    }
                    auto left=std::chrono::ceil<std::chrono::seconds>(codeUntil-now).count();
                    json(res,"{\"seconds\":"+std::to_string(left)+"}");
                    return;
                }
                if (code.empty()) { res.status=410; return; }
                if (req.get_param_value("code")!=code) {
                    res.status=403;
                    if (++codeFailures>=5) {
                        code.clear();
                        codeBlocked=now+30s;
                        res.status=429;
                    }
                    return;
                }
                code.clear();
                if (screen && display.pin.empty()) screen->pairing(false);
            }
            if (!ytdlp->setSource(source)) { res.status=500; return; }
            res.status=ytdlp->command("install","","").status;
            return;
        }
        auto reply=ytdlp->command(action,req.get_param_value("id"),req.get_param_value("url"),
                                  req.get_param_value("kind"));
        res.status=reply.status;
        if (!reply.body.empty()) json(res,reply.body);
    }

    void serve(const std::string& assets, int port, bool loopback) {
        server.new_task_queue=[this] {return new Workers([this]{ return slot && slot->controlled(); });};
        server.set_payload_max_length(Library::uploadLimit);
        server.set_read_timeout(3,0);
        server.set_write_timeout(3,0);
        server.set_keep_alive_max_count(5);
        server.set_keep_alive_timeout(2);
        server.set_address_family(AF_INET);
        server.set_socket_options([](socket_t sock) {
            int on=1;
            setsockopt(sock,SOL_SOCKET,SO_REUSEADDR,&on,sizeof(on));
        });
        server.set_default_headers({
            {"Cache-Control","no-store"},
            {"X-Content-Type-Options","nosniff"},
            {"Content-Security-Policy","default-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'"},
            {"Referrer-Policy","no-referrer"}
        });
        server.set_pre_routing_handler([](const Request& req, Response& res) {
            bool upload=req.method=="POST" && req.path=="/api/upload";
            auto type=req.get_header_value("Content-Type");
            if (req.has_header("Transfer-Encoding") || req.has_header("Content-Encoding") ||
                req.get_header_value_u64("Content-Length")>(upload ? Library::uploadLimit : 2048)) {
                res.status=413;
                res.set_header("Connection","close");
                return httplib::Server::HandlerResponse::Handled;
            }
            auto host=req.get_header_value("Host");
            auto suffix=":"+std::to_string(req.local_port);
            auto origin=req.get_header_value("Origin");
            if (!localNetwork(req.remote_addr) ||
                (host!=req.local_addr+suffix && host!="localhost"+suffix) ||
                (!origin.empty() && origin!="http://"+host) ||
                (req.method=="POST" && req.path.find("/button/")!=0 && req.path.find("/v1/")!=0 &&
                 (req.get_header_value("X-Fireplace")!="1" ||
                 req.target!=req.path || (upload ? type!="audio/mpeg" : type.find("application/x-www-form-urlencoded")!=0)))) {
                res.status=403;
                return httplib::Server::HandlerResponse::Handled;
            }
            return httplib::Server::HandlerResponse::Unhandled;
        });
        auto file=[&](const char* route,const std::string& path,const char* type) {
            std::ifstream input(path,std::ios::binary);
            if (!input) throw std::runtime_error("Cannot read "+path);
            std::string data(std::istreambuf_iterator<char>{input},{});
            server.Get(route,[data=std::move(data),type](const Request&,Response& res){
                res.set_content(data,type);
            });
        };
        file("/",assets+"index.html","text/html; charset=utf-8");
        file("/remote.css",assets+"remote.css","text/css");
        file("/remote.js",assets+"remote.js","text/javascript");
        file("/jsqr.js",assets+"jsqr.js","text/javascript");
        file("/slot.png",assets+"slot.png","image/png");
        file("/preview.png",assets+(std::ifstream(assets+"preview.png")?"":"../docs/")+"preview.png","image/png");
        auto handle=[this](const Request& req,Response& res) {
            if (!dismantle(req,res)) return;
            Later later;
            api(req,res,later);
            if (slot && !later.leaving.empty()) slot->forget(later.leaving);
            if (slot && !later.last.empty()) slot->dissolve(later.last);
        };
        server.Get("/api/state",handle);
        server.Get("/api/messages",handle);
        server.Post("/api/restart",[this](const Request& req,Response& res){restart(req,res);});
        server.Post("/api/(pin|login|logout|admin|settings|message|manage|clear|screen|button|add-log|chemicals)",handle);
        auto media=[this](const Request& req,Response& res){this->media(req,res);};
        server.Get("/api/(library|download|videos|slot|accounts|vouchers|cashier|controller|ytdlp|ytdlp/log)",media);
        server.Post("/api/(library|playlist|music|video|slot|cashier|controller|ytdlp)",media);
        auto button=[this](const Request& req,Response& res){press(req,res);};
        const char* route="/button/([a-z0-9-]{1,24})/([a-f0-9]{64})(/[^/]{0,12})?";
        server.Get(route,button);
        server.Post(route,button);
        auto master=[this](const Request& req,Response& res){this->master(req,res);};
        server.Get("/v1/.*",master);
        server.Post("/v1/.*",master);
        auto play=[this](const Request& req,Response& res){playing(req,res);};
        server.Get("/api/play",play);
        server.Post("/api/play",play);
        server.Post("/api/upload",[this](const Request& req,Response& res,const httplib::ContentReader& read) {
            {
                std::lock_guard<std::mutex> guard(lock);
                if (!authenticate(req,res,Clock::now()).owner) {
                    res.status=401;
                    res.set_header("Connection","close");
                    return;
                }
            }
            // Reading a song must never hold the display lock.
            auto name=httplib::decode_path_component(req.get_header_value("X-Filename"));
            res.status=library ? library->upload(name,req.get_header_value_u64("Content-Length"),
                [&](const Library::Sink& sink){return read(sink);}) : 503;
            if (res.status!=204) res.set_header("Connection","close");
        });
        const char* bind=loopback?"127.0.0.1":"0.0.0.0";
        if (!server.bind_to_port(bind,port)) {
            server.stop();
            port=server.bind_to_any_port(bind);
            if (port<1024) throw std::runtime_error("Cannot bind remote control port");
        }
        url="http://"+(loopback?std::string("127.0.0.1"):lanAddress())+":"+std::to_string(port);
        worker=std::thread([this]{server.listen_after_bind();});
        server.wait_until_ready();
        std::cout<<"Fireplace remote "<<url<<std::endl;
    }
};

Remote::Remote(const std::string& assets,int port,float heat,bool loopback,Music* music,
               ScreenPower* screen,const std::filesystem::path& home,const Autostart* autostart,
               Library* library,Ytdlp* ytdlp,VideoLibrary* videos,VideoPlayer* video,
               SlotMachine* slot,Program program)
               : impl(new Impl(home)) {
    impl->library=library;
    impl->ytdlp=ytdlp;
    impl->videos=videos;
    impl->video=video;
    impl->slot=slot;
    impl->screen=screen;
    impl->autostart=autostart;
    impl->music=music;
    impl->build=fingerprint(program.path);
    impl->program=std::move(program);
    impl->display.heat=int(std::round(heat*100));
    if (port) impl->serve(assets,port,loopback);
}
Remote::~Remote()=default;
std::string Remote::address() const { return impl->url; }
bool Remote::restarting() const {
    std::lock_guard<std::mutex> guard(impl->lock);
    return impl->restartAt!=Clock::time_point{} && Clock::now()>=impl->restartAt;
}
DisplayState Remote::state() {
    std::lock_guard<std::mutex> guard(impl->lock);
    auto now=Clock::now();
    impl->expire(now);
    auto state=impl->display;
    state.flames=impl->messages.caption(Effect::Flames);
    state.embers=impl->messages.caption(Effect::Embers);
    state.smoke=impl->messages.caption(Effect::Smoke);
    if (state.pin.empty() && impl->code.size()==6)
        state.pin="yt-dlp "+impl->code.substr(0,3)+" "+impl->code.substr(3);
    return state;
}
void Remote::changeHeat(int delta) {
    std::lock_guard<std::mutex> guard(impl->lock);
    impl->display.heat=std::clamp(impl->display.heat+delta,50,140);
}
void Remote::togglePause() {
    std::lock_guard<std::mutex> guard(impl->lock);
    impl->display.paused=!impl->display.paused;
}
int Remote::addChemical(int kind,int scoops) {
    std::lock_guard<std::mutex> guard(impl->lock);
    impl->expire(Clock::now());
    return impl->addChemical(kind,scoops);
}
void Remote::clearChemicals() {
    std::lock_guard<std::mutex> guard(impl->lock);
    impl->display.chemistry.clear();
}
void Remote::toggleFullscreen() {
    std::lock_guard<std::mutex> guard(impl->lock);
    impl->display.fullscreen=!impl->display.fullscreen;
    impl->fullscreenPending=true;
}

bool Remote::syncWindow(bool fullscreen,bool audioAvailable,int quietMs,unsigned recoveries) {
    std::lock_guard<std::mutex> guard(impl->lock);
    impl->display.audioAvailable=audioAvailable;
    impl->crackleQuietMs=quietMs;
    impl->crackleRecoveries=recoveries;
    // Consume each request once. Read native changes (including unsuccessful
    // transitions) back from SDL instead of forcing the window every frame.
    if (!impl->fullscreenPending) impl->display.fullscreen=fullscreen;
    impl->fullscreenPending=false;
    return impl->display.fullscreen;
}
