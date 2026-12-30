#include "purses.hpp"
#include "slot.hpp"
#include "visits.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <deque>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <regex>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

namespace {
using namespace std::chrono_literals;
using Slot=SlotMachine;
using Phase=Slot::Phase;
using Party=Slot::Party;
using Laid=Slot::Laid;
using Mini=Slot::Mini;
namespace fs=std::filesystem;

void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
}

// Fixed "random" numbers and a clock that only moves when told to.
struct Bench {
    std::deque<int> numbers;
    Slot::Clock::time_point time{1h};
    Slot::Options options() {
        return {[this](int n) {
            if (numbers.empty()) return 0;
            int value=numbers.front();
            numbers.pop_front();
            check(value<n,"scripted number out of range");
            return value;
        },[this]{ return time; },{},{}};
    }
    void wait(double seconds) {
        time+=std::chrono::duration_cast<Slot::Clock::duration>(std::chrono::duration<double>(seconds));
    }
};

const unsigned lemon=1, bell=16;
// Positions on the reels
constexpr int feather=0, egg=1, hen=2, pan=3, sling=4, corn=6;
bool has(Slot& m,const std::string& text) { return m.status().find(text)!=std::string::npos; }

// One game whose light moves to a field and whose reels stop as told.
struct Table {
    Bench b;
    Slot m;
    explicit Table(int money=100000) : m({},b.options()) {
        check(m.credit(money)==204,"credit");
        m.open();
        check(m.select(lemon,1)==204,"select");
    }
    Slot::View now() { return *m.view(); }
    void spin(int field,std::array<int,3> first,std::array<int,3> second={feather,egg,pan},unsigned picks=lemon,int stake=1) {
        int steps=((field-now().light)%20+20)%20;
        b.numbers={steps,first[0],first[1],first[2],second[0],second[1],second[2]};
        check(m.spin(picks,stake)==204 && b.numbers.empty(),"spin");
    }
    // To the start of a quick game, which comes at most twice in a row.
    int last=0, before=0;
    void quick(Mini kind,std::array<int,3> reels={feather,egg,pan}) {
        int steps=((4-now().light)%20+20)%20, next=int(kind)-1;
        if (last && last==before) next=(int(kind)-1-last+Slot::minis)%Slot::minis;
        check(next<(last && last==before ? Slot::minis-1 : Slot::minis),"the same game three times");
        before=last;
        last=int(kind);
        b.numbers={steps,reels[0],reels[1],reels[2],feather,egg,pan,19,0,0,next};
        check(m.spin(lemon,1)==204 && b.numbers.empty(),"spin");
        check(now().marks>>4&1 && now().mini==Mini::None && has(m,"\"mini\":\"none\""),"only the marks are visible");
        b.wait(6.51);
        check(now().phase==Phase::Ready && now().mini==kind,"a marked field starts a quick game");
        b.wait(3.38);
    }
    // To the start of the party game.
    void party(int symbol) {
        spin(4,{symbol,symbol,symbol});
        b.wait(6.51);
        check(now().phase==Phase::Show,"the reels start a party game");
        b.wait(1.8);
        check(now().phase==Phase::Intro,"intro");
        b.wait(2.79);
    }
};

void rules() {
    check(std::count(Slot::ring.begin(),Slot::ring.end(),int(Slot::Carmelo))==2,"two chickens on the ring");
    for (int fruit=Slot::Lemon; fruit<=Slot::Bell; ++fruit)
        check(std::count(Slot::ring.begin(),Slot::ring.end(),fruit)==3,"three of each fruit");
    for (int s:{Slot::Egg,Slot::Pan,Slot::Sling,Slot::Corn,Slot::Hen})
        check(std::count(Slot::strip.begin(),Slot::strip.end(),s)==3,"three of each prize on a reel");
    Bench closed;
    Slot shut({},closed.options());
    check(!shut.active() && !shut.view() && shut.spin(lemon,1)==409 && shut.select(lemon,1)==409 && shut.hold(0,true)==409 &&
          shut.take()==409 && shut.push(1)==409 && !shut.press(Slot::Key::Main),"closed machine");
    check(shut.credit(50)==400 && shut.credit(150)==400 && shut.credit(0)==400 && shut.credit(-100)==400 &&
          shut.credit(100100)==400 && shut.credit(1000)==204,"credit validation");

    Table t(1000);
    auto& m=t.m;
    check(m.spin(0,1)==400 && m.spin(7,1)==400 && m.spin(32,1)==400 && m.spin(lemon,3)==400,"bet validation");
    t.spin(1,{feather,egg,pan},{feather,egg,pan},lemon|bell,5);
    auto v=t.now();
    check(v.phase==Phase::Spin && v.credit==0 && v.cost==1000 && !v.landed && !v.payout && v.pot==20,"the result stays hidden");
    check(has(m,"\"credit\":0,") && has(m,"\"won\":0,") && has(m,"\"result\":null") && has(m,"\"left\":2400") &&
          has(m,R"("reels":[{"symbol":null,"held":0},{"symbol":null)"),"status hides the result");
    check(m.spin(lemon,1)==409 && m.select(lemon,1)==409 && m.reset()==409 && m.credit(1000)==204,"one spin at a time");
    t.b.wait(6.49);
    check(t.now().phase==Phase::Spin && t.now().credit==1000 && has(m,"\"won\":0,"),"still spinning");
    t.b.wait(0.02);
    v=t.now();
    check(v.phase==Phase::Idle && v.won && v.payout==1250 && v.credit==2250 && v.landing==Slot::Lemon && v.light==1 &&
          has(m,R"("result":{"field":"lemon","three":null,"party":null,"egg":null,"payout":1250})") &&
          v.message=="You win 1’250 C!","a picked fruit pays 2.5 times the stake");

    auto play=[&](int field) { t.spin(field,{feather,egg,pan}); t.b.wait(6.6); return t.now(); };
    int before=t.now().credit;
    check(play(5).credit==before && t.now().landing==Slot::Cherry,"the cherry returns the price");
    check(play(19).credit==before-100 && t.now().landing==Slot::Rotten,"rotten egg");
    check(play(6).credit==before-200 && !t.now().payout && t.now().losses==2,"another fruit loses");
    v=play(15);
    check(v.phase==Phase::Fox && v.credit==before-300 && m.spin(lemon,1)==409,"the fox arrives");
    check(m.shoo()==204 && m.shoo()==204 && t.now().shooed>=0,"shoo");
    t.b.wait(2.5);
    v=t.now();
    check(v.phase==Phase::Idle && v.credit==before-250 && v.payout==50 && m.shoo()==409,"the fox drops half the price once");
    play(15);
    t.b.wait(2.5);
    check(t.now().credit==before-350,"nobody shooed the fox");

    m.digit(4);
    m.digit(0);
    check(t.now().picks==bell && t.now().cost==100,"digits pick fruits");
    check(m.digit(1)==204 && t.now().picks==(bell|2) && m.digit(2)==204 && t.now().picks==4 && m.digit(1)==204 &&
          t.now().picks==6 && m.digit(5)==400 && m.digit(-1)==400,"a third fruit replaces the others");
    for (int i=0; i<3; ++i) check(m.press(Slot::Key::Right),"stake");
    check(t.now().stake==5 && t.now().cost==1000 && !m.press(Slot::Key::Up),"stake");
    check(m.reset()==204 && t.now().credit==0 && !t.now().ready && t.now().pot>0 && m.press(Slot::Key::Main) &&
          t.now().phase==Phase::Idle && m.spin(lemon,1)==402,"not enough money");
}

void reels() {
    Table t;
    auto& m=t.m;
    // A pair is held by itself, and the player may change that.
    t.spin(4,{egg,feather,egg},{pan,corn,sling});
    check(m.hold(0,true)==409,"no holding while the reels turn");
    t.b.wait(1.5);
    auto v=t.now();
    check(!v.reels[0].moving && v.reels[0].symbol==Slot::Egg && v.reels[0].position==egg && v.reels[1].moving && v.reels[2].moving,
          "the reels stop one by one");
    t.b.wait(1);
    v=t.now();
    check(v.choosing && v.reels[0].held && !v.reels[1].held && v.reels[2].held && has(m,"\"choosing\":1"),"a pair is held");
    check(m.hold(3,true)==400 && m.hold(0,false)==204 && m.hold(1,true)==204,"hold");
    m.digit(2);
    v=t.now();
    check(!v.reels[0].held && v.reels[1].held && !v.reels[2].held,"the player decides");
    t.b.wait(2.6);
    v=t.now();
    check(!v.choosing && v.reels[0].moving && !v.reels[1].moving && v.reels[2].moving && m.hold(0,true)==409,"the others turn again");
    t.b.wait(1.5);
    v=t.now();
    check(v.reels[0].symbol==Slot::Pan && v.reels[1].symbol==Slot::Feather && v.reels[2].symbol==Slot::Sling && v.three<0,"final reels");
    // The next game starts where this one stopped.
    t.spin(4,{corn,corn,feather},{feather,feather,corn});
    check(t.now().reels[0].position==pan && t.now().reels[1].position==feather,"reels continue");
    t.b.wait(6.6);
    v=t.now();
    check(v.three==Slot::Corn && v.payout==150 && v.message=="You win 150 C!","three corn pay 1.5 times the price");
    t.spin(1,{corn,corn,corn});
    t.b.wait(3);
    check(!t.now().choosing && m.hold(0,false)==409,"three equal reels stay");
    t.b.wait(4);
    check(t.now().payout==400 && t.now().phase==Phase::Idle,"fruit and corn add up");
    t.spin(4,{feather,feather,feather});
    t.b.wait(6.6);
    check(t.now().naked && !t.now().payout,"three feathers");
    t.spin(4,{feather,egg,pan});
    check(t.now().naked,"naked in the next game");
    t.b.wait(6.6);
    check(!t.now().naked,"dressed again");
    // Carmelo on the ring is wild in the next game only.
    t.spin(0,{feather,egg,pan});
    check(!t.now().wild,"Carmelo waits for the light");
    t.b.wait(6.6);
    check(t.now().wild && t.now().reels[1].symbol==Slot::Carmelo,"Carmelo sits down");
    t.spin(4,{corn,feather,pan},{egg,egg,corn});
    t.b.wait(2.5);
    v=t.now();
    check(v.wild && v.reels[1].held && v.reels[0].held && !v.reels[2].held && m.hold(1,false)==409,"he can't be moved");
    t.b.wait(4.1);
    check(t.now().three==Slot::Corn && t.now().payout==150,"he counts as corn");
    t.spin(4,{feather,egg,pan});
    check(!t.now().wild,"once only");
}

void pairs() {
    Table t;
    auto& m=t.m;
    t.spin(4,{egg,feather,egg},{pan,corn,sling});
    t.b.wait(6.49);
    check(t.now().pair<0 && !t.now().payout,"the pair waits for the light");
    t.b.wait(.02);
    auto v=t.now();
    check(v.pair==Slot::Egg && v.payout==10 && v.phase==Phase::Idle && !v.losses && v.message=="A pair! 10 C of chicken feed","a pair pays a little");
    t.spin(4,{feather,feather,pan},{feather,feather,pan});
    t.b.wait(6.6);
    check(t.now().pair<0 && !t.now().payout,"feathers are worth nothing");
    t.spin(1,{egg,feather,egg},{pan,corn,sling});
    t.b.wait(6.6);
    check(t.now().payout==260 && t.now().message=="You win 260 C!","fruit and pair add up");
    t.spin(0,{feather,egg,pan});
    t.b.wait(6.6);
    t.spin(4,{pan,feather,sling},{pan,feather,feather});
    t.b.wait(6.6);
    check(t.now().pair==Slot::Pan && t.now().payout==10,"Carmelo makes a pair with anything");
    // Six marks, and the light stops on one of them exactly when a quick game follows.
    std::mt19937 rng(5);
    Bench b;
    auto options=b.options();
    options.random=[&](int n) { return int(rng()%unsigned(n)); };
    Slot lively({},options);
    lively.credit(100000);
    lively.open();
    std::set<int> kinds, fields, surprises;
    int quick=0, last=0, row=0, longest=0;
    for (int i=0; i<800; ++i) {
        check(lively.spin(lemon,1)==204,"spin");
        auto marks=lively.view()->marks;
        surprises.insert(int(lively.view()->surprise));
        check(__builtin_popcount(marks)==Slot::marked,"five marks");
        for (int k=0; k<20; ++k) if (marks>>k&1) fields.insert(k);
        b.wait(6.5);
        if (lively.view()->phase==Phase::Fox) b.wait(2.5);
        v=*lively.view();
        check(v.marks==marks && (marks>>v.light&1)==(v.phase==Phase::Ready),"a mark means a game");
        if (v.phase==Phase::Ready) {
            ++quick;
            row=int(v.mini)==last ? row+1 : 1;
            longest=std::max(longest,row);
            last=int(v.mini);
            kinds.insert(last);
        }
        b.wait(150);
        check(lively.view()->phase==Phase::Idle,"every game ends by itself");
    }
    check(kinds.size()==size_t(Slot::minis) && fields.size()==20 && surprises.size()==9 && quick>150 && quick<235,"all quick games and surprises");
    check(longest==2,"never more than twice in a row");
    // Nonsense never changes a result.
    for (int kind=0; kind<9; ++kind) {
        t.b.numbers={(24-t.now().light)%20,egg,feather,egg,pan,corn,sling,0,0,kind ? kind+7 : 0};
        check(m.spin(lemon,1)==204 && int(t.now().surprise)==kind,"surprise");
        t.b.wait(6.6);
        check(t.now().payout==10 && t.now().phase==Phase::Idle,"only nonsense");
    }
}

void whack() {
    Table t;
    auto& m=t.m;
    t.quick(Mini::Whack);
    int before=t.now().credit;
    // Lane 2 is a fox, lane 3 Carmelo, lane 4 a fox. Then six times Carmelo.
    t.b.numbers={1,1, 0,0, 0,1};
    t.b.wait(.03);
    auto v=t.now();
    check(v.phase==Phase::Whack && v.picking && v.pops[0].lane==1 && v.pops[0].fox && !v.pops[1].fox && v.pops[2].lane==3,"whack");
    check(m.move(4)==400 && m.move(1)==204 && t.now().hits==0,"nobody there yet");
    t.b.wait(.8);
    check(m.move(0)==204 && t.now().hits==0 && m.move(1)==204 && t.now().hits==1 && m.move(1)==204 && t.now().hits==1 &&
          t.now().pops[0].hit>.6 && has(m,"\"phase\":\"whack\"") && has(m,"\"hits\":1,"),"one fox, one hit");
    t.b.wait(.8);
    m.digit(2);
    check(t.now().hits==0,"never Carmelo");
    t.b.wait(.8);
    m.digit(3);
    check(t.now().hits==1 && t.now().credit==before && m.hop()==409 && m.push(1)==409,"the next fox");
    t.b.wait(6);
    v=t.now();
    check(v.phase==Phase::Treat && v.treatTenths==1 && v.treat==10 && v.credit==before+10 && v.message=="1 fox! 10 C","a small prize");
    t.b.wait(2.9);
    v=t.now();
    check(v.phase==Phase::Idle && v.payout==10 && has(m,R"("party":null,"egg":null,"payout":10)"),"back to the board");
    t.quick(Mini::Race);
    t.b.wait(20);
    t.quick(Mini::Whack);
    for (int i=0; i<9; ++i) { t.b.numbers.push_back(0); t.b.numbers.push_back(3); }
    t.b.wait(.03);
    for (const auto& pop:t.now().pops) {
        t.b.wait(pop.at+.3-t.now().at);
        m.move(pop.lane);
    }
    check(t.now().hits==9,"nine foxes");
    t.b.wait(3);
    check(t.now().treat==50,"half a tenth for each");
}

void race() {
    Table t;
    auto& m=t.m;
    for (int bet:{2,0}) {
        if (bet==0) { t.quick(Mini::Whack); t.b.wait(20); }
        t.quick(Mini::Race);
        int before=t.now().credit;
        t.b.numbers={3,2,1,100,400,700,900};                // They finish in the order of their numbers
        t.b.wait(.03);
        check(t.now().phase==Phase::Race && t.now().picking && t.b.numbers.empty() && m.press(Slot::Key::Right) && t.now().lane==1 &&
              m.move(bet)==204 && t.now().lane==bet && t.now().left>11.9,"bet on a hen");
        t.b.wait(3.9);
        check(t.now().run==std::array<double,4>{} && has(m,"\"picking\":1"),"nobody starts early");
        t.b.wait(.2);
        check(!t.now().picking && m.move(1)==409 && m.push(2)==204 && m.press(Slot::Key::Main),"bets are closed, cheers are not");
        std::array<double,4> last{};
        std::set<long> leaders;
        std::vector<int> finish;
        while (t.now().phase==Phase::Race) {
            auto v=t.now();
            for (size_t i=0; i<4; ++i) check(v.run[i]>=last[i]-1e-9 && v.run[i]<1.121,"hens run forwards");
            for (int i=0; i<4; ++i) if (v.run[size_t(i)]>=1 && last[size_t(i)]<1) finish.push_back(i);
            check(!v.place && v.credit==before,"the result stays hidden");
            last=v.run;
            if (v.at>5 && v.at<8.5) leaders.insert(std::max_element(last.begin(),last.end())-last.begin());
            t.b.wait(.05);
        }
        check(finish==std::vector<int>{0,1,2,3} && leaders.size()>1,"an exciting race");
        auto v=t.now();
        check(v.phase==Phase::Treat && v.place==bet+1 && v.treat==(bet ? 10 : 80) && v.credit==before+v.treat,"race prize");
        t.b.wait(3);
    }
}

void buckets() {
    Table t;
    auto& m=t.m;
    for (int round=0; round<3; ++round) {
        t.quick(Mini::Buckets);
        int before=t.now().credit;
        t.b.numbers={2, 2,0, 3,0, 0,1, 1,1, 2,2, 0,2};
        t.b.wait(.03);
        auto v=t.now();
        check(v.phase==Phase::Buckets && v.under==2 && !v.picking && m.move(1)==409 && t.b.numbers.empty(),"watch him");
        std::array<double,4> last=v.bucket;
        for (int i=0; i<520; ++i) {
            t.b.wait(.01);
            v=t.now();
            for (size_t k=0; k<4; ++k) check(std::abs(v.bucket[k]-last[k])<.25,"buckets never jump");
            last=v.bucket;
        }
        t.b.wait(.1);
        v=t.now();
        check(v.picking && v.under==-1 && has(m,"\"picking\":1"),"he hides");
        std::set<long> places;
        for (double x:v.bucket) places.insert(std::lround(x));
        check(places.size()==4,"one bucket on every place");
        int home=int(std::lround(v.bucket[2]));
        if (round<2) check(m.move(round ? (home+1)%4 : home)==204,"choose");
        else t.b.wait(5);
        v=t.now();
        check(v.phase==Phase::Treat && v.under==2 && v.treat==(round ? 10 : 50) && v.credit==before+v.treat,"bucket prize");
        t.b.wait(3);
        t.quick(Mini::Whack);
        t.b.wait(20);
    }
}

void road() {
    Table t;
    auto& m=t.m;
    t.quick(Mini::Buckets);
    t.b.wait(20);
    t.quick(Mini::Road);
    int before=t.now().credit;
    // Every car is far away when he gets to its lane.
    for (int i=0; i<Slot::roads; ++i) t.b.numbers.push_back(int(1000*std::fmod((1.15+.3*i)/Slot::roadPeriod[i]+1.5,1.)));
    t.b.wait(.03);
    check(t.now().phase==Phase::Road && t.now().step==0 && m.move(1)==409,"road");
    t.b.wait(.97);
    for (int i=1; i<=6; ++i) {
        check(t.now().phase==Phase::Road && t.now().left>11,"still walking");
        check(m.hop()==204 && t.now().step==i && m.hop()==204 && t.now().step==i,"one hop at a time");
        t.b.wait(.3);
    }
    check(has(m,"\"step\":6"),"the other side");
    t.b.wait(1);
    auto v=t.now();
    check(v.phase==Phase::Treat && !v.flat && v.treat==80 && v.credit==before+80,"he made it");
    t.b.wait(3);
    // In front of a car. The time left must not tell.
    t.quick(Mini::Whack);
    t.b.wait(20);
    t.quick(Mini::Road);
    t.b.wait(.03);
    t.now();
    t.b.wait(2.15);
    m.press(Slot::Key::Main);
    v=t.now();
    check(v.step==1 && v.left>11 && v.phase==Phase::Road,"a bad idea");
    t.b.wait(.3);
    v=t.now();
    check(v.phase==Phase::Treat && v.flat && v.treat==10 && v.message=="Honk. 10 C","honk");
    t.b.wait(3);
    t.quick(Mini::Race);
    t.b.wait(20);
    t.quick(Mini::Road);
    t.b.wait(14.1);
    check(t.now().phase==Phase::Treat && t.now().step==0 && !t.now().flat && t.now().treat==10,"he stays at home");
}

void tower() {
    Table t;
    auto& m=t.m;
    int before=t.now().credit-100;
    t.quick(Mini::Tower);
    t.b.wait(.03);
    auto v=t.now();
    check(v.phase==Phase::Tower && !v.hanging && v.left<17 && m.button(1)==409 && m.hop()==204 && !t.now().dropped,"she needs a moment");
    // Always when the next one hangs over the last one
    auto above=[&](double off=0) {
        for (int i=0; i<400; ++i) {
            v=t.now();
            double below=v.dropped ? v.tower[size_t(v.dropped-1)].x : 0;
            if (v.hanging && std::abs(v.swinging-below-off)<.05) return;
            check(!v.hanging || std::abs(v.swinging-below)<=Slot::towerReach+.001,"the rope follows the tower");
            t.b.wait(.01);
        }
        check(false,"she swings");
    };
    for (int i=0; i<Slot::towerHens; ++i) {
        above(i%2 ? .3 : -.2);
        check(m.button(0)==204,"drop");
        v=t.now();
        check(v.dropped==i+1 && v.stacked==i && !v.hanging && has(m,"\"stacked\":"+std::to_string(i)+','),"she falls");
        m.hop();
        check(t.now().dropped==i+1,"one hen at a time");
        t.b.wait(.36);
        check(t.now().stacked==i+1,"she stands");
    }
    t.b.wait(1);
    v=t.now();
    check(v.phase==Phase::Treat && v.stacked==6 && v.treat==80 && v.credit==before+80 && v.message=="Six hens! An architect! 80 C","six hens");
    t.b.wait(3);
    t.quick(Mini::Tower);
    t.b.wait(.03);
    above();
    m.hop();
    t.b.wait(.4);
    above(.8);
    m.press(Slot::Key::Main);
    check(t.now().stacked==1 && t.now().left>10,"nobody knows yet");
    t.b.wait(1.4);
    v=t.now();
    check(v.phase==Phase::Treat && v.stacked==1 && !v.tower[1].good && v.treat==10 && v.message=="A tower of 1! 10 C","she misses");
    t.b.wait(3);
    t.quick(Mini::Race);
    t.b.wait(20);
    t.quick(Mini::Tower);
    t.b.wait(17.1);
    check(t.now().phase==Phase::Treat && t.now().treat==10,"nobody dropped a hen");
}

void choir() {
    Table t;
    auto& m=t.m;
    int before=t.now().credit-100;
    auto listen=[&](std::vector<int> song) {
        std::vector<int> heard;
        Slot::View v;
        for (double last=-1; !(v=t.now()).picking; t.b.wait(.02)) {
            check(v.phase==Phase::Choir && m.move(0)==409,"only listen");
            if (v.singer>=0 && v.note<.03 && v.at-last>.2) { heard.push_back(v.singer); last=v.at; }
        }
        check(heard==song,"the hens sing the melody");
    };
    t.quick(Mini::Choir);
    t.b.numbers={2,0,1,2,0};                                // 2, 3, 1, 0, 1
    t.b.wait(.03);
    listen({2,3,1});
    check(t.b.numbers.empty() && t.now().lane==-1 && m.button(3)==204 && t.now().singer==2 && t.now().sung==1,"sing");
    t.b.wait(.2);
    m.move(3);
    t.b.wait(.2);
    m.move(1);
    check(t.now().verse==1 && !t.now().picking && t.now().sung==0,"the first verse");
    t.b.wait(.45);
    listen({2,3,1,0});
    for (int lane:{2,3,1,0}) { check(m.move(lane)==204,"sing"); t.b.wait(.2); }
    t.b.wait(.3);
    listen({2,3,1,0,1});
    for (int lane:{2,3,1,0,1}) { check(m.move(lane)==204,"sing"); t.b.wait(.2); }
    check(t.now().verse==3 && !t.now().wrong && m.move(0)==409,"all verses");
    t.b.wait(1);
    auto v=t.now();
    check(v.phase==Phase::Treat && v.treatTenths==6 && v.credit==before+60 && v.message=="Standing ovation! 60 C","the whole melody");
    t.b.wait(3);
    t.quick(Mini::Choir);
    t.b.wait(.03);
    listen({0,1,2});
    m.move(1);
    check(t.now().wrong && !t.now().picking && t.now().message=="Ouch! My ears!","a wrong note");
    t.b.wait(1.2);
    check(t.now().phase==Phase::Treat && t.now().treat==10,"a small prize");
    t.b.wait(3);
    t.quick(Mini::Whack);
    t.b.wait(20);
    t.quick(Mini::Choir);
    t.b.wait(.03);
    listen({0,1,2});
    t.b.wait(4.6);
    check(t.now().phase==Phase::Treat && t.now().treat==10,"nobody sings");
}

// Hens run over the block towards the exit.
void slaughter() {
    Table t;
    auto& m=t.m;
    using Gait=Slot::Gait;
    for (auto gait:{Gait::Runs,Gait::Sprints,Gait::Stops,Gait::Turns,Gait::Sneaks}) {
        double x=Slot::runnerAt(gait,0), t=0;
        check(x==-Slot::runFrom && Slot::runnerAt(gait,-1)==x,"everybody starts far away");
        for (; x<Slot::runTo; t+=.01) {
            double next=Slot::runnerAt(gait,t);
            check(std::abs(next-x)<.09,"nobody jumps");
            x=next;
        }
        check(t<4.6,"everybody gets there");
    }
    int before=t.now().credit-100;
    t.quick(Mini::Slaughter);
    t.b.numbers={0,1,2,3,4,0,1};
    t.b.wait(.03);
    check(t.now().phase==Phase::Slaughter && t.b.numbers.empty() && has(m,"\"phase\":\"slaughter\"") && m.move(1)==409,"the hens are coming");
    check(m.hop()==204 && t.now().hits==0 && m.hop()==204,"nobody is there yet");
    int chops=0;
    while (t.now().phase==Phase::Slaughter) {
        auto v=t.now();
        for (const auto& hen:v.herd)
            if (hen.hit<0 && std::abs(Slot::runnerAt(hen.gait,v.at+Slot::chopSeconds-hen.at))<.1) { check(m.button(0)==204,"chop"); ++chops; break; }
        t.b.wait(.01);
    }
    auto v=t.now();
    check(v.phase==Phase::Treat && v.hits==7 && chops<=7 && v.treatTenths==8 && v.credit==before+80 &&
          v.message=="Nobody got away! 80 C","all of them");
    for (const auto& hen:v.herd) check(std::abs(Slot::runnerAt(hen.gait,hen.hit-hen.at))<=Slot::chopWidth,"only on the block");
    t.b.wait(3);
    t.quick(Mini::Slaughter);
    t.b.numbers={4,4,4,4,4,4,4};
    t.b.wait(.1);
    m.hop();
    double first=t.now().chopped;
    t.b.wait(.2);
    m.hop();
    check(t.now().chopped>first+.1,"the cleaver needs a moment");
    double left=t.now().left;
    check(left>12 && left<Slot::slaughterSeconds,"the last one takes her time");
    t.b.wait(left+.01);
    check(t.now().phase==Phase::Treat && t.now().hits==0 && t.now().treat==10,"everybody escapes");
}

// The other machine
void table() {
    namespace rl=roulette;
    std::set<int> all(rl::wheel.begin(),rl::wheel.end());
    check(all.size()==38 && *all.begin()==0 && *all.rbegin()==rl::doubleZero,"every pocket once");
    int reds=0;
    for (size_t i=0; i<38; ++i) {
        reds+=rl::red(rl::wheel[i]);
        int here=rl::wheel[i], next=rl::wheel[(i+1)%38];
        check(rl::place(here)==int(i),"place");
        if (here && here!=rl::doubleZero && next && next!=rl::doubleZero) check(rl::red(here)!=rl::red(next),"colors take turns");
    }
    check(reds==18,"18 red numbers");
    // Every chip loses the same share in the long run: 2 of 38.
    for (int spot=0; spot<rl::spots; ++spot) {
        int back=0;
        for (int pocket=0; pocket<38; ++pocket) back+=rl::wins(spot,pocket)*rl::returns(spot);
        check(back==36 && rl::find(rl::name(spot))==spot,"fair chips");
    }
    check(rl::find("37")==-1 && rl::find("")==-1 && rl::find("RED")==-1 && rl::name(37)=="00","names");
    check(rl::wins(rl::Dozen2,24) && !rl::wins(rl::Dozen2,25) && rl::wins(rl::Column3,36) && rl::wins(rl::Column1,1) && !rl::wins(rl::Even,0) &&
          !rl::wins(rl::Low,rl::doubleZero) && !rl::wins(rl::Black,rl::doubleZero) && rl::red(1) && !rl::red(2) && rl::red(12) && !rl::red(11),"the layout");

    Table t(10000);
    auto& m=t.m;
    using Machine=Slot::Machine;
    check(m.bet(17,100)==409 && m.roll()==409 && m.wipe()==409 && m.again()==409,"not at this machine");
    t.spin(1,{feather,egg,pan});
    check(m.play(Machine::Roulette)==409,"not during a game");
    t.b.wait(6.6);
    int credit=t.now().credit;
    check(m.play(Machine::Roulette)==204 && t.now().machine==Machine::Roulette && !t.now().played && has(m,"\"machine\":\"roulette\"") &&
          t.now().message=="Place your bets!","sit down at the table");
    check(m.spin(lemon,1)==409 && m.select(lemon,1)==409 && m.roll()==400 && m.again()==400,"no reels here");
    check(m.bet(-1,100)==400 && m.bet(rl::spots,100)==400 && m.bet(17,50)==400 && m.bet(17,-100)==400 && m.bet(17,20100)==400 &&
          m.bet(17,20000)==402 && m.bet(17,500)==204 && m.bet(17,100)==204 && m.bet(rl::Black,1000)==204 && m.bet(rl::Red,300)==204 &&
          m.bet(rl::Red,0)==204,"bets");
    check(t.now().total==1600 && t.now().credit==credit && has(m,R"("bets":{"17":600,"black":1000},"total":1600)"),"chips cost nothing yet");
    t.b.numbers={17};
    check(m.press(Slot::Key::Main) && t.b.numbers.empty() && t.now().phase==Phase::Roll && t.now().credit==credit-1600,"spin");
    check(m.bet(1,100)==409 && m.roll()==409 && m.payOut("me")==409 && m.play(Machine::Slot)==409,"no more bets");
    double before=t.now().ball;
    for (int i=0; i<82; ++i) {
        auto v=t.now();
        check(v.pocket<0 && !v.payout && has(m,"\"pocket\":null") && has(m,"\"past\":[]") && has(m,"\"result\":null") &&
              v.ball>=before && v.ballOut>=0 && v.ballOut<=1,"the ball tells nothing");
        before=v.ball;
        t.b.wait(.1);
    }
    t.b.wait(.15);
    check(t.now().pocket==17 && t.now().ballOut==0 && std::abs(t.now().ball-2*3.14159265*rl::place(17)/38)<1e-6 && t.now().credit==credit-1600,"it lies still");
    t.b.wait(.7);
    auto v=t.now();
    check(v.phase==Phase::Idle && v.payout==600*36+2000 && v.credit==credit-1600+v.payout && !v.total && v.past[0]==17 && v.pasts==1 &&
          has(m,R"("result":{"pocket":"17","payout":23600})") && v.message=="17 BLACK! You win 23’600 C!","a number pays 35 to 1");
    check(m.again()==204 && t.now().total==1600 && m.wipe()==204 && !t.now().total && m.again()==204,"the same bets");
    check(m.button(0)==409,"the last hit of a game does nothing");
    t.b.wait(1.2);
    t.b.numbers={37};
    check(m.button(0)==204,"spin without a phone");
    t.b.wait(9.1);
    check(t.now().payout==0 && has(m,"\"past\":[\"00\",\"17\"]") && t.now().message=="00 GREEN. The house thanks you","double zero");
    check(m.digit(0)==204 && m.digit(3)==204 && has(m,R"("bets":{"red":100,"even":100})"),"real buttons");
    for (int i=0; i<9; ++i) check(m.bet(5,2000)==204,"fill the table");
    check(m.bet(5,2000)==422 && m.payOut("me")==204 && !t.now().total,"the table's limit");
    credit=t.now().credit;
    check(!credit && m.payIn("me")==204,"pay in");
    int credit0=t.now().credit;
    m.bet(1,100);
    t.b.numbers={1};
    m.roll();
    m.close();
    check(has(m,"\"credit\":"+std::to_string(credit0+3500)+","),"closing pays");
    m.open();
    check(t.now().machine==Machine::Roulette && m.play(Machine::Slot)==204 && t.now().machine==Machine::Slot && !t.now().total,"back to the reels");
}

// Everybody's own money
void purses(const fs::path& dir) {
    using Machine=Slot::Machine;
    auto file=dir/"purses.tsv";
    Bench b;
    const std::string ann(64,'a'), ben(64,'b'), eve(64,'c');
    auto mine=[](Slot& m,const std::string& who) {
        auto text=m.status(who);
        auto at=text.find("\"credit\":",text.find("\"me\":"));
        return std::stoi(text.substr(at+9));
    };
    {
        Slot m(file,b.options());
        m.credit(5000);
        check(m.payOut("")==400 && m.payOut(ann)==204 && has(m,"\"credit\":0,") && mine(m,ann)==5000 && mine(m,ben)==0 && m.payOut(ann)==402,"pay out");
        check(m.payIn(ben)==402 && m.payIn(ann)==204 && has(m,"\"credit\":5000,") && mine(m,ann)==0,"pay in");
        check(m.payOut(ben)==204 && m.status().find("\"me\"")==std::string::npos && m.status(ann).find(ben)==std::string::npos &&
              m.accounts(ann).find(ben)==std::string::npos,"keys stay here");
        m.credit(1000);
        m.open();
        m.select(lemon,1);
        b.numbers={2,feather,egg,pan,feather,egg,pan};
        check(m.spin(lemon,1)==204 && m.payOut(ann)==409 && m.personalise(true,ann)==409,"not during a game");
        b.wait(6.6);
        check(m.payIn(ben)==204 && m.payOut(ben)==204,"in the pocket again");
    }
    int ben0;
    {
        Slot m(file,b.options());
        ben0=mine(m,ben);
        check(ben0==5900 && has(m,"\"credit\":0,"),"pockets survive a restart");
        m.credit(1000);
        check(m.personalise(true,"")==400 && m.personalise(true,ann)==204 && m.personalise(true,ben)==204 && has(m,"\"credit\":0,") && mine(m,ann)==1000,"the admin gets what was in the machine");
        check(m.payOut(ann)==409 && m.payIn(ben)==409 && m.credit(100)==409,"nobody plays");
        m.open();
        check(m.view()->personal && m.view()->player.empty() && m.view()->message=="Who plays? Tap PLAY on your phone" && m.spin(lemon,1)==402 &&
              m.allowed(ann)==423 && has(m,"\"player\":null"),"an empty seat");
        check(m.play(Machine::Slot,ann)==204 && m.view()->player=="Henrietta" && m.view()->credit==1000 && mine(m,ann)==1000,"Ann plays with her account");
        check(m.allowed(ann)==204 && m.allowed(ben)==423 && m.play(Machine::Slot,ben)==423 && m.leave(ben)==423 && !m.mayClose(ben) && m.mayClose(ann),"one at a time");
        b.numbers={(1-m.view()->light+20)%20,feather,egg,pan,feather,egg,pan};
        check(m.spin(lemon,1)==204 && m.leave(ann)==409 && m.allowed(ben,true)==423,"a game");
        b.wait(6.6);
        check(m.view()->credit==1150 && mine(m,ann)==1150 && m.play(Machine::Slot,ben)==423 && has(m,"\"seat\":30"),"a win");
        b.wait(29);
        check(m.play(Machine::Roulette,ben)==423,"still her seat");
        b.wait(1.1);
        check(m.mayClose(ben) && m.play(Machine::Slot,ben)==204 && m.view()->player=="Nugget" && m.view()->credit==ben0 && mine(m,ann)==1150 &&
              !m.view()->played,"Ben is next");
        check(m.credit(100)==204 && mine(m,ben)==ben0+100 && m.credit(200,1)==204 && m.credit(200,99)==404 && m.credit(200,-1)==400,"credits for somebody");
        auto list=m.accounts(ann);
        check(list.find(R"("name":"Henrietta","credit":1350,"games":1,"played":100,"won":250,"playing":0,"me":1,"devices":1,"admin":0)")!=std::string::npos,"the overview");
        check(list.find(R"("name":"Nugget","credit":)"+std::to_string(ben0+100)+R"(,"games":0,"played":0,"won":0,"playing":1,"me":0,"devices":1,"admin":0)")!=std::string::npos,"who plays");
        check(m.rename(ben,"Ben 🐔")==204 && m.view()->player=="Ben 🐔" && m.rename(ann,"Ben 🐔")==409 && m.rename(ann,"")==400 && m.rename(ann,"a\tb")==400 &&
              m.rename(ann,"123456789012345678901")==400 && m.rename(ann,"Ann \"%\"")==204 && m.accounts().find(R"("Ann \"%\"")")!=std::string::npos,"names");
        check(m.remove(2)==409 && m.remove(77)==404,"not who plays");
        // Cheering is for everybody, but only while it is harmless.
        check(m.trigger("overrun")==204,"overrun");
        b.wait(1.8+2.8+Slot::wheelSeconds+.1);
        check(m.view()->phase==Phase::Overrun && m.allowed(eve,true)==204 && m.allowed(eve)==423 && m.play(Machine::Slot,eve)==423,"the whole room clucks");
        m.trigger("stop");
        ben0=m.view()->credit;
    }
    {
        // A power cut or a restart while Ben sat there
        Slot m(file,b.options());
        check(has(m,"\"credit\":0,") && has(m,"\"personal\":1,\"player\":null") && mine(m,ben)==ben0 && mine(m,ann)==1350,"everybody has their money back");
        m.play(Machine::Slot,ben);
        b.wait(301);
        check(!m.active() && mine(m,ben)==ben0 && has(m,"\"player\":null"),"after five minutes, too");
        m.play(Machine::Slot,ben);
        check(m.leave(ben)==204 && m.active() && has(m,"\"player\":null") && mine(m,ben)==ben0 && m.leave(ben)==409,"done");
        m.play(Machine::Slot,ann);
        check(m.leave(ben,true)==204 && m.play(Machine::Slot,ann)==204 && m.personalise(false,ann)==204 && has(m,"\"credit\":0,") && mine(m,ann)==1350 && m.payIn(ann)==204 &&
              has(m,"\"credit\":1350,"),"back to one machine for all");
        check(m.reset(2)==204 || m.reset(1)==204,"empty an account");
        chmod(dir.c_str(),0500);
        check(m.credit(100)==500 && m.credit(100,1)==500 && has(m,"\"credit\":1350,"),"a failed save changes nothing");
        chmod(dir.c_str(),0700);
    }
    {
        // Credits become codes.
        auto cashed=dir/"cashed.tsv";
        auto sign=[](int amount,int serial) { return std::to_string(amount)+"/"+std::to_string(serial); };
        Voucher v;
        {
            Slot m(cashed,b.options());
            m.credit(1000);
            check(m.cash(ann,100,sign,"today",v)==402 && m.payOut(ann)==204,"only from the pocket");
            m.credit(700);
            b.numbers={98};
            check(m.cash("",100,sign,"today",v)==400 && m.cash(ann,100,sign,"today",v)==204 && v.code=="1000/99" && mine(m,ann)==0 && has(m,"\"credit\":700,"),"a code");
        }
        Slot m(cashed,b.options());
        Voucher again;
        check(mine(m,ann)==0 && m.cash(ann,100,sign,"later",again)==200 && again.code==v.code && again.date=="today" && again.amount==1000,"open codes survive a restart");
        check(m.settle("1000/99",true)==204 && m.settle("1000/99",true)==404 && m.settle("1000/99",false)==404 && mine(m,ann)==0 &&
              m.vouchers(ann).find("1000/99")!=std::string::npos && m.vouchers(ben).find("1000/99")==std::string::npos,"paid once");
        // Whoever sits at the machine cashes out what is in it.
        check(m.personalise(true,ann)==204 && m.play(Machine::Roulette,ann)==204 && m.bet(17,100,ann)==204 && m.roll(ann)==204 && m.cash(ann,100,sign,"now",v)==409,"not while the ball rolls");
        b.wait(60);
        int left=mine(m,ann);
        check(m.bet(17,100,ann)==204 && m.cash(ann,100,sign,"now",v)==204 && v.amount==left && v.code==std::to_string(left)+"/0" && mine(m,ann)==0 && m.view()->total==0,"from the table");
        check(m.settle(v.code,false)==204 && mine(m,ann)==left && m.credit(100)==204 && mine(m,ann)==left+100,"back to the table");
        check(m.bet(17,100,ann)==204 && m.cash(ben,100,sign,"now",v)==402 && m.view()->total==100,"somebody else leaves the table alone");
        m.close();
        chmod(dir.c_str(),0500);
        check(m.cash(ann,100,sign,"now",v)==500 && mine(m,ann)==left+100,"no code without the disk");
        chmod(dir.c_str(),0700);
    }
    // Many visitors: empty accounts make room, money never does.
    Purses many;
    many.enroll("rich").balance=100;
    for (int i=0; i<300; ++i) many.enroll("guest"+std::to_string(i));
    std::set<std::string> names;
    for (const auto& p:many.all) names.insert(p.name);
    check(many.all.size()==Purses::plenty && many.find("rich") && names.size()==many.all.size() && many.find("guest299")->id==301,"room for guests");
}

// Everybody has their own chips on one table, and one ball rolls for all.
void friends(const fs::path& dir) {
    using Machine=Slot::Machine;
    namespace rl=roulette;
    auto file=dir/"friends.tsv";
    Bench b;
    const std::string ann(64,'a'), ben(64,'b'), eve(64,'c');
    auto sees=[](Slot& m,const std::string& who,const std::string& text) { return m.status(who).find(text)!=std::string::npos; };
    auto credit=[&](Slot& m,const std::string& who,int amount) { return sees(m,who,",\"credit\":"+std::to_string(amount)+",\"seated\""); };
    std::string before;
    auto now=[&] { std::ifstream in(file); return std::string((std::istreambuf_iterator<char>(in)),{}); };
    {
        Slot m(file,b.options());
        m.personalise(true,ann);
        for (auto& who:{ann,ben,eve}) m.status(who);
        for (int id:{1,2,3}) m.credit(1000,id);
        check(m.play(Machine::Slot,ann)==204 && m.play(Machine::Roulette,ben)==423,"the reels belong to Ann");
        check(m.play(Machine::Roulette,ann)==204 && m.play(Machine::Roulette,ben)==204 && m.play(Machine::Roulette,eve)==204 && credit(m,ann,1000),"the table to everybody");
        check(m.view()->guests.size()==3 && m.view()->guests[1].name=="Nugget" && m.view()->guests[1].color==1 && m.view()->message=="Place your bets on your phones!","three guests");
        check(m.bet(17,100)==409 && m.bet(17,300,ann)==204 && m.bet(17,200,ben)==204 && m.bet(rl::Red,1000,ben)==402 && m.bet(rl::Red,500,ben)==204,"everybody pays for their own chips");
        check(m.view()->total==1000 && m.view()->bets[17]==500 && sees(m,ann,R"("bets":{"17":300},"total":300)") && sees(m,ben,R"("bets":{"17":200,"red":500},"total":700)") &&
              sees(m,eve,R"("bets":{},"total":0)") && sees(m,eve,R"("spots":["17","red"])"),"and sees all of them");
        check(m.play(Machine::Slot,ann)==423 && !m.mayClose(ann) && sees(m,ann,"\"free\":0"),"nobody ends the game of the others");
        // Ann is ready, the others are not yet.
        check(m.roll(eve)==400 && m.roll(ann)==204 && m.view()->phase==Phase::Idle && m.view()->closing==15 && sees(m,ann,"You’re in. Waiting for the others") &&
              sees(m,ben,"\"message\":\"Last bets!\"") && sees(m,ben,"\"closing\":15000"),"last bets");
        b.wait(5);
        check(m.bet(rl::Dozen1,100,ben)==204 && m.view()->closing==10 && m.view()->message=="Last bets! 10","still time");
        b.wait(9.9);
        check(m.view()->phase==Phase::Idle,"almost");
        b.numbers={17};
        b.wait(.2);
        check(m.view()->phase==Phase::Roll && b.numbers.empty() && credit(m,ann,700) && credit(m,ben,200) && credit(m,eve,1000) && m.view()->guests.size()==3,"it rolls without waiting for Eve");
        check(m.bet(5,100,eve)==409 && m.leave(ann)==409 && m.leave(eve)==204 && m.remove(2)==409 && m.reset(2)==409 && has(m,"\"pocket\":null") && !has(m,"payout\":10"),"nothing changes now");
        Voucher v;
        check(m.cash(ben,100,[](int,int){ return std::string("x"); },"now",v)==409,"no cashing out now");
        for (int i=0; i<200 && now().find("\t10800\n")==std::string::npos; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        before=now();
        b.wait(9);
        check(credit(m,ann,700+300*36) && credit(m,ben,200+200*36) && m.view()->message=="17 BLACK! 2 winners!" && sees(m,ann,"17 BLACK! You win 10’800 C!") &&
              sees(m,ben,"17 BLACK! You win 7’200 C!") && sees(m,eve,"\"message\":\"17 BLACK\"") && sees(m,ben,R"("result":{"pocket":"17","payout":7200})"),"everybody wins their own");
        auto list=m.accounts();
        check(list.find(R"("name":"Henrietta","credit":11500,"games":1,"played":300,"won":10800)")!=std::string::npos &&
              list.find(R"("name":"Nugget","credit":7400,"games":1,"played":800,"won":7200)")!=std::string::npos &&
              has(m,R"("games":1,"played":1100,"won":18000)"),"the books");
        // Both are ready: no waiting.
        check(m.again(ann)==204 && m.again(ben)==204 && m.roll(ben)==204 && m.view()->closing==15,"the same bets");
        b.numbers={0};
        check(m.roll(ann)==204 && m.view()->phase==Phase::Roll && b.numbers.empty(),"all are ready");
        b.wait(9.1);
        check(m.view()->message=="0 GREEN. The house thanks you" && credit(m,ann,11200),"the house wins");
        // Somebody changes their mind, or leaves.
        m.bet(1,100,ann);
        m.bet(2,100,ben);
        m.roll(ann);
        check(m.bet(3,100,ann)==204 && !m.view()->guests[0].ready && m.view()->closing==15 && m.wipe(ann)==204 && m.wipe(ben)==204 && m.view()->closing<0,"no chips, no hurry");
        m.bet(1,100,ann);
        m.bet(2,100,ben);
        m.roll(ann);
        check(m.leave(ben)==204 && m.view()->phase==Phase::Roll && m.view()->guests.size()==1,"the last one who thought about it has left");
        b.wait(9.1);
        // Without a phone, the croupier asks.
        m.bet(1,100,ann);
        b.wait(2);
        check(m.button(1)==409 && m.button(0)==204 && m.view()->closing==15 && m.button(0)==204 && m.view()->closing==15,"the button asks for the last bets");
        b.wait(15);
        check(m.view()->phase==Phase::Roll && m.trigger("race",eve)==204 && m.view()->machine==Machine::Slot && m.view()->player=="Sir Pecks" && !m.view()->guests.size(),"debug mode ends it");
        m.trigger("stop");
        m.leave(eve);
        // Who is alone decides alone, and gets what arrives without a name.
        m.play(Machine::Roulette,ann);
        int left=m.view()->guests[0].credit;
        check(m.credit(500)==204 && credit(m,ann,left+500) && m.bet(1,100,ann)==204 && m.roll(ann)==204 && m.view()->phase==Phase::Roll,"alone");
        b.wait(9.1);
        m.play(Machine::Roulette,ben);
        check(m.credit(500)==409,"for whom?");
        b.wait(31);
        check(m.mayClose(ann) && m.play(Machine::Slot,ann)==204 && m.view()->player=="Henrietta","the others have gone");
        m.leave(ann);
        // Eight colors, and those who have left make room.
        for (int i=0; i<Slot::guestLimit; ++i) check(m.play(Machine::Roulette,"guest"+std::to_string(i))==204,"a place");
        std::set<int> colors;
        const auto guests=m.view()->guests;
        for (const auto& guest:guests) colors.insert(guest.color);
        check(colors.size()==size_t(Slot::guestLimit) && *colors.rbegin()==Slot::guestLimit-1 && m.play(Machine::Roulette,ann)==422 && m.bet(1,100,ann)==422,"the table is full");
        b.wait(31);
        check(m.play(Machine::Roulette,ann)==204 && m.view()->guests.size()==size_t(Slot::guestLimit) && m.view()->guests.back().name=="Henrietta" && m.view()->guests.back().color==guests[0].color,"room again");
        chmod(dir.c_str(),0500);
        m.bet(1,100,ann);
        left=m.view()->guests.back().credit;
        check(m.roll(ann)==500 && m.view()->phase==Phase::Idle && credit(m,ann,left) && m.view()->total==100,"no game without the disk");
        chmod(dir.c_str(),0700);
        check(m.roll(ann)==204,"and with it");
        m.close();
    }
    {
        // The power goes out while the ball rolls. The prizes are safe.
        std::ofstream(file)<<before;
        Slot m(file,b.options());
        check(credit(m,ann,11500) && credit(m,ben,7400) && credit(m,eve,1000) && m.accounts().find("\"won\":10800")!=std::string::npos,"a power cut");
    }
}

// Two browsers with one account
void links(const fs::path& dir) {
    using Machine=Slot::Machine;
    auto file=dir/"links.tsv";
    Bench b;
    const std::string phone(64,'a'), tablet(64,'b'), other(64,'c'), laptop(64,'d');
    auto sees=[](Slot& m,const std::string& who,const std::string& text) { return m.status(who).find(text)!=std::string::npos; };
    auto credit=[&](Slot& m,const std::string& who,int amount) { return sees(m,who,",\"credit\":"+std::to_string(amount)+",\"seated\""); };
    auto accounts=[](Slot& m) { auto text=m.accounts(); int n=0; for (size_t at=0; (at=text.find("\"id\":",at))!=std::string::npos; ++at) ++n; return n; };
    auto id=[](Slot& m,const std::string& who) { auto text=m.status(who); return std::stoi(text.substr(text.find("\"me\":{\"id\":")+11)); };
    std::string name;
    {
        // An old file: one browser for each account
        std::ofstream(file)<<"fireplace-slot\t2\n0\t0\t0\t0\t1\t1\t0\t0\t0\t0\t0\t-1\t-1\npurses\t1\t0\npurse\t1\t"<<phone<<"\tAnn\t1000\t3\t300\t150\npurse\t2\t"
            <<tablet<<"\tTablet\t500\t1\t100\t0\nserial\t7\nvoucher\t0\t"<<phone<<"\tPAID\t100\ttoday\nvoucher\t1\t"<<tablet<<"\tOPEN\t200\ttoday\n";
        Slot m(file,b.options());
        check(credit(m,phone,1000) && credit(m,tablet,500) && sees(m,tablet,"\"waiting\":200") && m.vouchers(phone).find("PAID")!=std::string::npos && m.waiting(2)=="OPEN","files of 1.1.26");
        b.numbers={1,2,3,4,5,6,7,8};
        auto code=m.offer(phone);
        check(code=="12345678" && m.inspect(tablet,code,name)==204 && name=="Ann" && m.inspect(phone,code,name)==409 && m.inspect(tablet,"87654321",name)==404 && m.link(tablet,"")==404,"a code");
        check(m.link(tablet,code)==204 && credit(m,phone,1500) && credit(m,tablet,1500) && sees(m,tablet,"\"name\":\"Ann\"") && sees(m,phone,"\"devices\":2") && accounts(m)==1 &&
              m.accounts().find(R"("games":4,"played":400,"won":150)")!=std::string::npos,"one account");
        check(m.link(other,code)==404 && sees(m,phone,"\"waiting\":200") && m.settle("OPEN",false)==204 && credit(m,tablet,1700),"it works once, and codes move along");
        // Both may play, and it is the same player.
        check(m.play(Machine::Slot,phone)==204 && m.allowed(tablet)==204 && m.play(Machine::Slot,tablet)==204 && m.play(Machine::Slot,other)==423,"one player");
        // Fused while somebody sits at the machine
        m.credit(300,id(m,other));
        check(m.link(other,m.offer(phone))==204 && credit(m,other,2000) && m.view()->credit==2000 && m.allowed(other)==204 && sees(m,other,"\"devices\":3"),"during a visit");
        m.credit(400,id(m,laptop));
        check(m.link(phone,m.offer(laptop))==204 && m.view()->credit==2400 && m.allowed(laptop)==204 && sees(m,phone,"\"devices\":4"),"the other way round");
        check(m.unlink(laptop)==204 && credit(m,laptop,0) && credit(m,phone,2400) && m.unlink(laptop)==409 && m.unlink("")==409,"start over");
        // Old codes, too many guesses and full accounts
        code=m.offer(phone);
        b.wait(Slot::linkSeconds+1);
        check(m.link(laptop,code)==404,"too old");
        code=m.offer(phone);
        for (int i=0; i<10; ++i) m.link(laptop,"99999999");
        check(m.link(laptop,code)==429 && m.inspect(laptop,code,name)==429,"too many guesses");
        b.wait(31);
        for (int i=0; i<10; ++i) m.credit(100000,id(m,laptop));
        check(m.link(laptop,code)==409 && sees(m,phone,"\"devices\":3"),"too much money");
        m.forget(tablet);
        check(sees(m,phone,"\"devices\":2") && credit(m,phone,2400),"signing out");
    }
    {
        Slot m(file,b.options());
        check(credit(m,phone,2400) && credit(m,other,2400) && sees(m,phone,"\"devices\":2") && credit(m,tablet,0),"links survive a restart");
        // Linked at the table, while the ball rolls
        m.play(Machine::Roulette,phone);
        m.credit(100,id(m,tablet));
        m.play(Machine::Roulette,tablet);
        m.bet(5,100,phone);
        m.bet(5,100,tablet);
        m.roll(phone);
        b.numbers={5};
        m.roll(tablet);
        check(m.link(tablet,m.offer(phone))==204 && m.view()->guests.size()==1,"one guest less");
        b.wait(9.1);
        check(m.view()->payout==7200 && credit(m,tablet,2300+7200),"both prizes");
    }
    // All admins share an account.
    auto shared=dir/"shared.tsv";
    {
        Slot m(shared,b.options());
        m.personalise(true,phone);
        for (auto& who:{phone,tablet,laptop,other}) m.status(who);
        m.credit(1000,1);
        m.credit(500,2);
        check(m.account(phone,false)==phone && m.account(phone,true)==Purses::admin && m.account(tablet,true)==Purses::admin && m.account(laptop,true)==Purses::admin && credit(m,Purses::admin,1000),
              "the first admin brings the account");
        check(accounts(m)==3 && m.status(Purses::admin,tablet).find(R"("admins":{"shared":1,"own":{"name":"Nugget","credit":500})")!=std::string::npos &&
              m.status(Purses::admin,laptop).find("\"own\":null")!=std::string::npos && !sees(m,tablet,"\"admins\""),"money of their own waits");
        check(credit(m,phone,0) && credit(m,tablet,500),"after the logout");
        m.separate(tablet,true);
        check(m.account(tablet,true)==tablet && m.account(phone,true)==Purses::admin && m.status(tablet,tablet).find(R"("admins":{"shared":0,"own":null})")!=std::string::npos,"unless told otherwise");
    }
    {
        Slot m(shared,b.options());
        check(m.account(tablet,true)==tablet && m.account(laptop,true)==Purses::admin && credit(m,Purses::admin,1000),"after a restart, too");
        m.separate(tablet,false);
        check(m.absorb(tablet)==204 && m.absorb(tablet)==404 && credit(m,Purses::admin,1500) && credit(m,tablet,0),"all in one");
        // A guest joins the admins without being one.
        check(m.link(other,m.offer(Purses::admin))==204 && credit(m,other,1500) && m.unlink(other)==204,"a guest");
        m.credit(200,id(m,laptop));
        m.dissolve(laptop);
        check(credit(m,laptop,1700) && m.accounts().find("\"admin\":1")==std::string::npos,"the last admin keeps it");
        m.dissolve(phone);
    }
}

// Nobody can make money by paying in and out at the same time.
void rush(const fs::path& dir) {
    Slot m(dir/"rush.tsv");
    m.credit(100000);
    m.open();
    std::atomic<bool> stop{false};
    std::thread draw([&]{ while (!stop) { m.view(); m.status("0"); m.accounts(); } });
    std::vector<std::thread> people;
    for (int i=0; i<6; ++i) people.emplace_back([&,who=std::to_string(i)]{
        for (int k=0; k<60; ++k) {
            m.payOut(who);
            m.payIn(who);
            if (who=="5" && k%10==0) { m.close(); m.open(); }
            if (who=="4") m.personalise(k%2,who);
            if (who=="3") m.play(k%2 ? Slot::Machine::Slot : Slot::Machine::Roulette,who);
            if (who=="2") m.leave(who,true);
            if (who=="1") {
                m.bet(roulette::Red,100,who);
                m.link(who,m.offer("0"));
                m.unlink(who);
                m.absorb(m.account("0",true));
            }
        }
    });
    for (auto& p:people) p.join();
    stop=true;
    draw.join();
    m.close();
    m.personalise(false,"4");
    long long sum=0;
    auto list=m.accounts();
    for (size_t at=0; (at=list.find("\"credit\":",at))!=std::string::npos; ++at) sum+=std::stoi(list.substr(at+9));
    auto text=m.status();
    sum+=std::stoi(text.substr(text.find("\"credit\":")+9));
    check(sum==100000,"not a credit more or less");
}

// One of the songs, never the same twice in a row, and the credits only after it.
void champion(const fs::path& dir) {
    std::vector<fs::path> songs;
    for (int i=1; i<=4; ++i) songs.push_back("assets/king-"+std::to_string(i)+".mp3");
    songs.insert(songs.begin()+2,"assets/slot.png");        // Can't be played and is left out
    Bench b;
    std::mt19937 rng(3);
    auto options=b.options();
    options.random=[&](int n) { return int(rng()%unsigned(n)); };
    options.songs=songs;
    auto file=dir/"champion.tsv";
    std::vector<float> buffer(2*480);
    double before=-1;
    std::set<double> all;
    for (int visit=0; visit<4; ++visit) {
        Slot m(file,options);
        m.credit(1000);
        m.volume(100);
        for (int k=0; k<5; ++k) {
            check(m.trigger("winner")==204,"winner");
            auto v=*m.view();
            int credit=v.credit;
            check(v.phase==Phase::Winner && v.song>18 && v.song<23 && v.song!=before,"another song");
            all.insert(before=v.song);
            if (visit || k) { m.trigger("stop"); check(m.view()->credit>credit,"stopping still pays"); continue; }
            float beats=0, most=0;
            double music=0, side=0;
            int blocks=int(v.song*100);
            for (int i=0; i<blocks; ++i) {
                std::fill(buffer.begin(),buffer.end(),.25f);
                m.mix(buffer.data(),480);
                float peak=0;
                for (size_t s=0; s<buffer.size(); s+=2) {
                    peak=std::max(peak,std::abs(buffer[s]));
                    side+=std::abs(buffer[s]-buffer[s+1]);
                }
                music+=peak;
                b.wait(.01);
                v=*m.view();
                check(v.phase==Phase::Winner && v.credit==credit && !v.prize,"the song plays to its end");
                check(i<100 || i>blocks-150 || peak>.004f,"no gaps");
                beats+=v.beat;
                most=std::max(most,v.beat);
                if (i%7==0) m.push(20);                     // A room full of phones never cuts it off
            }
            check(music/blocks>.15 && side>100 && most>.9f && beats/float(blocks)>.05f && beats/float(blocks)<.7f,"a loud song with a beat");
            b.wait(.5);
            v=*m.view();
            check(v.phase==Phase::Prize && v.prize && v.credit==credit+v.prize && v.message==Slot::credits(v.prize),"then the credits");
        }
    }
    check(all.size()==4,"all four songs");
}

// The golden egg has songs of its own, and every title appears when it is sung.
void emperor(const fs::path& dir) {
    using triumph::Act;
    for (const auto& s:triumph::scores) {
        check(0<s.space && s.space<s.supreme && s.supreme<s.galactic && s.galactic<s.emperor && s.emperor<s.crowned && s.crowned<s.king &&
              s.king<s.queen && (s.champion<0 || (s.queen<s.champion && s.champion<s.eternal)) && s.queen<s.eternal && s.eternal<s.finale,"a timetable in order");
        check(triumph::actAt(s,-1)==Act::Reveal && triumph::actAt(s,0)==Act::Earth && triumph::actAt(s,s.space)==Act::Space &&
              triumph::actAt(s,s.queen)==Act::Queen && triumph::actAt(s,s.eternal-.01)==(s.champion<0 ? Act::Queen : Act::Champion) && triumph::actAt(s,99)==Act::Finale,"acts");
        for (int i=0; i<3; ++i) check(s.verse[i].at<s.verse[i+1].at || s.verse[i+1].at==99,"verses in order");
    }
    std::vector<fs::path> songs;
    for (int i=1; i<=4; ++i) songs.push_back("assets/eternal-"+std::to_string(i)+".mp3");
    songs[1]="assets/slot.png";                             // Can't be played. The others keep their timetables
    Bench b;
    std::mt19937 rng(4);
    auto options=b.options();
    options.random=[&](int n) { return int(rng()%unsigned(n)); };
    options.anthems=songs;
    auto file=dir/"emperor.tsv";
    std::vector<float> buffer(2*480);
    int before=-1;
    std::set<int> all;
    constexpr double lengths[]={19.6,0,18.7,19.6};
    for (int visit=0; visit<3; ++visit) {
        Slot m(file,options);
        m.credit(1000);
        m.volume(100);
        for (int k=0; k<4; ++k) {
            check(m.trigger("golden")==204,"golden egg");
            b.wait(Slot::hatchSeconds+.01);
            auto v=*m.view();
            check(v.phase==Phase::Emperor && v.anthem>=0 && v.anthem!=1 && v.anthem<4 && v.anthem!=before && std::abs(v.song-lengths[v.anthem])<1.2,"another anthem");
            check(triumph::score(v.anthem).finale<v.song-1.5,"time for the finale");
            all.insert(before=v.anthem);
            if (visit || k) { m.trigger("stop"); continue; }
            int blocks=int((triumph::revealSeconds+v.song)*100), credit=v.credit;
            double music=0;
            float most=0;
            for (int i=0; i<blocks; ++i) {
                std::fill(buffer.begin(),buffer.end(),.25f);
                m.mix(buffer.data(),480);
                float peak=0;
                for (float s:buffer) peak=std::max(peak,std::abs(s));
                b.wait(.01);
                v=*m.view();
                check(v.phase==Phase::Emperor && v.credit==credit && !v.prize && v.solo,"it plays to its end");
                if (v.music>0) { music+=peak; most=std::max(most,v.beat); }
                if (v.music>-.1 && v.music<0) check(m.alone(),"the other music is gone before the song starts");
                if (i%7==0) m.push(20);
            }
            check(music/(v.song*100)>.12 && most>.8f,"a loud song with a beat");
            b.wait(.5);
            v=*m.view();
            check(v.phase==Phase::Prize && v.prize==1000 && v.credit==credit+1000,"then the credits");
        }
    }
    check(all.size()==3,"all songs that can be played");
}

void debugging() {
    Bench b;
    std::mt19937 rng(5);
    auto options=b.options();
    options.random=[&](int n) { return int(rng()%unsigned(n)); };
    Slot m({},options);
    check(m.trigger("nothing")==400 && m.trigger("")==400 && !m.active() && m.trigger("stop")==409,"unknown events");
    auto running=[&] { return *m.view(); };
    constexpr const char* quick[]={"whack","race","buckets","road","tower","choir"};
    constexpr const char* parties[]={"fry","throw","egg","overrun","basket"};
    constexpr const char* odd[]={"blackout","ufo","giant","parade","parachute","disco","splats","quake"};
    // Without money, on a closed machine and in the middle of something else
    for (int i=0; i<6; ++i) {
        check(m.trigger(quick[i])==204 && running().phase==Phase::Ready && int(running().mini)==i+1,"quick game");
        b.wait(3.5);
        check(int(running().phase)==int(Phase::Whack)+i,"it starts");
        b.wait(40);
        check(running().phase==Phase::Idle && running().payout==running().treat && running().treat>0,"it pays");
    }
    for (int i=0; i<5; ++i) {
        check(m.trigger(parties[i])==204 && running().phase==Phase::Show && int(running().party)==i+1,"party game");
        b.wait(130);
        check(running().phase==Phase::Idle && running().payout>0,"it ends and pays");
    }
    int pot=running().pot;
    check(m.trigger("golden")==204 && running().phase==Phase::Hatch,"golden egg");
    b.wait(4);
    check(running().phase==Phase::Emperor && !running().prize,"the triumph");
    b.wait(23);
    check(running().laid==Laid::Golden && running().prize==1000 && running().pot==pot,"the pot stays");
    for (int i=0; i<8; ++i) {
        check(m.trigger(odd[i])==204 && running().phase==Phase::Spin && int(running().surprise)==i+1,"surprise");
        b.wait(3);
    }
    b.wait(120);
    constexpr struct { const char* name; int field; } lights[]={{"cherry",Slot::Cherry},{"fox",Slot::Fox},{"rotten",Slot::Rotten},{"joker",Slot::Carmelo}};
    for (const auto& light:lights) {
        check(m.trigger(light.name)==204,"light");
        b.wait(6.6);
        check(running().landing==light.field && !running().added,"the light stops there");
        b.wait(120);
        running();
    }
    check(m.trigger("fruit")==204,"fruit");
    b.wait(6.6);
    check(running().won && running().payout>=250,"a fruit wins");
    b.wait(120);
    for (int reel:{int(Slot::Corn),int(Slot::Feather)}) {
        check(m.trigger(reel==Slot::Corn ? "corn" : "feathers")==204,"reels");
        b.wait(6.6);
        check(running().three==reel,"three of a kind");
        b.wait(120);
        running();
    }
    check(has(m,"\"games\":0,\"played\":0,\"won\":0,") && running().eggs==0,"no trace in the statistics");
    m.trigger("race");
    check(m.trigger("stop")==204 && running().phase==Phase::Idle && m.trigger("stop")==204,"stop");
}

// A quick game comes first, and nothing is lost when the display closes.
void interrupted() {
    Table t;
    auto& m=t.m;
    auto credit=[&](int amount) { return has(m,"\"credit\":"+std::to_string(amount)+','); };
    int before=100000-100;
    t.quick(Mini::Whack,{pan,pan,pan});
    m.close();
    check(credit(before+=200+30),"both averages");
    m.open();
    t.quick(Mini::Race,{pan,pan,pan});
    t.b.wait(12.1);
    check(t.now().phase==Phase::Treat,"race");
    before+=t.now().treat-100;
    m.close();
    check(credit(before+=200),"the prize and the average");
    m.open();
    t.quick(Mini::Buckets,{pan,pan,pan});
    t.b.wait(10.4);
    check(t.now().phase==Phase::Treat,"buckets");
    t.b.wait(2.8);
    check(t.now().phase==Phase::Show && t.now().party==Party::Fry,"then the party game");
    t.b.wait(5);
    m.take();
    auto v=t.now();
    check(v.payout==v.treat+v.prize && v.credit==before-100+v.payout,"everything adds up");
    t.b.wait(5);
    check(t.now().phase==Phase::Idle,"done");
}

void fry() {
    Table t;
    auto& m=t.m;
    auto start=[&](int chance) {
        t.party(pan);
        t.b.numbers={chance};
        t.b.wait(.02);
        check(t.now().phase==Phase::Fry,"fry");
    };
    int before=t.now().credit-100;
    start(99999);                                           // u = 0.1, burns at 4.4 times the price after 9.8 s
    auto v=t.now();
    check(v.credit==before && v.multiplier<1.01 && v.left>19.9 && m.launch(50,45)==409 && m.push(1)==409,"only one action fits");
    t.b.wait(5);
    v=t.now();
    check(v.multiplier>2.1 && v.multiplier<2.2 && v.left>14.9 && !v.smoking && has(m,"\"credit\":"+std::to_string(before)+','),"he gets crispy");
    check(m.take()==204 && m.take()==409,"take him out");
    v=t.now();
    check(v.phase==Phase::Prize && !v.burned && v.tenths==21 && v.prize==210 && v.credit==before+210,"prize");
    t.b.wait(4.6);
    check(t.now().phase==Phase::Idle && has(m,R"("party":"fry","egg":null,"payout":210)"),"back to the board");
    start(99999);
    t.b.wait(7.7);
    check(!t.now().smoking && has(m,"\"smoking\":0"),"not yet");
    t.b.wait(.2);
    check(t.now().smoking && has(m,"\"smoking\":1"),"he smokes for two seconds first");
    t.b.wait(1.8);
    check(m.take()==204 && t.now().prize>=420,"enough time to react");
    t.b.wait(5);
    start(999999);                                          // u = 1, burns at 1.8 times the price
    t.b.wait(3.6);
    check(t.now().phase==Phase::Fry && t.now().multiplier>1.7,"never before 1.8 times");
    t.b.wait(.4);
    v=t.now();
    check(v.phase==Phase::Prize && v.burned && v.prize==50 && v.tanned && m.take()==409,"burnt");
    t.b.wait(5);
    start(0);
    t.b.wait(20.01);
    v=t.now();
    check(v.phase==Phase::Prize && !v.burned && v.prize==2000,"at most 20 times");
    // The view alone must not tell when he burns.
    t.b.wait(11);
    start(999999);
    auto a=t.now();
    a.time=0;
    t.b.wait(20);
    t.now();
    t.b.wait(5);
    start(0);
    auto b=t.now();
    check(std::abs(a.left-b.left)<.05,"no hints");
}

void toss() {
    Table t;
    auto& m=t.m;
    constexpr int middle[]={606530,999999/2};               // About one, and cos(pi) = -1
    auto start=[&] {
        t.party(sling);
        t.b.numbers={15};                                   // No wind
        t.b.wait(.02);
        check(t.now().phase==Phase::Aim && t.now().wind==0,"aim");
    };
    start();
    int before=t.now().credit;
    check(m.aim(101,45)==400 && m.aim(50,5)==400 && m.launch(50,85)==400 && m.launch(-1,45)==400 && m.aim(88,45)==204 &&
          has(m,"\"power\":88,\"angle\":45,\"wind\":0"),"aim");
    t.b.numbers={middle[0],middle[1]};
    check(m.launch(88,45)==204 && m.launch(88,45)==409 && t.now().phase==Phase::Flight && t.now().zone[0]<0,"fly");
    t.b.wait(2.5);
    auto v=t.now();
    check(v.zone[0]==Slot::Church-1 || v.zone[0]==Slot::Church,"distance");
    check(std::abs(v.distance[0]-(130*.88*.88-5))<.1,"wobble");
    t.b.numbers={30};
    t.b.wait(2.2);
    v=t.now();
    check(v.phase==Phase::Aim && v.attempt==1 && v.wind==15 && v.credit==before,"second throw");
    t.b.numbers={middle[0],middle[1]};
    m.launch(80,45);
    t.b.wait(4.7);
    v=t.now();
    check(v.zone[1]==Slot::Window && v.phase==Phase::Prize,"wind carries him");
    check(v.prize==Slot::zones[v.zone[0]].tenths*10+(v.zone[0]==Slot::Window ? 50 : 0) && v.credit==before+v.prize,"throw prize");
    t.b.wait(5);
    start();
    before=t.now().credit;
    for (int i=0; i<2; ++i) {
        t.b.numbers={999999,0,15};                          // No wobble, and no wind for the next one
        check(t.now().phase==Phase::Aim && m.launch(10,45)==204,"weak throw");
        t.b.wait(4.7);
        t.now();
    }
    t.b.numbers.clear();
    check(t.now().prize==50 && t.now().zone[0]==Slot::Puddle && t.now().zone[1]==Slot::Puddle,"the scarecrow helps");
    t.b.wait(5);
    start();
    t.b.wait(15.1);
    check(t.now().phase==Phase::Flight,"nobody throws");
    t.b.wait(60);
    check(t.now().phase==Phase::Idle,"the game always ends");
    for (auto [metres,zone]:{std::pair{0.,0},{29.9,0},{30.,1},{67.9,2},{79.9,3},{85.,4},{95.9,5},{96.,6},{104.,7},{500.,7}})
        check(Slot::zoneAt(metres)==zone,"zones");
}

void golden() {
    Table t;
    auto& m=t.m;
    auto start=[&] {
        t.party(egg);
        t.b.wait(.02);
        check(t.now().phase==Phase::Push,"push");
    };
    start();
    check(m.push(0)==400 && m.push(21)==400 && m.push(8)==204,"taps");
    t.b.wait(1.5);
    int before=t.now().credit;
    t.b.numbers={1400};                                     // Golden below 15% with a perfect score
    for (int i=0; t.now().phase==Phase::Push; ++i) {
        while (t.now().pressure<.7) m.push(1);
        check(t.now().pressure>.5 && t.now().pressure<.9,"green zone");
        t.b.wait(.1);
        if (i==40) check(t.now().green>.49 && t.now().green<.53,"half of it");
    }
    auto v=t.now();
    int pot=v.pot;
    check(v.phase==Phase::Hatch && v.green>.95 && v.credit==before && v.laid==Laid::Fried && !v.prize && pot>0 &&
          has(m,"\"pot\":"+std::to_string(pot)),"the egg stays hidden");
    t.b.wait(3.3);
    v=t.now();
    // The triumph comes first, and nobody can tell from it what the egg is worth.
    auto secret=[&] { v=t.now(); return v.phase==Phase::Emperor && v.laid==Laid::Golden && !v.prize && !v.payout && !v.potWon && v.pot==pot && v.credit==before && has(m,"\"phase\":\"emperor\""); };
    check(secret() && v.anthem==-1 && v.song==triumph::silentSeconds && v.music<0 && v.solo && v.message=="THE GOLDEN EGG!!!","the golden egg");
    check(m.push(3)==204 && t.now().cheer==3,"cheers for the emperor");
    std::vector<std::string> said;
    for (; t.now().phase==Phase::Emperor; t.b.wait(.1)) {
        check(secret(),"a secret until the end");
        if (said.empty() || said.back()!=v.message) said.push_back(v.message);
    }
    check(said.size()==13 && said[1]=="One small egg for a hen…" && said[2]=="CLAIM THE GOLDEN EGG" && said[6]=="THE SUPREME GALACTIC CHICKEN EMPEROR!" &&
          said[7]=="CROWNED IN FLAME!" && said[8]=="KING OF KINGS!" && said[11]=="ETERNAL IS YOUR NAME!","all his titles");
    v=t.now();
    check(v.phase==Phase::Prize && v.prize==1000+pot && v.pot==0 && v.credit==before+1000+pot && v.solo,"the golden egg and the pot");
    check(!m.celebrate(),"the fire waits");
    t.b.wait(5);
    check(t.now().phase==Phase::Prize,"time to read it");
    m.close();
    check(m.celebrate() && !m.celebrate(),"golden flames once");
    m.open();
    start();
    t.b.wait(5);
    check(m.push(12)==204 && t.now().popped>=0 && t.now().popped<.1 && std::abs(t.now().pressure-.3)<.01 && t.now().naked,"too much pressure");
    t.b.numbers={9999};
    t.b.wait(8);
    check(t.now().laid==Laid::Fried && t.now().prize==50 && t.now().green==0,"fried egg");
    // Time in the zone, from one push: 1.0 falls to 0.9, then to 0.5.
    t.b.wait(5);
    start();
    t.b.wait(2);
    m.push(10);
    t.b.wait(3);
    check(std::abs(t.now().green*8-.4/.42)<.001,"exact time in the zone");
}

void overrun() {
    Table t;
    auto& m=t.m;
    t.party(hen);
    // First the wheel. It waits, turns for ten seconds and tells nothing before it stands still.
    t.b.numbers={2,500};
    t.b.wait(.02);
    auto v=t.now();
    int before=v.credit;
    check(v.phase==Phase::Wheel && t.b.numbers.empty() && !v.spins && v.wheel==0 && v.left<=3 && v.left>2.9 &&
          m.press(Slot::Key::Main) && m.push(1)==409,"the wheel");
    t.b.wait(2.9);
    check(t.now().wheel==0 && t.now().wheelSpeed==0,"the wheel waits three seconds");
    double turned=0, fastest=0;
    for (int i=0; i<99; ++i) {
        t.b.wait(.1);
        v=t.now();
        check(v.phase==Phase::Wheel && v.wheel>=turned && !v.spins && has(m,"\"spins\":0,"),"the wheel turns and keeps its secret");
        turned=v.wheel;
        fastest=std::max(fastest,v.wheelSpeed);
        if (i==90) check(v.wheelSpeed>0 && v.wheelSpeed<1,"it runs out slowly");
    }
    t.b.wait(.2);
    v=t.now();
    check(fastest>9 && v.spins==5 && int(v.wheel)==52 && v.wheelSpeed==0 && has(m,"\"spins\":5,") &&
          v.message=="5 FREE SPINS!","the wheel stops at five");
    // Nothing, a pair, three of a kind, nothing, nothing
    t.b.numbers={0,1,3, 1,1,3, 2,2,2, 0,1,3, 0,1,3};
    t.b.wait(2.2);
    v=t.now();
    check(v.phase==Phase::Overrun && t.b.numbers.empty() && v.freeSpin<0 && v.points<1000 && m.take()==409,"overrun");
    long long last=0;
    int spins=0;
    for (int i=0; i<339; ++i) {
        t.b.wait(.1);
        v=t.now();
        check(v.phase==Phase::Overrun && v.points>=last && v.credit==before,"the counter only climbs");
        if (v.freeSpin>=0) spins|=1<<v.freeSpin;
        last=v.points;
        if (i==100) check(m.push(3)==204 && t.now().points>=last+3000,"clucks count");
        if (i==160) check(v.freeSpin==2 && v.reels[0].symbol==Slot::Hen && !v.reels[0].moving,"free spin");
    }
    check(spins==31 && has(m,"\"credit\":"+std::to_string(before)+','),"five free spins");
    t.b.wait(.2);
    v=t.now();
    // 65 + 200 + 1350 + 65 + 65 + 200 thousandths, and three clucks of 1000 points
    auto secret=[&] { v=t.now(); return v.phase==Phase::Winner && !v.prize && !v.payout && v.credit==before && has(m,"\"phase\":\"winner\"") &&
        has(m,"\"prize\":0,") && v.message.find_first_of("0123456789")==std::string::npos; };
    check(secret() && v.points==1948000 && v.song==Slot::silentSeconds,"the biggest winner ever");
    for (int i=0; i<200; ++i) { check(secret() && v.beat>=0 && v.beat<=1,"no credits before the end"); t.b.wait(.1); }
    check(m.push(3)==204 && m.press(Slot::Key::Main) && t.now().cheer==4 && m.take()==409,"cheers");
    t.b.wait(.4);
    v=t.now();
    check(v.phase==Phase::Prize && v.prize==194 && v.credit==before+194 && v.message=="194 C" && has(m,"\"prize\":194,"),"only the credits");
    t.b.wait(4.6);
    check(t.now().phase==Phase::Idle && has(m,R"("party":"overrun")"),"the chickens leave");
    t.party(hen);
    t.b.numbers={2,0};
    t.b.wait(.02);
    t.now();
    t.b.wait(15.2);
    t.now();
    for (int i=0; i<300; ++i) { t.b.numbers.assign(20,8999); m.push(20); t.b.wait(.1); }
    t.b.numbers.clear();
    check(t.now().points>7050000 && t.now().points<=7150000,"taps are limited"); // Five times three of a kind
    t.b.wait(40);
    check(t.now().phase==Phase::Idle,"overrun ends");
    // Every field of the wheel, from its start to its end
    std::set<int> seen;
    for (int field=0; field<Slot::wheelFields; ++field) {
        t.party(hen);
        t.b.numbers={field,field%2 ? 999 : 0};
        t.b.wait(.02);
        t.now();
        t.b.wait(13.1);
        v=t.now();
        int spins=v.spins;
        seen.insert(spins);
        check(spins==Slot::wheel[size_t(field)] && int(v.wheel)%Slot::wheelFields==field,"the pointer shows the number");
        t.b.wait(2.1);
        double whole=Slot::overrunSeconds(spins);
        long long points=0;
        int last=-1;
        for (double at=0; at<whole-.2; at+=.1) {
            v=t.now();
            check(v.phase==Phase::Overrun && v.spins==spins && v.points>=points && v.freeSpin>=last && v.freeSpin<=last+1,"free spins in order");
            // The reels stand still before the next spin starts, and their points are counted.
            if (v.freeSpin>last && last>=0) check(points>=(last+1)*1350000LL,"every free spin counts");
            points=v.points;
            last=v.freeSpin;
            t.b.wait(.1);
        }
        check(last==spins-1 && whole<54,"all free spins");
        t.b.wait(33);
        check(t.now().phase==Phase::Idle && t.now().prize==135*spins+20,"every free spin pays");
        m.credit(10000);
    }
    check(int(seen.size())==10 && *seen.begin()==3 && *seen.rbegin()==12,"three to twelve free spins");
}

void basket() {
    Table t;
    auto& m=t.m;
    auto play=[&](int field,int stake) {
        t.spin(field,{feather,egg,pan},{feather,egg,pan},lemon,stake);
        t.b.wait(6.6);
        return t.now();
    };
    check(play(4,1).eggs==1 && t.now().added==1 && m.move(1)==409,"every game adds an egg");
    check(play(19,1).eggs==4 && t.now().added==3 && has(m,"\"eggs\":4,\"basket\":40"),"a rotten egg adds three");
    for (int i=0; i<35; ++i) check(play(4,1).phase==Phase::Idle,"collect");
    check(t.now().eggs==39,"almost full");
    t.spin(4,{feather,egg,pan},{feather,egg,pan},lemon,5);
    t.b.wait(6.6);
    auto v=t.now();
    int before=v.credit;
    check(v.phase==Phase::Show && v.party==Party::Basket && v.eggs==40 && v.message=="The basket is full!","full");
    t.b.numbers.clear();
    for (int i=0; i<40; ++i) { t.b.numbers.push_back(i%4); t.b.numbers.push_back(i==10 ? 0 : i==11 || i==12 ? 4 : 19); }
    t.b.wait(4.6);
    v=t.now();
    check(v.phase==Phase::Catch && v.eggs==0 && t.b.numbers.empty() && v.lane==1 && m.move(4)==400 && m.move(-1)==400 &&
          m.push(1)==409,"the eggs come back");
    check(m.press(Slot::Key::Right) && t.now().lane==2 && t.now().laneBefore==1,"arrows move the basket");
    m.digit(3);
    check(t.now().lane==3 && has(m,"\"lane\":3"),"digits too");
    int caught=0;
    for (int i=0; i<40; ++i) {
        const auto& d=v.rain[size_t(i)];
        check(d.lane==i%4 && (!i || d.at>v.rain[size_t(i-1)].at+.5) && d.at-d.fall>0 && d.at<Slot::catchSeconds,"rain");
        t.b.wait(d.at-.05-t.now().at);
        check(!t.now().rain[size_t(i)].caught,"still in the air");
        // Catch all but two, and one of the two rotten ones.
        bool want=i!=20 && i!=21 && i!=12;
        m.move(want ? d.lane : (d.lane+1)%4);
        t.b.wait(.1);
        check(t.now().rain[size_t(i)].caught==want,"caught where the basket stands");
        caught+=want;
    }
    v=t.now();
    check(caught==37 && v.score==35-3+5 && v.credit==before,"score");
    t.b.wait(3);
    v=t.now();
    // The average price was a little above one franc, in spite of the last expensive game.
    check(v.phase==Phase::Prize && v.tenths==19 && v.prize==110*19/10 && v.credit==before+v.prize,"basket prize");
    t.b.wait(5);
    check(t.now().phase==Phase::Idle && t.now().eggs==0 && has(m,R"("party":"basket")"),"a new basket");
    // A party game comes first, then the basket.
    for (int i=0; i<39; ++i) play(4,1);
    t.party(pan);
    t.b.numbers.clear();
    t.b.wait(.1);
    t.now();
    m.take();
    check(t.now().phase==Phase::Prize && t.now().party==Party::Fry,"fry first");
    t.b.wait(4.6);
    check(t.now().phase==Phase::Show && t.now().party==Party::Basket,"then the eggs");
    before=t.now().credit;
    m.close();
    check(has(m,"\"credit\":"+std::to_string(before+200)+',') && has(m,"\"eggs\":0"),"an interrupted basket pays the average once");
}

void light() {
    for (int steps=80; steps<100; ++steps) {
        double last=0;
        for (int i=1; i<=steps; ++i) {
            double gap=Slot::stepTime(i,steps)-Slot::stepTime(i-1,steps);
            check(gap>last,"the light must slow down");
            check(std::abs(Slot::stepsAt(Slot::stepTime(i,steps),steps)-i)<1e-6,"timetable");
            last=gap;
        }
        check(Slot::stepTime(steps,steps)==Slot::spinSeconds && last>0.6 && last<0.75,"the last field takes longest");
    }
    // Light and reels continue from where they stopped, reach their targets and never jump.
    Bench b;
    std::mt19937 rng(3);
    auto options=b.options();
    options.random=[&](int n) { return int(rng()%unsigned(n)); };
    Slot m({},options);
    m.credit(100000);
    m.open();
    for (int i=0; i<60; ++i) {
        auto before=*m.view();
        check(m.spin(lemon,1)==204,"spin");
        auto v=*m.view();
        check(v.light==before.light,"start at the last field");
        int light=v.light;
        for (int k=0; k<651; ++k) {
            b.wait(.01);
            auto next=*m.view();
            int moved=(next.light-light+20)%20;
            check(moved<=1,"the light passes every field");
            for (size_t r=0; r<3; ++r) if (!v.wild && next.phase==Phase::Spin && k<640) {
                double way=std::fmod(next.reels[r].position-v.reels[r].position+20.0000001,20.);
                check(way<1.2,"the reels turn forwards without jumps");
            }
            light=next.light;
            v=next;
        }
        check(v.landed && Slot::ring[size_t(v.light)]==v.landing,"stop at the target");
        b.wait(180);
        m.view();
    }
}

// Whole evenings through the machine itself. Skill makes a difference, but not too much.
struct Player { double aim, push; bool hold, two; double react, grab; };
// Wins and parties count games. The shares are what each part pays back.
struct Evening { double payback=0, wins=0, parties=0, minis=0, treats=0, big=0, basket=0; std::array<double,Slot::minis+1> average{}; };
Evening evening(Player player,unsigned seed) {
    constexpr int games=200000;
    Bench b;
    std::mt19937 rng(seed);
    std::normal_distribution<double> error(0,1);
    auto options=b.options();
    options.random=[&](int n) { return std::uniform_int_distribution<int>(0,n-1)(rng); };
    Slot m({},options);
    m.open();
    double paid=0, won=0;
    int winners=0, party=0, baskets=0, quick=0;
    double treats=0, big=0, basket=0;
    std::array<double,Slot::minis+1> sums{}, counts{};
    auto luck=[&]{ return std::uniform_real_distribution<double>(0,1)(rng); };
    unsigned picks=player.two ? 3 : 1;
    int price=player.two ? 200 : 100;
    m.credit(100000);
    int last=m.view()->credit;
    for (int i=0; i<games; ++i) {
        if (last<10000) { m.credit(100000); last+=100000; }
        if (last>800000) { m.reset(); last=0; m.credit(100000); last=100000; }
        check(m.spin(picks,1)==204,"spin");
        paid+=price;
        b.wait(2.5);
        auto v=*m.view();
        if (player.hold && v.choosing && !v.wild) {
            int held=0, lone=-1;
            for (int r=0; r<3; ++r) {
                held+=v.reels[size_t(r)].held;
                if (v.reels[size_t(r)].symbol!=Slot::Feather && v.reels[size_t(r)].symbol!=Slot::Corn) lone=r;
            }
            if (!held && lone>=0) m.hold(lone,true);
        }
        b.wait(4.1);
        while ((v=*m.view()).phase!=Phase::Idle) switch (v.phase) {
        case Phase::Fox:
            if (player.hold) m.shoo();
            b.wait(2.5);
            break;
        case Phase::Show:
            ++(v.party==Party::Basket ? baskets : party);
            b.wait(4.6001);
            break;
        case Phase::Fry:
            if (player.react<0) b.wait(3+std::uniform_real_distribution<double>(0,10)(rng));
            else {
                while (v.phase==Phase::Fry && !v.smoking) { b.wait(.1); v=*m.view(); }
                b.wait(std::max(.2,player.react+.35*error(rng)*(player.aim>0)));
            }
            m.take();
            break;
        case Phase::Aim: {
            double target=player.aim<0 ? 20+std::uniform_real_distribution<double>(0,100)(rng)
                : (player.aim>0 ? 85 : 100)-v.wind+player.aim*error(rng);
            m.launch(std::clamp(int(std::lround(100*std::sqrt(std::max(0.,target)/130))),0,100),45);
            b.wait(4.7);
            break;
        }
        case Phase::Push: {
            b.wait(1.4);
            m.push(8);
            double until=9.4*player.push+1.5*(1-player.push);
            while ((v=*m.view()).phase==Phase::Push && v.at<until) { if (v.pressure<.7) m.push(1); b.wait(.12); }
            b.wait(10);
            break;
        }
        case Phase::Overrun:
            for (int k=0; k<(player.hold ? 5 : 1); ++k) m.push(12);
            b.wait(m.view()->left+.001);
            break;
        case Phase::Catch:
            for (const auto& d:v.rain) if (player.grab>0) {
                b.wait(d.at-.05-m.view()->at);
                bool good=std::uniform_real_distribution<double>(0,1)(rng)<player.grab;
                m.move(good==(d.kind!=Slot::Rain::Rotten) ? d.lane : (d.lane+1)%4);
            }
            b.wait(37-m.view()->at);
            break;
        case Phase::Ready: ++quick; b.wait(3.4001); break;
        case Phase::Whack:
            for (const auto& pop:v.pops) {
                double react=player.react<0 ? .2+luck() : player.aim>0 ? .5+.25*std::abs(error(rng)) : .4;
                b.wait(std::max(0.,pop.at+react-m.view()->at));
                bool seen=player.react<0 ? luck()<.5 : player.aim>0 ? luck()<.95 : true;
                if (seen && (pop.fox || player.react<0)) m.move(pop.lane);
            }
            b.wait(8.41-m.view()->at);
            break;
        case Phase::Race: m.move(int(rng()%4)); m.push(1); b.wait(12.001); break;
        case Phase::Buckets: {
            b.wait(1);
            int home=m.view()->under;
            b.wait(5);
            v=*m.view();
            int place=int(std::lround(v.bucket[size_t(home)]));
            m.move(luck()<(player.react<0 ? .3 : player.aim>0 ? .7 : 1) ? place : (place+1)%4);
            break;
        }
        case Phase::Road: {
            // Wait for a gap in the next lane, with a human delay.
            double sharp=player.react<0 ? 0 : player.aim>0 ? .75 : 1;
            while ((v=*m.view()).phase==Phase::Road) {
                if (v.step>Slot::roads) { b.wait(.1); continue; }
                bool clear=v.step==Slot::roads;
                if (!clear) {
                    double period=Slot::roadPeriod[v.step], since=v.cars[size_t(v.step)];
                    clear=since>Slot::roadDanger+.08 && since<period-Slot::roadDanger-.55;
                }
                if (!clear && luck()<sharp*.1+.9*(sharp>0)) { b.wait(.05); continue; }
                b.wait(sharp<=0 ? .3+.6*luck() : sharp<1 ? .12+.14*std::abs(error(rng)) : .02);
                m.hop();
                b.wait(.16);
            }
            break;
        }
        case Phase::Tower: {
            // Let go when she is above the others, a little late.
            while ((v=*m.view()).phase==Phase::Tower) {
                double below=v.dropped ? v.tower[size_t(v.dropped-1)].x : 0;
                if (!v.hanging) { b.wait(.05); continue; }
                if (player.react<0) b.wait(.2+1.5*luck());
                else if (std::abs(v.swinging-below)>.12) { b.wait(.02); continue; }
                else if (player.aim>0) b.wait(.09*std::abs(error(rng)));
                m.hop();
            }
            break;
        }
        case Phase::Choir: {
            std::vector<int> heard;
            double at=-1;
            while ((v=*m.view()).phase==Phase::Choir) {
                if (!v.picking) {
                    if (v.singer>=0 && v.note<.05 && v.at-at>.3) { heard.push_back(v.singer); at=v.at; }
                    b.wait(.04);
                    continue;
                }
                double right=player.react<0 ? .6 : player.aim>0 ? v.verse==0 ? .985 : v.verse==1 ? .96 : .93 : 1;
                for (int lane:heard) { m.move(luck()<right ? lane : (lane+1)%4); b.wait(.42); }
                heard.clear();
                at=-1;
            }
            break;
        }
        case Phase::Slaughter: {
            // Let the cleaver go a moment before she is there, more or less.
            while ((v=*m.view()).phase==Phase::Slaughter) {
                if (player.react<0) { b.wait(.7+1.2*luck()); m.hop(); continue; }
                double next=9;
                for (const auto& hen:v.herd) for (double t=0; t<6 && hen.hit<0; t+=.01)
                    if (Slot::runnerAt(hen.gait,v.at+t+Slot::chopSeconds-hen.at)>=0) {
                        if (t>0) next=std::min(next,t);
                        break;
                    }
                if (next>8) { b.wait(.2); continue; }
                b.wait(std::max(0.,next+(player.aim>0 ? .1*error(rng) : 0)));
                m.hop();
                b.wait(.15);
            }
            break;
        }
        case Phase::Treat:
            treats+=v.treat;
            sums[size_t(v.mini)]+=v.treatTenths;
            ++counts[size_t(v.mini)];
            b.wait(2.8001);
            break;
        case Phase::Winner: b.wait(v.left+.001); break;
        case Phase::Prize:
            (v.party==Party::Basket ? basket : big)+=v.prize;
            b.wait(v.left+.001);
            break;
        default: b.wait(.5);
        }
        check(v.phase==Phase::Idle && v.credit==last-price+v.payout,"the credit follows every game");
        last=v.credit;
        won+=v.payout;
        winners+=v.payout>0;
    }
    Evening e{won/paid,double(winners)/games,double(games)/party,double(games)/quick,treats/paid,big/paid,basket/paid,{}};
    for (size_t i=1; i<=Slot::minis; ++i) e.average[i]=sums[i]/counts[i];
    return e;
}

void payback() {
    struct Case { const char* name; Player player; double low, high; } cases[]={
        {"perfect",{0,1,true,false,1.5,1},.86,.93}, {"typical",{7,.7,true,false,1.1,.75},.83,.87},
        {"typical with two fruits",{7,.7,true,true,1.1,.75},.83,.87}, {"careless",{-1,.1,false,false,-1,0},.63,.73}};
    std::vector<std::future<Evening>> running;
    for (auto& c:cases) running.push_back(std::async(std::launch::async,[&c] { return evening(c.player,11); }));
    bool fine=true;
    for (size_t i=0; i<running.size(); ++i) {
        auto e=running[i].get();
        std::printf("  %s: payback %.1f%% (quick games %.1f%%, party games %.1f%%, basket %.1f%%), wins %.1f%%,\n"
                    "    a quick game every %.1f games (%.1f %.1f %.1f %.1f %.1f %.1f %.1f tenths), a party game every %.1f\n",cases[i].name,
                    100*e.payback,100*e.treats,100*e.big,100*e.basket,100*e.wins,e.minis,e.average[1],e.average[2],e.average[3],e.average[4],e.average[5],e.average[6],e.average[7],e.parties);
        fine=fine && e.payback>cases[i].low && e.payback<cases[i].high;
    }
    check(fine,"payback");
    // The system's random numbers reach every field.
    std::set<int> seen;
    Bench b;
    auto options=b.options();
    options.random={};
    Slot m({},options);
    m.credit(100000);
    m.open();
    for (int i=0; i<400; ++i) {
        m.spin(lemon,1);
        b.wait(150);
        seen.insert(m.view()->light);
        b.wait(10);
        m.view();
    }
    check(seen.size()==20,"system random numbers");
}

void storage(const fs::path& dir) {
    auto file=dir/"slot.tsv";
    Bench b;
    auto start=[&](Slot& m,int field,int reel) {
        int steps=((field-m.view()->light)%20+20)%20;
        b.numbers={steps,reel,reel,reel,0,1,3};
        return m.spin(lemon|bell,2);
    };
    auto row=[&] {
        std::ifstream input(file);
        std::string head,text;
        std::getline(input,head);
        std::getline(input,text);
        return head+'\n'+text;
    };
    {
        Slot m(file,b.options());
        m.open();
        check(m.credit(2000)==204 && start(m,1,feather)==204 && m.view()->credit==1600,"spin");
        check(row()=="fireplace-slot\t2\n1600\t500\t8\t0\t17\t2\t1\t400\t0\t0\t0\t-1\t-1","saved before the light starts");
    }
    {
        // As after a power cut while the light runs.
        Slot m(file,b.options());
        check(has(m,"\"credit\":2100,") && has(m,"\"pot\":8,\"eggs\":0,") &&
              has(m,R"("fruits":["lemon","bell"],"games":1,"played":400,"won":500)"),"the prize survives a restart");
        m.open();
        chmod(dir.c_str(),0500);
        check(m.spin(lemon,1)==500 && m.view()->phase==Phase::Idle && m.credit(100)==500 && m.reset()==500 &&
              m.view()->credit==2100 && m.view()->pot==8,"a failed save changes nothing");
        chmod(dir.c_str(),0700);
        check(start(m,4,pan)==204,"spin");
        b.wait(12);
        check(m.view()->phase==Phase::Fry && m.view()->credit==1700,"fry");
    }
    {
        Slot m(file,b.options());                           // The average prize
        check(has(m,"\"credit\":2500,") && has(m,"\"eggs\":1,"),"a power cut during a party game");
        m.open();
        check(start(m,1,feather)==204,"spin");
        m.close();
        check(!m.active() && has(m,"\"credit\":2600,"),"closing keeps the prize");
        m.open();
        check(start(m,1,feather)==204,"spin");
        b.wait(6.6);
        check(m.view()->credit==2700,"win");
        for (int i=0; i<200 && row().find("\t2\n2700\t0\t")==std::string::npos; ++i) std::this_thread::sleep_for(10ms);
        check(row().find("\t2\n2700\t0\t")!=std::string::npos,"results are saved in the background");
        check(start(m,0,feather)==204,"spin");
        b.wait(6.6);
        check(m.view()->wild,"wild");
    }
    {
        Slot m(file,b.options());
        m.open();
        check(m.view()->wild,"Carmelo keeps his seat");
        for (int i=0; i<9; ++i) check(m.credit(100000)==204,"fill");
        check(m.credit(100000)==409 && m.credit(90000)==204,"upper limit");
        b.wait(1);
        b.numbers={1,0,1,3,0,1,3};
        check(m.spin(lemon,5)==204 && m.credit(6000)==204,"money during a game");
        b.wait(7);
        check(m.view()->credit<=Slot::limit,"wins stop at the limit");
    }
    std::ofstream(file)<<"fireplace-slot\t1\n500\t3\t2\t5\t17\t5\t9\t900\t700\n";
    {
        Slot m(file,b.options());
        check(has(m,"\"credit\":3500,") && has(m,"\"stake\":5,") && has(m,"\"games\":9,\"played\":900,\"won\":700"),
              "old free spins become money");
    }
    for (const char* text:{"","fireplace-slot\t2\n","fireplace-slot\t1\n5\t6\n","something else\n1\t2\n",
                           "fireplace-slot\t2\n-5\t-1\t-9\t3\t99\t4\tx\t\t-1\n"}) {
        std::ofstream(file)<<text;
        Slot m(file,b.options());
        m.open();
        auto v=*m.view();
        check(v.credit==0 && v.pot==0 && v.picks==0 && v.stake==1 && !v.wild,"damaged file");
    }
}

void opening() {
    Bench b;
    Slot m({},b.options());
    m.credit(1000);
    m.open();
    b.wait(299);
    check(m.active() && m.select(lemon,1)==204,"open");
    b.wait(299);
    check(m.active(),"input keeps it open");
    b.wait(2);
    check(!m.active() && !m.view() && has(m,"\"open\":0,\"phase\":\"idle\",\"at\":0"),"closes after five minutes");
    check(Slot::parse("lemon,bell")==17 && Slot::parse("")==0 && Slot::parse("cherry")==-1 &&
          Slot::parse("lemon,lemon")==-1 && Slot::parse("lemon,")==-1,"fruit names");
    check(Slot::credits(5)=="5 C" && Slot::credits(1234567)=="1’234’567 C","amounts");
}

// Real buttons: Main and four numbers, without any phone
void hardware() {
    Bench b;
    Slot m({},b.options());
    m.credit(100000);
    check(m.button(1)==409 && m.button(5)==400 && m.button(-1)==400 && !m.active() && m.button(0)==204 && m.active(),"Main opens the machine");
    check(m.button(0)==409 && m.view()->phase==Phase::Idle,"no spin without a fruit");
    check(m.button(1)==204 && m.button(4)==204 && m.view()->picks==(1|8) && m.button(2)==204 && m.view()->picks==2,"pick fruits");
    auto start=[&](int reel) {
        b.numbers={0,reel,reel,reel,feather,egg,pan};
        check(m.button(0)==204 && m.view()->phase==Phase::Spin && b.numbers.empty() && m.button(0)==409,"spin");
    };
    b.numbers={0,feather,egg,pan,feather,egg,pan};
    check(m.button(0)==204 && m.button(1)==409,"spin");
    b.wait(2.5);
    check(m.button(3)==204 && m.view()->reels[2].held && m.button(3)==204 && !m.view()->reels[2].held && m.button(4)==409,"hold");
    b.wait(4.1);
    check(m.view()->phase==Phase::Idle && m.button(0)==409,"a late hit starts nothing");
    b.wait(1.3);
    start(sling);
    b.wait(11.2);
    auto v=*m.view();
    check(v.phase==Phase::Aim && m.button(0)==409,"a late hit throws nothing");
    check(m.button(1)==204 && m.view()->power==v.power-10 && m.button(2)==204 && m.view()->power==v.power &&
          m.button(3)==204 && m.view()->angle==v.angle-5 && m.button(4)==204 && m.view()->angle==v.angle,"aim");
    b.wait(.7);
    check(m.button(0)==204 && m.view()->phase==Phase::Flight && m.button(0)==409,"throw");
    b.wait(60);
    check(m.view()->phase==Phase::Idle,"the game ends");
    start(pan);
    b.wait(14);
    check(m.view()->phase==Phase::Fry && m.button(2)==409 && m.button(0)==204 && m.view()->phase==Phase::Prize,"take him out");
    b.wait(20);
    start(egg);
    b.wait(12);
    check(m.button(0)==204 && m.view()->pressure>0,"push");
}

void sound() {
    for (const char* clucks:{"assets/chicken.wav","","assets/slot.png"}) {
        Table t;
        auto& m=t.m;
        m.close();
        Bench b;
        auto options=b.options();
        options.clucks=clucks;
        Slot loud({},options);
        std::vector<float> buffer(2*480);
        auto run=[&](double seconds,float music=0) {
            float peak=0;
            for (int i=0; i<int(seconds*100+.5); ++i) {
                std::fill(buffer.begin(),buffer.end(),music);
                loud.mix(buffer.data(),480);
                for (float s:buffer) {
                    check(std::isfinite(s) && std::abs(s)<=1,"sound range");
                    peak=std::max(peak,std::abs(s));
                }
                b.wait(0.01);
                loud.view();                                // The display moves the game along
            }
            return peak;
        };
        check(run(0.1)==0,"closed machine is silent");
        loud.credit(100000);
        loud.volume(100);
        loud.open();
        run(2);
        check(run(0.1)<.001f,"quiet without a game");
        for (int reel:{feather,corn,pan,sling,egg,hen}) {
            for (int i=0; i<4000 && loud.view()->phase!=Phase::Idle; ++i) b.wait(.01);
            run(6);
            b.numbers={1,reel,reel,reel,0,0,0};
            check(loud.spin(lemon,1)==204,"spin");
            check(run(1.3)>.05f && run(5.1)>.1f && run(1)>.05f,"spin and result are audible");
            if (reel==feather || reel==corn) continue;
            check(run(3.8)>.1f,"intro");
            check(run(.3)>.02f,"party game");
            run(2);
            loud.take();
            loud.push(3);
            loud.launch(70,45);
            check(run(1.5)>.05f,"action");
            // Ends by itself, with every loop stopped.
            run(72);
            check(loud.view()->phase==Phase::Idle && run(.3)<.001f,"sounds end");
        }
        // Quick games and surprises are loud and end as well.
        for (int kind=0; kind<Slot::minis; ++kind) {
            b.numbers={(24-loud.view()->light)%20,feather,egg,pan,feather,egg,pan,19,0,8+kind,kind};
            loud.spin(lemon,1);
            check(run(6.5)>.05f && loud.view()->phase==Phase::Ready && int(loud.view()->mini)==kind+1,"quick game");
            check(run(3.4)>.05f && run(2)>.05f,"quick game is audible");
            if (kind==5) run(.5);                           // The hens have to finish first
            for (int lane=0; lane<4; ++lane) loud.move(lane);
            loud.push(2);
            loud.hop();
            check(run(1)>.05f,"action");
            run(20);
            check(loud.view()->phase==Phase::Idle && run(.3)<.001f,"quick games end");
            b.numbers={(24-loud.view()->light)%20,feather,egg,pan,feather,egg,pan,0,0,10+kind%6};
            loud.spin(lemon,1);
            check(run(6.5)>.05f,"surprise");
            run(6);
            check(run(.3)<.001f,"surprises end");
        }
        // The hens sing without other music, which has to wait until they are done.
        for (const char* event:{"choir","overrun"}) {
            loud.trigger(event);
            check(!loud.alone(),"the music fades first");
            run(5,.5f);
            check(loud.alone() && loud.view()->solo && has(loud,"\"solo\":1"),"alone");
            loud.trigger("stop");
            check(!loud.view()->solo,"over");
            run(.1,.5f);
            check(!loud.alone(),"the music goes on");
            run(8,.5f);
        }
        loud.trigger("slaughter");
        run(8,.5f);
        check(!loud.alone() && !loud.view()->solo,"but only for them");
        loud.trigger("stop");
        run(8,.5f);
        // Music becomes quieter during a party game and returns.
        b.numbers={3,pan,pan,pan,0,0,0,0};
        loud.volume(0);
        run(1);
        loud.spin(lemon,1);
        check(run(5,.5f)==.5f,"music plays on during a spin");
        run(5,.5f);
        check(std::abs(run(.1,.5f)-.175f)<.01f,"quiet music");
        run(42,.5f);
        check(std::abs(run(.1,.5f)-.5f)<.01f,"the music returns");
        loud.volume(100);
        b.numbers={1,pan,pan,pan,0,0,0,0};
        loud.spin(lemon,1);
        run(12);
        loud.close();
        run(4);
        check(run(1)==0,"closing ends the sound");
        check(run(.1,.25f)==.25f,"music passes through");
    }
}

void threads(const fs::path& dir) {
    Slot m(dir/"busy.tsv");
    m.credit(100000);
    m.open();
    std::atomic<int> accepted{0};
    std::atomic<bool> stop{false};
    std::thread audio([&]{ std::vector<float> s(1024); while (!stop) m.mix(s.data(),512); });
    std::thread draw([&]{ while (!stop) { m.view(); m.status(); } });
    std::vector<std::thread> players;
    for (int i=0; i<8; ++i) players.emplace_back([&]{
        if (m.spin(lemon,1)==204) ++accepted;
        m.credit(100);
        m.hold(0,true);
        m.push(1);
        m.press(Slot::Key::Main);
    });
    for (auto& t:players) t.join();
    check(accepted==1 && m.view()->credit==100000-100+800,"simultaneous spins");
    m.close();
    stop=true;
    audio.join();
    draw.join();
}

// The controller mode. The test plays the game master.
struct Casino {
    using Machine=Slot::Machine;
    static constexpr const char* ann="11111111-1111-4111-8111-111111111111";
    static constexpr const char* ben="22222222-2222-4222-8222-222222222222";
    static constexpr const char* cleo="33333333-3333-4333-8333-333333333333";
    struct Game { std::string id, visit, game, state, win, on, result; int bet=0; };
    fs::path dir;
    // The disk's thread also starts games, so this clock is shared.
    std::mutex mutex;
    std::deque<int> numbers;
    Slot::Clock::time_point time{1h};
    std::unique_ptr<Slot> m;

    explicit Casino(fs::path folder,bool on=true) : dir(std::move(folder)) {
        fs::create_directories(dir);
        start();
        if (on) check(m->control(true)==204 && m->controlled(),"controller mode on");
        m->hear();
    }
    ~Casino() { chmod(dir.c_str(),0700); }
    Slot::Options options() {
        return {[this](int n) {
            std::lock_guard<std::mutex> guard(mutex);
            if (numbers.empty()) return 0;
            int value=numbers.front();
            numbers.pop_front();
            return value%n;
        },[this]{ std::lock_guard<std::mutex> guard(mutex); return time; },{},{}};
    }
    void start() { m.reset(); m=std::make_unique<Slot>(dir/"slot.tsv",options()); }
    // What the disk has at this moment is all that is left.
    std::unique_ptr<Casino> cut(const char* name) {
        auto to=dir.parent_path()/(dir.filename().string()+"-"+name);
        fs::create_directories(to);
        // Only whole files: a temporary one may get its real name at this very moment.
        for (const char* name:{"slot.tsv","controller.tsv"})
            if (fs::exists(dir/name)) fs::copy_file(dir/name,to/name,fs::copy_options::overwrite_existing);
        return std::make_unique<Casino>(to,false);
    }
    // The game master asks all the time.
    void wait(double seconds,bool asks=true) {
        {
            std::lock_guard<std::mutex> guard(mutex);
            time+=std::chrono::duration_cast<Slot::Clock::duration>(std::chrono::duration<double>(seconds));
        }
        if (asks) m->hear();
        m->active();
    }
    int seat(const char* id,Machine machine=Machine::Slot,int balance=5000,const char* name="Ann",int price=100) {
        Slot::Arrival a;
        a.id=id;
        a.name=name;
        a.back="http://192.168.1.2/me";
        a.machine=machine;
        a.balance=balance;
        a.unit={price,"C",false};
        return m->arrive(a);
    }
    std::string json() { return m->report(false,"1").json; }
    bool says(const std::string& text) { return json().find(text)!=std::string::npos; }
    bool shows(const std::string& text,const char* who="") { return m->status(who).find(text)!=std::string::npos; }
    std::vector<Game> games() {
        static const std::regex row(R"re(\{"id":"([0-9a-f]{32})","visit":"([^"]*)","game":"(\w+)","state":"(\w+)","bet":(\d+),"win":(null|\d+),"on":"([^"]*)","result":(null|"[^"]*")\})re");
        auto text=json();
        std::vector<Game> all;
        for (std::sregex_iterator i(text.begin(),text.end(),row), end; i!=end; ++i)
            all.push_back({(*i)[1],(*i)[2],(*i)[3],(*i)[4],(*i)[6],(*i)[7],(*i)[8],std::stoi((*i)[5])});
        return all;
    }
    Game only() {
        auto all=games();
        check(all.size()==1,"one game");
        return all[0];
    }
    Game of(const char* visit) {
        for (auto& g:games()) if (g.visit==visit) return g;
        throw std::runtime_error("no game of this visit");
    }
    // Things that wait for the disk happen in the background.
    template<class Done> void until(Done done,const char* what) {
        for (int i=0; i<500; ++i) {
            if (done()) return;
            std::this_thread::sleep_for(10ms);
        }
        check(false,what);
    }
    void finished(const char* what) { until([&]{ auto all=games(); return !all.empty() && std::all_of(all.begin(),all.end(),[](const Game& g) { return g.state=="finished"; }); },what); }
    // The light goes to a field, and the reels stop as told.
    void light(int field,std::array<int,3> reels={feather,egg,pan},std::initializer_list<int> more={}) {
        int now=m->view()->light;
        std::lock_guard<std::mutex> guard(mutex);
        numbers={((field-now)%20+20)%20,reels[0],reels[1],reels[2],feather,egg,pan};
        numbers.insert(numbers.end(),more);
    }
    // A bet that is booked
    std::string bet(unsigned picks=lemon,int stake=1) {
        check(m->spin(picks,stake,ann)==204,"asks for the bet");
        auto id=only().id;
        check(m->accept(id,4000)==200 && only().state=="running","the light turns");
        return id;
    }
};

void booking(const fs::path& dir) {
    using Machine=Slot::Machine;
    Casino c(dir/"booking");
    auto& m=*c.m;
    check(c.says(R"("open":false,"busy":null,"disk":true,"pot":0,"game":null,"phase":"idle","seats":{"slot":1,"roulette":8},"visits":[],"games":[])"),"an empty casino");
    check(c.seat(c.ann)==200 && m.active() && c.says(R"("seats":{"slot":0,"roulette":0},"visits":[{"id":"11111111-1111-4111-8111-111111111111","game":"slot","idle":0}])"),"seated");
    check(c.seat(c.ben)==423 && c.seat(c.ben,Machine::Roulette)==409,"the machine is in use");
    check(c.seat(c.ann,Machine::Slot,4321,"Anna")==200 && c.shows(R"("name":"Anna","credit":4321,"seated":1)",c.ann),"a known visit gets a new name and balance");
    c.seat(c.ann);

    // Accepted
    check(m.spin(0,1,c.ann)==400 && m.spin(lemon,1,c.ben)==423 && m.spin(lemon,1,"phone")==423,"who and what");
    check(m.spin(lemon|bell,2,c.ann)==204,"asks");
    auto g=c.only();
    check(g.visit==c.ann && g.game=="slot" && g.state=="asked" && g.bet==400 && g.win=="null" && g.on=="lemon, bell" && g.result=="null","the question");
    c.wait(2.9);
    check(m.view()->phase==Phase::Idle && m.view()->asking && !m.view()->played && c.only().state=="asked" && m.view()->message=="One moment…","nothing turns before the answer");
    check(m.spin(lemon,1,c.ann)==409 && m.select(bell,1)==409,"one question at a time");
    check(m.accept("00000000000000000000000000000000",5)==404,"an unknown game never starts");
    c.light(1);                                             // Lemon
    check(m.accept(g.id,4600)==200 && m.view()->phase==Phase::Spin && c.only().state=="running" && c.shows("\"credit\":4600,\"seated\"",c.ann),"accepted");
    c.wait(1);
    check(m.accept(g.id,1)==200 && c.shows("\"credit\":4600,\"seated\"",c.ann) && m.view()->serial==1 && m.view()->at>=1,"accepting twice changes nothing");
    check(m.settled(g.id,0)==409 && m.refuse(g.id,"closed",0)==409 && c.only().state=="running","a running game can't be settled or refused");
    c.wait(5.4);
    check(c.only().win=="null" && c.only().state=="running" && !c.shows("lemon\",\"three",c.ann),"no result before the light stops");
    c.wait(.2);
    c.finished("the end is saved");
    g=c.only();
    check(g.win=="500" && g.result=="\"lemon\"" && c.shows("\"payout\":500",c.ann),"the whole win at once");
    check(c.shows("\"credit\":4600,\"seated\"",c.ann),"Fireplace never pays by itself");
    check(m.spin(lemon,1,c.ann)==425 && c.games().size()==1,"nothing new before the old game is settled");
    check(m.settled(g.id,5100)==200 && c.games().empty() && c.shows("\"credit\":5100,\"seated\"",c.ann),"settled");
    check(m.settled(g.id,1)==200 && c.shows("\"credit\":5100,\"seated\"",c.ann) && m.accept(g.id,1)==404,"settled twice");

    // Refused
    check(m.spin(lemon,1,c.ann)==204,"asks");
    g=c.only();
    check(m.refuse(g.id,"balance",30)==200 && c.games().empty() && !m.view()->asking && m.view()->phase==Phase::Idle &&
          c.shows("\"why\":\"balance\"",c.ann) && c.shows("\"credit\":30,\"seated\"",c.ann),"refused");
    check(m.accept(g.id,30)==404 && m.spin(lemon,1,c.ann)==402,"and now there is too little");
    c.wait(6);
    check(m.view()->message.find("balance")==std::string::npos && m.view()->message.find("credits")==std::string::npos &&
          c.shows("Your balance is too low",c.ann) && !c.shows("too low"),"only the player learns that");
    c.seat(c.ann);

    // No answer
    check(m.spin(lemon,1,c.ann)==204,"asks");
    g=c.only();
    c.wait(3.01);
    check(c.only().state=="void" && !m.view()->asking && m.view()->phase==Phase::Idle && c.shows("\"why\":\"connection\"",c.ann),"void after three seconds");
    check(m.accept(g.id,1)==409 && m.view()->phase==Phase::Idle && c.only().state=="void" && c.shows("\"credit\":5000,\"seated\"",c.ann),"too late");
    check(m.spin(lemon,1,c.ann)==425 && m.settled(g.id,5000)==200 && c.games().empty() && m.accept(g.id,1)==404,"the bet goes back");

    // No connection
    c.wait(5.1,false);
    check(m.spin(lemon,1,c.ann)==504 && c.games().empty(),"nobody asks, so nobody can bet");
    m.hear();

    // The keyboard acts for the player
    c.light(0);
    check(m.press(Slot::Key::Main) && c.only().state=="asked" && m.accept(c.only().id,4900)==200,"the keyboard asks as well");
    // The end of the visit waits for the game
    check(m.depart(c.ann,false)==200 && m.view()->phase==Phase::Spin && c.says("\"visits\":[{") && m.depart(c.ben,false)==404,"after the game");
    c.wait(6.6);
    c.finished("finished");
    check(c.says("\"visits\":[]") && c.says("\"slot\":1") && m.spin(lemon,1,c.ann)==409 && !c.shows("\"visit\":",c.ann),"the visit is over");
    check(m.settled(c.only().id,0)==200,"settled after the visit");

    // At once
    check(c.seat(c.ann)==200,"seated again");
    c.light(4,{pan,pan,pan});
    c.bet();
    c.wait(12);
    check(m.view()->phase==Phase::Fry && m.depart(c.ann,true)==200 && m.view()->phase==Phase::Idle && c.says("\"visits\":[]"),"at once");
    c.finished("interrupted");
    check(c.only().win=="200","the average prize");
    m.settled(c.only().id,0);

    // A bet without an answer dies with the visit.
    check(c.seat(c.ann)==200 && m.spin(lemon,1,c.ann)==204 && m.depart(c.ann,true)==200 && c.only().state=="void" && !m.view()->asking &&
          m.accept(c.only().id,0)==409,"called off");
}

void outages(const fs::path& dir) {
    using Machine=Slot::Machine;
    {
        Casino c(dir/"outages");
        auto& m=*c.m;
        c.seat(c.ann);
        m.spin(lemon,1,c.ann);
        auto id=c.only().id;
        {
            auto after=c.cut("asked");
            check(after->m->controlled() && after->games().empty() && after->m->accept(id,1)==404,"asked: forgotten");
        }
        // The disk is full
        chmod(c.dir.c_str(),0500);
        check(m.accept(id,4900)==500 && m.view()->phase==Phase::Idle && !m.view()->played && c.only().state=="void" && c.says("\"disk\":false") &&
              c.shows("\"why\":\"disk\"",c.ann),"no game without the disk");
        check(m.accept(id,4900)==409,"and not later either");
        chmod(c.dir.c_str(),0700);
        check(c.cut("disk")->games().empty() && m.settled(id,5000)==200,"nothing was saved");
        c.light(1);
        id=c.bet();
        check(c.says("\"disk\":true"),"the disk is back");
        {
            auto after=c.cut("running");
            after->finished("running: finished");
            auto g=after->only();
            check(g.id==id && g.visit==c.ann && g.win=="250" && g.bet==100 && g.on=="lemon" && g.result=="\"lemon\"" && after->says("\"visits\":[]"),"with its prize");
            check(after->cut("again")->only().state=="finished","and again");
            check(after->m->settled(id,1)==200,"settled");
            after->start();
            check(after->games().empty() && after->m->controlled(),"settled games are gone after a restart");
        }
        // The end can't be saved
        chmod(c.dir.c_str(),0500);
        c.wait(6.6);
        std::this_thread::sleep_for(200ms);
        check(m.view()->phase==Phase::Idle && c.only().state=="running" && c.only().win=="null" && c.says("\"disk\":false"),"not finished before it is saved");
        chmod(c.dir.c_str(),0700);
        c.start();
        c.finished("finished after a restart");
        check(c.only().id==id && c.only().win=="250","the same win");
        check(c.m->arrive({c.ann,"Ann","http://a/",Machine::Slot,5000,{100,"C",false}})==200,"back again");
        c.m->hear();
        check(c.m->spin(lemon,1,c.ann)==425,"still not settled");
        c.m->settled(id,5000);
    }
    {
        // A party game
        Casino c(dir/"party");
        c.seat(c.ann);
        c.light(4,{pan,pan,pan});
        c.bet(bell,2);
        c.wait(12);
        check(c.m->view()->phase==Phase::Fry,"fry");
        std::this_thread::sleep_for(100ms);
        auto after=c.cut("party");
        after->finished("a party game");
        check(after->only().win=="400" && after->only().bet==200,"the average prize");
        // The program ends normally
        c.start();
        c.finished("a normal end");
        check(c.only().win=="400","the same");
    }
    {
        // The ball rolls
        Casino c(dir/"ball");
        c.seat(c.ann,Machine::Roulette);
        check(c.m->bet(17,200,c.ann)==204 && c.m->bet(roulette::Red,100,c.ann)==204,"chips");
        c.numbers={17};
        check(c.m->roll(c.ann)==204 && c.m->accept(c.only().id,4700)==200,"rolls");
        auto after=c.cut("ball");
        after->finished("the ball");
        check(after->only().win=="7200" && after->only().on=="17, red" && after->only().result=="\"17\"","the ball has decided already");
    }
}

void rounds(const fs::path& dir) {
    using Machine=Slot::Machine;
    Casino c(dir/"rounds");
    auto& m=*c.m;
    check(c.seat(c.ann,Machine::Roulette)==200 && c.seat(c.ben,Machine::Roulette,5000,"Ben",250)==200 && c.seat(c.cleo,Machine::Roulette,5000,"Cleo")==200 &&
          c.says("\"seats\":{\"slot\":0,\"roulette\":5}"),"three players");
    check(m.bet(1,100,"phone")==423 && m.wipe("phone")==423 && m.bet(1,100)==409,"paired phones only watch");
    m.bet(17,100,c.ann);
    m.bet(roulette::Red,200,c.ben);
    m.bet(4,300,c.cleo);
    check(m.allowed(c.ann)==204 && m.allowed(c.cleo)==204 && m.allowed("phone")==423 && m.allowed("phone",true)==423,"only players");
    check(m.view()->message=="9 C on the table","in the unit of each player");
    check(m.roll(c.ann)==204 && m.roll(c.ben)==204 && c.games().empty(),"the others wait for Cleo");
    check(m.roll(c.cleo)==204 && c.games().size()==3 && m.view()->phase==Phase::Idle && m.view()->message=="No more bets!","asked together");
    check(m.bet(1,100,c.ann)==409 && m.leave(c.ann)==409,"no more bets");
    c.numbers={17};
    check(m.accept(c.of(c.ann).id,4900)==200 && m.view()->phase==Phase::Idle && c.of(c.ann).state=="accepted","one has to wait for the others");
    check(m.refuse(c.of(c.ben).id,"balance",150)==200 && m.view()->phase==Phase::Idle,"one is refused");
    check(m.accept(c.of(c.cleo).id,4700)==200 && m.view()->phase==Phase::Roll && m.view()->total==400,"the ball rolls for the others");
    check(c.games().size()==2 && c.of(c.ann).state=="running" && c.of(c.cleo).state=="running" && c.shows("\"why\":\"balance\"",c.ben),"two bets");
    c.wait(8);
    check(!c.shows("\"pocket\":\"17\"",c.ann) && !c.says("\"result\":\"17\"") && !c.says("3600"),"the ball still rolls");
    c.wait(.5);
    check(c.shows("\"pocket\":\"17\"",c.ann) && c.of(c.ann).state=="running","it lies still");
    c.wait(.6);
    c.finished("all at once");
    check(c.of(c.ann).win=="3600" && c.of(c.cleo).win=="0" && c.of(c.ann).result=="\"17\"" && c.shows("\"payout\":3600",c.ann),"the wins");
    check(m.view()->message=="17 BLACK! Ann wins 36 C!","the display shows the unit");
    m.settled(c.of(c.ann).id,8500);
    // Cleo's game is not settled, so only she can't go on.
    m.bet(1,100,c.cleo);
    check(m.roll(c.cleo)==425,"Cleo waits");
    m.bet(2,100,c.ann);
    check(m.bet(3,200,c.ben)==402 && m.bet(3,100,c.ben)==204,"Ben has less");
    check(m.roll(c.ann)==204,"the last bets");
    c.wait(14.9);
    check(c.games().size()==1,"still time");
    // Nobody waits any longer, and nobody waits for the disk while it draws.
    c.wait(.2);
    check(m.view()->asking && c.games().size()==3 && c.of(c.ann).state=="asked" && c.shows("\"why\":\"unsettled\"",c.cleo),"the time for the last bets is over");
    check(c.of(c.ben).bet==100 && c.shows("},\"total\":100,",c.ben) && c.shows("},\"total\":0,",c.cleo),"Cleo gets the chips back");
}

void lastBets(const fs::path& dir) {
    using Machine=Slot::Machine;
    Casino c(dir/"last");
    auto& m=*c.m;
    c.seat(c.ann,Machine::Roulette);
    c.seat(c.ben,Machine::Roulette,5000,"Ben");
    c.seat(c.cleo,Machine::Roulette,5000,"Cleo");
    m.bet(17,100,c.ann);
    m.bet(18,100,c.ben);
    m.bet(19,100,c.cleo);
    m.roll(c.ann);
    c.wait(15.1);
    check(c.games().size()==3 && m.view()->asking,"asks for everybody with chips");
    check(m.accept(c.of(c.ann).id,1)==200 && m.accept(c.of(c.ben).id,2)==200,"two answers");
    c.numbers={18};
    c.wait(3.01);
    // This time the disk's thread starts the ball.
    c.until([&]{ return m.view()->phase==Phase::Roll; },"the ball rolls without the third");
    check(c.of(c.cleo).state=="void" && c.of(c.ann).state=="running" && m.accept(c.of(c.cleo).id,1)==409 && m.view()->total==200,"without an answer");
    auto after=c.cut("disk");
    after->finished("saved before the ball rolled");
    check(after->games().size()==2 && after->of(c.ben).win=="3600","both bets");
    // Ending a visit at once never tells the result early.
    check(m.depart(c.ben,true)==200 && c.of(c.ben).state=="running","the ball decides");
    // Somebody new must not inherit his bet.
    check(c.seat("44444444-4444-4444-8444-444444444444",Machine::Roulette,700,"Dora")==200 &&
          c.shows("\"name\":\"Dora\",\"credit\":700","44444444-4444-4444-8444-444444444444") && m.view()->guests.size()==3 && m.view()->guests.back().staked==0,"a new player");
    c.wait(9.1);
    c.until([&]{ return c.of(c.ben).state=="finished"; },"finished");
    check(c.of(c.ben).win=="3600" && c.of(c.ann).win=="0","the wins");
}

void jackpots(const fs::path& dir) {
    Casino c(dir/"jackpots");
    auto& m=*c.m;
    c.seat(c.ann);
    // A quick game, a pair of nothing, and a party game: one win at the end.
    c.light(4,{sling,sling,sling},{19,0,0,int(Mini::Race)-1});
    auto id=c.bet(lemon,5);
    c.wait(6.51);
    check(m.view()->phase==Phase::Ready,"a quick game first");
    int most=0;
    bool quiet=true;
    std::string seen;
    for (int i=0; i<2000 && m.view()->phase!=Phase::Idle; ++i) {
        auto g=c.only();
        quiet=quiet && g.state=="running" && g.win=="null" && g.result=="null";
        most=std::max(most,m.view()->payout);
        c.wait(.1);
    }
    c.finished("finished");
    check(quiet && m.view()->treat>0 && m.view()->prize>0 && c.only().win==std::to_string(m.view()->payout) &&
          m.view()->payout==m.view()->treat+m.view()->prize && most==m.view()->payout,"everything in one win");
    check(c.games().size()==1 && m.settled(id,5000)==200,"reported once");
    c.wait(1);
    check(c.games().empty(),"and never again");
    // The golden egg with the pot. A slow button is enough.
    c.light(4,{egg,egg,egg});
    id=c.bet(lemon|bell,5);
    int pot=m.view()->pot;
    check(pot>0 && c.says("\"pot\":"+std::to_string(pot)),"the pot of this mode");
    c.wait(6.51+1.8+2.8);
    check(m.view()->phase==Phase::Push,"push");
    c.wait(9.55);
    check(m.view()->phase==Phase::Hatch && c.says("\"pot\":"+std::to_string(pot)) && c.only().state=="running","nobody knows yet that the pot is gone");
    check(m.view()->laid==Laid::Fried,"nor what comes");
    for (int i=0; i<4000 && m.view()->phase!=Phase::Idle; ++i) c.wait(.1);
    c.finished("finished");
    check(m.view()->laid==Laid::Golden && c.only().win==std::to_string(10000+pot) && c.says("\"pot\":0"),"the pot is in the win");
    m.settled(id,5000);
    // More than an account in Fireplace could hold
    check(c.seat(c.ann,Slot::Machine::Slot,1000000)==200,"a rich player");
    c.light(1);
    c.bet();
    c.wait(6.6);
    c.finished("finished");
    check(c.only().win=="250" ,"nothing is cut off");
}

void seats(const fs::path& dir) {
    using Machine=Slot::Machine;
    Casino c(dir/"seats");
    auto& m=*c.m;
    auto visits=[&] { auto text=c.json(); int n=0; for (size_t at=0; (at=text.find("\"idle\":",at))!=std::string::npos; ++at) ++n; return n; };
    c.seat(c.ann);
    c.wait(29);
    check(c.seat(c.ben,Machine::Slot,5000,"Ben")==423 && m.allowed(c.ann)==204 && m.allowed(c.ben)==423 && m.allowed("phone")==423,"Ann is still there");
    c.wait(29);
    check(c.seat(c.ben)==423,"a tap counts");
    c.wait(1.5);
    check(c.seat(c.ben,Machine::Slot,5000,"Ben")==200 && visits()==1 && m.depart(c.ann,false)==404 && m.view()->player=="Ben","after 30 seconds the seat is free");
    c.wait(31);
    check(c.seat(c.ann,Machine::Roulette)==200 && visits()==1 && m.view()->machine==Machine::Roulette,"and the machine as well");
    // Up to eight at the table
    std::string id="55555555-5555-4555-8555-555555555550";
    for (int i=0; i<7; ++i) { id.back()=char('0'+i); check(c.seat(id.c_str(),Machine::Roulette)==200,"a place"); }
    check(c.seat(c.ben,Machine::Roulette)==422 && c.says("\"roulette\":0") && c.seat(c.ben)==409,"full");
    for (int i=0; i<7; ++i) { id.back()=char('0'+i); c.wait(4.5); if (i!=3) check(m.wipe(id)==204,"a tap"); }
    check(m.wipe(c.ann)==204 && c.says("\"roulette\":1") && c.seat(c.ben,Machine::Roulette)==200 && visits()==8,"one was away");
    id.back()='3';
    check(m.depart(id,false)==404,"that one lost the place");
    // Five minutes, also while others play
    for (int i=0; i<11; ++i) { c.wait(28); check(m.bet(1,0,c.ben)==204 && (i==9 || visits()==(i<9 ? 8 : 1)),"five minutes without a tap"); }
    check(m.active(),"Ben plays on");
    // Links for phones
    check(m.invite(c.ann,"abc")==404 && m.invite(c.ben,"abc")==200 && !m.enter("abd","key") && m.enter("abc","key") && !m.enter("abc","other") &&
          m.visitor("key")==c.ben && m.visitor("other").empty() && m.visitor("").empty(),"a link works once");
    m.invite(c.ben,"def");
    c.wait(100); m.wipe(c.ben);
    c.wait(81);
    check(!m.enter("def","late"),"and for three minutes");
    m.invite(c.ben,"ghi");
    check(m.enter("ghi","second") && m.visitor("second")==c.ben && m.visitor("key")==c.ben,"several phones");
    m.close();
    check(m.visitor("key").empty() && visits()==0 && c.says("\"open\":false"),"nothing after the visit");
}

void switching(const fs::path& dir) {
    using Machine=Slot::Machine;
    auto read=[](const fs::path& file) { std::ifstream in(file); return std::string(std::istreambuf_iterator<char>(in),{}); };
    Casino c(dir/"switching",false);
    auto* m=c.m.get();
    std::string name;
    m->open();
    check(m->credit(3000)==204 && m->personalise(true,"ann")==204 && m->play(Machine::Slot,"ann")==204,"normal accounts");
    check(m->control(true)==409 && !m->controlled(),"not while somebody plays");
    c.light(4);
    check(m->spin(lemon,5,"ann")==204 && m->control(true)==409,"not during a game");
    c.wait(40);
    m->hear();
    Voucher code;
    check(m->cash("ann",100,[](int,int) { return std::string("CODE"); },"2026-01-01",code)==204 && code.amount==2500,"a code");
    check(m->credit(700,1)==204 && m->offer("ann").size()==8,"more");
    m->close();
    c.start();
    m=c.m.get();
    auto file=read(c.dir/"slot.tsv");
    auto accounts=m->accounts("ann");
    check(has(*m,"\"pot\":10,") && has(*m,"\"eggs\":1,") && m->control(true)==204 && m->control(true)==204 && m->controlled(),"on");
    check(has(*m,"\"pot\":0,") && has(*m,"\"eggs\":0,") && has(*m,"\"controller\":1") && m->accounts("ann").find("\"accounts\":[]")!=std::string::npos,"an empty machine");
    c.start();
    m=c.m.get();
    m->hear();
    check(m->controlled() && has(*m,"\"pot\":0,"),"the mode survives a restart");
    check(c.seat(c.ann)==200,"a player");
    // Everything that has to do with Fireplace's own money
    auto bank=[](int,int) { return std::string("X"); };
    check(m->credit(100)==409 && m->credit(100,1)==409 && m->reset()==409 && m->reset(1)==409 && m->payOut("ann")==409 && m->payIn("ann")==409 &&
          m->rename("ann","Zoe")==409 && m->rename(c.ann,"Zoe")==409 && m->remove(1)==409 && m->personalise(false,"ann")==409 && m->offer("ann").empty() &&
          m->inspect("ann","1",name)==409 && m->link("ann","1")==409 && m->unlink("ann")==409 && m->cash("ann",100,bank,"",code)==409 &&
          m->cash(c.ann,100,bank,"",code)==409 && m->settle("CODE",false)==409 && m->absorb("ann")==409 && m->trigger("fry","ann")==409 && m->trigger("stop")==409 &&
          m->play(Machine::Slot,"ann")==409 && m->play(Machine::Roulette,"ann")==409 && m->leave(c.ann,true)==409,"off in this mode");
    check(m->account("ann",true)=="ann" && !m->mayClose("ann") && c.shows("\"credit\":0,\"seated\":0","ann"),"a paired phone");
    c.light(4);
    c.bet(lemon,5);
    c.wait(7);
    c.finished("finished");
    check(m->control(false)==409 && m->control(false,{"x"})==409 && m->controlled(),"a game is not settled");
    check(m->books().find(R"("name":"Ann","game":"slot","state":"finished","bet":"5 C","win":"0 C")")!=std::string::npos,"the warning");
    check(read(c.dir/"slot.tsv")==file,"the normal file was never touched");
    check(m->control(false,{c.only().id})==204 && !m->controlled() && !fs::exists(c.dir/"controller.tsv") && c.games().empty() && !m->active(),"off");
    check(m->accounts("ann")==accounts && has(*m,"\"pot\":10,") && has(*m,"\"eggs\":1,"),"everything is back");
    c.start();
    check(c.m->accounts("ann")==accounts && read(c.dir/"slot.tsv")==file && !c.m->controlled(),"also after a restart");
    // Neither on nor off without the disk
    chmod(c.dir.c_str(),0500);
    check(c.m->control(true)==500 && !c.m->controlled(),"no disk");
    chmod(c.dir.c_str(),0700);
    check(c.m->control(true)==204,"on again");
    check(c.says("\"games\":[]"),"with nothing from the last time");
    std::ofstream(c.dir/"controller.tsv")<<"damaged";
    // The destructor would repair it, so look at a copy.
    auto after=c.cut("damaged");
    check(after->m->controlled() && has(*after->m,"\"pot\":0,"),"a damaged file is no reason to play for the normal credits");
    Slot memory{fs::path{}};
    check(memory.control(true)==500,"the mode needs a disk");
}

void units() {
    Unit c{100,"C",false}, odd{250,"$",true}, tiny{33,"",false}, plain;
    check(c.money(100)=="1 C" && c.money(250)=="2.50 C" && c.money(123456)=="1’234.56 C" && c.money(5)=="0.05 C","one credit is a hundredth");
    check(odd.money(100)=="$ 2.50" && odd.money(200)=="$ 5" && tiny.money(100)=="0.33" && tiny.money(50)=="0.16","rounded down");
    check(plain.money(1250)=="1’250 C" && plain.number(1250)=="1’250" && plain.chip(500)=="500" && plain.chip(1500)=="1.5k" && plain.chip(20000)=="20k","as before");
    check(c.chip(100)=="1" && odd.chip(100)=="2.50" && c.chip(150000)=="1.5k","chips");
    check(visits::uuid(Casino::ann) && !visits::uuid("11111111-1111-4111-8111-11111111111") && !visits::uuid("11111111x1111-4111-8111-111111111111"),"visit ids");
    check(visits::address("http://192.168.1.2:3000/me?a=1#b") && visits::address("https://home.example/") && !visits::address("javascript:alert(1)") &&
          !visits::address("//x") && !visits::address("http://") && !visits::address("http://a/\"x") && !visits::address("http://a/ b") && !visits::address(""),"the way back");
    auto a=visits::secret(32), b=visits::secret(32);
    check(a.size()==32 && a!=b && a.find_first_not_of("0123456789abcdef")==std::string::npos,"secrets");
}

void crowd(const fs::path& dir) {
    // Everybody at once, with a real clock.
    using Machine=Slot::Machine;
    auto folder=dir/"crowd";
    fs::create_directories(folder);
    Slot m(folder/"slot.tsv");
    check(m.control(true)==204,"on");
    std::atomic<bool> stop{false};
    std::string id="55555555-5555-4555-8555-555555555550";
    std::vector<std::string> all;
    for (int i=0; i<4; ++i) { id.back()=char('0'+i); all.push_back(id); m.arrive({id,"P","http://a/",Machine::Roulette,100000,{100,"C",false}}); }
    std::thread draw([&]{ while (!stop) { m.view(); m.status(all[0]); } });
    std::thread audio([&]{ std::vector<float> s(1024); while (!stop) m.mix(s.data(),512); });
    std::thread master([&]{
        static const std::regex asked(R"re("id":"([0-9a-f]{32})","visit":"[^"]*","game":"\w+","state":"asked")re");
        while (!stop) {
            m.hear();
            auto text=m.report(false,"1").json;
            for (std::sregex_iterator i(text.begin(),text.end(),asked), end; i!=end; ++i) m.accept((*i)[1],99900);
            m.await(m.pulse(),20ms);
        }
    });
    std::vector<std::thread> players;
    for (const auto& who:all) players.emplace_back([&,who]{ m.bet(3,100,who); m.roll(who); m.bet(4,100,who); });
    for (auto& t:players) t.join();
    bool rolls=false;
    for (int i=0; i<2000 && !rolls; ++i) {
        // Whoever has put new chips on the table is not ready any more.
        for (const auto& who:all) m.roll(who);
        rolls=m.view()->phase==Phase::Roll;
        std::this_thread::sleep_for(5ms);
    }
    m.close();
    stop=true;
    for (auto* t:{&draw,&audio,&master}) t->join();
    check(rolls && !m.active(),"the ball rolls for everybody");
}

}

int main(int argc,char** argv) {
    try {
        const bool controller=argc>1 && argv[1]==std::string("controller");
        if (argc>1 && !controller) { payback(); return 0; } // Only the simulated evenings
        auto dir=(fs::temp_directory_path()/"fireplace-slot-XXXXXX").string();
        check(mkdtemp(dir.data())!=nullptr,"test directory");
        struct Cleanup {
            std::string path;
            ~Cleanup() { chmod(path.c_str(),0700); std::error_code e; fs::remove_all(path,e); }
        } cleanup{dir};
        auto mode=[&] {
            units();
            booking(dir);
            outages(dir);
            rounds(dir);
            lastBets(dir);
            jackpots(dir);
            seats(dir);
            switching(dir);
            crowd(dir);
        };
        if (controller) { mode(); std::cout<<"Controller mode tests passed\n"; return 0; }
        rules();
        reels();
        pairs();
        whack();
        race();
        buckets();
        road();
        tower();
        choir();
        slaughter();
        table();
        purses(dir);
        friends(dir);
        links(dir);
        rush(dir);
        interrupted();
        fry();
        toss();
        golden();
        overrun();
        champion(dir);
        emperor(dir);
        debugging();
        basket();
        light();
        payback();
        storage(dir);
        opening();
        hardware();
        sound();
        threads(dir);
        mode();
        std::cout<<"Slot machine tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr<<"FAIL: "<<e.what()<<'\n';
        return 1;
    }
}
