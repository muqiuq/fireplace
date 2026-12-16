#include "remote.hpp"
#include "autostart.hpp"
#include "music.hpp"
#include "pairings.hpp"
#include "screen.hpp"
#include "text.hpp"
#include "vendor/httplib.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/random.h>
#include <sys/stat.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>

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

// This credential grants one action, independently of browser sessions.
// Keep the URL stable through restarts. Publish a complete file atomically.
std::string buttonToken(const std::filesystem::path& home,bool create=false,bool rotate=false) {
    if (home.empty()) return {};
    auto file=home/"button.token";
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

int number(const Request& req, const std::string& key, int low, int high) {
    auto v=req.get_param_value(key);
    int result;
    auto end=v.data()+v.size();
    auto parsed=std::from_chars(v.data(),end,result);
    if (parsed.ec!=std::errc{} || parsed.ptr!=end || result<low || result>high) return -1;
    return result;
}

std::string pairingCookie(const Request& req) {
    const std::string prefix="fireplace_pairing=";
    std::istringstream cookies(req.get_header_value("Cookie"));
    std::string item;
    while (std::getline(cookies>>std::ws,item,';')) {
        if (item.compare(0,prefix.size(),prefix)==0) return item.substr(prefix.size());
    }
    return {};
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
} // namespace

struct Remote::Impl {
    std::mutex lock;
    DisplayState display;
    bool fullscreenPending=false;
    Messages messages;
    Music* music=nullptr;
    ScreenPower* screen=nullptr;
    const Autostart* autostart=nullptr;
    Clock::time_point pinUntil{}, blockedUntil{}, last=Clock::now();
    int failures=0, nextMessage=1, nextOwner=1;
    int crackleQuietMs=0;
    unsigned crackleRecoveries=0;
    struct Session { Clock::time_point expires; int owner; };
    std::map<std::string,Session> sessions;
    Pairings pairings;
    std::filesystem::path home;
    std::map<std::string,int> pairedOwners;
    std::string url;
    httplib::Server server;
    std::thread worker;

    explicit Impl(const std::filesystem::path& home) : pairings(home),home(home) {}

    ~Impl() {
        if (worker.joinable()) {
            server.stop();
            worker.join();
        }
    }

    void expire(Clock::time_point now) {
        if (now>=pinUntil) display.pin.clear();
        double dt=std::chrono::duration<double>(now-last).count();
        messages.advance(display.burn.advance(dt,display.heat,display.speed,display.paused));
        last=now;
    }

    // Call with lock held. Browser pairings survive app restarts. Existing
    // API clients can still use their short-lived Authorization header.
    struct Identity { int owner=0; std::string pairing; };
    Identity authenticate(const Request& req,Response& res,Clock::time_point now) {
        if (req.has_header("Authorization")) {
            auto it=sessions.find(req.get_header_value("Authorization"));
            if (it==sessions.end() || it->second.expires<=now) return {};
            return {it->second.owner,{}};
        }
        auto secret=pairingCookie(req);
        auto digest=pairings.identify(secret);
        if (digest.empty()) return {};
        auto [it,added]=pairedOwners.try_emplace(digest,nextOwner);
        if (added) ++nextOwner;
        if (req.path=="/api/messages" && req.get_header_value("X-Fireplace-Renew")=="1")
            setPairingCookie(res,secret);
        return {it->second,std::move(digest)};
    }

    void addLog(Response* res=nullptr) {
        bool added=display.burn.addWood();
        display.paused=false;
        if (res) json(*res,std::string("{\"effect\":\"")+(added ? "log" : "sawdust")+
                      "\",\"logs\":"+std::to_string(display.burn.count())+"}");
    }

    void press(const Request& req,Response& res) {
        if ((req.method!="GET" && req.method!="POST") || req.target!=req.path ||
            req.has_header("Purpose") || req.has_header("Sec-Purpose")) {
            res.status=403;
            return;
        }
        std::lock_guard<std::mutex> guard(lock);
        auto key=buttonToken(home);
        if (key.empty()) { res.status=403; return; }
        auto supplied=req.matches[1].str();
        unsigned mismatch=0;
        for (size_t i=0;i<key.size();++i) mismatch|=key[i]^supplied[i];
        if (mismatch) { res.status=403; return; }
        expire(Clock::now());
        addLog(&res);
    }

    void api(const Request& req,Response& res) {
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
            sessions["Bearer "+token]={now+12h,nextOwner++};
            json(res,"{\"token\":\""+token+"\"}");
            return;
        }

        auto [owner,pairing]=authenticate(req,res,now);
        if (!owner) { res.status=401; return; }
        int id=number(req,"id",1,std::numeric_limits<int>::max());
        auto item=messages.find(id);
        if (req.path=="/api/button") {
            auto action=req.get_param_value("action");
            if (action!="show" && action!="rotate") { res.status=400; return; }
            auto key=buttonToken(home,true,action=="rotate");
            if (key.empty()) { res.status=500; return; }
            auto base=req.local_addr=="127.0.0.1" ? url :
                "http://"+req.local_addr+":"+std::to_string(req.local_port);
            json(res,"{\"url\":\""+base+"/button/add-log/"+key+"\"}");
            return;
        } else if (req.path=="/api/add-log") {
            addLog(&res);
            return;
        } else if (req.path=="/api/logout") {
            if (pairing.empty()) sessions.erase(req.get_header_value("Authorization"));
            else {
                if (!pairings.revoke(pairing)) { res.status=500; return; }
                pairedOwners.erase(pairing);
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
            else if (name=="volume" && v>=0 && v<=100) display.volume=v;
            else if (name=="power" && v>=0 && v<=1) {
                if (v && !display.burn.fuel) { res.status=409; return; }
                display.burn.power=v;
                if (v) display.paused=false;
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
        } else if (req.path=="/api/music") {
            auto action=req.get_param_value("action");
            if (!music || (action=="play" && !display.audioAvailable)) { res.status=503; return; }
            if (!music->control(action,req.get_param_value("value"))) { res.status=400; return; }
        } else if (req.path=="/api/message") {
            auto text=req.get_param_value("text");
            auto effect=req.get_param_value("effect");
            // Keep older remotes that send seconds working across an upgrade.
            if (req.has_param("minutes")==req.has_param("seconds")) { res.status=400; return; }
            int seconds=req.has_param("minutes") ? 60*number(req,"minutes",1,240)
                                                 : number(req,"seconds",1,14400);
            int frequency=req.has_param("frequency") ? number(req,"frequency",1,100) : 100;
            int characters=visibleLength(text,40);
            if (seconds<=0 || frequency<=0 || !characters) { res.status=400; return; }
            Effect style;
            if (effect=="flames") style=Effect::Flames;
            else if (effect=="embers") style=Effect::Embers;
            else if (effect=="smoke") style=Effect::Smoke;
            else { res.status=400; return; }
            if (req.has_param("id")) {
                if (!item) { res.status=404; return; }
                if (item->owner!=owner) { res.status=403; return; }
            } else {
                if (messages.items.size()>=Messages::limit) { res.status=409; return; }
                id=nextMessage++;
            }
            messages.put({id,owner,std::move(text),style,characters,seconds,frequency});
        } else if (req.path=="/api/manage") {
            if (!item) { res.status=404; return; }
            auto action=req.get_param_value("action");
            if (action=="remove") messages.remove(id);
            else if (action=="pause" || action=="resume") messages.pause(*item,action=="pause");
            else { res.status=400; return; }
        } else if (req.path=="/api/clear") {
            messages.items.clear();
        } else if (req.path=="/api/state" || req.path=="/api/messages") {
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
            if (screen) out<<",\"screen\":"<<screen->status();
            if (autostart) {
                auto enabled=autostart->enabled();
                out<<",\"autostart\":"<<(!enabled ? "null" : *enabled ? "1" : "0");
            }
            if (music) out<<",\"music\":"<<music->status();
            if (req.path=="/api/state") {
                // Keep the original status response free of message text.
                auto last=messages.items.empty() ? nullptr : &messages.items.back();
                out<<",\"remaining\":"<<(last ? std::ceil(last->schedule.seconds-last->elapsed) : 0)
                   <<",\"frequency\":"<<(last ? last->schedule.frequency : 100)<<"}";
            } else {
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
                    if (m.owner==owner) out<<",\"text\":"<<std::quoted(m.text);
                    out<<'}';
                }
                out<<"]}";
            }
            json(res,out.str());
            return;
        } else { res.status=404; return; }
        res.status=204;
    }

    void serve(const std::string& assets, int port, bool loopback) {
        server.new_task_queue=[] {return new httplib::ThreadPool(3,12);};
        server.set_payload_max_length(Music::uploadLimit);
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
                req.get_header_value_u64("Content-Length")>(upload ? Music::uploadLimit : 2048)) {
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
                (req.method=="POST" && req.path.find("/button/add-log/")!=0 &&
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
        file("/preview.png",assets+(std::ifstream(assets+"preview.png")?"":"../docs/")+"preview.png","image/png");
        auto handle=[this](const Request& req,Response& res){api(req,res);};
        server.Get("/api/state",handle);
        server.Get("/api/messages",handle);
        server.Post("/api/(pin|login|logout|settings|message|manage|clear|music|screen|button|add-log)",handle);
        auto button=[this](const Request& req,Response& res){press(req,res);};
        server.Get("/button/add-log/([a-f0-9]{64})",button);
        server.Post("/button/add-log/([a-f0-9]{64})",button);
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
            res.status=music ? music->upload(name,req.get_header_value_u64("Content-Length"),
                [&](const Music::Sink& sink){return read(sink);}) : 503;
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
               ScreenPower* screen,const std::filesystem::path& home,const Autostart* autostart)
               : impl(new Impl(home)) {
    impl->screen=screen;
    impl->autostart=autostart;
    impl->music=music;
    impl->display.heat=int(std::round(heat*100));
    if (port) impl->serve(assets,port,loopback);
}
Remote::~Remote()=default;
std::string Remote::address() const { return impl->url; }
DisplayState Remote::state() {
    std::lock_guard<std::mutex> guard(impl->lock);
    auto now=Clock::now();
    impl->expire(now);
    auto state=impl->display;
    state.flames=impl->messages.caption(Effect::Flames);
    state.embers=impl->messages.caption(Effect::Embers);
    state.smoke=impl->messages.caption(Effect::Smoke);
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
