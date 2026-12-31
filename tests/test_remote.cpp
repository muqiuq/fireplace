#include "remote.hpp"
#include "autostart.hpp"
#include "library.hpp"
#include "music.hpp"
#include "screen.hpp"
#include "slot.hpp"
#include "cashier.hpp"
#include "digest.hpp"
#include "video.hpp"
#include "video_library.hpp"
#include "ytdlp.hpp"
#include <atomic>
#include <fstream>
#include "vendor/httplib.h"

#include <chrono>
#include <cmath>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <sys/stat.h>

namespace {
void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

template<typename Test>
void waitFor(Test test,const char* message) {
    for (int i=0;i<300;++i) {
        if (test()) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(false,message);
}

void checkPairings(const std::string& home) {
    auto login=[](Remote& remote,httplib::Client& client) {
        httplib::Headers headers={{"X-Fireplace","1"}};
        const char* type="application/x-www-form-urlencoded";
        check(client.Post("/api/pin",headers,"",type)->status==200,"request pairing");
        auto pin=remote.state().pin;
        auto result=client.Post("/api/login",headers,"remember=1&pin="+pin,type);
        check(result && result->status==204 && result->body.empty(),"cookie login");
        auto cookie=result->get_header_value("Set-Cookie");
        check(cookie.find("fireplace_pairing=")==0 && cookie.find("HttpOnly")!=std::string::npos &&
              cookie.find("SameSite=Strict")!=std::string::npos && cookie.find("Path=/api/")!=std::string::npos &&
              cookie.find("Max-Age=34560000")!=std::string::npos &&
              cookie.find("Secure")==std::string::npos,"persistent HTTP cookie");
        return cookie.substr(0,cookie.find(';'));
    };
    std::string first,second,button;
    auto getButton=[&](Remote& remote,httplib::Client& client,const std::string& action) {
        httplib::Headers h={{"Cookie",first},{"X-Fireplace","1"}};
        auto result=client.Post("/api/button",h,"action="+action,"application/x-www-form-urlencoded");
        std::string prefix="{\"url\":\""+remote.address();
        check(result && result->status==200 && result->body.find(prefix+"/button/add-log/")==0,
              "paired browser can configure the button");
        return result->body.substr(prefix.size(),result->body.size()-prefix.size()-2);
    };
    {
        Remote remote("assets/",18081,1,true,nullptr,nullptr,home);
        httplib::Client client(remote.address());
        first=login(remote,client);
        second=login(remote,client);
        check(first!=second,"distinct pairings");
        httplib::Headers paired={{"X-Fireplace","1"},{"Cookie",first}};
        check(client.Post("/api/button",paired,"action=show&control=screen-on",
                          "application/x-www-form-urlencoded")->status==503,"screen requires Pi");
        check(client.Post("/api/button",paired,"action=list","application/x-www-form-urlencoded")
              ->body.find(R"("screen-off":null)")!=std::string::npos,"screen unavailable in manager");
        auto exported=client.Post("/api/button",paired,"action=export","application/x-www-form-urlencoded");
        check(exported->body.find(R"("screen-on":null)")!=std::string::npos &&
              exported->body.find(R"("music-on":null)")!=std::string::npos &&
              exported->body.find(R"("add-log":"")")!=std::string::npos,"export distinguishes disabled and unavailable");
        check(client.Post("/api/button",{{"X-Fireplace","1"}},"action=show",
                          "application/x-www-form-urlencoded")->status==401,"protect button URL");
        button=getButton(remote,client,"show");
        check(button.size()==80 && button==getButton(remote,client,"show"),"stable button token");
        auto wrong=button;
        wrong.back()=wrong.back()=='a' ? 'b' : 'a';
        check(client.Get(wrong)->status==403 && client.Post(wrong)->status==403 &&
              client.Head(button)->status==403 && client.Get(button+"?preview")->status==403 &&
              client.Get(button,{{"Origin","http://example.org"}})->status==403 &&
              remote.state().burn.count()==4,"reject invalid and preview requests");
        auto log=client.Post(button);
        check(log && log->status==200 && log->body==R"({"effect":"log","logs":5})","hardware POST");
        check(client.Get(button)->body==R"({"effect":"sawdust","logs":5})","hardware GET at capacity");
        check(client.Get("/api/state",{{"Authorization","Bearer "+button.substr(16)}})->status==401,
              "button cannot access other controls");
        struct stat info{};
        check(stat((home+"/button.token").c_str(),&info)==0 && (info.st_mode&0777)==0600,"private button token");
        check(stat((home+"/pairings").c_str(),&info)==0 && (info.st_mode&0777)==0700,"private pairing directory");
        for (auto& entry:std::filesystem::directory_iterator(home+"/pairings")) {
            auto key=entry.path().filename().string();
            check(key.size()==64 && first.find(key)==std::string::npos && second.find(key)==std::string::npos &&
                  entry.file_size()==0,"no plaintext secrets stored");
        }
    }
    httplib::Headers browser={{"Cookie","other=1; "+first+"; last=1"},{"X-Fireplace","1"}};
    httplib::Headers other={{"Cookie",second}};
    {
        Remote remote("assets/",18081,1,true,nullptr,nullptr,home);
        httplib::Client client(remote.address());
        check(client.Get("/api/state",browser)->status==200 && remote.state().pin.empty(),"restore without PIN");
        check(client.Get("/api/messages",browser)->body.find("\"autostart\"")==std::string::npos &&
              client.Post("/api/settings",browser,"name=autostart&value=1",
                          "application/x-www-form-urlencoded")->status==403,"no startup control outside Pi");
        check(client.Get(button)->status==200 && button==getButton(remote,client,"show"),"button after restart");
        check(client.Get("/api/messages",browser)->body.find(button.substr(16))==std::string::npos,
              "no button token in polling data");
        auto next=getButton(remote,client,"rotate");
        check(button!=next && client.Get(button)->status==403 && client.Post(next)->status==200,"rotate token");
        check(client.Get("/api/state",httplib::Headers{{"Cookie",first+"0"}})->status==401,"invalid cookie");
        const char* type="application/x-www-form-urlencoded";
        check(client.Post("/api/message",browser,"text=Private&effect=embers&minutes=1",type)->status==204,
              "cookie control");
        auto renewal=browser;
        renewal.emplace("X-Fireplace-Renew","1");
        auto list=client.Get("/api/messages",renewal);
        check(list->body.find("Private")!=std::string::npos && list->get_header_value("Set-Cookie").find(first)==0,
              "same browser sees its note and renews its cookie");
        check(client.Get("/api/messages",other)->body.find("Private")==std::string::npos,"separate browser privacy");
        auto logout=client.Post("/api/logout",browser,"",type);
        check(logout->status==204 && logout->get_header_value("Set-Cookie").find("Max-Age=0")!=std::string::npos,
              "clear cookie");
        check(client.Get("/api/state",browser)->status==401 &&
              client.Post("/api/upload",browser,"test","audio/mpeg")->status==401,"reject revoked cookie");
    }
    {
        Remote remote("assets/",18081,1,true,nullptr,nullptr,home);
        httplib::Client client(remote.address());
        check(client.Get("/api/state",browser)->status==401 && client.Get("/api/state",other)->status==200,
              "logout persists and leaves other pairings active");
    }
}

void checkCashier(const std::string& home) {
    // RFC 4231, test case 2
    check(hmacSha256("Jefe","what do ya want for nothing?")=="5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843","HMAC");
    // Calculated with Python: int(hmac.new(key,b"00011800428",sha256).hexdigest()[:12],16)%10**9
    check(Cashier::code(1180,428,std::string(16,'k'))=="0001-1800-4285-8608-2694","a code");
    check(Cashier::code(1000000,9999,std::string(16,'k')).rfind("1000-0009-999",0)==0 &&
          Cashier::code(1180,428,std::string(16,'l'))!=Cashier::code(1180,428,std::string(16,'k')),"amount, number and key");
    for (auto yes:{"OK"," ok\r\n","\"OK\"",R"({"status":"OK"})",R"({ "id": 5, "list":[{"status":"no"}], "status" : "ok", "more":{"a":null} })",R"({"text":"a \"status\": b","status":"OK"})"})
        check(Cashier::agrees(yes),yes);
    for (auto no:{"","NO","OKAY","not OK","<html>OK</html>",R"({"status":"ERROR"})",R"({"status":"ERROR","message":"OK"})",R"({"status":200})",R"({"a":{"status":"OK"}})",
                  R"({"text":"status","b":"OK"})",R"(["status","OK"])",R"({"status":"OK")",R"({"status":["OK"]})",R"({"status":"OK"} x)",R"({"a":"status":"OK"}})"})
        check(!Cashier::agrees(no),no);
    for (auto bad:{"","ftp://a","http://","https:///x","http://a b","http://a\"b","http://a\nb","javascript:alert(1)","http://a#b"}) check(!Cashier::validUrl(bad),bad);
    check(Cashier::validUrl("http://192.168.1.4:8080/cash?token=a%20b") && Cashier::date().size()==25,"URL and date");
    Cashier desk(home);
    check(!desk.ready() && desk.save({"http://a/","short",true})==422 && desk.save({"http://a/","",true})==422 && desk.save({"a",std::string(16,'k'),true})==400 && !desk.ready(),"nothing saved");
    check(desk.save({"http://a/",std::string(16,'k'),true})==204 && desk.save({"http://b/","",false})==204 && Cashier(home).settings().key==std::string(16,'k') &&
          Cashier(home).settings().url=="http://b/" && !Cashier(home).settings().post,"the key stays");
    struct stat info{};
    check(stat((home+"/cashier").c_str(),&info)==0 && (info.st_mode&0777)==0600 && desk.forget() && desk.forget() && !desk.ready(),"private file");
}

// Credits leave as a code, against a real server and a real curl.
template<typename Call,typename Status>
void checkCash(Remote& remote,const httplib::Headers& host,const httplib::Headers& guest,Call call,Status status) {
    const std::string key="preshared-key-0123456789";
    struct Seen { std::string method,code,amount,date,rest; };
    std::vector<Seen> seen;
    std::mutex mutex;
    std::string answer="OK";
    int code=200;
    std::atomic<int> delay{0};
    httplib::Server other;
    auto handle=[&](const httplib::Request& req,httplib::Response& res) {
        std::this_thread::sleep_for(std::chrono::milliseconds(int(delay)));
        std::lock_guard<std::mutex> guard(mutex);
        seen.push_back({req.method,req.get_param_value("code"),req.get_param_value("amount"),req.get_param_value("date"),req.get_param_value("token")});
        res.status=code;
        if (code==302) res.set_header("Location","/elsewhere");
        res.set_content(answer,"text/plain");
    };
    other.Get("/cash",handle);
    other.Post("/cash",handle);
    int port=other.bind_to_any_port("127.0.0.1");
    std::thread worker([&]{ other.listen_after_bind(); });
    struct Stop { httplib::Server& s; std::thread& t; ~Stop() { s.stop(); t.join(); } } stop{other,worker};
    other.wait_until_ready();
    auto url="http://127.0.0.1:"+std::to_string(port)+"/cash";
    auto has=[&](const httplib::Headers& who,const char* path,const std::string& text) { return status(who,path)->body.find(text)!=std::string::npos; };
    auto offers=[&](const httplib::Headers& who,const char* text) { return httplib::Client(remote.address()).Get("/api/messages",who)->body.find(text)!=std::string::npos; };
    call(host,"slot","action=reset");
    call(guest,"slot","action=payin");
    call(host,"slot","action=reset");
    call(host,"slot","action=credit&amount=1100");
    check(call(guest,"slot","action=payout")->status==204 && call(guest,"slot","action=cash")->status==412 && offers(guest,"\"cashier\":0"),"no cashier yet");
    check(status(guest,"/api/cashier")->status==403 && call(guest,"cashier","action=save&method=POST&url="+url+"&key="+key)->status==403 &&
          call(guest,"cashier","action=off")->status==403 && call(host,"cashier","action=save&method=PUT&url="+url+"&key="+key)->status==400 &&
          call(host,"cashier","action=save&method=POST&url="+url)->status==422 && call(host,"cashier","action=save&method=POST&url="+url+"&key="+key)->status==204,"an admin sets the URL");
    check(has(host,"/api/cashier",url) && has(host,"/api/cashier","\"key\":1") && !has(host,"/api/cashier",key) && offers(guest,"\"cashier\":1"),"the key stays here");
    // Paid
    auto paid=call(guest,"slot","action=cash");
    check(paid->status==200,("cash out: "+std::to_string(paid->status)).c_str());
    auto text=paid->body.substr(9,24);
    check(paid->status==200 && seen.size()==1 && seen[0].method=="POST" && seen[0].code==text && seen[0].amount=="1100" && seen[0].date.size()==25 && seen[0].date[10]=='T' &&
          paid->body.find(seen[0].date)!=std::string::npos,"the other side hears about it");
    int serial=std::stoi(text.substr(8,1)+text.substr(10,3));
    check(text.size()==24 && text==Cashier::code(1100,serial,key),"signed with the key");
    check(has(guest,"/api/vouchers",text) && !has(host,"/api/vouchers",text) && status(httplib::Headers{},"/api/vouchers")->status==401 &&
          has(guest,"/api/slot",R"("credit":0,"seated":0,"waiting":0,)") && call(guest,"slot","action=cash")->status==402,"only this browser sees its code");
    // Refused: the credits come back, and nobody sees the code.
    auto fill=[&] { call(host,"slot","action=credit&amount=500"); call(guest,"slot","action=payout"); };
    fill();
    for (auto [status,body]:{std::pair{200,"no"},{200,R"({"status":"ERROR"})"},{201,"OK"},{302,"OK"},{403,"OK"}}) {
        code=status; answer=body;
        check(call(guest,"slot","action=cash")->status==422 && has(guest,"/api/slot",R"("credit":500,"seated":0,"waiting":0,)"),"refused");
    }
    check(seen.size()==6 && !has(guest,"/api/vouchers",seen.back().code) && seen[1].code!=seen[2].code,"a new code each time");
    // GET, with a parameter of its own
    code=200; answer=R"({"status":"OK","id":7})";
    check(call(host,"cashier","action=save&method=GET&url="+url+"%3Ftoken%3Dx")->status==204 && call(guest,"slot","action=cash")->status==200 &&
          seen.back().method=="GET" && seen.back().rest=="x" && seen.back().amount=="500" && seen.back().date.size()==25 && seen.back().date[19]!=' ',"GET");
    // The server fails: nobody knows whether it has the code, so it stays the same one.
    fill();
    code=500;
    check(call(guest,"slot","action=cash")->status==504 && has(guest,"/api/slot",R"("credit":0,"seated":0,"waiting":500,)") && has(guest,"/api/vouchers","\"code\":null"),"no answer");
    auto lost=seen.back();
    code=400;
    check(call(guest,"slot","action=cash")->status==504 && has(guest,"/api/slot",R"("waiting":500,)"),"only an OK or an admin ends it");
    code=200; answer="OK";
    delay=300;
    int busy=0;
    std::thread second([&]{ std::this_thread::sleep_for(std::chrono::milliseconds(100)); busy=call(guest,"slot","action=cash")->status; });
    int first=call(guest,"slot","action=cash")->status;
    second.join();
    delay=0;
    check(first==200 && busy==429 && seen.back().code==lost.code && seen.back().date==lost.date && has(guest,"/api/slot",R"("credit":0,"seated":0,"waiting":0,)"),"the same code again");
    // An admin gives it back.
    fill();
    code=503;
    auto text2=status(guest,"/api/slot")->body;
    auto at=text2.find("\"me\":{\"id\":")+11;
    auto account="&account="+text2.substr(at,text2.find(',',at)-at);
    check(call(guest,"slot","action=cash")->status==504 && has(host,"/api/accounts","\"waiting\":500}") && call(host,"slot","action=remove"+account)->status==409 &&
          call(guest,"slot","action=refund"+account)->status==403 && call(host,"slot","action=refund"+account)->status==204 &&
          call(host,"slot","action=refund"+account)->status==404 && has(guest,"/api/slot",R"("credit":500,"seated":0,"waiting":0,)"),"give it back");
    // Nobody is there: the code was never sent.
    check(call(host,"cashier","action=save&method=GET&url=http://127.0.0.1:1/")->status==204 && call(guest,"slot","action=cash")->status==502 &&
          has(guest,"/api/slot",R"("credit":500,"seated":0,"waiting":0,)"),"unreachable");
    check(call(host,"cashier","action=off")->status==204 && call(guest,"slot","action=cash")->status==412,"turn off");
}

// The PIN of the admins, with two paired browsers
void checkAdmins(const std::string& home) {
    const char* type="application/x-www-form-urlencoded";
    SlotMachine slot({});
    auto start=[&](std::unique_ptr<Remote>& remote) {
        remote.reset();
        remote=std::make_unique<Remote>("assets/",18082,1.f,true,nullptr,nullptr,home,nullptr,nullptr,nullptr,nullptr,nullptr,&slot);
    };
    std::unique_ptr<Remote> remote;
    start(remote);
    auto call=[&](const httplib::Headers& who,const std::string& path,const std::string& form) {
        httplib::Client client(remote->address());
        return client.Post("/api/"+path,who,form,type);
    };
    auto pair=[&] {
        httplib::Headers headers={{"X-Fireplace","1"}};
        call(headers,"pin","");
        auto cookie=call(headers,"login","remember=1&pin="+remote->state().pin)->get_header_value("Set-Cookie");
        headers.emplace("Cookie",cookie.substr(0,cookie.find(';')));
        return headers;
    };
    auto sees=[&](const httplib::Headers& who,const char* text) {
        httplib::Client client(remote->address());
        return client.Get("/api/messages",who)->body.find(text)!=std::string::npos;
    };
    auto host=pair(), guest=pair();
    constexpr const char* off=R"("admin":{"active":0,"me":0})", *in=R"("admin":{"active":1,"me":1})", *out=R"("admin":{"active":1,"me":0})";
    check(call({{"X-Fireplace","1"}},"admin","action=activate&pin=1234")->status==401 && sees(host,off),"only paired browsers");
    check(call(guest,"admin","action=login&pin=1234")->status==409 && call(guest,"slot","action=credit&amount=100")->status==204 &&
          call(guest,"button","action=list")->status==200,"no restrictions without a PIN");
    check(call(host,"slot","action=trigger&event=race")->status==403 && !slot.active(),"no debug mode without a PIN");
    for (auto pin:{"","123","12345","12a4","-123"})
        check(call(host,"admin",std::string("action=activate&pin=")+pin)->status==400 && sees(host,off),"four digits");
    check(call(host,"admin","action=activate&pin=0427")->status==204 && sees(host,in) && sees(guest,out),"turn on");
    struct stat info{};
    std::ifstream saved(home+"/admin");
    std::string text((std::istreambuf_iterator<char>(saved)),{});
    check(stat((home+"/admin").c_str(),&info)==0 && (info.st_mode&0777)==0600 && text.size()==129 && text.find("0427 ")==std::string::npos,
          "private admin file");
    auto url=call(host,"button","action=show&control=slot-credit")->body;
    url=url.substr(url.find("/button/"),url.rfind('"')-url.find("/button/"));
    auto refused=[&](const httplib::Headers& who) {
        return call(who,"slot","action=credit&amount=100")->status==403 && call(who,"slot","action=reset")->status==403 && call(who,"slot","action=trigger&event=race")->status==403 &&
               call(who,"button","action=list")->status==403 && call(who,"button","action=show&control=status")->status==403 &&
               call(who,"button","action=export&create=1")->status==403 && call(who,"admin","action=activate&pin=1111")->status==403 &&
               call(who,"admin","action=deactivate")->status==403;
    };
    check(refused(guest) && call(guest,"slot","action=open")->status==204 && call(guest,"slot","action=close")->status==204,"a guest can only play");
    check(call(host,"slot","action=credit&amount=100")->status==204 && call(host,"button","action=list")->status==200,"an admin may");
    check(call(host,"slot","action=trigger&event=race")->status==204 && slot.status().find(R"("phase":"ready")")!=std::string::npos &&
          call(host,"slot","action=trigger&event=dance")->status==400 && call(host,"slot","action=trigger")->status==400 &&
          call(host,"slot","action=trigger&event=stop")->status==204 && slot.status().find(R"("phase":"idle")")!=std::string::npos,"debug mode");
    slot.close();
    {
        httplib::Client client(remote->address());
        check(url.size()>10 && client.Get(url)->status==204 && slot.status().find("\"credit\":1230,")!=std::string::npos,"the URL needs no PIN");
    }
    // Everybody has an account. One plays at the slot machine at a time, and several at the table.
    auto status=[&](const httplib::Headers& who,const char* path="/api/slot") {
        httplib::Client client(remote->address());
        return client.Get(path,who);
    };
    auto has=[&](const httplib::Headers& who,const char* text){ return status(who)->body.find(text)!=std::string::npos; };
    check(call(guest,"slot","action=personal&on=1")->status==403 && call(host,"slot","action=personal&on=2")->status==400 &&
          call(host,"slot","action=personal&on=1")->status==204 && has(host,R"("credit":1230,"seated":0,)") && has(guest,R"("credit":0,"seated":0,)") &&
          has(guest,R"("personal":1,"player":null)"),"personal accounts");
    check(status(guest,"/api/accounts")->status==403 && status(host,"/api/accounts")->status==200 &&
          status(host,"/api/accounts")->body.find(R"("credit":1230,)")!=std::string::npos,"the overview is for admins");
    auto number=[&](const httplib::Headers& who) {
        auto text=status(who)->body;
        return text.substr(text.find("\"me\":{\"id\":")+11,text.find(",\"name\"")-text.find("\"me\":{\"id\":")-11);
    };
    auto account="&account="+number(guest);
    check(call(guest,"slot","action=credit&amount=500"+account)->status==403 && call(host,"slot","action=credit&amount=500"+account)->status==204 &&
          has(guest,R"("credit":500,"seated":0,)") && call(host,"slot","action=credit&amount=500&account=999")->status==404 &&
          call(host,"slot","action=credit&amount=500&account=x")->status==400,"an admin fills an account");
    check(call(guest,"slot","action=open")->status==204 && has(guest,R"("seated":1,)") && has(guest,R"("credit":500,)") &&
          call(host,"slot","action=open&machine=roulette")->status==423 && call(host,"slot","action=spin&fruits=lemon&stake=1")->status==423 &&
          call(host,"slot","action=select&fruits=lemon&stake=1")->status==423,"one at a time");
    {
        httplib::Client client(remote->address());
        check(client.Get(url)->status==204 && has(guest,R"("credit":1500,"seated":1,)"),"the URL fills the account of the player");
    }
    check(call(guest,"slot","action=leave")->status==204 && has(guest,R"("credit":1500,"seated":0,)") &&
          call(host,"slot","action=open&machine=roulette")->status==204 && call(guest,"slot","action=close")->status==423 &&
          call(guest,"slot","action=leave")->status==409 && call(host,"slot","action=leave")->status==204,"the next one plays");
    check(call(guest,"slot","action=open")->status==204 && call(host,"slot","action=leave")->status==204 && has(guest,R"("player":null)"),"an admin frees the seat");
    {
        // Signing out frees the seat, and the money stays.
        auto visitor=pair();
        auto theirs="&account="+number(visitor);
        check(call(host,"slot","action=credit&amount=300"+theirs)->status==204 && call(visitor,"slot","action=open")->status==204 && slot.status().find("\"player\":null")==std::string::npos &&
              call(host,"slot","action=remove"+theirs)->status==409 && call(visitor,"logout","")->status==204 && slot.status().find("\"player\":null")!=std::string::npos &&
              status(host,"/api/accounts")->body.find(R"("credit":300,)")!=std::string::npos,"signing out leaves the seat");
        check(call(guest,"slot","action=remove"+theirs)->status==403 && call(host,"slot","action=remove"+theirs)->status==204 &&
              status(host,"/api/accounts")->body.find(R"("credit":300,)")==std::string::npos,"remove an account");
    }
    {
        // Both play roulette, and each sees their own chips.
        check(call(guest,"slot","action=open&machine=roulette")->status==204 && call(host,"slot","action=open&machine=roulette")->status==204 &&
              call(guest,"slot","action=bet&spot=17&amount=200")->status==204 && call(host,"slot","action=bet&spot=red&amount=300")->status==204 &&
              has(guest,R"("bets":{"17":200},"total":200)") && has(host,R"("bets":{"red":300},"total":300)") && slot.view()->total==500,"one table");
        check(call(guest,"slot","action=roll")->status==204 && has(guest,R"("phase":"idle")") && call(guest,"slot","action=open&machine=slot")->status==423 &&
              call(host,"slot","action=roll")->status==204 && has(guest,R"("phase":"roll")") && has(guest,R"("credit":1300,"seated":1,)"),"one ball");
        slot.close();
        call(host,"slot","action=reset"+account);
        call(host,"slot","action=credit&amount=1500"+account);
    }
    {
        // Two browsers become one player. A third one is an admin, too.
        auto tablet=pair(), laptop=pair();
        auto offer=call(guest,"slot","action=offer")->body;
        auto code=offer.substr(9,8);
        check(offer.find("\"url\":\""+remote->address()+"/#"+code+"\"")!=std::string::npos && offer.find("\"seconds\":180")!=std::string::npos,"an address for the QR code");
        check(call(tablet,"slot","action=inspect&code="+code)->status==200 && call(guest,"slot","action=inspect&code="+code)->status==409 &&
              call({{"X-Fireplace","1"}},"slot","action=link&code="+code)->status==401 && call(tablet,"slot","action=link&code=1")->status==404 &&
              call(tablet,"slot","action=link&code="+code)->status==204 && has(tablet,R"("credit":1500,)") && has(tablet,R"("devices":2})"),"link");
        check(call(tablet,"logout","")->status==204 && has(guest,R"("devices":1})") && has(guest,R"("credit":1500,)"),"signing out leaves the money");
        auto money=[&](const httplib::Headers& who) { auto text=status(who)->body; return text.substr(text.find("\"credit\":",text.find("\"me\":")),18); };
        check(call(laptop,"slot","action=separate&on=1")->status==403 && call(laptop,"slot","action=absorb")->status==403 &&
              call(host,"slot","action=credit&amount=400&account="+number(laptop))->status==204 && call(laptop,"admin","action=login&pin=0427")->status==204 &&
              number(laptop)==number(host) && money(laptop)==money(host) && has(laptop,R"("credit":400}})"),"admins share an account");
        check(call(laptop,"slot","action=separate&on=1")->status==204 && has(laptop,R"("credit":400,"seated")") && call(laptop,"slot","action=separate&on=2")->status==400 &&
              call(laptop,"slot","action=separate&on=0")->status==204 && call(laptop,"slot","action=absorb")->status==204 && money(laptop)==money(host) &&
              call(laptop,"slot","action=absorb")->status==404,"by default");
        check(call(laptop,"admin","action=logout")->status==204 && has(laptop,R"("credit":0,"seated")") && call(laptop,"logout","")->status==204,"a former admin has an empty account");
    }
    start(remote);
    check(has(guest,R"("credit":1500,"seated":0,)"),"accounts belong to the paired browser");
    check(call(host,"slot","action=personal&on=0")->status==204 && call(host,"slot","action=payin")->status==204 && has(guest,R"("personal":0)"),"one machine for all");
    slot.close();
    checkCash(*remote,host,guest,call,status);
    check(sees(host,in) && refused(guest),"admins stay logged in after a restart");
    check(call(host,"admin","action=logout")->status==204 && refused(host) && sees(host,out),"log out");
    for (int i=0; i<4; ++i) check(call(guest,"admin","action=login&pin=0000")->status==403,"wrong PIN");
    check(call(guest,"admin","action=login&pin=0427")->status==204 && sees(guest,in) && sees(host,out),"log in");
    check(call(host,"admin","action=login&pin=0427")->status==204 && call(guest,"admin","action=activate&pin=9999")->status==204 &&
          sees(guest,in) && refused(host),"a new PIN ends other logins");
    for (int i=0; i<5; ++i) check(call(host,"admin","action=login&pin=0427")->status==(i<4 ? 403 : 429),"limited guesses");
    check(call(host,"admin","action=login&pin=9999")->status==429 && refused(host),"wait after five wrong PINs");
    check(call(guest,"logout","")->status==204 && call(guest,"slot","action=credit&amount=100")->status==401,"signing out ends the admin login");
    std::ofstream(home+"/admin")<<"damaged";
    check(refused(host) && sees(host,out),"a damaged file keeps protecting");
    std::filesystem::remove(home+"/admin");
    check(sees(host,off) && call(host,"slot","action=credit&amount=100")->status==204,"deleting the file helps if the PIN is lost");
    check(call(host,"admin","action=activate&pin=1234")->status==204 && call(host,"cashier","action=save&method=GET&url=http://127.0.0.1:9/&key=0123456789abcdef")->status==204 &&
          Cashier(home).ready() && call(host,"admin","action=deactivate")->status==204 && !Cashier(home).ready() && call(host,"slot","action=cash")->status==412 &&
          call(host,"cashier","action=save&method=GET&url=http://127.0.0.1:9/&key=0123456789abcdef")->status==403,"no codes without an admin");
    check(call(host,"admin","action=activate&pin=1234")->status==204 && call(host,"admin","action=deactivate")->status==204 &&
          sees(host,off) && call(host,"admin","action=dance")->status==400 && call(host,"slot","action=trigger&event=race")->status==403,"turn off");
}

template<typename Get,typename Post,typename List>
void checkMedia(Remote& remote,Ytdlp& ytdlp,const std::string& tone,Get get,Post post,List list) {
    auto data=get("library");
    auto at=data->body.find(R"(,"file":"A.mp3")");
    check(data->status==200 && at!=std::string::npos,"library listing");
    auto start=data->body.rfind("\"id\":",at)+5;
    auto track=data->body.substr(start,at-start);
    auto file=get("download?id="+track);
    check(file && file->status==200 && file->body==tone+tone && file->get_header_value("Content-Type")=="audio/mpeg" &&
          file->get_header_value("Content-Disposition")=="attachment; filename=\"A.mp3\"; filename*=UTF-8''A.mp3",
          "download MP3");
    check(get("download?id=999")->status==404 && get("download?id=..%2FA.mp3")->status==404,"download by ID only");
    check(post("library","action=edit&id="+track+"&title=Caf%C3%A9&artist=The+Band")->status==204,"edit details");
    check(get("download?id="+track)->get_header_value("Content-Disposition")==
          // The httplib client percent-decodes header values. Browsers receive "The%20Band%20-%20Caf%C3%A9.mp3".
          "attachment; filename=\"The Band - Caf_.mp3\"; filename*=UTF-8''The Band - Caf\xc3\xa9.mp3",
          "download name from details");
    check(post("library","action=edit&id="+track+"&title=+")->status==400 &&
          post("library","action=edit&id=999&title=x")->status==404,"edit validation");
    auto created=post("playlist","action=create&name=Evening");
    check(created->status==200 && created->body.rfind("{\"id\":",0)==0,"create playlist");
    auto playlist=created->body.substr(6,created->body.size()-7);
    check(post("playlist","action=create&name=+")->status==400,"playlist name required");
    check(post("playlist","action=add&id="+playlist+"&tracks="+track+","+track)->status==204,"add entries");
    check(post("playlist","action=add&id="+playlist+"&tracks=x")->status==400 &&
          post("playlist","action=add&id="+playlist+"&tracks=999")->status==400 &&
          post("playlist","action=add&id=999&tracks="+track)->status==404,"reject invalid entries");
    check(post("playlist","action=move&id="+playlist+"&from=1&to=0")->status==204 &&
          post("playlist","action=move&id="+playlist+"&from=2&to=0")->status==400 &&
          post("playlist","action=remove&id="+playlist+"&index=1")->status==204,"reorder and remove");
    check(post("playlist","action=rename&id="+playlist+"&name=Late")->status==204 &&
          get("library")->body.find(R"("name":"Late","tracks":[)"+track+"]")!=std::string::npos,"rename playlist");
    check(post("music","action=source&value="+playlist)->status==204 &&
          list()->body.find("\"source\":\""+playlist+"\"")!=std::string::npos,"play from playlist");
    check(post("music","action=shuffle&value=1")->status==204 && post("music","action=shuffle&value=2")->status==400 &&
          post("music","action=source&value=999")->status==400 &&
          post("music","action=seek&value=1.5")->status==400 && post("music","action=seek&value=0")->status==204,
          "playback options");
    check(post("playlist","action=delete&id="+playlist)->status==204 &&
          list()->body.find(R"("source":"library")")!=std::string::npos,"deleted playlist falls back to the library");
    check(post("library","action=rescan")->status==204,"rescan");
    check(post("admin","action=activate&pin=1234")->status==204 && list()->body.find(R"("me":1})")!=std::string::npos &&
          post("admin","action=logout")->status==204 && post("library","action=delete&ids=998")->status==403 &&
          post("library","action=rescan")->status==204 && post("admin","action=login&pin=1234")->status==204 &&
          post("library","action=delete&ids=998")->status==404 && post("admin","action=deactivate")->status==204,"only admins delete music");
    check(post("library","action=delete&ids=1,x")->status==400 && post("library","action=delete&ids=998,999")->status==404,
          "bulk delete validation");
    check(list()->body.find(R"("tracks":[)")==std::string::npos && list()->body.find(R"("next":[)")!=std::string::npos,
          "the poll sends a preview instead of every filename");

    auto status=get("ytdlp");
    check(status->status==200 && status->body.find(R"("release":null)")!=std::string::npos &&
          status->body.find(R"("code":0,)")==1,"yt-dlp status");
    check(list()->body.find(R"("ytdlp":{"revision":)")!=std::string::npos,"poll includes the yt-dlp revision");
    check(post("ytdlp","action=queue&url=https%3A%2F%2Fexample.com%2Fa")->status==412,"queue needs yt-dlp");
    check(post("ytdlp","action=install")->status==412,"install needs a source");
    check(post("ytdlp","action=source&url=https%3A%2F%2Fgithub.com%2Fo%2Fr&code=000000")->status==410,"source needs a code");
    check(post("ytdlp","action=source&url=https%3A%2F%2Fexample.com%2Fo%2Fr&code=1")->status==400,"GitHub repositories only");
    auto shown=post("ytdlp","action=code");
    auto pin=remote.state().pin;
    check(shown->status==200 && pin.rfind("yt-dlp ",0)==0 && pin.size()==14,"code on the fire");
    auto code=pin.substr(7,3)+pin.substr(11,3);
    check(shown->body.find(code)==std::string::npos && get("ytdlp")->body.find(code)==std::string::npos,"code exposure");
    check(post("pin")->status==200 && remote.state().pin.size()==6 && post("login","pin="+code)->status==401,
          "the code never pairs");
    check(post("ytdlp","action=source&url=https%3A%2F%2Fgithub.com%2Fo%2Fr&code=abcdef")->status==403,"wrong code");
    check(post("ytdlp","action=source&url=https%3A%2F%2Fgithub.com%2Fo%2Fr&code="+code)->status==202,"confirm source");
    check(post("ytdlp","action=source&url=https%3A%2F%2Fgithub.com%2Fo%2Fr&code="+code)->status==410,"single use");
    ytdlp.wait();
    status=get("ytdlp");
    check(status->body.find(R"("source":"https://github.com/o/r")")!=std::string::npos &&
          status->body.find(R"("error":null)")==std::string::npos && status->body.find(R"("hasLog":true)")!=std::string::npos,
          "failed install is reported");
    auto output=get("ytdlp/log?id=0");
    check(output->status==200 && output->get_header_value("Content-Type")=="text/plain; charset=utf-8" &&
          output->body.find("Cannot start ")!=std::string::npos && output->body.find("missing-curl")!=std::string::npos && output->body.find("exit status 127")!=std::string::npos,"install output");
    check(get("ytdlp/log?id=7")->status==404 && post("ytdlp","action=retry&id=7")->status==404 &&
          post("ytdlp","action=bogus")->status==400,"job validation");
    check(post("ytdlp","action=uninstall")->status==204 && get("ytdlp")->body.find(R"("source":null)")!=std::string::npos,
          "remove yt-dlp");
    for (int i=0;i<4;++i) post("ytdlp","action=code"), post("ytdlp","action=source&url=https%3A%2F%2Fgithub.com%2Fo%2Fr&code=x");
    check(post("ytdlp","action=source&url=https%3A%2F%2Fgithub.com%2Fo%2Fr&code=x")->status==429 &&
          post("ytdlp","action=code")->status==429,"code cooldown");
}

// The controller mode over HTTP. The test plays the game master, and nothing leaves this computer.
void checkController(const std::string& home) {
    using namespace std::chrono_literals;
    using Clock=std::chrono::steady_clock;
    const char* type="application/x-www-form-urlencoded";
    std::filesystem::create_directories(home+"/videos");
    std::atomic<int> skipped{0};                            // Seconds
    SlotMachine slot(home+"/slot.tsv",{[](int) { return 0; },[&]{ return Clock::now()+std::chrono::seconds(skipped); },{},{}});
    VideoLibrary videos(home+"/videos",home+"/media");
    VideoPlayer video(videos);
    Remote remote("assets/",18082,1.f,true,nullptr,nullptr,home,nullptr,nullptr,nullptr,&videos,&video,&slot,Program{"/nonexistent/fireplace","1.2.3"});
    auto call=[&](const httplib::Headers& who,const std::string& path,const std::string& form) {
        httplib::Client client(remote.address());
        return client.Post("/api/"+path,who,form,type)->status;
    };
    auto get=[&](const httplib::Headers& who,const std::string& path) {
        httplib::Client client(remote.address());
        return client.Get(path,who);
    };
    auto pair=[&] {
        httplib::Headers headers={{"X-Fireplace","1"}};
        call(headers,"pin","");
        httplib::Client client(remote.address());
        auto cookie=client.Post("/api/login",headers,"remember=1&pin="+remote.state().pin,type)->get_header_value("Set-Cookie");
        headers.emplace("Cookie",cookie.substr(0,cookie.find(';')));
        return headers;
    };
    auto host=pair(), guest=pair();
    check(get(host,"/api/controller")->status==403 && call(host,"controller","action=on")==403,"only with an admin PIN");
    check(call(host,"slot","action=credit&amount=3000")==204 && call(host,"admin","action=activate&pin=0427")==204,"an admin");
    check(get({},"/api/controller")->status==401 && get(guest,"/api/controller")->status==403 && call(guest,"controller","action=on")==403 &&
          call(host,"controller","action=token")==409 && call(host,"controller","action=dance")==400,"only for admins");
    auto field=[](const std::string& text,const std::string& name) {
        auto from=text.find("\""+name+"\":\"");
        if (from==std::string::npos) return std::string{};
        from+=name.size()+4;
        return text.substr(from,text.find('"',from)-from);
    };
    check(field(get(host,"/api/controller")->body,"token").empty(),"no token before");
    check(call(host,"slot","action=open")==204 && call(host,"slot","action=select&fruits=lemon&stake=1")==204 && call(host,"slot","action=spin&fruits=lemon&stake=1")==204 &&
          call(host,"controller","action=on")==409 && !std::filesystem::exists(home+"/controller.token"),"not while somebody plays");
    call(host,"slot","action=close");
    auto before=slot.status();
    check(call(host,"controller","action=on")==204 && call(host,"controller","action=on")==204,"on");
    auto shown=get(host,"/api/controller")->body;
    auto token=field(shown,"token");
    struct stat info{};
    check(token.size()==64 && field(shown,"url")==remote.address() && stat((home+"/controller.token").c_str(),&info)==0 && (info.st_mode&0777)==0600,"a private token");
    check(get(host,"/api/messages")->body.find(token)==std::string::npos && get(guest,"/api/slot")->body.find(token)==std::string::npos,"nobody else sees it");

    // The game master
    auto master=[&](const std::string& path,const std::string& form="",const httplib::Headers& headers={}) {
        httplib::Client client(remote.address());
        return client.Post("/v1/"+token+path,headers,form,type);
    };
    auto state=[&](const std::string& query="") { return get({},"/v1/"+token+"/casino"+query)->body; };
    auto wrong=token;
    wrong.back()=wrong.back()=='a' ? 'b' : 'a';
    check(state().rfind(R"({"version":"1.2.3","change":)",0)==0 && state().find(R"("open":false,"busy":null,"disk":true)")!=std::string::npos,"the state");
    check(get({},"/v1/"+wrong+"/casino")->status==403 && get({},"/v1/"+token.substr(1)+"/casino")->status==403 && get({},"/v1//casino")->status==403 && get({},"/v1/")->status==403,"wrong tokens");
    check(get({{"Origin","http://example.org"}},"/v1/"+token+"/casino")->status==403 && get({{"Host","example.org"}},"/v1/"+token+"/casino")->status==403 &&
          master("/visit/x/end","now=1",{{"Origin","http://example.org"}})->status==403 && master("/visit/x/end",std::string(3000,'x'))->status==413,"the other checks stay");
    check(get({},"/v1/"+token+"/visit/x")->status==404 && get({},"/v1/"+token+"/other")->status==404 && master("/casino")->status==404 && master("/game/x/other","balance=1")->status==404,"nothing else");
    const std::string ann="0197aaaa-0000-7000-8000-000000000001", ben="0197aaaa-0000-7000-8000-000000000002";
    const std::vector<std::pair<std::string,std::string>> fields={{"game","slot"},{"name","%3Cb%3EAnn+%26+%22Co%22"},{"balance","5000"},{"price","100"},{"symbol","C"},
                                                                {"position","after"},{"back","http%3A%2F%2F192.168.1.2%2Fme"}};
    auto form=[&](const std::string& other="",const std::string& value="",bool leave=false) {
        std::string all;
        for (const auto& [name,text]:fields) if (!(leave && name==other)) all+=(all.empty() ? "" : "&")+name+"="+(name==other ? value : text);
        return all;
    };
    for (const auto& [name,text]:fields) check(master("/visit/"+ann,form(name,"",true))->status==400,("missing "+name).c_str());
    for (auto [name,value]:{std::pair{"game","poker"},{"name",""},{"name","12345678901234567890123456789012345678901"},{"balance","1.5"},{"balance",""},{"price","0"},{"price","x"},
                            {"position","left"},{"symbol","%0A"},{"back","javascript%3Aalert(1)"},{"back","ftp%3A%2F%2Fa%2F"},{"back",""}})
        check(master("/visit/"+ann,form(name,value))->status==400,name);
    check(master("/visit/abc",form())->status==400 && master("/visit/"+ann+"/link")->status==404 && master("/visit/"+ann+"/end")->status==404 && !slot.active(),"nobody is there");
    check(master("/visit/"+ann,form())->status==200 && master("/visit/"+ann,form("symbol",""))->status==200 && slot.active(),"seated");
    check(master("/visit/"+ben,form())->status==423 && master("/visit/"+ben,form("game","roulette"))->status==409,"in use");

    // The link for the phone
    auto link=[&] {
        auto answer=master("/visit/"+ann+"/link");
        auto url=field(answer->body,"url"), start=remote.address()+"/#play=";
        check(answer->status==200 && url.rfind(start,0)==0 && url.size()==start.size()+32,"a link");
        return url.substr(start.size());
    };
    auto enter=[&](const std::string& code,int wanted=204) {
        httplib::Client client(remote.address());
        auto answer=client.Post("/api/play",{{"X-Fireplace","1"}},"action=enter&code="+code,type);
        check(answer->status==wanted,"exchange the code");
        auto cookie=answer->get_header_value("Set-Cookie");
        if (wanted!=204) { check(cookie.empty(),"no cookie"); return httplib::Headers{}; }
        check(cookie.rfind("fireplace_play=",0)==0 && cookie.find("; Path=/api/; HttpOnly; SameSite=Strict")!=std::string::npos,"its own cookie");
        return httplib::Headers{{"X-Fireplace","1"},{"Cookie",cookie.substr(0,cookie.find(';'))}};
    };
    auto code=link();
    auto player=enter(code), tablet=enter(link());
    enter(code,410);
    enter("",410);
    code=link();
    skipped+=181;
    enter(code,410);
    check(get(player,"/api/play")->status==200 && get(tablet,"/api/play")->status==200 && get({},"/api/play")->status==401 && get(guest,"/api/play")->status==401,"two phones of one visit");
    auto seen=get(player,"/api/play")->body;
    check(seen.find(R"("visit":{"name":"<b>Ann & \"Co\"","back":"http://192.168.1.2/me")")!=std::string::npos && seen.find(R"("credit":5000,"seated":1)")!=std::string::npos &&
          seen.find(R"("unit":{"price":100,"symbol":"C","position":"after"})")!=std::string::npos,"the player's page");
    check(get(guest,"/api/slot")->body.find("5000")==std::string::npos && get(guest,"/api/slot")->body.find("192.168.1.2")==std::string::npos,"others don't see the balance");

    for (const char* action:{"open","close","credit&amount=100","reset","payout","payin","name&name=Zoe","personal&on=0","separate&on=1","absorb","remove&account=1","refund&account=1",
                             "trigger&event=fry","cash","offer","link&code=1","inspect&code=1","unlink","on","off","token","dance",""})
        check(call(player,"play",std::string("action=")+action)==400,action);
    check(call({{"Cookie",player.find("Cookie")->second}},"play","action=select&fruits=lemon&stake=1")==403,"the page's own header");
    check(remote.state().burn.power && remote.state().burn.count()==4 && slot.active() && slot.controlled(),"nothing has happened");

    // The game master waits for news, and nobody else has to wait for that
    auto number=[&] { auto text=state(); auto from=text.find("\"change\":")+9; return text.substr(from,text.find(',',from)-from); };
    auto now=number();
    auto start=Clock::now();
    check(now==number(),"nothing new");
    state("?after="+now);
    auto took=Clock::now()-start;
    check(took>1900ms && took<3s,"two seconds at the most");
    start=Clock::now();
    state("?after=1");
    check(Clock::now()-start<500ms,"at once if something is new");
    std::vector<std::future<std::string>> polls;
    for (int i=0; i<6; ++i) polls.push_back(std::async(std::launch::async,[&]{ return state("?after="+now); }));
    std::this_thread::sleep_for(200ms);
    start=Clock::now();
    std::vector<std::future<int>> phones;
    for (int i=0; i<10; ++i) phones.push_back(std::async(std::launch::async,[&]{ return get(player,"/api/play")->status; }));
    for (auto& p:phones) check(p.get()==200,"phones");
    check(Clock::now()-start<1s && remote.state().burn.power,"everybody else goes on");
    check(call(player,"play","action=select&fruits=lemon&stake=2")==204 && call(player,"play","action=spin&fruits=lemon&stake=2")==204,"a bet");
    int asked=0;
    for (auto& p:polls) asked+=p.get().find("\"state\":\"asked\"")!=std::string::npos;
    check(asked==4 && Clock::now()-start<1500ms,"the news arrive at once, and only four may wait");
    auto text=state();
    auto id=text.substr(text.find("\"games\":[{\"id\":\"")+16,32);
    check(text.find(R"("game":"slot","state":"asked","bet":200,"win":null,"on":"lemon","result":null})")!=std::string::npos,"the bet");
    check(call(player,"play","action=spin&fruits=lemon&stake=1")==409,"one bet at a time");
    check(master("/game/"+id+"/accept")->status==400 && master("/game/"+std::string(32,'0')+"/accept","balance=1")->status==404 && master("/game/"+id+"/refuse","balance=1&reason=mood")->status==400,"answers have to be complete");
    check(master("/game/"+id+"/accept","balance=4800")->status==200 && master("/game/"+id+"/accept","balance=4800")->status==200,"accepted");
    text=state();
    check(text.find("\"state\":\"running\"")!=std::string::npos && text.find("\"win\":null")!=std::string::npos && get(player,"/api/play")->body.find("\"result\":null")!=std::string::npos &&
          get(guest,"/api/slot")->body.find("\"phase\":\"spin\"")!=std::string::npos,"it runs, and nobody knows how it ends");

    // What others can't do while somebody plays
    for (const char* action:{"open&machine=slot","open&machine=roulette","select&fruits=lemon&stake=1","spin&fruits=lemon&stake=1","bet&spot=17&amount=100","roll","hold&reel=0&on=1","take","shoo","move&lane=1","hop","leave",
                             "payout","payin","name&name=Zoe","cash","offer","link&code=1","inspect&code=1","unlink"})
        check(call(guest,"slot",std::string("action=")+action)==409,action);
    for (const char* action:{"credit&amount=100","credit&amount=100&account=1","reset","reset&account=1","personal&on=1","personal&on=0","separate&on=1","absorb","remove&account=1","refund&account=1","trigger&event=fry","trigger&event=stop","name&name=Zoe","cash","open"})
        check(call(host,"slot",std::string("action=")+action)==409,action);
    check(get(host,"/api/accounts")->status==409 && get(host,"/api/cashier")->status==409 && call(host,"cashier","action=off")==409 && get(guest,"/api/vouchers")->status==409,"no money here");
    check(call(guest,"slot","action=push&taps=1")==423 && call(guest,"slot","action=close")==423 && call(guest,"video","action=play&id=1")==423 && call(guest,"restart","")==423,"nobody interrupts a player");
    check(call(host,"video","action=play&id=1")==404 && call(host,"restart","")==500,"except for an admin");
    httplib::Client machine(remote.address());
    auto button=[&](const char* name) {
        auto url=field(machine.Post("/api/button",host,std::string("action=show&control=")+name,type)->body,"url");
        return machine.Post(url.substr(url.find("/button/")))->status;
    };
    check(button("slot-credit")==409 && button("slot-1")==409,"the URL for credits is off");
    check(call(host,"admin","action=deactivate")==409 && call(host,"controller","action=off")==409 && call(guest,"admin","action=deactivate")==403 &&
          get(host,"/api/controller")->body.find("\"games\":[{\"id\":\""+id)!=std::string::npos && slot.controlled(),"a game is not settled");
    skipped+=30;
    waitFor([&]{ return state().find("\"state\":\"finished\"")!=std::string::npos; },"finished");
    check(call(player,"play","action=spin&fruits=lemon&stake=1")==425 && master("/game/"+id+"/settled","balance=5000")->status==200 && master("/game/"+id+"/settled","balance=1")->status==200 &&
          get(player,"/api/play")->body.find(R"("credit":5000,"seated":1)")!=std::string::npos,"settled");
    check(button("slot-main")==204 && state().find("\"state\":\"asked\"")!=std::string::npos,"button URLs act for the player");
    text=state();
    id=text.substr(text.find("\"games\":[{\"id\":\"")+16,32);
    check(master("/game/"+id+"/refuse","balance=100&reason=closed")->status==200 && get(player,"/api/play")->body.find("\"why\":\"closed\"")!=std::string::npos,"refused");
    skipped+=6;
    check(call(player,"play","action=spin&fruits=lemon&stake=1")==504,"no connection to the game master");
    state();

    // The end of a visit
    check(master("/visit/"+ann+"/end","now=0")->status==200 && get(player,"/api/play")->status==401 && call(tablet,"play","action=select&fruits=lemon&stake=1")==401 &&
          get(player,"/api/play")->get_header_value("Set-Cookie").find("Max-Age=0")!=std::string::npos,"the cookie ends with the visit");
    check(master("/visit/"+ann,form())->status==200 && get(player,"/api/play")->status==401,"also if the player comes back");
    player=enter(link());
    check(call(player,"play","action=leave")==204 && get(player,"/api/play")->status==401 && state().find("\"visits\":[]")!=std::string::npos,"I'm done");
    check(master("/visit/"+ben,form("game","roulette"))->status==200 && state().find("\"roulette\":7")!=std::string::npos,"roulette");
    code=field(master("/visit/"+ben+"/link")->body,"url");
    player=enter(code.substr(code.find('=')+1));
    check(call(player,"play","action=bet&spot=red&amount=200")==204 && call(player,"play","action=bet&spot=17&amount=100")==204 && call(player,"play","action=wipe")==204 &&
          call(player,"play","action=again")==400 && call(player,"play","action=bet&spot=17&amount=100")==204 && call(player,"play","action=roll")==204 &&
          state().find("\"on\":\"17\"")!=std::string::npos && call(guest,"slot","action=bet&spot=17&amount=100")==409,"chips");
    text=state();
    id=text.substr(text.find("\"games\":[{\"id\":\"")+16,32);
    check(master("/game/"+id+"/refuse","balance=100&reason=balance")->status==200 && state().find("\"games\":[]")!=std::string::npos,"refused at the table");

    // Another token, and the way back
    auto old=token;
    check(call(host,"controller","action=token")==204,"a new token");
    token=field(get(host,"/api/controller")->body,"token");
    check(token.size()==64 && token!=old && get({},"/v1/"+old+"/casino")->status==403 && get({},"/v1/"+token+"/casino")->status==200,"the old one is gone");
    check(master("/visit/"+ben+"/end","now=1")->status==200 && master("/visit/"+ann,form())->status==200,"the slot machine again");
    slot.spin(1,1,ann);
    text=state();
    id=text.substr(text.find("\"games\":[{\"id\":\"")+16,32);
    check(master("/game/"+id+"/accept","balance=4900")->status==200 && call(host,"admin","action=deactivate&lose=1")==409 && call(host,"admin","action=deactivate&lose="+id)==204,"an admin gives up a game");
    check(!slot.controlled() && !std::filesystem::exists(home+"/controller.token") && !std::filesystem::exists(home+"/controller.tsv") && get({},"/v1/"+token+"/casino")->status==403 &&
          master("/game/"+id+"/settled","balance=1")->status==403 && get(player,"/api/play")->status==401,"off");
    auto credit=[](const std::string& s) { auto at=s.find("\"credit\":"); return s.substr(at,s.find(",\"stake\"",at)-at); };
    check(credit(slot.status())==credit(before) && get(host,"/api/messages")->body.find(R"("admin":{"active":0)")!=std::string::npos,"the old credits are back");
}

// A player of the game master has the rights of a paired phone, but only for the visit, and never those of an admin.
void checkVisitors(const std::string& home) {
    using namespace std::chrono_literals;
    const char* type="application/x-www-form-urlencoded";
    std::filesystem::create_directories(home+"/videos");
    SlotMachine slot(home+"/slot.tsv",{[](int) { return 0; },[]{ return std::chrono::steady_clock::now(); },{},{}});
    Library library(home+"/music",home);
    Music music(library);
    VideoLibrary videos(home+"/videos",home);
    VideoPlayer video(videos);
    Ytdlp::Options offline;
    offline.curl=home+"/missing-curl";
    offline.search={home+"/no-tools"};
    Ytdlp ytdlp(home+"/yt-dlp",library,offline);
    Remote remote("assets/",18083,1.f,true,&music,nullptr,home,nullptr,&library,&ytdlp,&videos,&video,&slot,Program{"/nonexistent/fireplace","1.2.3"});
    using Phone=httplib::Headers;
    auto post=[&](const Phone& who,const std::string& path,const std::string& form,const std::string& root="/api/") {
        httplib::Client client(remote.address());
        return client.Post(root+path,who,form,type);
    };
    auto call=[&](const Phone& who,const std::string& path,const std::string& form) { return post(who,path,form)->status; };
    auto get=[&](const Phone& who,const std::string& path) {
        httplib::Client client(remote.address());
        return client.Get("/api/"+path,who);
    };
    auto has=[](const std::string& text,const std::string& part) { return text.find(part)!=std::string::npos; };
    auto field=[](const std::string& text,const std::string& name) {
        auto from=text.find("\""+name+"\":\"")+name.size()+4;
        return text.substr(from,text.find('"',from)-from);
    };
    auto cookie=[](const httplib::Result& answer) {
        auto text=answer->get_header_value("Set-Cookie");
        return text.substr(0,text.find(';'));
    };
    const Phone page={{"X-Fireplace","1"}};
    auto pair=[&] {
        call(page,"pin","");
        return cookie(post(page,"login","remember=1&pin="+remote.state().pin));
    };
    auto with=[&](const std::string& cookies) { return Phone{{"X-Fireplace","1"},{"Cookie",cookies}}; };
    auto hostKey=pair();
    auto host=with(hostKey), guest=with(pair());
    check(call(host,"admin","action=activate&pin=0427")==204 && call(host,"controller","action=on")==204,"the mode is on");
    auto token=field(get(host,"controller")->body,"token");
    auto master=[&](const std::string& path,const std::string& form="") { return post({},token+path,form,"/v1/"); };
    const std::string ann="0197aaaa-0000-7000-8000-000000000001", ben="0197aaaa-0000-7000-8000-000000000002";
    auto seat=[&](const std::string& id,const std::string& name) {
        check(master("/visit/"+id,"game=roulette&name="+name+"&balance=5000&price=100&symbol=C&position=after&back=http%3A%2F%2F192.168.1.2%2Fme")->status==200,"a seat"); };
    auto enter=[&](const std::string& id,const Phone& phone={{"X-Fireplace","1"}}) {
        auto url=field(master("/visit/"+id+"/link")->body,"url");
        return cookie(post(phone,"play","action=enter&code="+url.substr(url.find('=')+1)));
    };
    seat(ann,"Ann");
    seat(ben,"Ben");
    auto annKey=enter(ann);
    auto player=with(annKey), tablet=with(enter(ann)), other=with(enter(ben));

    // Everything outside the casino works as for a paired phone
    auto messages=get(player,"messages")->body;
    check(has(messages,R"("paired":0,"admin":{"active":1,"me":0})") && has(messages,R"("visit":{"name":"Ann")") && has(messages,R"("credit":5000)") &&
          has(get(guest,"messages")->body,R"("paired":1)") && !has(get(guest,"messages")->body,R"("visit":{)"),"the whole page");
    check(has(get(player,"slot")->body,R"("visit":{"name":"Ann")") && !has(get(player,"state")->body,R"("visit":{)"),"the casino belongs to the visit");
    for (const char* path:{"state","messages","library","download?id=1","videos","slot","accounts","vouchers","cashier","controller","ytdlp","ytdlp/log?id=1"})
        check(get(player,path)->status==get(guest,path)->status && get(player,path)->status!=401,path);
    for (auto [path,form]:{std::pair{"settings","name=heat&value=120"},{"settings","name=power&value=0"},{"settings","name=power&value=1"},{"settings","name=slotVolume&value=40"},{"settings","name=autostart&value=1"},
                           {"add-log",""},{"chemicals","action=add&chemical=copper&scoops=1"},{"chemicals","action=clear"},{"screen","action=power&value=0"},{"button","action=export&create=1"},{"button","action=list"},
                           {"library","action=rescan"},{"library","action=delete&ids=1"},{"library","action=edit&id=1&title=x"},{"playlist","action=create&name=x"},{"music","action=stop"},{"music","action=play"},
                           {"video","action=play&id=1"},{"video","action=delete&id=1"},{"video","action=stop"},{"restart",""},{"cashier","action=off"},{"controller","action=off"},{"controller","action=token"},
                           {"ytdlp","action=install"},{"ytdlp","action=queue&url=https%3A%2F%2Fexample.com%2F"},{"ytdlp","action=dance"},{"slot","action=close"},{"slot","action=open"},{"slot","action=credit&amount=100"},
                           {"slot","action=spin&fruits=lemon&stake=1"},{"slot","action=bet&spot=17&amount=100"},{"slot","action=personal&on=0"},{"slot","action=trigger&event=fry"},{"slot","action=name&name=Zoe"},{"slot","action=leave"}}) {
        int mine=call(player,path,form), theirs=call(guest,path,form);
        check(mine==theirs && mine!=401,(std::string(path)+" "+form).c_str());
    }
    check(remote.state().heat==120 && call(player,"video","action=play&id=1")==423 && call(player,"restart","")==423 && call(player,"slot","action=close")==423 &&
          call(player,"button","action=list")==403 && call(player,"library","action=delete&ids=1")==403,"what needs an admin still does");
    auto upload=[&](const Phone& who) { httplib::Client client(remote.address()); return client.Post("/api/upload",who,"test","audio/mpeg")->status; };
    check(upload(player)==upload(guest) && upload(player)!=401,"upload");
    check(call({{"Cookie",annKey}},"add-log","")==403,"the page's own header");

    // Never an admin, not even with the right PIN or without any
    for (const char* form:{"action=login&pin=0427","action=logout","action=activate&pin=1111","action=deactivate","action=dance",""}) check(call(player,"admin",form)==403,form);
    check(call(player,"logout","")==403 && get(player,"messages")->status==200 && slot.controlled(),"nothing to sign out of");
    std::filesystem::rename(home+"/admin",home+"/away");
    check(call(guest,"button","action=list")==200 && call(player,"button","action=list")==403 && call(player,"admin","action=activate&pin=1111")==403 && call(player,"library","action=delete&ids=1")==403,"nor without a PIN");
    std::filesystem::rename(home+"/away",home+"/admin");

    // Each visit has its own messages. Its phones share them.
    check(call(player,"message","text=Secret&effect=flames&seconds=600&frequency=100")==204 && has(get(player,"messages")->body,"Secret") && has(get(tablet,"messages")->body,"Secret"),"its own message");
    for (const auto& who:{other,guest,host}) check(!has(get(who,"messages")->body,"Secret") && has(get(who,"messages")->body,R"("effect":"flames")") && call(who,"message","id=1&text=Mine&effect=flames&seconds=60&frequency=100")==403,"nobody else reads or edits it");
    check(call(guest,"message","text=Paired&effect=smoke&seconds=600&frequency=100")==204 && !has(get(player,"messages")->body,"Paired"),"nor the other way round");

    // Chips and the visit stay, whichever part of the page asks
    check(call(player,"play","action=bet&spot=17&amount=100")==204 && call(player,"play","action=bet&spot=red&amount=200")==204,"chips");
    for (int i=0; i<3; ++i) for (const char* path:{"play","messages","library","slot"}) check(get(player,path)->status==200,path);
    check(has(get(player,"play")->body,R"("bets":{"17":100,"red":200})") && has(get(player,"messages")->body,R"("bets":{"17":100,"red":200})") && has(get(player,"slot")->body,R"("bets":{"17":100,"red":200})"),"the chips stay");
    // Only the casino counts as a tap
    auto idle=[&](const std::string& id) {
        httplib::Client client(remote.address());
        auto text=client.Get("/v1/"+token+"/casino")->body;
        auto at=text.find("\"id\":\""+id);
        return std::stoi(text.substr(text.find("\"idle\":",at)+7));
    };
    std::this_thread::sleep_for(1100ms);
    call(player,"settings","name=heat&value=100");
    call(player,"add-log","");
    get(player,"messages");
    check(idle(ann)>=1 && call(player,"play","action=wipe")==204 && idle(ann)==0,"only taps in the casino count");

    // A paired phone with a visit: the pairing has the rights, and the visit has the seat
    auto bothKey=hostKey+"; "+enter(ben,host);
    auto both=with(bothKey);
    messages=get(both,"messages")->body;
    check(has(messages,R"("paired":1,"admin":{"active":1,"me":1})") && has(messages,R"("visit":{"name":"Ben")") && has(messages,R"("credit":5000)"),"both in one page");
    check(call(both,"button","action=list")==200 && get(both,"controller")->status==200 && call(both,"video","action=play&id=1")==404 && call(both,"restart","")==500,"the rights of the admin");
    check(call(both,"play","action=bet&spot=black&amount=500")==204 && has(get(both,"messages")->body,R"("bets":{"black":500})") && has(get(other,"play")->body,R"("bets":{"black":500})") &&
          has(get(host,"slot")->body,R"("credit":0,"seated":0)") && call(host,"slot","action=bet&spot=red&amount=100")==409,"the chips of the visit");
    check(call(both,"play","action=close")==400 && call(both,"slot","action=bet&spot=red&amount=100")==409,"moves only through the visit");
    // An old cookie for another path comes first.
    check(get(with("fireplace_play=old; "+annKey),"play")->status==200 && get(with("fireplace_play=old; "+annKey),"messages")->status==200 && get(with("fireplace_play=old"),"messages")->status==401,"the right one of two");
    // Signing out ends the pairing, not the visit
    auto thirdKey=pair();
    auto third=with(thirdKey+"; "+annKey);
    check(call(third,"logout","")==204 && has(get(third,"messages")->body,R"("paired":0)") && has(get(third,"play")->body,R"("name":"Ann")") && get(with(thirdKey),"messages")->status==401,"the visit goes on");

    // The end
    check(call(player,"play","action=leave")==204,"I'm done");
    for (const auto& who:{player,tablet}) {
        for (const char* path:{"play","state","messages","library","download?id=1","videos","slot","accounts","vouchers","cashier","controller","ytdlp","ytdlp/log?id=1"}) check(get(who,path)->status==401,path);
        for (const char* path:{"play","settings","message","manage","clear","screen","button","add-log","chemicals","restart","logout","admin","library","playlist","music","video","slot","cashier","controller","ytdlp"})
            check(call(who,path,"action=push&taps=1&name=heat&value=60")==401,path);
        check(upload(who)==401,"no upload");
    }
    check(remote.state().heat==100 && get(third,"messages")->status==401,"nothing afterwards");
    seat(ann,"Ann");
    auto again=with(enter(ann));
    check(get(player,"messages")->status==401 && get(again,"messages")->status==200 && !has(get(again,"messages")->body,"Secret"),"another visit with the same ID is somebody else");
    check(master("/visit/"+ben+"/end","now=1")->status==200 && get(both,"play")->status==401 && get(both,"messages")->status==200 && !has(get(both,"messages")->body,R"("visit":{)") &&
          has(get(both,"messages")->body,R"("me":1)") && get(other,"messages")->status==401,"a paired phone stays paired");
    check(call(both,"slot","action=close")==204 && get(again,"messages")->status==401,"an admin closes the casino");
    seat(ann,"Ann");
    again=with(enter(ann));
    check(get(again,"messages")->status==200 && call(host,"controller","action=off")==204 && get(again,"messages")->status==401 && get(again,"play")->status==401,"and nothing without the mode");
}

void checkScreen(const std::string& file) {
    for (int m=0;m<1440;++m)
        check(ScreenSchedule::parse(ScreenSchedule::format(m))==m,"round trip local times");
    for (auto text:{"", "7:30","24:00","12:60","09:00:00","00:0a"})
        check(ScreenSchedule::parse(text)==-1,"invalid local time");
    ScreenSchedule daily{true,420,1380};
    check(!daily.activeAt(419) && daily.activeAt(420) && daily.activeAt(1379) &&
          !daily.activeAt(1380),"daytime boundaries");
    ScreenSchedule night{true,1320,360};
    check(night.activeAt(1320) && night.activeAt(0) && night.activeAt(359) &&
          !night.activeAt(360) && !night.activeAt(1319),"overnight boundaries");
    std::atomic<int> minute{1300},writes{0};
    bool state=true;
    auto device=[&](std::optional<bool> target) {
        if (target) { state=*target; ++writes; }
        return state;
    };
    auto clock=[&]{ return minute.load(); };
    {
        ScreenPower screen(file,device,clock);
        check(!screen.configure({true,121,121}),"equal times rejected");
        check(screen.configure(night),"schedule saved");
        waitFor([&]{return screen.asleep();},"schedule applied immediately");
        screen.power(true);
        waitFor([&]{return !screen.asleep();},"manual override");
        int before=writes;
        minute=1320;
        waitFor([&]{return writes>before;},"next scheduled transition");
        minute=360;
        waitFor([&]{return screen.asleep();},"automatic power off");
        minute=1321;
        waitFor([&]{return !screen.asleep();},"automatic wake");
    }
    minute=720;
    {
        ScreenPower restarted(file,device,clock);
        waitFor([&]{return restarted.asleep();},"restore schedule on restart");
        check(restarted.configure({false,420,1380}) && restarted.asleep(),"disable without power change");
    }
    ScreenPower unavailable(file,[](std::optional<bool>){return std::optional<bool>{};},clock);
    unavailable.power(false);
    waitFor([&]{return unavailable.status().find(R"("failed":1)")!=std::string::npos;},"unsupported display");
    check(!unavailable.asleep(),"do not suppress rendering on failure");
}

void checkSchedule() {
    MessageSchedule always(14400,100,Effect::Smoke,10);
    check(always.at(0).remaining==14400 && always.at(14399).remaining==1 &&
          always.at(14400).remaining==0,"four-hour timer");
    MessageSchedule sometimes(60,25,Effect::Embers,6);
    check(sometimes.at(0).remaining==7.5f && sometimes.at(7.5).remaining==0 &&
          sometimes.at(29).remaining==0 && sometimes.at(30).remaining==7.5f &&
          sometimes.at(30).elapsed==0 && sometimes.at(60).remaining==0,"visibility cycle");
    MessageSchedule longNote(600,25,Effect::Flames,40);
    check(longNote.at(0).remaining==50 && longNote.at(200).elapsed==0,
          "allow a full hidden message per appearance");
    for (int percent=1; percent<=100; ++percent) {
        for (auto effect : {Effect::Flames,Effect::Embers,Effect::Smoke}) {
            MessageSchedule schedule(14400,percent,effect,23);
            double visible=schedule.at(0).remaining*schedule.appearances;
            check(std::abs(visible-144*percent)<0.005,"frequency over four hours");
            double period=14400.0/schedule.appearances;
            check(schedule.at(14400-period+0.01).remaining>0,"last appearance");
            if (percent!=100) check(schedule.at(14399.9).remaining==0,"last gap");
        }
    }
}
}

int main(int argc, char**) {
    using namespace std::chrono_literals;
    Messages queue;
    queue.put({1,1,"First",Effect::Smoke,5,60,100});
    queue.put({2,1,"Second",Effect::Smoke,6,60,100});
    queue.advance(8);
    check(queue.caption(Effect::Smoke).message=="Second" && queue.find(1)->elapsed==7.5,"handoff");
    queue.advance(7.1);
    check(queue.caption(Effect::Smoke).message=="First","fair rotation");
    queue.pause(*queue.find(1),true);
    double frozen=queue.find(1)->elapsed;
    queue.advance(61);
    check(queue.find(1)->elapsed==frozen && !queue.find(2),"paused timer and independent expiry");
    queue.pause(*queue.find(1),false);
    queue.advance(60);
    check(queue.items.empty(),"resume and finish");
    for (int n=1; n<=100; ++n) {
        queue.put({n,1,"Hello",Effect::Flames,5,14400,n});
        queue.advance(14400.01);
        check(queue.items.empty(),"long timer expiry");
    }
    queue.put({1,1,"Always",Effect::Flames,6,60,100});
    queue.put({2,1,"Other",Effect::Flames,5,60,25});
    queue.advance(7.4);
    check(queue.caption(Effect::Flames).message=="Always","complete hidden letter sequence");
    queue.advance(0.2);
    check(queue.caption(Effect::Flames).message=="Other","next flame note");
    queue.advance(8);
    check(queue.caption(Effect::Flames).message=="Always" && queue.find(2)->gap,"resting timer");
    checkSchedule();
    auto dir=(std::filesystem::temp_directory_path()/"fireplace-test-XXXXXX").string();
    check(mkdtemp(dir.data())!=nullptr,"isolated music library");
    struct Cleanup {
        std::string path;
        ~Cleanup() { std::filesystem::remove_all(path); }
    } cleanup{dir};
    checkPairings(dir+"/home");
    checkCashier(dir+"/cashier");
    checkAdmins(dir+"/admins");
    checkController(dir+"/controller");
    checkVisitors(dir+"/visitors");
    checkScreen(dir+"/schedule");
    bool monitor=true;
    ScreenPower screen(dir+"/screen.conf",[&](std::optional<bool> target){
        if (target) monitor=*target;
        return monitor;
    },[]{return 720;});
    Library library(dir+"/music",dir+"/media");
    Music music(library);
    // No network in tests: curl is missing, so installs fail with their output.
    Ytdlp::Options offline;
    offline.curl=dir+"/missing-curl";
    offline.search={dir+"/no-tools"};
    Ytdlp ytdlp(dir+"/media/yt-dlp",library,offline);
    VideoLibrary videos(dir+"/videos",dir+"/media");
    std::ofstream(dir+"/video.mp4")<<"x";
    Video film;
    film.title="A Movie";
    film.duration=60;
    int movie=videos.import(dir+"/video.mp4",film).second;
    std::filesystem::create_directories(dir+"/tools");
    std::ofstream(dir+"/tools/ffmpeg")<<"#!/bin/sh\nsleep 30\n";
    chmod((dir+"/tools/ffmpeg").c_str(),0700);
    VideoPlayer::Options decoder;
    decoder.search={dir+"/tools"};
    VideoPlayer video(videos,decoder);
    std::atomic<int> slotSeconds{1000};
    SlotMachine::Options gambling;
    std::atomic<int> slotRandom{1};                 // The light moves to the lemon and the reels show three eggs
    gambling.random=[&](int n){ return std::min<int>(slotRandom,n-1); };
    gambling.clock=[&]{ return SlotMachine::Clock::time_point{}+std::chrono::seconds(slotSeconds); };
    SlotMachine slot(dir+"/media/slot.tsv",gambling);
    auto config=std::filesystem::path(dir)/"config";
    auto launcher=config/"autostart/local.fireplace.app.desktop";
    Autostart startup(config,"/home/pi/My Fireplace/fireplace",18080,true);
    auto install=[&](const char* script) {
        // Like a package manager: write a new file, then put it in place of the old one.
        std::ofstream(dir+"/tools/new")<<"#!/bin/sh\n"<<script<<'\n';
        chmod((dir+"/tools/new").c_str(),0700);
        std::filesystem::rename(dir+"/tools/new",dir+"/tools/program");
    };
    install("echo Fireplace 1.1.0");
    Remote remote("assets/",18080,1.0f,true,&music,&screen,dir+"/controls",&startup,&library,&ytdlp,&videos,&video,&slot,
                  {dir+"/tools/program","1.1.0"});
    httplib::Client client(remote.address());
    httplib::Headers headers={{"X-Fireplace","1"}};
    auto post=[&](std::string path,std::string form="") {
        return client.Post("/api/"+path,headers,form,"application/x-www-form-urlencoded");
    };
    auto upload=[&](std::string name,const std::string& content) {
        auto h=headers;
        h.emplace("X-Filename",httplib::encode_path_component(name));
        auto result=client.Post("/api/upload",h,content,"audio/mpeg");
        return result ? result->status : 0;
    };
    check(upload("A.mp3","test")==401 && post("music","action=play")->status==401,"music authorization");
    auto get=[&](std::string path){ return client.Get("/api/"+path,headers); };
    check(get("library")->status==401 && get("download?id=1")->status==401 && get("ytdlp")->status==401 &&
          get("ytdlp/log?id=0")->status==401 && post("library","action=rescan")->status==401 &&
          post("playlist","action=create&name=x")->status==401 && post("ytdlp","action=code")->status==401 &&
          get("videos")->status==401 && post("video","action=play&id=1")->status==401 && !video.active() &&
          post("slot","action=open")->status==401 && post("slot","action=credit&amount=1000")->status==401 && !slot.active() &&
          remote.state().pin.empty(),"media authorization");
    auto state=[&] {return client.Get("/api/state",headers);};
    check(client.Get("/")->status==200,"remote page");
    check(remote.state().pin.empty(),"unrequested PIN");
    auto list=[&]{return client.Get("/api/messages",headers);};
    check(list()->status==401 && post("manage","id=1&action=pause")->status==401,"message access");
    check(client.Post("/api/pin","","application/x-www-form-urlencoded")->status==403,"missing request header");
    check(state()->status==401 && post("settings","name=heat&value=130")->status==401,"unauthorized settings");
    check(post("chemicals","action=add&chemical=copper&scoops=1")->status==401 &&
          post("chemicals","action=clear")->status==401 && remote.state().chemistry.empty(),"unauthorized chemicals");
    check(post("message","text=test&effect=flames&seconds=1")->status==401,"unauthorized message");
    check(post("screen","action=power&value=0")->status==401,"screen authorization");
    check(post("restart")->status==401 && !remote.restarting(),"restart authorization");
    for (auto action:{"list","show","rotate","revoke","export","export&create=1"})
        check(post("button",std::string("control=fire-off&action=")+action)->status==401,"private endpoint manager");
    check(post("settings","name=autostart&value=1")->status==401 && !std::filesystem::exists(config),
          "startup requires pairing");
    screen.power(false);
    waitFor([&]{return screen.asleep();},"initial sleep");
    auto response=post("pin");
    waitFor([&]{return !screen.asleep();},"temporary PIN wake");
    auto code=remote.state().pin;
    check(code.size()==6 && code.find_first_not_of("0123456789")==std::string::npos,"PIN format");
    check(response->status==200 && response->body.find(code)==std::string::npos,"PIN exposure");
    check(post("pin")->status==200 && remote.state().pin==code,"repeat request");
    if (argc>1) {
        std::this_thread::sleep_for(61s);
        check(remote.state().pin.empty() && post("login","pin="+code)->status==410,"expired PIN");
        post("pin");
        code=remote.state().pin;
    }
    check(post("login","pin=not-a-code")->status==401,"wrong PIN");
    auto login=post("login","pin="+code);
    check(login->status==200 && remote.state().pin.empty(),"pair");
    check(post("login","pin="+code)->status==410,"PIN reuse");
    auto token=login->body.substr(std::string("{\"token\":\"").size(),64);
    headers.emplace("Authorization","Bearer "+token);
    check(state()->status==200,"authorized status");
    waitFor([&]{return screen.asleep();},"restore sleep after PIN");
    check(post("screen","action=power&value=2")->status==400 &&
          post("screen","action=schedule&enabled=1&on=11:00&off=11:00")->status==400,"screen validation");
    check(post("screen","action=power&value=1")->status==204,"remote display on");
    waitFor([&]{return !screen.asleep();},"remote wake");
    check(post("screen","action=schedule&enabled=1&on=22:30&off=06:30")->status==204,"remote schedule");
    waitFor([&]{return screen.asleep();},"night schedule via API");
    check(remote.state().burn.power && list()->body.find(R"("on":"22:30")")!=std::string::npos,
          "screen and fire independent");
    check(post("screen","action=schedule&enabled=0&on=22:30&off=06:30")->status==204,"schedule disable");
    check(post("screen","action=power&value=1")->status==204,"relight monitor");
    auto setting=[&](std::string name,int value) {
        return post("settings","name="+name+"&value="+std::to_string(value))->status;
    };
    check(list()->body.find(R"("autostart":0)")!=std::string::npos && setting("autostart",2)==400 &&
          !std::filesystem::exists(config),"startup off by default and strict switch");
    check(setting("autostart",1)==204 && setting("autostart",1)==204 &&
          state()->body.find(R"("autostart":1)")!=std::string::npos,"enable once");
    std::ifstream entry(launcher);
    std::string textEntry(std::istreambuf_iterator<char>{entry},{});
    check(textEntry.find("Exec=\"/home/pi/My Fireplace/fireplace\" --port 18080 --local-only\n")!=std::string::npos,
          "quote executable and preserve remote options");
    Autostart restarted(config,"/home/pi/My Fireplace/fireplace",18080,true);
    check(restarted.enabled()==true,"startup persists across restarts");
    check(setting("autostart",0)==204 && setting("autostart",0)==204 &&
          !std::filesystem::exists(launcher) && restarted.enabled()==false,"disable startup");
    std::ofstream(launcher)<<"unrelated file";
    check(setting("autostart",1)==500 && setting("autostart",0)==500 &&
          list()->body.find(R"("autostart":null)")!=std::string::npos &&
          std::filesystem::file_size(launcher)==14,"leave conflicting entry alone");
    check(setting("power",2)==400 && setting("manual",2)==400 && setting("burnMinutes",0)==400,"burn bounds");
    check(setting("manual",1)==204 && setting("burnMinutes",1)==204,"manual burn");
    check(setting("power",0)==204 && !remote.state().burn.power,"fire off");
    auto fuel=remote.state().burn.fuel;
    check(fuel==remote.state().burn.fuel && setting("power",1)==204,"saved wood");
    check(setting("addWood",1)==204 && remote.state().burn.count()==5 && setting("manual",0)==204,"add log");
    check(post("add-log")->body==R"({"effect":"sawdust","logs":5})","GUI overflow");
    check(post("chemicals","action=add&chemical=gold&scoops=1")->status==400 &&
          post("chemicals","action=add&chemical=copper&scoops=6")->status==400 &&
          post("chemicals","action=add&chemical=copper")->status==400 &&
          post("chemicals","action=mix")->status==400 && remote.state().chemistry.empty(),"chemical validation");
    check(setting("paused",1)==204,"pause before throwing");
    check(post("chemicals","action=add&chemical=copper&scoops=3")->body==
          R"({"chemical":"copper","added":3,"load":3,"capacity":5})" && !remote.state().paused,
          "throw copper and resume");
    check(post("chemicals","action=add&chemical=strontium&scoops=4")->body==
          R"({"chemical":"strontium","added":2,"load":5,"capacity":5})","fill the coals");
    check(post("chemicals","action=add&chemical=boron&scoops=1")->status==409,"coals full");
    auto colors=list()->body;
    check(colors.find(R"("chemicals":{"capacity":5,"load":5,"items":[{"name":"strontium","scoops":2,"seconds":)")
              !=std::string::npos && colors.find(R"({"name":"copper","scoops":3,"seconds":)")!=std::string::npos &&
          state()->body.find(R"("chemicals":{"capacity":5,"load":5,)")!=std::string::npos,"chemicals in status");
    check(setting("paused",1)==204,"pause colors");
    auto held=remote.state().chemistry.charges[3].scoops;
    std::this_thread::sleep_for(30ms);
    check(remote.state().chemistry.charges[3].scoops==held && setting("power",0)==204,"pause holds the colors");
    std::this_thread::sleep_for(30ms);
    check(remote.state().chemistry.charges[3].scoops==held &&
          post("chemicals","action=add&chemical=copper&scoops=1")->status==409 && remote.addChemical(3)==0,
          "fire off holds the colors and refuses more");
    check(setting("power",1)==204 && setting("paused",0)==204,"relight colors");
    std::this_thread::sleep_for(30ms);
    check(remote.state().chemistry.charges[3].scoops<held,"colors burn with the fire");
    check(post("chemicals","action=clear")->status==204 && remote.state().chemistry.empty() &&
          post("chemicals","action=clear")->status==204,"clean up");
    check(remote.addChemical(1)==1 && !remote.state().chemistry.empty(),"keyboard throw");
    remote.clearChemicals();
    check(remote.state().chemistry.empty() && remote.state().burn.count()==5,"keyboard clean up keeps the wood");
    auto endpoint=[&](std::string control,std::string action="show") {
        auto response=post("button","control="+control+"&action="+action);
        auto prefix="{\"url\":\""+remote.address();
        check(response && response->status==200 && response->body.find(prefix+"/button/"+control+"/")==0,
              "get scoped URL");
        return response->body.substr(prefix.size(),response->body.size()-prefix.size()-2);
    };
    auto cleanColors=endpoint("chemicals-clear");
    check(post("chemicals","action=add&chemical=sodium&scoops=2")->status==200 && client.Get(cleanColors+"/1")->status==400 &&
          client.Get(cleanColors)->status==204 && remote.state().chemistry.empty() && client.Post(cleanColors)->status==204,
          "clean up by URL");
    check(post("button","action=show&control=unknown")->status==400 &&
          post("button","action=revoke&control=../button")->status==400,"only defined actions");
    check(post("button","action=list")->body.find(R"("fire-on":0)")!=std::string::npos,"URLs start disabled");
    auto fireOn=endpoint("fire-on"),fireOff=endpoint("fire-off");
    check(client.Get(fireOff)->status==204 && !remote.state().burn.power,"fire off by URL");
    auto swapped="/button/fire-on/"+fireOff.substr(fireOff.rfind('/')+1);
    check(client.Get(swapped)->status==403 && !remote.state().burn.power,"token restricted to one action");
    check(client.Post(fireOn)->status==204 && remote.state().burn.power &&
          remote.state().burn.count()==5,"fire on without adding wood");
    check(client.Get(fireOff+"/10")->status==400 && client.Get(fireOff+"?x=1")->status==403 &&
          client.Get(fireOff,{{"Sec-Purpose","prefetch"}})->status==403 && remote.state().burn.power,
          "reject extra values and link previews");
    auto rotated=endpoint("fire-off","rotate");
    check(client.Get(fireOff)->status==403 && client.Get(rotated)->status==204 &&
          client.Get(fireOn)->status==204,"independent URL replacement");
    check(post("button","action=revoke&control=fire-off")->status==204 && client.Get(rotated)->status==403,
          "disable URL");
    auto preview=post("button","action=export")->body;
    check(preview.find(R"("fire-off":"")")!=std::string::npos &&
          preview.find(remote.address()+fireOn)!=std::string::npos &&
          post("button","action=list")->body.find(R"("fire-off":0)")!=std::string::npos,
          "package preview leaves revoked URLs disabled");
    auto exported=post("button","action=export&create=1")->body;
    for (auto control:{"screen-on","screen-off","music-on","music-off","music-next","music-volume",
                       "fire-on","fire-off","add-log","chemicals-clear","status","message",
                       "slot-main","slot-1","slot-2","slot-3","slot-4","slot-credit"})
        check(exported.find("\""+std::string(control)+"\":\""+remote.address()+endpoint(control)+"\"")
              !=std::string::npos,"package uses each scoped URL");
    check(endpoint("fire-on")==fireOn && endpoint("fire-off")!=rotated && client.Get(rotated)->status==403 &&
          post("button","action=export&create=1")->body==exported && remote.state().burn.power,
          "package creation preserves enabled URLs and never reuses a revoked token");
    auto overview=post("button","action=list")->body;
    check(overview.find(R"("fire-on":1)")!=std::string::npos && overview.find(fireOn.substr(16))==std::string::npos &&
          list()->body.find(fireOn.substr(16))==std::string::npos,"no secrets in overview or polling");
    auto statusUrl=endpoint("status"),messageUrl=endpoint("message");
    auto send=[&](const std::string& body) {
        return client.Post(messageUrl,body,"application/x-www-form-urlencoded; charset=utf-8");
    };
    auto wrongMethod=client.Get(messageUrl);
    check(wrongMethod->status==405 && wrongMethod->get_header_value("Allow")=="POST" &&
          client.Post(statusUrl)->status==405 && client.Get(statusUrl+"/1")->status==400 &&
          client.Post(messageUrl,"text=Hello","text/plain")->status==415,"automation methods and content type");
    check(client.Get("/button/status/"+messageUrl.substr(messageUrl.rfind('/')+1))->status==403 &&
          client.Post("/button/message/"+statusUrl.substr(statusUrl.rfind('/')+1),"text=Hello",
                      "application/x-www-form-urlencoded")->status==403,"status and message grants are independent");
    for (auto invalid:{"","text=+++","text=%ff","text=12345678901234567890123456789012345678901",
                      "text=X&id=1","text=X&effect=fog","text=X&frequency=0","text=X&frequency=101",
                      "text=X&seconds=0","text=X&minutes=241","text=X&minutes=1&seconds=40",
                      "text=X&text=Y","text=X&duration=15"})
        check(send(invalid)->status==400,"reject invalid external message");
    auto sent=send("text=Gr%C3%BCezi+%26+%2B");
    check(sent->status==201 && sent->body.find("{\"id\":")==0 && sent->body.find("Gr")==std::string::npos &&
          remote.state().flames.message=="Grüezi & +" && remote.state().flames.remaining>0,
          "send a private UTF-8 message with defaults");
    check(send("text=Secret&effect=smoke&minutes=240&frequency=25")->status==201 &&
          send("text=Third&effect=embers&seconds=10")->status==201 && remote.state().smoke.message=="Secret" &&
          remote.state().embers.message=="Third","external message timing and effects");
    auto snapshot=client.Get(statusUrl);
    check(snapshot->status==200 && snapshot->get_header_value("Content-Type")=="application/json" &&
          snapshot->body.find(R"("messageCount":3)")!=std::string::npos &&
          snapshot->body.find(R"("power":1)")!=std::string::npos && snapshot->body.find(R"("logs":5)")!=std::string::npos &&
          snapshot->body.find(R"("music":{)")!=std::string::npos && snapshot->body.find(R"("screen":{)")!=std::string::npos &&
          snapshot->body.find("Secret")==std::string::npos && snapshot->body.find("\"messages\"")==std::string::npos &&
          snapshot->body.find("\"pin\"")==std::string::npos && snapshot->body.find("/button/")==std::string::npos &&
          list()->body.find("\"text\"")==std::string::npos,"status and paired browsers omit automation message text");
    check(client.Get(endpoint("fire-off"))->status==204 && client.Get(statusUrl)->body.find(R"("power":0)")!=std::string::npos &&
          client.Get(fireOn)->status==204,"status follows actual fire power");
    for (size_t i=3;i<Messages::limit;++i) check(send("text=Queued")->status==201,"fill automation queue");
    check(send("text=Full")->status==409 && post("clear")->status==204 &&
          client.Get(statusUrl)->body.find(R"("messageCount":0)")!=std::string::npos,"shared message limit and clear");
    check(endpoint("status","rotate")!=statusUrl && client.Get(statusUrl)->status==403 &&
          post("button","action=revoke&control=message")->status==204 && send("text=Blocked")->status==403,
          "invalidate automation URLs");
    check(client.Post(endpoint("screen-off"))->status==202,"screen off by URL");
    waitFor([&]{return screen.asleep();},"hardware display sleep");
    check(remote.state().burn.power && client.Get(endpoint("screen-on"))->status==202,"independent screen power");
    waitFor([&]{return !screen.asleep();},"hardware display wake");
    auto play=endpoint("music-on"),stop=endpoint("music-off"),nextTrack=endpoint("music-next");
    check(client.Post(play)->status==503 && client.Get(nextTrack)->status==409 &&
          client.Get(stop)->status==204,"no device or tracks");
    auto volume=endpoint("music-volume");
    volume.resize(volume.rfind('/'));
    auto musicHas=[&](const std::string& value){return music.status().find(value)!=std::string::npos;};
    for (int level:{0,100,37}) {
        auto value=std::to_string(level);
        check(client.Get(volume+"/"+value)->status==204 && musicHas("\"volume\":"+value+","),
              "set music volume only");
    }
    for (auto invalid:{"","/","/101","/999","/-1","/0.5","/abc","/42x"})
        check(client.Post(volume+invalid)->status==400,"invalid endpoint volume");
    check(musicHas("\"volume\":37,") && remote.state().volume==22,"volume validation preserves both levels");
    std::ifstream input("tests/tone.mp3",std::ios::binary);
    std::string tone(std::istreambuf_iterator<char>{input},{});
    check(!tone.empty(),"tone fixture");
    check(upload("../A.mp3",tone)==400 && upload("A.wav",tone)==400,"safe names");
    check(upload("A.mp3","invalid audio")==415,"reject damaged upload");
    check(post("settings",std::string(2049,'x'))->status==413,"small settings body limit");
    check(upload("A.mp3",tone+tone)==204 && upload("A.mp3",tone)==409,"no replacement");
    check(upload("B & café.MP3",tone)==204,"unicode name");
    check(post("music","action=select&value=invalid")->status==400 &&
          post("music","action=repeat&value=invalid")->status==400,"invalid playback commands");
    check(post("music","action=play")->status==503,"no output");
    check(setting("musicVolume",101)==400 && setting("musicVolume",59)==204,"music volume");
    {
        Library reloaded(dir+"/music",dir+"/media");
        Music reopened(reloaded);
        check(reloaded.json().find("B & café.MP3")!=std::string::npos &&
              reopened.status().find(R"("playing":0)")!=std::string::npos,"saved music starts stopped");
    }
    checkMedia(remote,ytdlp,tone,get,post,list);
    auto movieId=std::to_string(movie);
    check(get("videos")->body.find(R"("title":"A Movie")")!=std::string::npos &&
          list()->body.find(R"("video":{"active":0)")!=std::string::npos,"video listing");
    check(post("video","action=play&id=99")->status==404 && post("video","action=play")->status==404 &&
          post("video","action=pause")->status==409 && post("video","action=dance")->status==400,"video validation");
    check(post("message","text=Hold&effect=smoke&seconds=60")->status==204 && setting("manual",1)==204,"burning wood");
    screen.power(false);
    waitFor([&]{return screen.asleep();},"sleep before the video");
    check(post("video","action=play&id="+movieId)->status==204 && video.active(),"play video");
    waitFor([&]{return !screen.asleep();},"a video wakes the display");
    auto before=remote.state();
    std::this_thread::sleep_for(50ms);
    auto after=remote.state();
    check(before.burn.fuel==after.burn.fuel && before.smoke.remaining==after.smoke.remaining,"a video holds the fire");
    check(post("video","action=seek&value=x")->status==400 && post("video","action=seek&value=30000")->status==204 &&
          post("video","action=pause")->status==204 &&
          list()->body.find(R"("video":{"active":1,"playing":0,"paused":1)")!=std::string::npos,"video controls");
    check(setting("videoVolume",101)==400 && setting("videoVolume",33)==204 &&
          list()->body.find(R"("volume":33,"duration":60,"elapsed":30.0)")!=std::string::npos,"video volume");
    check(post("video","action=stop")->status==204 && !video.active(),"stop video");
    std::this_thread::sleep_for(50ms);
    check(remote.state().burn.fuel<after.burn.fuel && setting("manual",0)==204 && post("clear")->status==204,
          "the fire continues after the video");
    auto shows=[&](const char* text){ return list()->body.find(text)!=std::string::npos; };
    check(client.Get("/slot.png")->status==200 && shows(R"("slot":{"open":0,"phase":"idle","at":0,"left":0,"credit":0)"),"slot machine");
    check(post("slot","action=spin&fruits=lemon&stake=1")->status==409 && post("slot","action=dance")->status==400 &&
          post("slot","action=credit&amount=50")->status==400 && post("slot","action=credit&amount=-100")->status==400 &&
          post("slot","action=credit&amount=100100")->status==400 && post("slot","action=credit")->status==400 &&
          post("slot","action=credit&amount=1000")->status==204 && shows(R"("credit":1000,)"),"add money");
    check(post("video","action=play&id="+movieId)->status==204 && post("slot","action=open")->status==409,
          "no slot machine during a video");
    check(post("video","action=stop")->status==204 && post("message","text=Hold&effect=smoke&seconds=60")->status==204 &&
          setting("manual",1)==204,"burning wood");
    screen.power(false);
    waitFor([&]{return screen.asleep();},"sleep before the slot machine");
    check(post("slot","action=open")->status==204 && slot.active(),"open the slot machine");
    waitFor([&]{return !screen.asleep();},"the slot machine wakes the display");
    before=remote.state();
    std::this_thread::sleep_for(50ms);
    after=remote.state();
    check(before.burn.fuel==after.burn.fuel && before.smoke.remaining==after.smoke.remaining,"the slot machine holds the fire");
    check(post("slot","action=select&fruits=cherry&stake=1")->status==400 && post("slot","action=select&fruits=lemon&stake=3")->status==400 &&
          post("slot","action=select&fruits=lemon,grapes,bell&stake=1")->status==400 &&
          post("slot","action=spin&fruits=&stake=1")->status==400 && post("slot","action=select&fruits=lemon,bell&stake=2")->status==204 &&
          shows(R"("stake":2,"volume":60,"fruits":["lemon","bell"])"),"select fruits");
    auto game=[&](const char* text){ return client.Get("/api/slot",headers)->body.find(text)!=std::string::npos; };
    check(client.Get("/api/slot")->status==401 && game(R"("phase":"idle")"),"slot status");
    check(post("slot","action=spin&fruits=lemon,bell&stake=2")->status==204 && game(R"("phase":"spin","at":0,"left":2400,"credit":600,)") &&
          game(R"("result":null)") && post("slot","action=spin&fruits=lemon&stake=1")->status==409 &&
          post("slot","action=hold&reel=0&on=1")->status==409,"spin without revealing the result");
    check(post("slot","action=hold&reel=3&on=1")->status==400 && post("slot","action=hold&reel=1")->status==400 &&
          post("slot","action=push")->status==400 && post("slot","action=push&taps=21")->status==400 &&
          post("slot","action=aim&power=101&angle=45")->status==400 && post("slot","action=throw&power=50&angle=5")->status==400 &&
          post("slot","action=move")->status==400 && post("slot","action=move&lane=4")->status==400 &&
          post("slot","action=move&lane=3")->status==409 && post("slot","action=push&taps=2")->status==409 && post("slot","action=shoo")->status==409 &&
          post("slot","action=take")->status==409 && post("slot","action=throw&power=50&angle=45")->status==409,"actions need their game");
    slotSeconds+=7;
    check(game(R"("phase":"show")") && game(R"("credit":1100,)") && post("slot","action=reset")->status==409,"win and a party game");
    slotSeconds+=5;
    check(game(R"("phase":"push")") && post("slot","action=push&taps=7")->status==204 && game(R"("pressure":70,)"),"push");
    slotSeconds+=14;
    check(game(R"("phase":"emperor")") && game(R"("credit":1100,)") && game(R"("prize":0,)"),"the triumph hides the prize");
    slotSeconds+=30;
    // Everything lands on the smallest number, so it is the golden egg: 10 times 400 C and the pot.
    check(game(R"("credit":5108,)") && game(R"("pot":0,)") && game(R"("egg":"golden","payout":4508})"),"the golden egg");
    slotRandom=3;
    check(post("slot","action=spin&fruits=lemon&stake=1")->status==204,"spin");
    slotSeconds+=14;
    check(game(R"("phase":"fry")") && post("slot","action=take")->status==204 && game(R"("phase":"prize")"),"fry");
    slotSeconds+=20;
    slotRandom=2;
    check(post("slot","action=credit&amount=1000")->status==204 && post("slot","action=spin&fruits=lemon&stake=1")->status==204,"spin for hens");
    slotSeconds+=16;
    check(game(R"("phase":"wheel")") && game(R"("spins":0,"points":0,)") && post("slot","action=push&taps=3")->status==409,"the wheel");
    slotSeconds+=14;
    check(game(R"("phase":"overrun")") && game(R"("spins":5,)") && game(R"("eggs":3,"basket":40,)") && game(R"("party":"overrun")") &&
          post("slot","action=push&taps=3")->status==204 && !game(R"("points":0,)"),"chicken overrun");
    slotSeconds+=60;
    // Everything on the largest number: a marked field, a surprise and the slaughterhouse.
    slotRandom=1000000;
    check(post("slot","action=hop")->status==409 && post("slot","action=spin&fruits=lemon&stake=1")->status==204 && game(R"("mini":"none")"),"spin for a quick game");
    slotSeconds+=7;
    check(game(R"("phase":"ready")") && game(R"("mini":"slaughter","picking":0,)") && game(R"("solo":0)"),"quick game");
    slotSeconds+=4;
    check(game(R"("phase":"slaughter")") && post("slot","action=hop")->status==204 && post("slot","action=move&lane=3")->status==409,"chop");
    slotSeconds+=60;
    // The slaughterhouse again, and then something else
    check(post("slot","action=spin&fruits=lemon&stake=1")->status==204,"spin for the next quick game");
    slotSeconds+=7;
    check(game(R"("mini":"slaughter")"),"twice in a row");
    slotSeconds+=60;
    check(post("slot","action=spin&fruits=lemon&stake=1")->status==204,"spin for the next quick game");
    slotSeconds+=16;
    check(game(R"("phase":"choir")") && game(R"("mini":"choir","picking":1,)") && game(R"("solo":1)") && post("slot","action=move&lane=0")->status==204 &&
          post("slot","action=move&lane=3")->status==409,"never three times, and a wrong note");
    slotSeconds+=2;
    check(game(R"("phase":"treat")") && !game(R"("treat":0,)"),"a small prize");
    slotSeconds+=60;
    // The other machine has the same money.
    check(post("slot","action=reset")->status==204 && post("slot","action=credit&amount=2000")->status==204 &&
          post("slot","action=bet&spot=17&amount=100")->status==409 && post("slot","action=roll")->status==409,"no chips on the slot machine");
    check(post("slot","action=open&machine=poker")->status==400 && post("slot","action=open&machine=roulette")->status==204 &&
          game(R"("credit":2000,)") && game(R"("machine":"roulette")") && post("slot","action=spin&fruits=lemon&stake=1")->status==409,"roulette");
    check(post("slot","action=roll")->status==400 && post("slot","action=bet&spot=38&amount=100")->status==400 && post("slot","action=bet&spot=17")->status==400 &&
          post("slot","action=bet&spot=17&amount=50")->status==400 && post("slot","action=bet&spot=17&amount=20100")->status==400 &&
          post("slot","action=bet&spot=00&amount=100")->status==204 && post("slot","action=bet&spot=red&amount=500")->status==204 &&
          game(R"("bets":{"00":100,"red":500},"total":600,)") && game(R"("credit":2000,)") && post("slot","action=bet&spot=17&amount=1500")->status==402,"chips");
    check(post("slot","action=wipe")->status==204 && game(R"("total":0,)") && post("slot","action=bet&spot=00&amount=100")->status==204 &&
          post("slot","action=bet&spot=red&amount=500")->status==204 && post("slot","action=roll")->status==204 && game(R"("phase":"roll")") &&
          game(R"("credit":1400,)") && game(R"("pocket":null)") && game(R"("result":null)") && post("slot","action=wipe")->status==409 &&
          post("slot","action=payout")->status==409,"the ball rolls and tells nothing");
    slotSeconds+=60;
    // The largest number is the double zero.
    check(game(R"("result":{"pocket":"00","payout":3600})") && game(R"("credit":5000,)") && game(R"("past":["00"])") &&
          post("slot","action=again")->status==204 && game(R"("total":600,)"),"double zero");
    check(post("slot","action=payout")->status==204 && game(R"("credit":0,)") && game(R"("credit":5000,"seated":0,)") &&
          post("slot","action=payout")->status==402 && post("slot","action=payin")->status==204 && game(R"("credit":5000,)") &&
          game(R"("credit":0,"seated":0,)") && post("slot","action=payin")->status==402,"pay out and in");
    check(post("slot","action=name&name=Berta")->status==204 && game(R"("name":"Berta")") && post("slot","action=name&name=")->status==400 &&
          post("slot","action=personal&on=1")->status==403 && client.Get("/api/accounts",headers)->status==403 && client.Get("/api/accounts")->status==401,
          "accounts need an admin");
    check(post("slot","action=open")->status==204 && game(R"("machine":"slot")"),"back to the slot machine");
    check(post("slot","action=reset")->status==204 && post("slot","action=spin&fruits=lemon&stake=1")->status==402,"no money");
    auto credit=endpoint("slot-credit"), hit=endpoint("slot-main"), one=endpoint("slot-1"), four=endpoint("slot-4");
    auto amount=[&](const char* credits) { return client.Get(credit.substr(0,credit.rfind('/')+1)+credits)->status; };
    check(credit.substr(credit.size()-5)=="/1000" && amount("0")==400 && amount("10")==400 && amount("150")==400 && amount("100100")==400 && amount("-5")==400 && amount("1.5")==400 &&
          amount("9999999")==400 && client.Get(credit.substr(0,credit.size()-5))->status==400 && amount("1200")==204 &&
          game(R"("credit":1200,)"),"add money by URL");
    check(client.Post(four)->status==204 && game(R"("fruits":["lemon","strawberry"])") && client.Get(four+"/1")->status==400 &&
          client.Get(one)->status==204 && game(R"("fruits":["strawberry"])") && client.Post(hit)->status==204 &&
          game(R"("phase":"spin")") && client.Get(hit)->status==409,"play by URL");
    check(post("slot","action=close")->status==204 && client.Get(four)->status==409 && post("video","action=play&id="+movieId)->status==204 &&
          client.Get(hit)->status==409 && !slot.active() && post("video","action=stop")->status==204,"a video keeps its place");
    screen.power(false);
    waitFor([&]{return screen.asleep();},"sleep before the button");
    check(client.Get(hit)->status==204 && slot.active(),"open by URL");
    waitFor([&]{return !screen.asleep();},"the button wakes the display");
    check(setting("slotVolume",101)==400 && setting("slotVolume",33)==204 && shows(R"("stake":1,"volume":33,)"),"slot volume");
    check(post("video","action=play&id="+movieId)->status==204 && !slot.active() && post("video","action=stop")->status==204,
          "a video closes the slot machine");
    check(post("slot","action=open")->status==204 && post("slot","action=close")->status==204 && !slot.active(),"close");
    std::this_thread::sleep_for(50ms);
    check(remote.state().burn.fuel<after.burn.fuel && setting("manual",0)==204 && post("clear")->status==204,
          "the fire continues after the slot machine");
    check(post("video","action=play&id="+movieId)->status==204 && post("video","action=delete&id="+movieId)->status==204 &&
          !video.active() && post("video","action=delete&id="+movieId)->status==404,"delete the open video");
    check(remote.state().crackle==16 && remote.state().volume==22,"quiet startup");
    check(shows(R"("app":{"version":"1.1.0","launch":")") && shows(R"("updated":0})"),"running version");
    install("echo broken; exit 1");
    check(shows(R"("updated":1})") && post("restart")->status==500,"a broken update");
    install("echo 'Fireplace \"1\"'");
    check(post("restart")->status==500,"an unexpected version");
    std::filesystem::remove(dir+"/tools/program");
    check(shows(R"("updated":0})") && post("restart")->status==500,"no program");
    std::this_thread::sleep_for(500ms);
    check(!remote.restarting(),"the fire goes on after a failed restart");
    install("echo Fireplace 1.1.9");
    auto again=post("restart");
    check(again->status==200 && again->body==R"({"version":"1.1.9"})" && !remote.restarting(),"answer before the restart");
    waitFor([&]{return remote.restarting();},"restart");
    auto dying=remote.state();
    dying.burn.manual=true;
    dying.burn.fuel=0.001;
    check(dying.crackleActivity()==1,"low fuel rounded a lit fire down to mute");
    dying.crackle=1;
    check(dying.crackleActivity()==1,"lowest slider setting with fuel remaining");
    dying.crackle=0;
    check(!dying.crackleActivity(),"muted fire has crackle");
    dying.crackle=100;
    dying.paused=true;
    check(!dying.crackleActivity(),"paused fire has crackle");
    dying.paused=false;
    dying.burn.advance(10,100,100,false);
    check(!dying.crackleActivity() && !dying.burn.power,"burned-out fire has crackle");
    dying.burn.addWood();
    check(dying.crackleActivity()==50,"one fresh log restores crackle");
    for (auto key:{"crackle","volume"}) {
        check(setting(key,-1)==400 && setting(key,101)==400,"reject invalid audio levels");
        check(setting(key,0)==204 && setting(key,100)==204,"full audio range");
    }
    check(setting("volume",36)==204 && remote.state().volume==36 &&
          remote.state().crackle==100,"independent volume");
    check(setting("fullscreen",2)==400,"invalid window mode");
    check(remote.syncWindow(true,true,2800,2) && list()->body.find(R"("fullscreen":1)")!=std::string::npos,
          "fullscreen at startup");
    auto diagnostics=list()->body;
    check(diagnostics.find(R"("crackleActivity":100)")!=std::string::npos &&
          diagnostics.find(R"("crackleQuietMs":2800)")!=std::string::npos &&
          diagnostics.find(R"("crackleRecoveries":2)")!=std::string::npos,"crackle diagnostics");
    check(setting("fullscreen",0)==204 && !remote.syncWindow(true,true),"windowed request");
    check(!remote.syncWindow(false,true),"windowed sync");
    remote.toggleFullscreen();
    check(remote.syncWindow(false,true),"keyboard fullscreen");
    check(!remote.syncWindow(false,false) && !remote.state().audioAvailable,"native mode and audio failure");
    check(setting("fullscreen",1)==204 && remote.syncWindow(false,true),"fullscreen request");
    check(client.Get(play)->status==204 && musicHas(R"("playing":1)") && musicHas(R"("position":0)"),
          "play via URL");
    check(client.Post(nextTrack)->status==204 && musicHas(R"("position":1)") && musicHas(R"("playing":1)"),
          "advance playback via URL");
    check(client.Post(stop)->status==204 && musicHas(R"("playing":0,"paused":0)"),"stop via URL");
    check(post("music","action=repeat&value=one")->status==204 &&
          post("music","action=play")->status==204 && setting("power",0)==204,"start music");
    check(list()->body.find(R"("playing":1)")!=std::string::npos && setting("power",1)==204,"independent playback");
    check(post("music","action=pause")->status==204 && post("music","action=stop")->status==204,"pause and stop");
    auto controls=list()->body;
    check(controls.find(R"("audioAvailable":1)")!=std::string::npos &&
          controls.find(R"("volume":36)")!=std::string::npos &&
          controls.find(R"("crackle":100)")!=std::string::npos,"remote sound controls");
    check(post("settings","name=heat&value=141")->status==400,"reject out of range");
    check(post("settings","name=heat&value=120")->status==204 && remote.state().heat==120,"intensity");
    remote.changeHeat(-10);
    check(state()->body.find("\"heat\":110")!=std::string::npos,"keyboard sync");
    remote.togglePause();

    std::string text(39,'x');
    text += "%C3%A9";
    auto message=[&](std::string body,std::string effect,std::string seconds) {
        return post("message","text="+body+"&effect="+effect+"&seconds="+seconds)->status;
    };
    check(message(text+"a","flames","2")==400,"41 characters");
    check(message("%ff","flames","2")==400 && message("+++","flames","2")==400,"invalid text");
    check(message(text,"bad","2")==400 && message(text,"smoke","0")==400,"invalid options");
    auto timed=[&](std::string params) {
        return post("message","text=Hello&effect=smoke&"+params)->status;
    };
    for (auto invalid : {"minutes=0","minutes=241","minutes=1.5","seconds=14401",
                         "minutes=1&seconds=1","minutes=5&frequency=0",
                         "minutes=1&frequency=101","minutes=1&frequency=no"})
        check(timed(invalid)==400,"reject invalid schedule");
    check(timed("minutes=240&frequency=100")==204 && remote.state().smoke.remaining>14399,
          "four-hour message");
    check(post("clear")->status==204,"clear first timer");
    check(timed("minutes=1&frequency=1")==204 && remote.state().smoke.remaining<=0.6f,
          "one percent schedule");
    std::this_thread::sleep_for(700ms);
    auto gap=state()->body;
    check(remote.state().smoke.message.empty() && gap.find("\"remaining\":0")==std::string::npos &&
          gap.find("\"frequency\":1}")!=std::string::npos,"schedule continues during gap");
    check(post("clear")->status==204 && state()->body.find("\"remaining\":0")!=std::string::npos,
          "clear during gap");
    for (auto style : {"flames","embers","smoke"}) {
        check(message(text,style,"1")==204,"40 characters");
        auto display=remote.state();
        auto expected=std::string(39,'x')+"é";
        check(display.flames.message+display.embers.message+display.smoke.message==expected,"visible");
        check(state()->body.find("xxx")==std::string::npos,"message exposure");
        check(post("clear")->status==204 && remote.state().smoke.message.empty(),"clear");
    }
    check(message("Hello","smoke","1")==204,"timed message");
    std::this_thread::sleep_for(1100ms);
    check(remote.state().smoke.message.empty(),"expiry while paused");
    check(timed("minutes=5")==204 && message("Second","embers","300")==204 &&
          message("Third","flames","300")==204 && message("Last","smoke","300")==204,"multi send");
    auto display=remote.state();
    check(display.smoke.message=="Hello" && display.embers.message=="Second" &&
          display.flames.message=="Third","independent effects");
    auto data=list()->body;
    auto id=data.substr(data.find(R"("id":)",data.find(R"("messages":)"))+5);
    id=id.substr(0,id.find(','));
    check(data.find("queued")!=std::string::npos && data.find("Hello")!=std::string::npos,"manager");
    check(post("manage","id="+id+"&action=pause")->status==204 &&
          remote.state().smoke.message=="Last","pause one");
    check(timed("minutes=4&id="+id)==204 && list()->body.find("paused")!=std::string::npos,"edit paused");
    check(post("manage","id="+id+"&action=resume")->status==204,"resume");
    check(post("manage","id="+id+"&action=unknown")->status==400,"bad action");
    post("pin");
    auto second=post("login","pin="+remote.state().pin);
    auto saved=headers;
    headers={{"X-Fireplace","1"},{"Authorization","Bearer "+second->body.substr(10,64)}};
    check(list()->status==200 && list()->body.find(R"("text")")==std::string::npos,"private messages");
    check(timed("minutes=4&id="+id)==403,"private edit");
    headers=saved;
    check(post("manage","id="+id+"&action=remove")->status==204,"remove one");
    check(timed("minutes=2&id="+id)==404 && remote.state().smoke.message=="Last","stale edit");
    check(post("clear")->status==204 && list()->body.find(R"("messages":[])")!=std::string::npos,"clear all");
    check(post("logout")->status==204 && state()->status==401,"logout");
    post("pin");
    for (int i=0;i<4;++i) check(post("login","pin=0")->status==401,"bad PIN count");
    check(post("login","pin=0")->status==429 && post("pin")->status==429,"cooldown");
    std::cout<<"Remote checks passed.\n";
}
