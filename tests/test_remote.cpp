#include "remote.hpp"
#include "vendor/httplib.h"

#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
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
    Remote remote("assets/",18080,1.0f,true);
    httplib::Client client(remote.address());
    httplib::Headers headers={{"X-Fireplace","1"}};
    auto post=[&](std::string path,std::string form="") {
        return client.Post("/api/"+path,headers,form,"application/x-www-form-urlencoded");
    };
    auto state=[&] {return client.Get("/api/state",headers);};
    check(client.Get("/")->status==200,"remote page");
    check(remote.state().pin.empty(),"unrequested PIN");
    auto list=[&]{return client.Get("/api/messages",headers);};
    check(list()->status==401 && post("manage","id=1&action=pause")->status==401,"message access");
    check(client.Post("/api/pin","","application/x-www-form-urlencoded")->status==403,"missing request header");
    check(state()->status==401 && post("settings","name=heat&value=130")->status==401,"unauthorized settings");
    check(post("message","text=test&effect=flames&seconds=1")->status==401,"unauthorized message");
    auto response=post("pin");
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
    auto setting=[&](std::string name,int value) {
        return post("settings","name="+name+"&value="+std::to_string(value))->status;
    };
    check(remote.state().crackle==16 && remote.state().volume==22,"quiet startup");
    for (auto key:{"crackle","volume"}) {
        check(setting(key,-1)==400 && setting(key,101)==400,"reject invalid audio levels");
        check(setting(key,0)==204 && setting(key,100)==204,"full audio range");
    }
    check(setting("volume",36)==204 && remote.state().volume==36 &&
          remote.state().crackle==100,"independent volume");
    check(setting("fullscreen",2)==400,"invalid window mode");
    check(remote.syncWindow(true,true) && list()->body.find(R"("fullscreen":1)")!=std::string::npos,
          "fullscreen at startup");
    check(setting("fullscreen",0)==204 && !remote.syncWindow(true,true),"windowed request");
    check(!remote.syncWindow(false,true),"windowed sync");
    remote.toggleFullscreen();
    check(remote.syncWindow(false,true),"keyboard fullscreen");
    check(!remote.syncWindow(false,false) && !remote.state().audioAvailable,"native mode and audio failure");
    check(setting("fullscreen",1)==204 && remote.syncWindow(false,true),"fullscreen request");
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
    auto id=data.substr(data.find(R"("id":)")+5);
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
