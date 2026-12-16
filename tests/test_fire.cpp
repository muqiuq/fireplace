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
    check(burn.addWood() && burn.power && burn.fuel==0.25 && burn.count()==1,"relight one log");
    Fire fire;
    burn.advance(15,100,100,false);
    fire.setBurn(burn);
    fire.advance();
    for (auto log:fire.wood().logs) check(log.age==1 && log.top(log.x)==0,"spent log");
    burn.addWood();
    fire.setBurn(burn);
    fire.advance();
    check(fire.wood().logs[2].age==0 && fire.wood().logs[0].age==1,"only the new log appears");
    burn.advance(6,100,100,false);
    auto remaining=burn.pieces[2].remaining;
    for (int i=2;i<=5;++i) check(burn.addWood() && burn.count()==i,"fill stack");
    check(burn.pieces[2].remaining==remaining && burn.pieces[2].seconds==6,"refreshed an older log");
    double total=burn.fuel;
    check(!burn.addWood() && burn.sinceDust==0 && burn.fuel==total && burn.count()==5,"sawdust capacity");
    burn.advance(30,100,100,true);
    check(burn.sinceDust==0 && burn.fuel==total,"paused effects");
    burn.advance(48,100,100,false);
    check(burn.count()==4 && burn.addWood() && burn.pieces[2].seconds==0,"reuse spent position");
    burn.advance(1000,100,100,false);
    check(!burn.power && !burn.count() && !burn.fuel,"complete burn after refilling");
}

void checkFlare() {
    Burn burn;
    burn.manual=true;
    Fire fire;
    auto advance=[&](int frames) {
        for (int i=0;i<frames;++i) {
            burn.advance(Fire::step,100,100,false);
            fire.setBurn(burn);
            fire.advance();
        }
        const auto& field=fire.texture();
        int energy=0;
        for (size_t i=0;i<field.size();i+=4) energy+=field[i]+field[i+1]+field[i+2];
        return energy;
    };
    int baseline=advance(90);
    check(burn.count()==4 && burn.addWood(),"fifth log");
    int dip=advance(78);
    float age=fire.wood().logs[4].age;
    check(age<0.01f && dip<baseline*0.75,"fresh wood and reduced draft");
    int rise=advance(252);
    check(fire.wood().logs[4].age>age && rise>baseline,"wood catching fire");
    int settled=advance(630);
    check(settled<rise,"fire failed to settle");
    check(!burn.addWood(),"sawdust at five logs");
    int peak=advance(54);
    check(peak>settled*1.4 && fire.sparks().size()<=128,"sawdust surge");
    check(advance(150)<peak*0.8 && burn.count()==5 && fire.heat()==1,"flare persisted");
}

void checkChemistry() {
    check(Chemistry::find("copper")==3 && Chemistry::find("gold")<0,"chemical names");
    Chemistry c;
    check(c.empty() && c.room()==5 && !c.add(3,0) && !c.add(7,1),"invalid throws");
    check(c.add(3,3)==3 && c.add(0,4)==2 && !c.add(1,1) && c.used()==5,"shared capacity");
    check(std::abs(c.charges[0].x-c.charges[3].x)>200 && c.strength(3)==1,"separate landing spots");
    c.advance(60,100);
    check(std::abs(c.charges[3].scoops-2.5)<1e-9 && c.room()==1,"partly spent scoops keep their place");
    check(std::abs(c.secondsLeft(3,100,100)-300)<1e-6 && std::abs(c.secondsLeft(3,125,120)-200)<1e-6,
          "time left follows heat and speed");
    c.advance(165,100);
    check(c.strength(0)>0.2f && c.strength(0)<0.8f && c.strength(3)==1,"color fades at the end");
    c.advance(15,100);
    check(c.strength(0)==0 && c.charges[0].scoops==0 && c.used()==1,"charge burned off");
    float spot=c.charges[3].x;
    unsigned serial=c.charges[3].serial;
    check(c.add(3,1)==1 && c.charges[3].x==spot && c.charges[3].serial==serial+1,"another throw keeps the spot");
    c.clear();
    check(c.empty() && c.room()==5,"clean up");

    Chemistry full;
    full.add(2,5);
    full.advance(599,100);
    check(full.strength(2)>0,"ten minutes of color");
    full.advance(1,100);
    check(full.empty(),"five scoops last ten minutes");
    Chemistry hot;
    hot.add(2,5);
    hot.advance(430,140);
    check(hot.empty(),"heat burns chemicals faster");
    Chemistry spread;
    for (int k=0;k<Chemistry::kinds;++k) spread.add(k,1);
    for (int a=0;a<Chemistry::kinds;++a)
        for (int b=a+1;b<Chemistry::kinds;++b)
            check(std::abs(spread.charges[a].x-spread.charges[b].x)>100,"colors spread across the bed");
}

void checkPassiveDye() {
    Fire plain, colored;
    Chemistry chemistry;
    for (int k=0;k<Chemistry::kinds;++k) chemistry.add(k,1);
    colored.setChemistry(chemistry);
    bool sparked=false;
    for (int i=0;i<600;++i) {
        plain.advance();
        colored.advance();
        sparked|=!colored.colorSparks().empty();
        check(colored.colorSparks().size()<=48,"colored spark limit");
    }
    auto same=[&] {
        const auto& a=plain.sparks();
        const auto& b=colored.sparks();
        if (a.size()!=b.size() || plain.texture()!=colored.texture()) return false;
        for (size_t i=0;i<a.size();++i)
            if (a[i].x!=b[i].x || a[i].y!=b[i].y || a[i].life!=b[i].life || a[i].cinder!=b[i].cinder)
                return false;
        return true;
    };
    check(same(),"chemicals changed the flames or sparks");
    check(!plain.tinted() && colored.tinted() && sparked,"colored flames");
    const auto* tint=colored.tint();
    const auto& gas=colored.texture();
    int burning=0, covered=0, red=0, blue=0;
    for (int i=0;i<Fire::width*Fire::height;++i) {
        if (gas[4*i]+gas[4*i+1]+gas[4*i+2]>150) {
            ++burning;
            if (tint[4*i+3]>40) ++covered;
        }
        if (tint[4*i+3]>60 && tint[4*i]>2*tint[4*i+2]) ++red;
        if (tint[4*i+3]>60 && tint[4*i+2]>2*tint[4*i]) ++blue;
    }
    check(burning>500 && covered>burning/2,"color follows the flames");
    check(red>200 && blue>200,"separate colors instead of a blend");
    chemistry.clear();
    colored.setChemistry(chemistry);
    for (int i=0;i<300;++i) {
        plain.advance();
        colored.advance();
    }
    check(!colored.tinted() && same(),"clean up restores the natural fire");

    Fire still;
    still.setSparks(0);
    Chemistry one;
    one.add(3,2);
    still.setChemistry(one);
    for (int i=0;i<120;++i) {
        still.advance();
        check(still.colorSparks().empty(),"colored sparks follow the slider");
    }
    check(still.tinted(),"color without sparks");
}

int main() {
    checkChemistry();
    checkPassiveDye();
    checkBurn();
    checkFlare();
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
