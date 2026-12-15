#include "fire.hpp"
#include "burn.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void checkWood() {
    hearth::Stack stack;
    stack.update(0);
    auto start = stack.logs;
    std::array<bool,4> settled{};
    for (int tick=1; tick<=20*60*60; ++tick) {
        auto previous=stack.logs;
        stack.update(tick/60.0);
        for (int j=0; j<4; ++j) {
            const auto& log=stack.logs[j];
            const auto& old=previous[j];
            check(log.age>=old.age && log.age<1, "wood regenerated");
            check(log.atlasY==start[j].atlasY && log.length==start[j].length, "log swapped");
            check(std::abs(log.x-start[j].x)<5, "log slid across the coals");
            for (float side : {-0.5f,0.5f}) {
                float before=old.y+side*old.sine*old.length;
                float after=log.y+side*log.sine*log.length;
                check(after<=before+0.0001f && after>=before-2.0f, "lift or jump");
                if (before-after>0.1f) settled[j]=true;
                if (side*log.sine<0) {
                    float anchor=start[j].x+side*start[j].cosine*start[j].length;
                    check(std::abs(log.x+side*log.cosine*log.length-anchor)<0.001f,
                          "lower contact slid");
                }
            }
        }
        if (tick%60==0)
            for (int x=0; x<hearth::width; x+=20)
                for (int layer=0; layer<3; ++layer) {
                    float y=stack.sourceHeight(layer,x);
                    check(y>0 && y<hearth::height, "invalid flame source");
                }
    }
    stack.update(86400);
    for (int j=0; j<4; ++j) {
        const auto& log=stack.logs[j];
        check(settled[j], "missing wood collapse");
        check(log.top(log.x)<start[j].top(start[j].x)-15, "wood failed to shrink");
        check(log.top(log.x)>90 && log.y>50, "long burn lost the stack");
    }
}

void checkBurn() {
    Burn burn;
    burn.minutes=1;
    burn.advance(600,100,100,false);
    check(burn.power && burn.fuel==1,"continuous burn");
    burn.manual=true;
    burn.advance(30,100,100,false);
    check(burn.fuel==0.5,"full load duration");
    burn.advance(180,100,100,true);
    burn.power=false;
    check(burn.advance(10,100,100,false)==0 && burn.fuel==0.5,"save wood when paused or off");
    burn.power=true;
    check(burn.advance(80,125,120,false)==20 && !burn.power && !burn.fuel,"burn out");
    burn.advance(1000,100,100,false);
    check(!burn.power && !burn.fuel,"no automatic reload");
    burn.addWood();
    check(burn.power && burn.fuel==1 && burn.loads==1,"relight");
    Fire fire;
    fire.setFuel(0);
    fire.advance();
    for (auto log:fire.wood().logs) check(log.age==1 && log.top(log.x)==0,"spent log");
    fire.addWood();
    fire.setFuel(1);
    fire.advance();
    check(fire.wood().logs[0].age<0.5f,"fresh wood");
}

int main() {
    checkBurn();
    checkWood();
    Fire fire;
    fire.setHeat(0);
    check(fire.heat() == 0.5f, "lower heat bound");
    fire.setHeat(42);
    check(fire.heat() == 1.4f, "upper heat bound");
    fire.setHeat(1);
    std::array<int,4> totals{};
    for (int i = 0; i < 180; ++i) {
        fire.advance();
        check(fire.sparks().size() <= 128, "particle limit");
        for (auto s : fire.sparks())
            check(std::isfinite(s.x) && std::isfinite(s.y) && s.life > 0, "spark state");
    }
    auto frame = fire.texture();
    for (std::size_t i=0; i<frame.size(); ++i) totals[i%4] += frame[i];
    for (int sum : totals) check(sum > 1000, "inactive layer");
    check(std::abs(fire.seconds()-3.0) < 0.0001, "simulation time drift");
    Fire cooler = fire;
    cooler.setHeat(0.5f);
    for (int i = 0; i < 75; ++i) {
        fire.advance();
        cooler.advance();
    }
    check(fire.wood().logs[0].age > cooler.wood().logs[0].age, "heat should affect burn rate");
    auto& hot = fire.texture();
    auto& cold = cooler.texture();
    check(hot != frame, "stationary fire");
    int difference = 0;
    for (std::size_t i=0; i<hot.size(); i+=4) difference += hot[i] - cold[i];
    check(difference > 5000, "heat control");
    bool fell=false;
    for (int i=0; i<360; ++i) {
        fire.advance();
        for (const auto& s : fire.sparks()) if (s.cinder) {
            check(s.y>=8, "cinder below ash");
            if (s.vy<-0.5f) fell=true;
        }
    }
    check(fell, "no falling cinders");
    std::cout << "Fire simulation tests passed.\n";
}
