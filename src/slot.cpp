#include "slot.hpp"
#include "slot_sound.hpp"
#include "store.hpp"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <fstream>
#include <limits>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace {
constexpr auto idleLimit=std::chrono::minutes(5);
constexpr double pi=3.14159265358979323846;
constexpr double never=std::numeric_limits<double>::infinity();
constexpr int fruitFactor=3, potPercent=2;
constexpr int cornTenths=15, comfortTenths=5;       // Tenths of the price
constexpr int averageTenths=20;                     // For a party game that was interrupted
constexpr int boiledTenths=15, easterTenths=30, goldenTenths=100;
constexpr double fryRate=.15;                       // 20 times the price after 20 seconds
constexpr double burnLeast=1.8, burnShape=2.6;      // He never burns below 1.8 times
constexpr double pushStep=.1, pushDecay=.42, popLimit=1.1, popRest=.3;
constexpr int goldenCatch=5, rottenCatch=-3;        // In eggs. Every egg is a tenth of the price
// Points in thousandths of the price: nothing, a pair, three of a kind, the crowd, and all taps.
constexpr int freeNothing=150, freePair=450, freeTriple=2500, crowdShare=250, tapShare=300;

int count(unsigned picks) {
    int n=0;
    for (; picks; picks&=picks-1) ++n;
    return n;
}

bool validStake(int stake) {
    return std::find(std::begin(SlotMachine::stakes),std::end(SlotMachine::stakes),stake)!=std::end(SlotMachine::stakes);
}

int wrap(int position) { return (position%SlotMachine::fields+SlotMachine::fields)%SlotMachine::fields; }
} // namespace

struct SlotMachine::Impl {
    // Everything that is saved.
    struct Account {
        int balance=0;
        int pending=0;                              // Paid out if the game can't end, as after a power cut
        int pot=0;
        bool wild=false;                            // Carmelo sits on the middle reel in the next game
        unsigned picks=0;
        int stake=1;
        long long games=0, played=0, won=0;
        int eggs=0;                                 // The basket, and what was paid for its eggs
        long long eggMoney=0;
    };
    struct Game {
        int price=0;
        int base=0;                                 // What the prizes of the party game multiply
        int from=0, steps=0, landing=0;
        std::array<int,3> before{}, first{}, second{};
        unsigned held=0;
        bool wild=false, offered=false, resolved=false;
        bool won=false;
        double shooedAt=-1;
        int ringWin=0, three=-1, reelWin=0, paid=0;
        Party party=Party::None;
        double burnAt=never, multiplier=1;
        bool burned=false;
        int attempt=0, power=60, angle=45, wind=0;
        std::array<double,2> distance{};
        std::array<int,2> zone{-1,-1};
        double pressure=0, pressedAt=0, green=0, poppedAt=-1;
        Laid laid=Laid::Fried;
        std::array<std::array<int,3>,freeSpins> free{};
        long long tapped=0;
        std::array<Drop,basketSize> rain{};
        int landed=0, streak=0, lane=1, laneBefore=1, score=0;
        double movedAt=-10;
        int added=0;
        int tenths=0, prize=0, potWon=0;
    };

    std::filesystem::path file;
    Options options;
    // `saving` serializes writes to the disk. The render loop and the audio callback
    // only ever need `lock`. Take `saving` first when both are needed.
    std::mutex saving, lock;
    std::condition_variable wake;
    std::thread saver;
    bool changed=false, ending=false;
    Account account;
    bool opened=false, golden=false;
    Clock::time_point openedAt, touched;
    Phase phase=Phase::Idle;
    Clock::time_point started;                      // Of the phase
    std::optional<Game> game;
    std::array<int,3> rest{1,3,4};
    int light=0, naked=0, tanned=0, losses=0;
    unsigned serial=0;
    int level=60;
    Clock::time_point lastBok, lastStretch;

    std::unique_ptr<const slotsound::Library> sounds;
    std::array<slotsound::Cue,256> cues{};
    unsigned issued=0, epoch=0;
    // Used by the audio callback only. It keeps its last copy of the shared state,
    // so a busy lock never leaves a gap in the sound.
    struct {
        slotsound::Mixer mixer;
        const slotsound::Library* sounds=nullptr;
        unsigned heard=0, epoch=0;
        float level=0, behind=1;
        bool opened=false;
    } audio;

    Clock::time_point now() const { return options.clock ? options.clock() : Clock::now(); }
    int random(int n) const {
        if (options.random) return options.random(n);
        std::random_device source;
        return std::uniform_int_distribution<int>(0,n-1)(source);
    }
    double chance() const { return (random(1000000)+1)/1e6; }   // Above 0, up to 1
    static double seconds(Clock::duration d) { return std::chrono::duration<double>(d).count(); }
    static Clock::time_point after(Clock::time_point t,double s) {
        return t+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(s));
    }

    // Everything below needs `lock`, except where noted.

    void cue(int sound,Clock::time_point at,float gain=1,double rate=1,slotsound::Group group=slotsound::Free) {
        slotsound::Cue c;
        c.sound=sound; c.at=at; c.gain=gain; c.rate=rate; c.group=group;
        cues[issued++%cues.size()]=c;
    }
    void loop(int sound,Clock::time_point at,float gain,slotsound::Group group,double slide=0,double swell=0,double rate=1) {
        cue(sound,at,gain,rate,group);
        auto& c=cues[(issued-1)%cues.size()];
        c.loop=true; c.slide=slide; c.swell=swell;
    }
    void hush(slotsound::Group group,Clock::time_point at) { cue(-1,at,1,1,group); }

    void mark() {
        if (file.empty()) return;
        changed=true;
        wake.notify_all();
    }
    void earn(int amount) {
        amount=std::min(amount,limit-account.balance);
        account.balance+=amount;
        account.won+=amount;
        account.pending=std::max(0,account.pending-amount);
        game->paid+=amount;
        mark();
    }
    int prizeOf(int tenths) const { return game->base*tenths/10; }

    static int symbolAt(int position) { return strip[size_t(wrap(position))]; }
    // The symbol of three equal reels, or -1. A wild middle reel matches anything.
    static int triple(const std::array<int,3>& stops,bool wild) {
        int a=symbolAt(stops[0]), b=symbolAt(stops[1]), c=symbolAt(stops[2]);
        return a==c && (wild || a==b) ? a : -1;
    }
    // What the machine suggests: everything that belongs together, but no feathers.
    static unsigned suggestion(const std::array<int,3>& stops,bool wild) {
        if (triple(stops,wild)>=0) return 7;
        int s[]={symbolAt(stops[0]),symbolAt(stops[1]),symbolAt(stops[2])};
        if (wild) return 2u|(s[0]!=Feather ? 1u : s[2]!=Feather ? 4u : 0u);
        for (int i=0; i<3; ++i) for (int j=i+1; j<3; ++j) if (s[i]==s[j] && s[i]!=Feather) return 1u<<i|1u<<j;
        return 0;
    }
    std::array<int,3> finalStops() const {
        auto stops=game->first;
        if (game->resolved) for (size_t i=0; i<3; ++i) if (!(game->held>>i&1)) stops[i]=game->second[i];
        return stops;
    }

    double length() const {
        switch (phase) {
        case Phase::Idle: return never;
        case Phase::Spin: return spinSeconds;
        case Phase::Fox: return foxSeconds;
        case Phase::Show: return showSeconds;
        case Phase::Intro: return introSeconds;
        case Phase::Fry: return std::min(game->burnAt,frySeconds);
        case Phase::Aim: return aimSeconds;
        case Phase::Flight: return flightSeconds;
        case Phase::Push: return pushSeconds;
        case Phase::Hatch: return hatchSeconds;
        case Phase::Overrun: return overrunSeconds;
        case Phase::Catch: return catchSeconds;
        case Phase::Prize: return game->party==Party::Overrun ? countSeconds : game->potWon || game->tenths>=goldenTenths ? goldenSeconds : prizeSeconds;
        }
        return never;
    }

    void enter(Phase next,Clock::time_point at) {
        using namespace slotsound;
        phase=next;
        started=at;
        auto& g=*game;
        switch (next) {
        case Phase::Fox:
            cue(Sniff,at,.8f);
            cue(slotsound::Panic,after(at,.5),.6f);
            break;
        case Phase::Show:
            cue(Boook,at,.9f);
            cue(Siren,after(at,.25),.8f);
            break;
        case Phase::Intro:
            for (int i=0; i<3; ++i) cue(Slam,after(at,.35+.55*i),.8f,1+.12*i);
            cue(slotsound::Panic,after(at,1.75),.7f,g.party==Party::Fry ? .95 : 1.1);
            if (g.party==Party::Overrun) cue(Crow,after(at,.2),.9f,1.15);
            break;
        case Phase::Fry: {
            double u=chance();
            double burn=burnLeast*std::pow(u,-1/burnShape);
            g.burnAt=burn<20 ? std::log(burn)/fryRate : never;
            loop(Spa,at,.55f,Tune);
            loop(Sizzle,at,.22f,Scene,0,.14);
            loop(Rise,at,.05f,Scene,.14,.17,.6);
            loop(Heart,after(at,5),.5f,Scene,.07);
            if (g.burnAt<frySeconds) loop(Alarm,after(at,g.burnAt-smokeSeconds),.8f,Scene,.1);
            break;
        }
        case Phase::Aim:
            g.wind=random(31)-15;
            loop(March,at,.5f,Tune);
            break;
        case Phase::Push:
            loop(Drums,at,.5f,Tune,.02,.08);
            break;
        case Phase::Hatch:
            hush(Tune,at);
            cue(Strain,at,.9f);
            cue(Boook,after(at,1.65),1,.9);
            cue(Plop,after(at,2.05),1);
            break;
        case Phase::Overrun: stampede(at); break;
        case Phase::Catch: rainEggs(at); break;
        case Phase::Idle:
            losses=g.paid ? 0 : losses+1;
            break;
        default: break;
        }
    }

    // The light has stopped. Fox comes later, everything else counts now.
    void land(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        if (naked>0) --naked;
        if (tanned>0) --tanned;
        rest=finalStops();
        switch (g.landing) {
        case SlotMachine::Fox: enter(Phase::Fox,at); return;
        case SlotMachine::Cherry: cue(slotsound::Cherry,at); break;
        case SlotMachine::Rotten: cue(Squelch,at,.8f); cue(Bok,after(at,.6),.7f,.85); break;
        case SlotMachine::Carmelo: cue(Cackle,at,.8f); account.wild=true; mark(); break;
        default:
            if (g.won) cue(slotsound::Win,at);
            else if (g.three<0) { cue(Trombone,after(at,.1),.45f); cue(Cluck,after(at,.2),.5f); }
        }
        settle(at);
    }
    void settle(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        if (g.ringWin) earn(g.ringWin);
        if (g.reelWin) {
            earn(g.reelWin);
            cue(Munch,after(at,g.won ? 1.2 : .1),.9f);
        }
        if (g.three==SlotMachine::Feather) {
            naked=1;
            cue(Pop,after(at,.2));
            cue(slotsound::Panic,after(at,.4),.6f);
        }
        g.added=g.landing==SlotMachine::Rotten ? 3 : 1;
        account.eggs+=g.added;
        account.eggMoney+=(long long)(g.added)*g.price;
        mark();
        cue(Plop,after(at,.95),.5f);
        if (g.party==Party::None) finish(at);
        else enter(Phase::Show,at);
    }
    // Back to the board, or on to the egg game when the basket is full.
    void finish(Clock::time_point at) {
        auto& g=*game;
        if (account.eggs<basketSize) { enter(Phase::Idle,at); return; }
        // Its prizes use the average price of these eggs, so a last expensive game gains nothing.
        g.base=int(account.eggMoney/account.eggs);
        account.eggs-=basketSize;
        account.eggMoney=(long long)(g.base)*account.eggs;
        g.party=Party::Basket;
        g.tenths=g.prize=g.potWon=0;
        promise(prizeOf(averageTenths));
        enter(Phase::Show,at);
    }

    void promise(int amount) {
        account.pending=amount;
        mark();
    }
    void award(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        g.prize=g.party==Party::Overrun ? int(std::min<long long>(limit,points(g,overrunSeconds)/pointsPerRappen)) : prizeOf(g.tenths)+g.potWon;
        account.pending=g.prize;
        enter(Phase::Prize,at);
        earn(g.prize);
        hush(Tune,at);
        hush(Scene,at);
        if (g.party==Party::Fry) {
            if (g.burned) {
                cue(Foomp,at);
                cue(BokBok,after(at,1.7),.8f,.8);
            } else {
                cue(Ding,at);
                cue(Cackle,after(at,.5),.8f);
                if (g.tenths>=40) cue(Crowd,after(at,.4),.7f);
            }
        } else if (g.party==Party::Throw) {
            if (g.tenths>comfortTenths) {
                cue(slotsound::Win,at);
                if (g.tenths>=15) cue(Crowd,after(at,.3),.8f);
            } else cue(Trombone,at,.6f);
        } else if (g.party==Party::Overrun) {
            // First the drums, then the exchange rate.
            loop(Drums,at,.5f,Tune,.1);
            hush(Tune,after(at,3));
            cue(Trombone,after(at,3.1),.9f);
            cue(BokBok,after(at,5.2),.8f,.8);
        } else if (g.party==Party::Basket) {
            cue(g.score>=20 ? slotsound::Win : int(Ding),at);
            cue(Crowd,after(at,.3),.8f);
        } else if (g.laid==Laid::Golden) {
            golden=true;
            cue(Choir,at);
            cue(Fanfare,after(at,3.6));
            cue(Crow,after(at,6.4),.9f);
            cue(Crowd,after(at,3.8),.8f);
            cue(Crowd,after(at,7),.7f,1.08);
        } else if (g.laid==Laid::Easter) {
            cue(slotsound::Win,at);
            cue(Crowd,after(at,.3),.8f);
        } else if (g.laid==Laid::Boiled) {
            cue(Ding,at);
            cue(Cackle,after(at,.5),.7f);
        } else {
            cue(Splat,at);
            cue(Cluck,after(at,.8),.7f,.85);
        }
    }

    // The stampede: everything is drawn and planned at its start.
    void stampede(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        for (auto& stops:g.free) for (auto& stop:stops) stop=random(fields);
        loop(Frenzy,at,.8f,Tune,.012);
        cue(Crow,at,.8f,1.2);
        // Clucks everywhere, denser and higher all the time.
        double t=.6;
        constexpr int voices[]={slotsound::Bok,BokBok,Cluck,slotsound::Bok,slotsound::Panic,Pop,Plop,slotsound::Chatter,Splat,Boing};
        for (int i=0; t<overrunSeconds-1.5; ++i, t+=.62-.42*t/overrunSeconds)
            cue(voices[(i*7+i/3)%10],after(at,t),.34f,.8+.09*((i*5)%11));
        for (int i=0; i<freeSpins; ++i) {
            double from=freeFrom+i*freeEvery;
            loop(Whirr,after(at,from),.5f,Reels,.5);
            for (int k=0; k<3; ++k) cue(Clack,after(at,from+freeStop[k]),.8f,1.1-.08*k);
            hush(Reels,after(at,from+freeStop[2]));
            int worth=freeWorth(g.free[size_t(i)]);
            auto done=after(at,from+freeStop[2]+.05);
            if (worth==freeTriple) { cue(Fanfare,done,.9f,1.1); cue(Crowd,done,.8f); }
            else if (worth==freePair) cue(slotsound::Win,done,.8f,1.15);
            else cue(slotsound::Cherry,done,.6f);
        }
        cue(Siren,after(at,overrunSeconds-4),.8f,1.2);
        cue(slotsound::Panic,after(at,overrunSeconds-2.6),.9f,1.3);
        cue(Foomp,after(at,overrunSeconds-1),.9f);
    }
    static int freeWorth(const std::array<int,3>& stops) {
        int a=symbolAt(stops[0]), b=symbolAt(stops[1]), c=symbolAt(stops[2]);
        return a==b && b==c ? freeTriple : a==b || b==c || a==c ? freePair : freeNothing;
    }
    // The counter climbs with every step of the crowd and jumps with every free spin.
    static long long points(const Game& g,double t) {
        double part=std::clamp(t/overrunSeconds,0.,1.);
        double sum=crowdShare*part*part;
        for (int i=0; i<freeSpins; ++i)
            sum+=freeWorth(g.free[size_t(i)])*std::clamp((t-freeFrom-i*freeEvery-freeStop[2])/1.4,0.,1.);
        return (long long)(sum/1000*g.base*pointsPerRappen)+g.tapped;
    }

    void rainEggs(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        double t=3.4;
        for (int i=0; i<basketSize; ++i) {
            auto& d=g.rain[size_t(i)];
            double part=double(i)/(basketSize-1);
            d.at=t;
            d.fall=2.5-1.1*part;
            d.lane=random(lanes);
            int kind=random(20);
            d.kind=i<3 ? Rain::Normal : kind<2 ? Rain::Golden : kind<5 ? Rain::Rotten : Rain::Normal;
            d.caught=false;
            t+=1.05-.5*part;
        }
        g.landed=g.streak=g.score=0;
        g.lane=g.laneBefore=1;
        g.movedAt=-10;
        loop(Scramble,at,.7f,Tune,.008);
        cue(Crow,at,.7f);
    }
    // One egg reaches the ground. The basket stands where it stood at that moment.
    void dropEgg(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        auto& d=g.rain[size_t(g.landed++)];
        d.caught=d.lane==g.lane;
        if (d.caught) {
            g.score=std::max(0,g.score+(d.kind==Rain::Golden ? goldenCatch : d.kind==Rain::Rotten ? rottenCatch : 1));
            g.streak=d.kind==Rain::Rotten ? 0 : g.streak+1;
            if (d.kind==Rain::Rotten) { cue(Squelch,at,.9f); cue(slotsound::Panic,at,.5f,1.3); }
            else if (d.kind==Rain::Golden) cue(slotsound::Cherry,at);
            else cue(Plop,at,.9f,1+.05*std::min(g.streak,16));
        } else if (d.kind!=Rain::Rotten) {
            g.streak=0;
            cue(Splat,at,.55f,1.2);
        }
        promise(prizeOf(std::max(comfortTenths,g.score)));
    }

    static double range(int power,int angle) {
        double p=power/100.;
        return 130*p*p*std::sin(2*angle*pi/180);
    }
    void fly(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        // He flaps, so nobody lands exactly where they aimed.
        double wobble=5*std::sqrt(-2*std::log(chance()))*std::cos(2*pi*chance());
        size_t i=size_t(g.attempt);
        g.distance[i]=std::max(0.,range(g.power,g.angle)+g.wind+wobble);
        g.zone[i]=zoneAt(g.distance[i]);
        hush(Tune,at);
        cue(Twang,at);
        cue(slotsound::Panic,after(at,.25),.9f,1.15);
        cue(Fall,after(at,.9),.6f);
        constexpr int landings[]={Splat,Rustle,Squelch,Boing,Crowd,Crash,Church,Plane};
        auto touch=after(at,airSeconds);
        cue(landings[g.zone[i]],touch,.95f);
        cue(g.zone[i]==Window ? slotsound::Chatter : BokBok,after(touch,.7),.7f,.9);
        if (g.attempt==1) {
            g.tenths=zones[g.zone[0]].tenths+zones[g.zone[1]].tenths;
            if (!g.tenths) g.tenths=comfortTenths;
            promise(prizeOf(g.tenths));
        }
        enter(Phase::Flight,at);
    }

    // Pressure falls evenly between taps, so the time in the green zone is exact.
    static double pressureAt(const Game& g,double t) { return std::max(0.,g.pressure-pushDecay*std::max(0.,t-g.pressedAt)); }
    static double greenUntil(const Game& g,double t) {
        double from=std::max({warmupSeconds,g.pressedAt,g.pressedAt+(g.pressure-greenHigh)/pushDecay});
        double to=std::min({pushSeconds,t,g.pressedAt+(g.pressure-greenLow)/pushDecay});
        return g.green+std::max(0.,to-from);
    }
    void lay(Clock::time_point at) {
        auto& g=*game;
        g.green=greenUntil(g,pushSeconds);
        g.pressure=pressureAt(g,pushSeconds);
        g.pressedAt=pushSeconds;
        double score=g.green/(pushSeconds-warmupSeconds), r=random(10000)/1e4;
        double gold=.03+.12*score, easter=.10+.15*score, boiled=.32+.05*score;
        g.laid=r<gold ? Laid::Golden : r<gold+easter ? Laid::Easter : r<gold+easter+boiled ? Laid::Boiled : Laid::Fried;
        constexpr int tenths[]={comfortTenths,boiledTenths,easterTenths,goldenTenths};
        g.tenths=tenths[int(g.laid)];
        if (g.laid==Laid::Golden) g.potWon=std::exchange(account.pot,0);
        promise(prizeOf(g.tenths)+g.potWon);
        enter(Phase::Hatch,at);
    }

    void offer(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        g.offered=true;
        g.held=suggestion(g.first,g.wild);
        if (count(g.held)!=2) return;
        // A pair makes the chicken nervous.
        double wait=.42;
        for (double t=.15; t<2.5; t+=wait, wait*=.86) cue(slotsound::Bok,after(at,t),.45f,1+.12*t,Tease);
    }
    void resolve(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        g.resolved=true;
        hush(Tease,at);
        double last=0;
        for (int i=0; i<3; ++i) if (!(g.held>>i&1)) {
            cue(Clack,after(at,secondStop[i]-holdUntil),.8f,1.05-.08*i);
            last=secondStop[i]-holdUntil;
        }
        if (last>0) {
            loop(Whirr,at,.5f,Reels,count(g.held)==2 ? .9 : 0);
            hush(Reels,after(at,last));
        }
        g.three=triple(finalStops(),g.wild);
        g.base=g.price;
        if (g.three==Pan) g.party=Party::Fry;
        else if (g.three==Hen) g.party=Party::Overrun;
        else if (g.three==Sling) g.party=Party::Throw;
        else if (g.three==SlotMachine::Egg) g.party=Party::Egg;
        else if (g.three==Corn) g.reelWin=prizeOf(cornTenths);
        if (g.party!=Party::None) promise(g.ringWin+prizeOf(averageTenths));
        else if (g.reelWin) promise(g.ringWin+g.reelWin);
    }

    static Phase gameOf(Party party) {
        return party==Party::Fry ? Phase::Fry : party==Party::Throw ? Phase::Aim : party==Party::Egg ? Phase::Push :
               party==Party::Overrun ? Phase::Overrun : Phase::Catch;
    }

    // Work through everything that has happened by now, each at its exact time.
    bool step(Clock::time_point t) {
        if (phase==Phase::Idle) return false;
        auto& g=*game;
        double at=seconds(t-started);
        if (phase==Phase::Spin) {
            if (!g.offered && at>=holdFrom) offer(after(started,holdFrom));
            if (!g.resolved && at>=holdUntil) resolve(after(started,holdUntil));
        }
        if (phase==Phase::Catch) while (g.landed<basketSize && g.rain[size_t(g.landed)].at<=at)
            dropEgg(after(started,g.rain[size_t(g.landed)].at));
        double whole=length();
        if (at<whole) return false;
        auto end=after(started,whole);
        switch (phase) {
        case Phase::Spin: land(end); break;
        case Phase::Fox: settle(end); break;
        case Phase::Show: enter(Phase::Intro,end); break;
        case Phase::Intro: enter(gameOf(g.party),end); break;
        case Phase::Fry:
            g.burned=g.burnAt<frySeconds;
            g.multiplier=std::min(20.,std::exp(fryRate*whole));
            g.tenths=g.burned ? comfortTenths : 200;
            if (g.burned) tanned=3;
            award(end);
            break;
        case Phase::Aim: fly(end); break;
        case Phase::Flight:
            if (g.attempt==1) award(end);
            else {
                g.attempt=1;
                enter(Phase::Aim,end);
            }
            break;
        case Phase::Push: lay(end); break;
        case Phase::Hatch: case Phase::Overrun: award(end); break;
        case Phase::Catch:
            g.tenths=std::max(comfortTenths,g.score);
            award(end);
            break;
        case Phase::Prize: finish(end); break;
        case Phase::Idle: break;
        }
        return true;
    }
    void shut() {
        if (account.pending) {
            account.balance=std::min(limit,account.balance+account.pending);
            account.won+=account.pending;
            account.pending=0;
        }
        mark();
        opened=false;
        phase=Phase::Idle;
        game.reset();
        ++epoch;
    }
    bool alive() {
        if (!opened) return false;
        auto t=now();
        while (step(t));
        if (phase==Phase::Idle && t-touched>=idleLimit) shut();
        return opened;
    }
    // For everything a player does in one phase.
    template<class Action> int act(Phase wanted,Action action) {
        std::lock_guard<std::mutex> guard(lock);
        if (!alive() || phase!=wanted) return 409;
        touched=now();
        return action(*game,seconds(touched-started));
    }
    int check(unsigned picks,int stake) {
        if (!alive() || phase!=Phase::Idle) return 409;
        return picks>=1u<<fruits || count(picks)>2 || !validStake(stake) ? 400 : 204;
    }

    View look() {
        const auto& a=account;
        auto t=now();
        View v;
        v.phase=phase;
        v.time=seconds(t-openedAt);
        v.at=game ? seconds(t-started) : v.time;
        v.serial=serial;
        v.light=light;
        v.credit=a.balance;
        v.pot=a.pot;
        v.eggs=std::min(a.eggs,basketSize);
        v.picks=a.picks;
        v.stake=a.stake;
        v.cost=SlotMachine::game*a.stake*count(a.picks);
        v.ready=phase==Phase::Idle && a.picks && a.balance>=v.cost;
        v.naked=naked>0;
        v.tanned=tanned>0;
        v.losses=losses;
        v.wild=phase==Phase::Idle && a.wild;
        for (size_t i=0; i<3; ++i) {
            v.reels[i].position=rest[i];
            v.reels[i].symbol=symbolAt(rest[i]);
            v.reels[i].still=v.time;
        }
        if (game) lookAtGame(v,*game);
        if (v.wild) v.reels[1].symbol=Carmelo;
        v.message=describe(v);
        return v;
    }
    void lookAtGame(View& v,const Game& g) const {
        v.played=true;
        v.wild|=g.wild;
        v.steps=g.steps;
        v.landed=phase!=Phase::Spin;
        v.elapsed=v.landed ? spinSeconds : v.at;
        v.light=wrap(g.from+(v.landed ? g.steps : int(stepsAt(v.at,g.steps))));
        v.payout=g.paid;
        double whole=phase==Phase::Fry ? frySeconds : length(); // Never tell when he burns
        v.left=whole==never ? 0 : whole-v.at;
        if (!v.landed) {
            v.choosing=g.offered && !g.resolved && triple(g.first,g.wild)<0;
            v.left=(v.at<holdFrom ? holdFrom : v.at<holdUntil ? holdUntil : spinSeconds)-v.at;
            for (int i=0; i<3; ++i) {
                auto& r=v.reels[size_t(i)];
                bool again=g.resolved && !(g.held>>i&1);
                double begin=again ? holdUntil : 0, stop=again ? secondStop[i] : firstStop[i];
                int from=again ? g.first[size_t(i)] : g.before[size_t(i)], to=(again ? g.second : g.first)[size_t(i)];
                int way=wrap(to-from);
                way+=again ? (way<8 ? fields : 0) : fields*(i<2 ? 1 : 2);
                double left=1-std::clamp((v.at-begin)/(stop-begin),0.,1.);
                r.position=std::fmod(from+way*(1-left*left),double(fields));
                r.moving=left>0;
                r.still=std::max(0.,v.at-stop);
                r.symbol=symbolAt(to);
                r.held=g.offered && (g.held>>i&1);
            }
            if (g.wild) v.reels[1]={v.reels[1].position,false,true,v.at,Carmelo};
            return;
        }
        v.landing=g.landing;
        v.won=g.won;
        v.shooed=g.shooedAt<0 ? -1 : phase==Phase::Fox ? v.at-g.shooedAt : foxSeconds;
        v.ringWin=g.ringWin;
        v.three=g.three;
        v.reelWin=g.reelWin;
        v.party=g.party;
        v.multiplier=phase==Phase::Fry ? std::min(20.,std::exp(fryRate*v.at)) : g.multiplier;
        v.burned=g.burned;
        v.smoking=phase==Phase::Fry && v.at>=g.burnAt-smokeSeconds;
        v.added=g.added;
        if (g.party==Party::Overrun) {
            v.points=points(g,phase==Phase::Overrun ? v.at : phase<Phase::Overrun ? 0 : overrunSeconds);
            if (phase==Phase::Overrun && v.at>=freeFrom) lookAtFreeSpin(v,g);
        }
        if (g.party==Party::Basket) {
            if (phase==Phase::Show || phase==Phase::Intro) v.eggs=basketSize;
            v.rain=g.rain;
            v.lane=g.lane;
            v.laneBefore=g.laneBefore;
            v.laneSince=v.at-g.movedAt;
            v.score=g.score;
        }
        v.attempt=g.attempt;
        v.power=g.power;
        v.angle=g.angle;
        v.wind=g.wind;
        v.distance=g.distance;
        for (size_t i=0; i<2; ++i)
            if (int(i)<g.attempt || phase==Phase::Prize || phase==Phase::Idle || (phase==Phase::Flight && v.at>=airSeconds))
                v.zone[i]=g.zone[i];
        double t=phase==Phase::Push ? v.at : pushSeconds;
        v.pressure=pressureAt(g,t);
        v.green=std::min(1.,(phase==Phase::Push ? greenUntil(g,t) : g.green)/(pushSeconds-warmupSeconds));
        v.popped=g.poppedAt<0 ? -1 : t-g.poppedAt;
        if (phase==Phase::Hatch) v.pot+=g.potWon;
        if (phase==Phase::Prize || phase==Phase::Idle) {
            v.laid=g.laid;
            v.tenths=g.tenths;
            v.prize=g.prize;
            v.potWon=g.potWon;
        }
    }

    static void lookAtFreeSpin(View& v,const Game& g) {
        v.freeSpin=std::min(freeSpins-1,int((v.at-freeFrom)/freeEvery));
        double t=v.at-freeFrom-v.freeSpin*freeEvery;
        const auto& stops=g.free[size_t(v.freeSpin)];
        for (size_t i=0; i<3; ++i) {
            auto& r=v.reels[i];
            int from=v.freeSpin ? g.free[size_t(v.freeSpin-1)][i] : 0;
            double way=wrap(stops[i]-from)+fields*(i<2 ? 1 : 2), left=1-std::clamp(t/freeStop[i],0.,1.);
            r={std::fmod(from+way*(1-left*left),double(fields)),left>0,false,std::max(0.,t-freeStop[i]),symbolAt(stops[i])};
        }
        if (!v.reels[2].moving) v.gain=(long long)(freeWorth(stops))*g.base*pointsPerRappen/1000;
    }

    static std::string tenthsText(int tenths) { return std::to_string(tenths/10)+"."+std::to_string(tenths%10)+"×"; }

    static std::string describe(const View& v) {
        auto money=[](int amount) { return francs(amount); };
        switch (v.phase) {
        case Phase::Spin: return v.choosing ? "HOLD what you want to keep!" : "Good luck!";
        case Phase::Fox: return v.shooed>=0 ? "The fox drops "+money(v.ringWin)+" and runs!" : "The fox! Shoo him away!";
        case Phase::Show: return v.party==Party::Basket ? "The basket is full!" : v.party==Party::Overrun ? "Three hens! They called their friends…" : v.three==Pan ? "Three pans! Oh no…" : v.three==Sling ? "Three slingshots! Oh no…" : "Three eggs! Oh yes…";
        case Phase::Intro: return v.party==Party::Basket ? "Egg panic!" : v.party==Party::Overrun ? "CHICKEN OVERRUN!" : v.party==Party::Fry ? "Fry the chicken!" : v.party==Party::Throw ? "Throw the chicken!" : "Lay THE GOLDEN EGG!";
        case Phase::Fry: return v.smoking ? "HE’S SMOKING! TAKE HIM OUT!" : "Wait… take him out when he smokes!";
        case Phase::Aim: return v.attempt ? "Second throw. Pull back and let go!" : "First throw. Pull back and let go!";
        case Phase::Flight: {
            constexpr const char* places[]={"Splat! A puddle","Hay! How soft","The dung heap. Lovely","The scarecrow hugs him",
                "The henhouse! The hens applaud","“MY SOUP!”","DING DONG! The church tower","Bye-bye, Carmelo…"};
            int zone=v.zone[size_t(v.attempt)];
            return zone<0 ? "Aaaaaaah!" : std::string(places[zone])+(zone==Beyond ? "" : " · "+std::to_string(int(v.distance[size_t(v.attempt)]))+" m");
        }
        case Phase::Push: return v.at<warmupSeconds ? "Everybody ready? PUSH!" : v.popped>=0 && v.popped<1.2 ? "Not THAT hard!" :
            v.pressure>greenHigh ? "Easy, easy!" : v.pressure<greenLow ? "PUSH! PUSH!" : "Yes! Keep it there!";
        case Phase::Hatch: return "Something is coming…";
        case Phase::Overrun:
            if (v.freeSpin<0) return "5 FREE SPINS! Everybody CLUCK!";
            return v.at>overrunSeconds-3 ? "MAKE IT STOP!!" : "Free spin "+std::to_string(v.freeSpin+1)+" of "+std::to_string(freeSpins)+" · CLUCK!";
        case Phase::Catch: return v.at<2.4 ? "Your 40 eggs are coming back. Catch them!" : "Eggs worth "+tenthsText(v.score)+" · Dodge the rotten ones!";
        case Phase::Prize: case Phase::Idle: break;
        }
        if (v.phase==Phase::Prize) {
            auto win=" You win "+money(v.prize)+"!";
            if (v.party==Party::Fry) return v.burned ? "Burnt! Still "+money(v.prize)+" for the ashes" : "Medium rare!"+win;
            if (v.party==Party::Overrun) return v.at<3 ? "And that makes…" : grouped(v.points)+" points are "+money(v.prize)+". Sorry.";
            if (v.party==Party::Basket) return (v.score>=35 ? "What a catch!" : v.score>=15 ? "Omelette for everyone!" : "Mostly on the floor.")+win;
            if (v.party==Party::Throw) return v.zone[0]>=0 && zones[v.zone[0]].tenths+zones[v.zone[1]].tenths==0 ?
                "The scarecrow lends you "+money(v.prize) : "What a flight!"+win;
            constexpr const char* eggs[]={"A fried egg.","A boiled egg, with a spoon!","An Easter egg!","THE GOLDEN EGG!"};
            return eggs[int(v.laid)]+win;
        }
        if (v.played && v.at<6) {
            if (v.payout && (v.won || v.reelWin || v.party!=Party::None)) return "You win "+money(v.payout)+"!";
            if (v.three==Feather) return "Three feathers! Now he is naked";
            if (v.landing==Cherry) return "Cherry! You get "+money(v.payout)+" back";
            if (v.landing==SlotMachine::Fox) return v.shooed>=0 ? "Shooed! You get "+money(v.payout)+" back" : "The fox got away with it";
            if (v.landing==Carmelo) return "Carmelo joins the reels in the next game!";
            if (v.landing==Rotten) return "A rotten egg! Open a window";
            return "Try again!";
        }
        if (v.ready) return v.wild ? "Ready. Carmelo counts as anything!" : "Ready to spin";
        return v.credit<SlotMachine::game || (v.picks && v.credit<v.cost) ? "Add money on your phone" : "Pick one or two fruits";
    }

    // In the constructor only.
    void load() {
        std::ifstream input(file);
        std::string head,row;
        if (!std::getline(input,head) || !std::getline(input,row)) return;
        auto f=store::split(row,'\t');
        auto value=[&](size_t i,long long low,long long high,long long other) {
            auto n=store::number(f[i],other);
            return n<low || n>high ? other : n;
        };
        constexpr long long most=1000000000000000;
        Account a;
        size_t at=0;
        long long extra=0;
        if (head=="fireplace-slot\t2" && f.size()>=9) {
            extra=value(1,0,limit,0);                   // The last game never ended
            a.pot=int(value(2,0,limit,0));
            a.wild=value(3,0,1,0);
            at=4;
            if (f.size()>=11) {
                a.eggs=int(value(9,0,2*basketSize,0));
                a.eggMoney=value(10,0,(long long)(a.eggs)*2*5*game_,(long long)(a.eggs)*game_);
            }
        } else if (head=="fireplace-slot\t1" && f.size()>=9) {
            // The first version had free spins. Pay out what they were worth.
            extra=value(1,0,1000,0)*game_*value(2,1,2,1)*value(3,1,5,1);
            at=4;
        } else return;
        a.balance=int(value(0,0,limit,0));
        a.picks=unsigned(value(at,0,(1<<fruits)-1,0));
        a.stake=int(value(at+1,1,5,1));
        a.games=value(at+2,0,most,0);
        a.played=value(at+3,0,most,0);
        a.won=value(at+4,0,most,0);
        extra=std::min<long long>(extra,limit-a.balance);
        a.balance+=int(extra);
        if (head.back()=='2') a.won+=extra;
        if (!validStake(a.stake)) a.stake=1;
        if (count(a.picks)>2) a.picks=0;
        account=a;
    }
    static constexpr int game_=SlotMachine::game;       // `game` is the running game here

    // Needs `saving`, not `lock`.
    bool save(const Account& a) const {
        if (file.empty()) return true;
        std::ostringstream out;
        out<<"fireplace-slot\t2\n"<<a.balance<<'\t'<<a.pending<<'\t'<<a.pot<<'\t'<<a.wild<<'\t'
           <<a.picks<<'\t'<<a.stake<<'\t'<<a.games<<'\t'<<a.played<<'\t'<<a.won<<'\t'<<a.eggs<<'\t'<<a.eggMoney<<'\n';
        return store::write(file,out.str());
    }
    bool saveChanges() {
        std::lock_guard<std::mutex> order(saving);
        Account copy;
        {
            std::lock_guard<std::mutex> guard(lock);
            if (!changed) return true;
            changed=false;
            copy=account;
        }
        if (save(copy)) return true;
        std::lock_guard<std::mutex> guard(lock);
        changed=true;
        return false;
    }
    // Results appear while the display draws, which must never wait for the disk.
    void saveInBackground() {
        for (;;) {
            {
                std::unique_lock<std::mutex> guard(lock);
                wake.wait(guard,[this]{ return changed || ending; });
                if (ending) return;
            }
            if (saveChanges()) continue;
            std::unique_lock<std::mutex> guard(lock);
            wake.wait_for(guard,std::chrono::seconds(10),[this]{ return ending; });
        }
    }
};

SlotMachine::SlotMachine(std::filesystem::path file) : SlotMachine(std::move(file),Options{}) {}
SlotMachine::SlotMachine(std::filesystem::path file,Options options) : impl(new Impl) {
    impl->file=std::move(file);
    impl->options=std::move(options);
    if (impl->file.empty()) return;
    impl->load();
    impl->saver=std::thread([p=impl.get()]{ p->saveInBackground(); });
}
SlotMachine::~SlotMachine() {
    if (!impl->saver.joinable()) return;
    {
        std::lock_guard<std::mutex> guard(impl->lock);
        impl->ending=true;
        impl->wake.notify_all();
    }
    impl->saver.join();
    impl->saveChanges();
}

const char* SlotMachine::name(int symbol) {
    constexpr const char* names[]={"cherry","lemon","grapes","melon","strawberry","bell","rotten","fox",
                                   "egg","pan","slingshot","corn","feather","carmelo"};
    return symbol==Hen ? "hen" : names[std::clamp(symbol,0,int(Carmelo))];
}

int SlotMachine::parse(const std::string& names) {
    if (names.empty()) return 0;
    int picks=0;
    for (const auto& part:store::split(names,',')) {
        int fruit=0;
        while (fruit<fruits && part!=name(Lemon+fruit)) ++fruit;
        if (fruit==fruits || picks&(1<<fruit)) return -1;
        picks|=1<<fruit;
    }
    return picks;
}

std::string SlotMachine::grouped(long long number) {
    auto whole=std::to_string(number);
    for (int i=int(whole.size())-3; i>0; i-=3) whole.insert(size_t(i),"’");
    return whole;
}
std::string SlotMachine::francs(int rappen) {
    return "CHF "+grouped(rappen/100)+(rappen%100<10 ? ".0" : ".")+std::to_string(rappen%100);
}

// The light brakes evenly: fast at first, about 0.6 seconds for the last field.
double SlotMachine::stepTime(int step,int steps) {
    return spinSeconds*(1-std::sqrt(std::max(0.,1-double(step)/steps)));
}
double SlotMachine::stepsAt(double seconds,int steps) {
    double left=1-std::clamp(seconds/spinSeconds,0.,1.);
    return steps*(1-left*left);
}

int SlotMachine::zoneAt(double metres) {
    int zone=0;
    while (metres>=zones[zone].until) ++zone;
    return zone;
}

void SlotMachine::open() {
    auto& p=*impl;
    std::lock_guard<std::mutex> order(p.saving);
    if (!p.sounds) {
        auto made=std::make_unique<const slotsound::Library>(p.options.clucks);
        std::lock_guard<std::mutex> guard(p.lock);
        p.sounds=std::move(made);
    }
    std::lock_guard<std::mutex> guard(p.lock);
    p.touched=p.now();
    if (p.opened) return;
    p.opened=true;
    p.openedAt=p.touched;
    p.losses=p.naked=p.tanned=0;
    p.cue(slotsound::Cluck,p.touched,.6f);
}

void SlotMachine::close() {
    std::lock_guard<std::mutex> guard(impl->lock);
    if (impl->alive()) impl->shut();
}

bool SlotMachine::active() {
    std::lock_guard<std::mutex> guard(impl->lock);
    return impl->alive();
}

std::optional<SlotMachine::View> SlotMachine::view() {
    std::lock_guard<std::mutex> guard(impl->lock);
    if (!impl->alive()) return std::nullopt;
    return impl->look();
}

bool SlotMachine::celebrate() {
    std::lock_guard<std::mutex> guard(impl->lock);
    return !impl->opened && std::exchange(impl->golden,false);
}

int SlotMachine::select(unsigned picks,int stake) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    int result=p.check(picks,stake);
    if (result!=204) return result;
    p.account.picks=picks;
    p.account.stake=stake;
    p.touched=p.now();
    return 204;
}

int SlotMachine::spin(unsigned picks,int stake) {
    auto& p=*impl;
    std::lock_guard<std::mutex> order(p.saving);
    Impl::Account previous, next;
    Impl::Game g;
    {
        std::lock_guard<std::mutex> guard(p.lock);
        int result=p.check(picks,stake);
        if (result!=204) return result;
        if (!picks) return 400;
        previous=next=p.account;
        g.price=game*stake*count(picks);
        if (next.balance<g.price) return 402;
        g.from=p.light;
        g.steps=4*fields+p.random(fields);
        g.landing=ring[size_t(wrap(g.from+g.steps))];
        g.before=p.rest;
        for (auto& stop:g.first) stop=p.random(fields);
        for (auto& stop:g.second) stop=p.random(fields);
        g.wild=next.wild;
        if (g.landing>=Lemon && g.landing<=Bell && picks>>(g.landing-Lemon)&1) {
            g.won=true;
            g.ringWin=game*stake*fruitFactor;
        } else if (g.landing==Cherry) g.ringWin=g.price;

        next.balance-=g.price;
        next.pending=g.ringWin;
        next.pot=std::min(limit,next.pot+g.price*potPercent/100);
        next.wild=false;
        next.picks=picks;
        next.stake=stake;
        ++next.games;
        next.played+=g.price;
    }
    // Save before the light starts, so a power cut can't lose or repeat a game.
    if (!p.save(next)) return 500;
    std::lock_guard<std::mutex> guard(p.lock);
    p.account=next;
    if (!p.opened) {
        // Closed in the meantime. The game can't be shown, so take it back.
        p.account=previous;
        p.mark();
        return 409;
    }
    p.game=g;
    p.light=wrap(g.from+g.steps);
    p.phase=Phase::Spin;
    p.started=p.touched=p.now();
    ++p.serial;
    auto at=[&](double s) { return Impl::after(p.started,s); };
    for (int i=0; i<g.steps; ++i) p.cue(slotsound::TickA+i*7%3,at(stepTime(i,g.steps)),.8f);
    p.loop(slotsound::Whirr,p.started,.5f,slotsound::Reels);
    for (int i=0; i<3; ++i) if (!(g.wild && i==1)) p.cue(slotsound::Clack,at(firstStop[i]),.8f,1.05-.08*i);
    p.hush(slotsound::Reels,at(firstStop[2]));
    return 204;
}

int SlotMachine::hold(int reel,bool on) {
    if (reel<0 || reel>2) return 400;
    return impl->act(Phase::Spin,[&](Impl::Game& g,double at) {
        if (!g.offered || g.resolved || at>=holdUntil || (g.wild && reel==1) || Impl::triple(g.first,g.wild)>=0) return 409;
        unsigned bit=1u<<reel;
        g.held=on ? g.held|bit : g.held&~bit;
        impl->cue(slotsound::TickB,impl->touched,1.5f,on ? .7 : .5);
        return 204;
    });
}

int SlotMachine::shoo() {
    return impl->act(Phase::Fox,[&](Impl::Game& g,double at) {
        if (g.shooedAt>=0) return 204;
        g.shooedAt=at;
        g.ringWin=g.price/2;
        impl->account.pending+=g.ringWin;
        impl->mark();
        impl->cue(slotsound::Boing,impl->touched,.8f,1.2);
        impl->cue(slotsound::Cackle,Impl::after(impl->touched,.3),.8f);
        return 204;
    });
}

int SlotMachine::take() {
    return impl->act(Phase::Fry,[&](Impl::Game& g,double at) {
        g.multiplier=std::min(20.,std::exp(fryRate*at));
        g.tenths=int(g.multiplier*10+1e-6);
        impl->award(impl->touched);
        return 204;
    });
}

int SlotMachine::aim(int power,int angle) {
    if (power<0 || power>100 || angle<10 || angle>80) return 400;
    return impl->act(Phase::Aim,[&](Impl::Game& g,double) {
        if (std::abs(power-g.power)>=12 && impl->touched-impl->lastStretch>std::chrono::milliseconds(700)) {
            impl->lastStretch=impl->touched;
            impl->cue(slotsound::Stretch,impl->touched,.6f,.8+power*.004);
        }
        g.power=power;
        g.angle=angle;
        return 204;
    });
}

int SlotMachine::launch(int power,int angle) {
    if (power<0 || power>100 || angle<10 || angle>80) return 400;
    return impl->act(Phase::Aim,[&](Impl::Game& g,double) {
        g.power=power;
        g.angle=angle;
        impl->fly(impl->touched);
        return 204;
    });
}

int SlotMachine::push(int taps) {
    if (taps<1 || taps>20) return 400;
    // In the overrun, everybody clucks along. Many taps look great and are worth little.
    int clucked=impl->act(Phase::Overrun,[&](Impl::Game& g,double) {
        for (int i=0; i<taps; ++i) g.tapped+=(1000+impl->random(9000))*(long long)(g.base)/game;
        g.tapped=std::min(g.tapped,(long long)(tapShare)*g.base*pointsPerRappen/1000);
        if (impl->touched-impl->lastBok>std::chrono::milliseconds(120)) {
            impl->lastBok=impl->touched;
            impl->cue(slotsound::Bok,impl->touched,.6f,.8+.1*impl->random(9));
        }
        return 204;
    });
    if (clucked!=409) return clucked;
    return impl->act(Phase::Push,[&](Impl::Game& g,double at) {
        g.green=Impl::greenUntil(g,at);
        g.pressure=Impl::pressureAt(g,at)+pushStep*taps;
        g.pressedAt=at;
        if (g.pressure>popLimit) {
            g.pressure=popRest;
            g.poppedAt=at;
            impl->naked=2;
            impl->cue(slotsound::Pop,impl->touched,1);
            impl->cue(slotsound::Panic,Impl::after(impl->touched,.1),.7f,1.2);
        } else if (impl->touched-impl->lastBok>std::chrono::milliseconds(170)) {
            impl->lastBok=impl->touched;
            impl->cue(slotsound::Bok,impl->touched,.75f,.8+.6*g.pressure);
        }
        return 204;
    });
}

int SlotMachine::move(int lane) {
    if (lane<0 || lane>=lanes) return 400;
    return impl->act(Phase::Catch,[&](Impl::Game& g,double at) {
        if (lane==g.lane) return 204;
        g.laneBefore=g.lane;
        g.lane=lane;
        g.movedAt=at;
        return 204;
    });
}

void SlotMachine::digit(int index) {
    auto v=view();
    if (!v || index<0 || index>=fruits) return;
    if (v->phase==Phase::Catch) move(index);
    else if (v->choosing && index<3) hold(index,!v->reels[size_t(index)].held);
    else if (v->phase==Phase::Idle) select(v->picks^1u<<index,v->stake);
}

bool SlotMachine::press(Key key) {
    auto v=view();
    if (!v) return false;
    if (v->phase==Phase::Aim && key!=Key::Main) {
        int power=v->power+(key==Key::Up ? 2 : key==Key::Down ? -2 : 0);
        int angle=v->angle+(key==Key::Left ? 1 : key==Key::Right ? -1 : 0);
        aim(std::clamp(power,0,100),std::clamp(angle,10,80));
        return true;
    }
    if (key==Key::Up || key==Key::Down) return false;
    if (key==Key::Left || key==Key::Right) {
        if (v->phase==Phase::Catch) {
            move(std::clamp(v->lane+(key==Key::Right ? 1 : -1),0,lanes-1));
            return true;
        }
        if (v->phase!=Phase::Idle) return true;
        int index=int(std::find(std::begin(stakes),std::end(stakes),v->stake)-std::begin(stakes));
        select(v->picks,stakes[std::clamp(index+(key==Key::Right ? 1 : -1),0,int(std::size(stakes))-1)]);
        return true;
    }
    switch (v->phase) {
    case Phase::Idle: spin(v->picks,v->stake); break;
    case Phase::Fox: shoo(); break;
    case Phase::Fry: take(); break;
    case Phase::Aim: launch(v->power,v->angle); break;
    case Phase::Push: case Phase::Overrun: push(1); break;
    default: break;
    }
    return true;
}

int SlotMachine::credit(int amount) {
    auto& p=*impl;
    if (amount<game || amount>limit/10 || amount%game) return 400;
    std::lock_guard<std::mutex> order(p.saving);
    Impl::Account next;
    {
        std::lock_guard<std::mutex> guard(p.lock);
        next=p.account;
    }
    if (next.balance+amount>limit) return 409;
    next.balance+=amount;
    if (!p.save(next)) return 500;
    std::lock_guard<std::mutex> guard(p.lock);
    // A prize may have arrived while the disk was busy.
    p.account.balance=std::min(limit,p.account.balance+amount);
    p.touched=p.now();
    return 204;
}

int SlotMachine::reset() {
    auto& p=*impl;
    std::lock_guard<std::mutex> order(p.saving);
    Impl::Account next;
    {
        std::lock_guard<std::mutex> guard(p.lock);
        p.alive();
        if (p.phase!=Phase::Idle) return 409;
        next=p.account;
    }
    next.balance=0;
    if (!p.save(next)) return 500;
    std::lock_guard<std::mutex> guard(p.lock);
    p.account.balance=0;
    p.touched=p.now();
    return 204;
}

void SlotMachine::volume(int percent) {
    std::lock_guard<std::mutex> guard(impl->lock);
    impl->level=std::clamp(percent,0,100);
}

std::string SlotMachine::status() {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    bool open=p.alive();
    auto v=p.look();
    const auto& a=p.account;
    std::ostringstream out;
    constexpr const char* phases[]={"idle","spin","fox","show","intro","fry","aim","flight","push","hatch","overrun","catch","prize"};
    constexpr const char* parties[]={"none","fry","throw","egg","overrun","basket"};
    constexpr const char* eggs[]={"fried","boiled","easter","golden"};
    out<<"{\"open\":"<<open<<",\"phase\":\""<<phases[int(v.phase)]<<"\",\"at\":"<<int(1000*v.at*(open && v.played))
       <<",\"left\":"<<int(std::ceil(1000*std::max(0.,v.left)))
       <<",\"credit\":"<<v.credit<<",\"limit\":"<<limit<<",\"game\":"<<game<<",\"pot\":"<<v.pot
       <<",\"eggs\":"<<v.eggs<<",\"basket\":"<<basketSize
       <<",\"stake\":"<<v.stake<<",\"volume\":"<<p.level<<",\"fruits\":[";
    bool first=true;
    for (int i=0; i<fruits; ++i) if (v.picks>>i&1) {
        out<<(first ? "\"" : ",\"")<<name(Lemon+i)<<'"';
        first=false;
    }
    out<<"],\"games\":"<<a.games<<",\"played\":"<<a.played<<",\"won\":"<<a.won<<",\"message\":\""<<v.message<<"\",\"reels\":[";
    for (int i=0; i<3; ++i) {
        const auto& r=v.reels[size_t(i)];
        out<<(i ? "," : "")<<"{\"symbol\":";
        if (r.moving) out<<"null";
        else out<<'"'<<name(r.symbol)<<'"';
        out<<",\"held\":"<<r.held<<'}';
    }
    out<<"],\"choosing\":"<<v.choosing<<",\"wild\":"<<v.wild<<",\"shooed\":"<<(v.shooed>=0)<<",\"attempt\":"<<v.attempt<<",\"power\":"<<v.power
       <<",\"angle\":"<<v.angle<<",\"wind\":"<<v.wind<<",\"pressure\":"<<int(100*v.pressure)<<",\"smoking\":"<<v.smoking
       <<",\"points\":"<<v.points<<",\"lane\":"<<v.lane<<",\"score\":"<<v.score<<",\"party\":\""<<parties[int(v.party)]<<"\",\"result\":";
    if (open && v.played && v.phase==Phase::Idle) {
        out<<"{\"field\":\""<<name(v.landing)<<"\",\"three\":";
        if (v.three<0) out<<"null";
        else out<<'"'<<name(v.three)<<'"';
        out<<",\"party\":";
        if (v.party==Party::None) out<<"null";
        else out<<'"'<<parties[int(v.party)]<<'"';
        out<<",\"egg\":";
        if (v.party==Party::Egg) out<<'"'<<eggs[int(v.laid)]<<'"';
        else out<<"null";
        out<<",\"payout\":"<<v.payout<<'}';
    } else out<<"null";
    out<<'}';
    return out.str();
}

void SlotMachine::mix(float* stereo,int frames) {
    auto& p=*impl;
    auto& a=p.audio;
    if (std::unique_lock<std::mutex> guard(p.lock,std::try_to_lock); guard) {
        a.sounds=p.sounds.get();
        a.opened=p.opened;
        a.level=p.opened ? p.level*.01f : 0;
        a.behind=p.opened && p.phase>=Phase::Show ? .35f : 1;
        if (a.epoch!=p.epoch) {
            a.epoch=p.epoch;
            a.heard=p.issued;
            a.mixer.stop();
        }
        if (p.issued-a.heard>p.cues.size()) a.heard=p.issued-unsigned(p.cues.size());
        for (; a.heard!=p.issued; ++a.heard) a.mixer.add(p.cues[a.heard%p.cues.size()]);
    }
    if (!a.sounds || (!a.opened && a.mixer.silent())) return;
    a.mixer.mix(stereo,frames,*a.sounds,p.now(),a.level,a.behind);
}
