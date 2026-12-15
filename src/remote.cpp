#include "remote.hpp"
#include "vendor/httplib.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <unistd.h>
#include <sys/random.h>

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

int number(const Request& req, const std::string& key, int low, int high) {
    auto v=req.get_param_value(key);
    int result;
    auto end=v.data()+v.size();
    auto parsed=std::from_chars(v.data(),end,result);
    if (parsed.ec!=std::errc{} || parsed.ptr!=end || result<low || result>high) return -1;
    return result;
}

// Count Unicode scalar values, rejecting malformed UTF-8 before it gets
// anywhere near the system text renderer.
int messageLength(const std::string& text) {
    int count=0;
    bool visible=false;
    for (size_t i=0; i<text.size();) {
        unsigned char lead=text[i++];
        if (++count>40 || lead<32 || lead>=245 || (lead>=128 && lead<194)) return 0;
        int extra=lead<128 ? 0 : lead<224 ? 1 : lead<240 ? 2 : 3;
        unsigned cp=extra ? lead & (63>>extra) : lead;
        for (int j=0; j<extra; ++j) {
            if (i==text.size() || (text[i]&192)!=128) return 0;
            cp=(cp<<6)|(text[i++]&63);
        }
        if ((extra==2 && cp<0x800) || (extra==3 && cp<0x10000) ||
            (cp>=0xd800 && cp<=0xdfff) || cp>0x10ffff || (cp>=127 && cp<160)
            || cp==0x2028 || cp==0x2029) return 0;
        if (cp>32 && cp!=160 && !(cp>=0x2000 && cp<=0x200f)) visible=true;
    }
    return visible ? count : 0;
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
    Clock::time_point pinUntil{}, blockedUntil{}, last=Clock::now();
    int failures=0, nextMessage=1, nextOwner=1;
    struct Session { Clock::time_point expires; int owner; };
    std::map<std::string,Session> sessions;
    std::string url;
    httplib::Server server;
    std::thread worker;

    ~Impl() {
        if (worker.joinable()) {
            server.stop();
            worker.join();
        }
    }

    void expire(Clock::time_point now) {
        if (now>=pinUntil) display.pin.clear();
        messages.advance(std::chrono::duration<double>(now-last).count());
        last=now;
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
                    blockedUntil=now+30s;
                    res.status=429;
                }
                return;
            }
            auto token=randomSecret(false);
            display.pin.clear();
            if (sessions.size()>=16) sessions.erase(std::min_element(sessions.begin(),sessions.end(),
                [](const auto& a,const auto& b){return a.second.expires<b.second.expires;}));
            sessions["Bearer "+token]={now+12h,nextOwner++};
            json(res,"{\"token\":\""+token+"\"}");
            return;
        }

        auto session=sessions.find(req.get_header_value("Authorization"));
        if (session==sessions.end()) { res.status=401; return; }
        int owner=session->second.owner;
        int id=number(req,"id",1,std::numeric_limits<int>::max());
        auto item=messages.find(id);
        if (req.path=="/api/logout") {
            sessions.erase(session);
        } else if (req.path=="/api/settings") {
            auto name=req.get_param_value("name");
            int v=number(req,"value",0,200);
            if (name=="heat" && v>=50 && v<=140) display.heat=v;
            else if (name=="speed" && v>=50 && v<=150) display.speed=v;
            else if (name=="brightness" && v>=30 && v<=125) display.brightness=v;
            else if (name=="sparks" && v>=0) display.sparks=v;
            else if (name=="crackle" && v>=0 && v<=100) display.crackle=v;
            else if (name=="volume" && v>=0 && v<=100) display.volume=v;
            else if (name=="fullscreen" && v>=0 && v<=1) {
                display.fullscreen=v;
                fullscreenPending=true;
            }
            else if (name=="paused" && v>=0 && v<=1) display.paused=v;
            else { res.status=400; return; }
        } else if (req.path=="/api/message") {
            auto text=req.get_param_value("text");
            auto effect=req.get_param_value("effect");
            // Keep older remotes that send seconds working across an upgrade.
            if (req.has_param("minutes")==req.has_param("seconds")) { res.status=400; return; }
            int seconds=req.has_param("minutes") ? 60*number(req,"minutes",1,240)
                                                 : number(req,"seconds",1,14400);
            int frequency=req.has_param("frequency") ? number(req,"frequency",1,100) : 100;
            int characters=messageLength(text);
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
            out<<"{\"heat\":"<<display.heat<<",\"speed\":"<<display.speed
               <<",\"brightness\":"<<display.brightness<<",\"sparks\":"<<display.sparks
               <<",\"volume\":"<<display.volume<<",\"crackle\":"<<display.crackle
               <<",\"audioAvailable\":"<<display.audioAvailable<<",\"fullscreen\":"<<display.fullscreen
               <<",\"paused\":"<<display.paused;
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
        server.set_payload_max_length(2048);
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
            auto host=req.get_header_value("Host");
            auto suffix=":"+std::to_string(req.local_port);
            auto origin=req.get_header_value("Origin");
            if (!localNetwork(req.remote_addr) ||
                (host!=req.local_addr+suffix && host!="localhost"+suffix) ||
                (!origin.empty() && origin!="http://"+host) ||
                (req.method=="POST" && (req.get_header_value("X-Fireplace")!="1" ||
                 req.target!=req.path || req.get_header_value("Content-Type").find("application/x-www-form-urlencoded")!=0))) {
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
        server.Post("/api/(pin|login|logout|settings|message|manage|clear)",handle);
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

Remote::Remote(const std::string& assets,int port,float heat,bool loopback) : impl(new Impl) {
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

bool Remote::syncWindow(bool fullscreen,bool audioAvailable) {
    std::lock_guard<std::mutex> guard(impl->lock);
    impl->display.audioAvailable=audioAvailable;
    // Consume each request once. Read native changes (including unsuccessful
    // transitions) back from SDL instead of forcing the window every frame.
    if (!impl->fullscreenPending) impl->display.fullscreen=fullscreen;
    impl->fullscreenPending=false;
    return impl->display.fullscreen;
}
