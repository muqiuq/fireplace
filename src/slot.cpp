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
constexpr int fruitTenths=25, potPercent=2;         // Of the stake for one fruit
constexpr int cornTenths=15, comfortTenths=5;       // Tenths of the price
constexpr int pairTenths=1;
constexpr int averageTenths=20, averageTreat=3;     // For a game that was interrupted
// The quick games, by hits, place, a wrong or right bucket, and lanes crossed.
constexpr int raceTenths[]={8,3,1,1}, bucketTenths[]={1,5}, roadTenths[]={1,1,2,3,5,8};
constexpr int towerTenths[]={1,1,1,2,3,5,8}, choirTenths[]={1,2,3,6};
constexpr int boiledTenths=12, easterTenths=25, goldenTenths=100;
constexpr double fryRate=.15;                       // 20 times the price after 20 seconds
constexpr double burnLeast=1.8, burnShape=2.6;      // He never burns below 1.8 times
constexpr double pushStep=.1, pushDecay=.42, popLimit=1.1, popRest=.3;
constexpr int goldenCatch=5, rottenCatch=-3;        // In eggs. Two eggs are a tenth of the price
// Points in thousandths of the price: nothing, a pair, three of a kind, the crowd, and all taps.
constexpr int freeNothing=65, freePair=200, freeTriple=1350, crowdShare=200, tapShare=200;

int count(unsigned picks) {
    int n=0;
    for (; picks; picks&=picks-1) ++n;
    return n;
}

bool validStake(int stake) {
    return std::find(std::begin(SlotMachine::stakes),std::end(SlotMachine::stakes),stake)!=std::end(SlotMachine::stakes);
}

// What an admin can start.
enum class Kind { Stop, Quick, Party, Winner, Golden, Surprise, Light, Fruit, Reels };
struct Event { const char* name; Kind kind; int value=0; };
constexpr Event events[]={{"stop",Kind::Stop},
    {"whack",Kind::Quick,1},{"race",Kind::Quick,2},{"buckets",Kind::Quick,3},{"road",Kind::Quick,4},{"tower",Kind::Quick,5},{"choir",Kind::Quick,6},
    {"fry",Kind::Party,1},{"throw",Kind::Party,2},{"egg",Kind::Party,3},{"overrun",Kind::Party,4},{"basket",Kind::Party,5},
    {"winner",Kind::Winner},{"golden",Kind::Golden},
    {"blackout",Kind::Surprise,1},{"ufo",Kind::Surprise,2},{"giant",Kind::Surprise,3},{"parade",Kind::Surprise,4},
    {"parachute",Kind::Surprise,5},{"disco",Kind::Surprise,6},{"splats",Kind::Surprise,7},{"quake",Kind::Surprise,8},
    {"fruit",Kind::Fruit},{"cherry",Kind::Light,SlotMachine::Cherry},{"fox",Kind::Light,SlotMachine::Fox},
    {"rotten",Kind::Light,SlotMachine::Rotten},{"joker",Kind::Light,SlotMachine::Carmelo},
    {"corn",Kind::Reels,SlotMachine::Corn},{"feathers",Kind::Reels,SlotMachine::Feather}};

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
        int song=-1;                                // The last one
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
        int spins=0;                                // Free spins, and where in its field the wheel stops
        double wheelTurn=0;
        std::array<std::array<int,3>,mostSpins> free{};
        long long tapped=0;
        std::array<Drop,basketSize> rain{};
        int landed=0, streak=0, lane=1, laneBefore=1, score=0;
        double movedAt=-10;
        int added=0;
        int pair=-1;
        unsigned marks=0;
        Surprise surprise=Surprise::None;
        Mini mini=Mini::None;
        double endedAt=0;                           // Of the quick game
        std::array<Popup,popups> pops{};
        int hits=0, picked=-1;
        std::array<int,lanes> rank{};
        std::array<double,lanes> wobble{};
        int home=0;                                 // The bucket with Carmelo
        std::array<std::array<int,2>,swaps> swap{}; // Places that change
        std::array<double,roads> traffic{};
        int step=0;
        double hoppedAt=-10, hitAt=never;
        std::array<Perch,towerHens> tower{};
        int dropped=0;
        std::array<int,notes> melody{};
        int verse=0, sung=0, sang=-1;
        double verseAt=0, sangAt=-10, overAt=never;
        bool wrong=false;
        int song=-1;
        double songSeconds=silentSeconds;
        std::array<double,cheers> cheeredAt{};
        int cheer=0;
        bool trial=false;                           // An admin started it
        int treatTenths=0, treat=0;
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
    int lastMini=0, beforeLast=0;
    unsigned serial=0;
    int level=60;
    Clock::time_point lastBok, lastStretch;

    std::unique_ptr<const slotsound::Library> sounds;
    std::array<slotsound::Cue,256> cues{};
    unsigned issued=0, epoch=0, cut=0;               // Everything issued before `cut` is over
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
        if (!game->trial) account.won+=amount;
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
        case Phase::Wheel: return wheelSeconds;
        case Phase::Overrun: return overrunSeconds(game->spins);
        case Phase::Winner: return game->songSeconds+.4;
        case Phase::Catch: return catchSeconds;
        case Phase::Ready: return readySeconds;
        case Phase::Whack: return whackSeconds;
        case Phase::Race: return raceSeconds;
        case Phase::Buckets: return bucketsSeconds;
        case Phase::Road: return std::min(roadSeconds,game->step>roads ? game->hoppedAt+.7 : game->hitAt);
        case Phase::Tower: return !game->dropped || (lastHen(*game).good && game->dropped<towerHens) ? towerSeconds : lastHen(*game).at+dropSeconds+1;
        case Phase::Choir: return game->overAt<never ? game->overAt : answerFrom(*game)+answerSeconds(firstNotes+game->verse);
        case Phase::Treat: return treatSeconds;
        case Phase::Prize: return game->potWon || game->tenths>=goldenTenths ? goldenSeconds : prizeSeconds;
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
        case Phase::Wheel: turnWheel(at); break;
        case Phase::Overrun: stampede(at); break;
        case Phase::Winner: crown(at); break;
        case Phase::Catch: rainEggs(at); break;
        case Phase::Ready:
            for (int i=0; i<3; ++i) cue(Ding,after(at,.05+.12*i),.5f,1.2+.3*i);
            cue(Slam,after(at,titleFrom),.7f,1.25);
            cue(Cackle,after(at,titleFrom+.25),.7f,1.1);
            for (int i=0; i<3; ++i) cue(Ding,after(at,titleFrom+1.1+.4*i),.5f,i<2 ? .8 : 1.2);
            break;
        case Phase::Whack: popUp(at); break;
        case Phase::Race: lineUp(at); break;
        case Phase::Buckets: hide(at); break;
        case Phase::Road:
            for (size_t i=0; i<roads; ++i) g.traffic[i]=roadPeriod[i]*random(1000)/1000;
            loop(Traffic,at,.7f,Tune);
            for (int i=0; i<9; ++i) cue(Honk,after(at,.8+1.5*i),.3f,.8+.13*(i*5%7),Scene);
            break;
        case Phase::Tower:
            loop(Shuffle,at,.75f,Tune,.012,0,1.12);
            cue(Cackle,after(at,.1),.5f,1.2);
            break;
        case Phase::Choir:
            for (int i=0, before=-1; i<notes; ++i) before=g.melody[size_t(i)]=before<0 ? random(lanes) : (before+1+random(lanes-1))%lanes;
            singVerse(at,0);
            break;
        case Phase::Idle:
            if (!g.trial) losses=g.paid ? 0 : losses+1;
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
            else if (g.three<0 && !g.reelWin && g.mini==Mini::None) { cue(Trombone,after(at,.1),.45f); cue(Cluck,after(at,.2),.5f); }
        }
        settle(at);
    }
    void settle(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        if (g.ringWin) earn(g.ringWin);
        if (g.reelWin) {
            earn(g.reelWin);
            if (g.three==Corn) cue(Munch,after(at,g.won ? 1.2 : .1),.9f);
            else cue(Ding,after(at,g.won ? 1.1 : .3),.6f,1.3);
        }
        if (g.three==SlotMachine::Feather) {
            naked=1;
            cue(Pop,after(at,.2));
            cue(slotsound::Panic,after(at,.4),.6f);
        }
        g.added=g.trial ? 0 : g.landing==SlotMachine::Rotten ? 3 : 1;
        account.eggs+=g.added;
        account.eggMoney+=(long long)(g.added)*g.price;
        mark();
        if (g.added) cue(Plop,after(at,.95),.5f);
        if (g.mini!=Mini::None) enter(Phase::Ready,at);
        else goOn(at);
    }
    void goOn(Clock::time_point at) {
        if (game->party==Party::None) finish(at);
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
    static int worth(const Game& g) {
        return int(std::min<long long>(limit,points(g,overrunSeconds(g.spins))/pointsPerCredit));
    }
    // The biggest winner of all time, for as long as one of the songs plays.
    void crown(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        promise(worth(g));
        hush(Tune,at);
        hush(Scene,at);
        g.cheeredAt.fill(-10);
        if (int all=sounds ? sounds->songs() : 0) {
            // Never the same one twice in a row, not even after a restart.
            int last=account.song;
            g.song=all>1 && last>=0 && last<all ? (last+1+random(all-1))%all : random(all);
            g.songSeconds=sounds->songSeconds(g.song);
            account.song=g.song;
            mark();
            cue(Songs+g.song,at,1,1,Song);
        } else for (int i=0; i<4; ++i) {
            cue(i%2 ? Choir : Fanfare,after(at,.2+5*i),.9f);
            cue(Crowd,after(at,1+5*i),.7f);
        }
        cue(Crowd,at,.35f);
        cue(Crowd,after(at,g.songSeconds-1.5),.6f);
    }

    void award(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        g.prize=g.party==Party::Overrun ? worth(g) : prizeOf(g.tenths)+g.potWon;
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
            hush(Song,at);
            cue(slotsound::Win,at);
            cue(Crowd,after(at,.2),.9f);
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

    // Whack the fox: nine heads, and some of them are Carmelo's.
    void popUp(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        int before=-1;
        for (int i=0; i<popups; ++i) {
            auto& p=g.pops[size_t(i)];
            p.at=.6+.8*i;
            p.up=1.2-.035*i;
            p.lane=before<0 ? random(lanes) : (before+1+random(lanes-1))%lanes;
            p.fox=random(4)>0;
            p.hit=-1;
            before=p.lane;
            cue(Plop,after(at,p.at),.5f,p.fox ? .8 : 1.3);
        }
        g.lane=0;
        loop(Scramble,at,.7f,Tune,.01);
    }
    // The race: the order is drawn first, and everybody runs accordingly.
    void lineUp(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        g.rank={0,1,2,3};
        for (int i=lanes-1; i>0; --i) std::swap(g.rank[size_t(i)],g.rank[size_t(random(i+1))]);
        for (auto& w:g.wobble) w=random(1000)/1000.;
        g.lane=0;
        for (int i=0; i<lanes; ++i) cue(Cluck,after(at,.3+.5*i),.5f,.8+.2*i);
        for (int i=0; i<3; ++i) cue(TickB,after(at,raceBet-1.8+.6*i),2,.8);
        cue(Crow,after(at,raceBet-.1),.7f,1.3);
        loop(Gallop,after(at,raceBet),.9f,Tune,.02);
        cue(Crowd,after(at,raceBet+4.8),.8f);
    }
    // From 0 to 1 at the finish. Everybody leads once, and nobody believes the result.
    static double runs(const Game& g,int hen,double t) {
        double u=std::max(0.,t-raceBet)/(5.9+.42*g.rank[size_t(hen)]), w=2*pi*g.wobble[size_t(hen)];
        return u>=1 ? std::min(1.12,1+(u-1)*.9) : u+.13*std::sin(pi*u)*std::sin(5.5*u+w)*(1-u*.5);
    }
    // The buckets: Carmelo hides, and the places change faster and faster.
    void hide(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        g.home=random(lanes);
        for (int i=0; i<swaps; ++i) {
            int a=random(lanes), b=(a+1+random(lanes-1))%lanes;
            g.swap[size_t(i)]={a,b};
            cue(Whoosh,after(at,swapAt(i)),.7f,.9+.09*i);
        }
        cue(Clack,after(at,1.4),.8f,.7);
        g.picked=-1;
        loop(Shuffle,at,.8f,Tune,.02);
    }
    static double swapAt(int i) { return shuffleFrom+.72*i-.03*i*(i-1); }
    // Where every bucket stands, and how far it swings to the front or the back.
    static void shuffled(const Game& g,double t,std::array<double,lanes>& where,std::array<double,lanes>& swing) {
        for (size_t i=0; i<lanes; ++i) { where[i]=double(i); swing[i]=0; }
        for (int i=0; i<swaps; ++i) {
            double part=std::clamp((t-swapAt(i))/(swapAt(i+1)-swapAt(i)-.02),0.,1.);
            if (part<=0) break;
            double smooth=part*part*(3-2*part);
            for (size_t k=0, done=0; k<lanes && done<2; ++k) for (int s=0; s<2; ++s)
                if (std::abs(where[k]-g.swap[size_t(i)][size_t(s)])<1e-9) {
                    int from=g.swap[size_t(i)][size_t(s)], to=g.swap[size_t(i)][size_t(1-s)];
                    where[k]=part<1 ? from+(to-from)*smooth : to;
                    swing[k]=part<1 ? (s ? 1 : -1)*std::sin(pi*part) : 0;
                    ++done;
                    break;
                }
        }
    }
    static int bucketAt(const Game& g,int place) {
        std::array<double,lanes> where, swing;
        shuffled(g,bucketsSeconds,where,swing);
        for (int i=0; i<lanes; ++i) if (std::lround(where[size_t(i)])==place) return i;
        return -1;
    }
    // On the road: the first moment from t on when a car is where he stands.
    static double carAt(const Game& g,int lane,double t) {
        double period=roadPeriod[lane], since=std::fmod(t-g.traffic[size_t(lane)]+10*period,period);
        return since<=roadDanger || since>=period-roadDanger ? t : t+period-roadDanger-since;
    }

    // The tower: where a hen swings, from the moment she appears. The rope follows the highest hen.
    static const Perch& lastHen(const Game& g) { return g.tower[size_t(g.dropped-1)]; }
    static double hangsFrom(const Game& g) { return g.dropped ? lastHen(g).at+nextHen : .3; }
    static double swingAt(const Game& g,double t) {
        double period=3.1-.17*g.dropped, way=towerReach*std::cos(2*pi*std::max(0.,t-hangsFrom(g))/period);
        return (g.dropped ? lastHen(g).x : 0)+(g.dropped%2 ? way : -way);
    }
    static int standing(const Game& g,double t) {
        int n=0;
        while (n<g.dropped && g.tower[size_t(n)].good && t>=g.tower[size_t(n)].at+dropSeconds) ++n;
        return n;
    }
    // The choir: when the player may answer, and the notes of a verse.
    static double answerFrom(const Game& g) { return g.verseAt+choirLead+noteEvery*(firstNotes+g.verse); }
    static double pitch(int hen) { constexpr double notes[]={1,1.2599,1.4983,2}; return notes[hen]; }
    void singVerse(Clock::time_point start,double at) {
        auto& g=*game;
        g.verseAt=at;
        g.sung=0;
        for (int i=0; i<firstNotes+g.verse; ++i)
            cue(slotsound::Sing,after(start,at+choirLead+noteEvery*i),1.1f,pitch(g.melody[size_t(i)]));
    }

    void endMini(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        g.endedAt=seconds(at-started);
        bool good=true;
        switch (g.mini) {
        case Mini::Whack: g.treatTenths=std::max(1,(g.hits+1)/2); good=g.hits>=4; break;
        case Mini::Race: g.treatTenths=raceTenths[g.rank[size_t(g.lane)]]; good=g.rank[size_t(g.lane)]<2; break;
        case Mini::Buckets:
            good=g.picked>=0 && bucketAt(g,g.picked)==g.home;
            g.treatTenths=bucketTenths[good];
            break;
        case Mini::Tower: {
            int hens=standing(g,g.endedAt+dropSeconds);
            good=hens>=4;
            g.treatTenths=towerTenths[hens];
            break;
        }
        case Mini::Choir: good=g.verse>1; g.treatTenths=choirTenths[g.verse]; break;
        default:
            good=g.step>roads;
            g.treatTenths=roadTenths[std::clamp(g.step-1,0,roads)];
        }
        g.treat=prizeOf(g.treatTenths);
        account.pending=g.treat+(g.party==Party::None ? 0 : prizeOf(averageTenths));
        hush(Tune,at);
        hush(Scene,at);
        bool flat=g.mini==Mini::Road && g.step>0 && g.step<=roads && g.endedAt>=g.hitAt-1e-6;
        enter(Phase::Treat,at);
        earn(g.treat);
        if (flat) { cue(Bonk,at); cue(slotsound::Panic,after(at,.2),.6f,1.3); }
        else if (good) { cue(slotsound::Win,at,.9f,1.1); cue(Cackle,after(at,.5),.7f); }
        else { cue(Trombone,at,.5f,1.2); }
        cue(slotsound::Cherry,after(at,flat ? .9 : .5),.6f);
    }

    // Sounds for the nonsense during a spin
    void startle(Clock::time_point at) {
        using namespace slotsound;
        auto say=[&](int sound,double when,float gain=.7f,double rate=1) { cue(sound,after(at,when),gain,rate); };
        switch (game->surprise) {
        case Surprise::None: break;
        case Surprise::Blackout: say(PowerDown,.5); say(slotsound::Bok,1.1,.6f,1.3); say(slotsound::Bok,1.5,.6f,.8); say(slotsound::Panic,1.9,.5f); break;
        case Surprise::Ufo: say(Ufo,.4); say(BokBok,1.9,.6f,1.3); say(slotsound::Panic,2.4,.5f,1.5); break;
        case Surprise::Giant: say(Foomp,.5,.5f,.7); say(Boook,1.3,1,.5); break;
        case Surprise::Parade: for (int i=0; i<9; ++i) say(i%2 ? Cluck : slotsound::Bok,.4+.42*i,.5f,.9+.07*(i*4%7)); break;
        case Surprise::Parachute: say(Fall,.4,.5f); say(Boing,3.6,.6f); break;
        case Surprise::Disco: for (int i=0; i<8; ++i) say(Boing,.4+.44*i,.35f,i%2 ? 1.6 : 1.2); say(Cackle,1.2,.5f,1.2); break;
        case Surprise::Eggs: for (int i=0; i<7; ++i) say(Splat,.5+.38*i,.55f,1+.08*(i*3%5)); break;
        case Surprise::Quake: for (int i=0; i<4; ++i) say(Foomp,.4+.75*i,.6f,.8); say(slotsound::Panic,1,.5f); break;
        }
    }

    // The wheel of free spins. Every field is equally likely, and it stops somewhere inside of it.
    void turnWheel(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        int field=random(wheelFields);
        g.spins=wheel[size_t(field)];
        g.wheelTurn=5*wheelFields+field+.08+.84*random(1000)/1000;
        cue(Cackle,after(at,.05),.7f);
        for (int i=0; i<3; ++i) cue(Ding,after(at,wheelFrom-1.8+.6*i),.6f,.8+.1*i);
        cue(Whoosh,after(at,wheelFrom),1,.8);
        loop(Drums,at,.3f,Tune,.03,.08);
        // One click for every field that passes the pointer
        double passed=0;
        for (double t=wheelFrom; t<wheelStop; t+=.004) if (double now=std::floor(turned(g,t)); now>passed) {
            passed=now;
            cue(TickA+int(now)%3,after(at,t),1.6f,.75);
        }
        hush(Tune,after(at,wheelStop));
        cue(g.spins>=8 ? Fanfare : slotsound::Win,after(at,wheelStop+.1),.9f);
        cue(Crowd,after(at,wheelStop+.2),.8f);
        cue(g.spins>=8 ? slotsound::Panic : BokBok,after(at,wheelStop+.9),.7f,1.1);
    }
    // Fields that have passed the pointer: a short push, then the wheel runs out slowly.
    static double turned(const Game& g,double t) {
        constexpr double push=.06;
        double u=std::clamp((t-wheelFrom)/(wheelStop-wheelFrom),0.,1.);
        u=(u<push ? u*u/(2*push) : u-push/2)/(1-push/2);
        return g.wheelTurn*(1-std::pow(1-u,2.5));
    }

    // The stampede: everything is drawn and planned at its start.
    void stampede(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        for (int i=0; i<g.spins; ++i) for (auto& stop:g.free[size_t(i)]) stop=random(fields);
        double whole=overrunSeconds(g.spins), pace=freePace(g.spins), last=freeStop[2]*pace;
        loop(Frenzy,at,.8f,Tune,.012);
        cue(Crow,at,.8f,1.2);
        // Clucks everywhere, denser and higher all the time.
        double t=.6;
        constexpr int voices[]={slotsound::Bok,BokBok,Cluck,slotsound::Bok,slotsound::Panic,Pop,Plop,slotsound::Chatter,Splat,Boing};
        for (int i=0; t<whole-1.5; ++i, t+=(.72-.42*t/whole)*std::max(1.,whole/34))
            cue(voices[(i*7+i/3)%10],after(at,t),.34f,.8+.09*((i*5)%11));
        for (int i=0; i<g.spins; ++i) {
            double from=freeFrom+i*freeEvery(g.spins);
            loop(Whirr,after(at,from),.5f,Reels,.5);
            for (int k=0; k<3; ++k) cue(Clack,after(at,from+freeStop[k]*pace),.8f,1.1-.08*k);
            hush(Reels,after(at,from+last));
            int worth=freeWorth(g.free[size_t(i)]);
            auto done=after(at,from+last+.05);
            if (worth==freeTriple) { cue(Fanfare,done,.9f,1.1); cue(Crowd,done,.8f); }
            else if (worth==freePair) cue(slotsound::Win,done,.8f,1.15);
            else cue(slotsound::Cherry,done,.6f);
        }
        cue(Siren,after(at,whole-4),.8f,1.2);
        cue(slotsound::Panic,after(at,whole-2.6),.9f,1.3);
        cue(Foomp,after(at,whole-1),.9f);
    }
    static int freeWorth(const std::array<int,3>& stops) {
        int a=symbolAt(stops[0]), b=symbolAt(stops[1]), c=symbolAt(stops[2]);
        return a==b && b==c ? freeTriple : a==b || b==c || a==c ? freePair : freeNothing;
    }
    // The counter climbs with every step of the crowd and jumps with every free spin.
    static long long points(const Game& g,double t) {
        double part=std::clamp(t/overrunSeconds(g.spins),0.,1.), pace=freePace(g.spins);
        double sum=crowdShare*part*part;
        for (int i=0; i<g.spins; ++i)
            sum+=freeWorth(g.free[size_t(i)])*std::clamp((t-freeFrom-i*freeEvery(g.spins)-freeStop[2]*pace)/(1.4*pace),0.,1.);
        return (long long)(sum*g.base*pointsPerCredit/1000+.001)+g.tapped;
    }

    static int eggTenths(int score) { return std::max(comfortTenths,(score+1)/2); }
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
        promise(prizeOf(eggTenths(g.score)));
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
        if (g.laid==Laid::Golden && !g.trial) g.potWon=std::exchange(account.pot,0);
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
        else if (auto two=suggestion(finalStops(),g.wild); g.three<0 && count(two)==2) {
            for (size_t i=0; i<3; ++i) if (two>>i&1 && !(g.wild && i==1)) g.pair=symbolAt(finalStops()[i]);
            g.reelWin=prizeOf(pairTenths);
        }
        int owed=g.reelWin+(g.party==Party::None ? 0 : prizeOf(averageTenths))+(g.mini==Mini::None ? 0 : prizeOf(averageTreat));
        if (owed) promise(g.ringWin+owed);
    }

    static Phase gameOf(Party party) {
        return party==Party::Fry ? Phase::Fry : party==Party::Throw ? Phase::Aim : party==Party::Egg ? Phase::Push :
               party==Party::Overrun ? Phase::Wheel : Phase::Catch;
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
        case Phase::Wheel: enter(Phase::Overrun,end); break;
        case Phase::Overrun: enter(Phase::Winner,end); break;
        case Phase::Hatch: case Phase::Winner: award(end); break;
        case Phase::Catch:
            g.tenths=eggTenths(g.score);
            award(end);
            break;
        case Phase::Ready:
            enter(Phase(int(Phase::Whack)+int(g.mini)-1),end);
            break;
        case Phase::Whack: case Phase::Race: case Phase::Buckets: case Phase::Road: case Phase::Tower: case Phase::Choir: endMini(end); break;
        case Phase::Treat: goOn(end); break;
        case Phase::Prize: finish(end); break;
        case Phase::Idle: break;
        }
        return true;
    }
    // End whatever is running, pay what it owes and silence it.
    void breakOff() {
        if (account.pending) {
            account.balance=std::min(limit,account.balance+account.pending);
            if (!game || !game->trial) account.won+=account.pending;
            account.pending=0;
        }
        mark();
        phase=Phase::Idle;
        game.reset();
        cut=issued;
        ++epoch;
    }
    void shut() {
        breakOff();
        opened=false;
    }
    void begin(const Game& g,Clock::time_point at) {
        game=g;
        light=wrap(g.from+g.steps);
        phase=Phase::Spin;
        started=touched=at;
        ++serial;
    }
    // The light and the reels start to turn.
    void turn(const Game& g,Clock::time_point t) {
        begin(g,t);
        auto at=[&](double s) { return after(started,s); };
        for (int i=0; i<g.steps; ++i) cue(slotsound::TickA+i*7%3,at(stepTime(i,g.steps)),.8f);
        loop(slotsound::Whirr,started,.5f,slotsound::Reels);
        for (int i=0; i<3; ++i) if (!(g.wild && i==1)) cue(slotsound::Clack,at(firstStop[i]),.8f,1.05-.08*i);
        hush(slotsound::Reels,at(firstStop[2]));
        startle(started);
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
        v.surprise=g.surprise;
        if (phase!=Phase::Idle || v.at<2) v.marks=g.marks;
        // Never tell when he burns, gets run over or the tower falls.
        double whole=phase==Phase::Fry ? frySeconds : phase==Phase::Road ? roadSeconds : phase==Phase::Tower ? towerSeconds : length();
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
        v.pair=g.pair;
        v.mini=g.mini;
        if (phase>=Phase::Ready && phase<=Phase::Treat) lookAtMini(v,g);
        if (phase==Phase::Treat || phase==Phase::Prize || phase==Phase::Idle) {
            v.treatTenths=g.treatTenths;
            v.treat=g.treat;
        }
        v.party=g.party;
        v.multiplier=phase==Phase::Fry ? std::min(20.,std::exp(fryRate*v.at)) : g.multiplier;
        v.burned=g.burned;
        v.smoking=phase==Phase::Fry && v.at>=g.burnAt-smokeSeconds;
        v.added=g.added;
        if (g.party==Party::Overrun) {
            v.points=points(g,phase==Phase::Overrun ? v.at : phase==Phase::Winner || phase==Phase::Prize || phase==Phase::Idle ? overrunSeconds(g.spins) : 0);
            if (phase==Phase::Wheel) {
                v.wheel=turned(g,v.at);
                v.wheelSpeed=(turned(g,v.at+.01)-v.wheel)/.01;
                // Nobody knows before it stands still.
                if (v.at<wheelStop) v.left=(v.at<wheelFrom ? wheelFrom : wheelStop)-v.at;
            }
            if (phase!=Phase::Wheel || v.at>=wheelStop) v.spins=g.spins;
            v.song=g.songSeconds;
            v.cheered.fill(-1);
            if (phase==Phase::Winner) {
                v.cheer=g.cheer;
                for (size_t i=0; i<cheers; ++i) if (g.cheeredAt[i]>=0) v.cheered[i]=v.at-g.cheeredAt[i];
                v.beat=sounds && g.song>=0 ? sounds->beat(g.song,v.at) : float(std::pow(1-std::fmod(v.at*2,1.),3));
            }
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

    void lookAtMini(View& v,const Game& g) const {
        double t=phase==Phase::Ready ? 0 : phase==Phase::Treat ? g.endedAt : v.at;
        v.playing=t;
        v.lane=g.mini==Mini::Buckets ? g.picked : g.mini==Mini::Choir ? -1 : g.lane;
        v.laneSince=v.at-g.movedAt+(phase==Phase::Treat ? g.endedAt : 0);
        v.picking=phase==Phase::Whack || (phase==Phase::Race && t<raceBet) || (phase==Phase::Buckets && t>=bucketsOpen) ||
            (phase==Phase::Choir && g.overAt==never && t>=answerFrom(g));
        if (phase==Phase::Ready) return;
        v.pops=g.pops;
        v.hits=g.hits;
        if (g.mini==Mini::Race) {
            for (int i=0; i<lanes; ++i) v.run[size_t(i)]=runs(g,i,t);
            if (phase==Phase::Treat) v.place=g.rank[size_t(g.lane)]+1;
        }
        if (g.mini==Mini::Buckets) {
            shuffled(g,t,v.bucket,v.swing);
            if (t<1.5 || phase==Phase::Treat) v.under=g.home;
        }
        if (g.mini==Mini::Tower) {
            v.tower=g.tower;
            v.dropped=g.dropped;
            v.stacked=standing(g,t+(phase==Phase::Treat ? dropSeconds : 0));
            v.hanging=phase==Phase::Tower && g.dropped<towerHens && (!g.dropped || lastHen(g).good) && t>=hangsFrom(g);
            if (v.hanging) v.swinging=swingAt(g,t);
        }
        if (g.mini==Mini::Choir) {
            v.verse=g.verse;
            v.sung=g.sung;
            v.wrong=g.wrong;
            double since=t-g.verseAt-choirLead;
            int i=since<0 ? -1 : int(since/noteEvery);
            if (t-g.sangAt<noteSeconds) { v.singer=g.sang; v.note=t-g.sangAt; }
            else if (i>=0 && i<firstNotes+g.verse && g.overAt==never && since-i*noteEvery<noteSeconds) {
                v.singer=g.melody[size_t(i)];
                v.note=since-i*noteEvery;
            }
        }
        if (g.mini==Mini::Road) {
            v.step=g.step;
            v.hopped=v.at-g.hoppedAt+(phase==Phase::Treat ? g.endedAt : 0);
            double now=t+(phase==Phase::Treat ? v.at : 0);
            for (size_t i=0; i<roads; ++i) v.cars[i]=std::fmod(now-g.traffic[i]+10*roadPeriod[i],roadPeriod[i]);
            v.flat=phase==Phase::Treat && g.step<=roads && g.step>0 && g.endedAt>=g.hitAt-1e-6;
        }
    }

    static void lookAtFreeSpin(View& v,const Game& g) {
        double every=freeEvery(g.spins), pace=freePace(g.spins);
        v.freeSpin=std::min(g.spins-1,int((v.at-freeFrom)/every));
        double t=v.at-freeFrom-v.freeSpin*every;
        const auto& stops=g.free[size_t(v.freeSpin)];
        for (size_t i=0; i<3; ++i) {
            auto& r=v.reels[i];
            int from=v.freeSpin ? g.free[size_t(v.freeSpin-1)][i] : 0;
            double way=wrap(stops[i]-from)+fields*(i<2 ? 1 : 2), left=1-std::clamp(t/(freeStop[i]*pace),0.,1.);
            r={std::fmod(from+way*(1-left*left),double(fields)),left>0,false,std::max(0.,t-freeStop[i]*pace),symbolAt(stops[i])};
        }
        if (!v.reels[2].moving) v.gain=(long long)(freeWorth(stops))*g.base*pointsPerCredit/1000;
    }

    static std::string tenthsText(int tenths) { return std::to_string(tenths/10)+"."+std::to_string(tenths%10)+"×"; }

    static std::string describe(const View& v) {
        auto money=[](int amount) { return credits(amount); };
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
        case Phase::Wheel: return v.spins ? std::to_string(v.spins)+" FREE SPINS!" : v.at<wheelFrom ? "How many free spins?" : "Round and round it goes…";
        case Phase::Overrun:
            if (v.freeSpin<0) return std::to_string(v.spins)+" FREE SPINS! Everybody CLUCK!";
            return v.left<3 ? "MAKE IT STOP!!" : "Free spin "+std::to_string(v.freeSpin+1)+" of "+std::to_string(v.spins)+" · CLUCK!";
        case Phase::Winner: {
            constexpr const char* lines[]={"MAKE WAY! HERE COMES THE CROWN!","THE CHICKEN KING CHAMPION QUEEN!","TOP OF THE WORLD!","UNSTOPPABLE! SUPREME!","GREATEST EVER! LONG LIVE THE CHICKEN KING CHAMPION QUEEN!"};
            return lines[winnerAct(v.at/v.song)];
        }
        case Phase::Catch: return v.at<2.4 ? "Your 40 eggs are coming back. Catch them!" : std::to_string(v.score)+(v.score==1 ? " egg" : " eggs")+" · Dodge the rotten ones!";
        case Phase::Ready: return v.at<titleFrom ? "A quick game!" : v.mini==Mini::Whack ? "WHACK THE FOX!" : v.mini==Mini::Race ? "CHICKEN RACE!" :
            v.mini==Mini::Buckets ? "WHERE IS CARMELO?" : v.mini==Mini::Road ? "CROSS THE ROAD!" : v.mini==Mini::Tower ? "CHICKEN TOWER!" : "CHICKEN CHOIR!";
        case Phase::Whack: return "Hit the fox! Never Carmelo!";
        case Phase::Race: return v.picking ? "Bet on a hen! You have number "+std::to_string(v.lane+1) : "RUN, NUMBER "+std::to_string(v.lane+1)+"!";
        case Phase::Buckets: return v.picking ? "Which bucket?" : v.at<shuffleFrom ? "Watch him closely…" : "Round and round…";
        case Phase::Road: return v.step ? std::to_string(std::max(0,v.step-1))+" of "+std::to_string(roads)+" lanes. HOP!" : "HOP when it is clear!";
        case Phase::Tower: return v.stacked ? std::to_string(v.stacked)+" of "+std::to_string(towerHens)+" hens. DROP!" : "DROP her when she is above the hay!";
        case Phase::Choir: return v.wrong ? "Ouch! My ears!" : v.verse==verses ? "BRAVO! BRAVO!" : v.picking ? "Your turn! Sing it back!" : "Listen to the hens…";
        case Phase::Treat: {
            auto win=" "+money(v.treat);
            if (v.mini==Mini::Whack) return std::to_string(v.hits)+(v.hits==1 ? " fox!" : " foxes!")+win;
            if (v.mini==Mini::Race) return (v.place==1 ? "YOUR HEN WINS!" : v.place==2 ? "Second! Not bad." : v.place==3 ? "Third of four." : "Last. She stopped for corn.")+win;
            if (v.mini==Mini::Buckets) return (v.treatTenths>1 ? "Found him!" : "Not there.")+win;
            if (v.mini==Mini::Tower) return (v.stacked==towerHens ? "Six hens! An architect!" : v.stacked ? "A tower of "+std::to_string(v.stacked)+"!" : std::string("TIMBER!"))+win;
            if (v.mini==Mini::Choir) return (v.verse==verses ? "Standing ovation!" : v.verse ? "A lovely voice!" : "Sing in the shower, please.")+win;
            return (v.step>roads ? "He made it! Nobody knows why." : v.flat ? "Honk." : "He likes it there.")+win;
        }
        case Phase::Prize: case Phase::Idle: break;
        }
        if (v.phase==Phase::Prize) {
            auto win=" You win "+money(v.prize)+"!";
            if (v.party==Party::Fry) return v.burned ? "Burnt! Still "+money(v.prize)+" for the ashes" : "Medium rare!"+win;
            if (v.party==Party::Overrun) return money(v.prize);
            if (v.party==Party::Basket) return (v.score>=35 ? "What a catch!" : v.score>=15 ? "Omelette for everyone!" : "Mostly on the floor.")+win;
            if (v.party==Party::Throw) return v.zone[0]>=0 && zones[v.zone[0]].tenths+zones[v.zone[1]].tenths==0 ?
                "The scarecrow lends you "+money(v.prize) : "What a flight!"+win;
            constexpr const char* eggs[]={"A fried egg.","A boiled egg, with a spoon!","An Easter egg!","THE GOLDEN EGG!"};
            return eggs[int(v.laid)]+win;
        }
        if (v.played && v.at<6) {
            bool only=v.pair>=0 && !v.won && !v.ringWin && v.party==Party::None && v.mini==Mini::None;
            if (only) return "A pair! "+money(v.payout)+" of chicken feed";
            if (v.payout && (v.won || v.reelWin || v.treat || v.party!=Party::None)) return "You win "+money(v.payout)+"!";
            if (v.three==Feather) return "Three feathers! Now he is naked";
            if (v.landing==Cherry) return "Cherry! You get "+money(v.payout)+" back";
            if (v.landing==SlotMachine::Fox) return v.shooed>=0 ? "Shooed! You get "+money(v.payout)+" back" : "The fox got away with it";
            if (v.landing==Carmelo) return "Carmelo joins the reels in the next game!";
            if (v.landing==Rotten) return "A rotten egg! Open a window";
            return "Try again!";
        }
        if (v.ready) return v.wild ? "Ready. Carmelo counts as anything!" : "Ready to spin";
        return v.credit<SlotMachine::game || (v.picks && v.credit<v.cost) ? "Add credits to play" : "Pick one or two fruits";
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
                if (f.size()>=12) a.song=int(value(11,-1,99,-1));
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
           <<a.picks<<'\t'<<a.stake<<'\t'<<a.games<<'\t'<<a.played<<'\t'<<a.won<<'\t'<<a.eggs<<'\t'<<a.eggMoney<<'\t'<<a.song<<'\n';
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
std::string SlotMachine::credits(int amount) { return grouped(amount)+" C"; }

int SlotMachine::winnerAct(double part) {
    constexpr double ends[]={.1,.34,.52,.7};
    int act=0;
    while (act<4 && part>=ends[act]) ++act;
    return act;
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
        auto made=std::make_unique<const slotsound::Library>(p.options.clucks,p.options.songs);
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
        // Five fields are marked. The light stops on one of them in 6 of 25 games.
        bool bonus=p.random(25)>=25-quickOf25;
        unsigned seed=unsigned(p.random(1000000)), free=marked-bonus;
        if (bonus) g.marks=1u<<wrap(g.from+g.steps);
        for (unsigned left=fields-1, i=0; i<fields; ++i) if (int(i)!=wrap(g.from+g.steps)) {
            seed=seed*1103515245u+12345u;
            if ((seed>>16)%left--<free) { g.marks|=1u<<i; --free; }
        }
        if (int kind=p.random(16); kind>=8) g.surprise=Surprise(kind-7);
        if (bonus) {
            // The same one at most twice in a row
            int next=p.lastMini && p.lastMini==p.beforeLast ? (p.lastMini+p.random(minis-1))%minis+1 : p.random(minis)+1;
            p.beforeLast=std::exchange(p.lastMini,next);
            g.mini=Mini(next);
        }
        if (g.landing>=Lemon && g.landing<=Bell && picks>>(g.landing-Lemon)&1) {
            g.won=true;
            g.ringWin=game*stake*fruitTenths/10;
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
    p.turn(g,p.now());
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
        g.tapped=std::min(g.tapped,(long long)(tapShare)*g.base*pointsPerCredit/1000);
        if (impl->touched-impl->lastBok>std::chrono::milliseconds(120)) {
            impl->lastBok=impl->touched;
            impl->cue(slotsound::Bok,impl->touched,.6f,.8+.1*impl->random(9));
        }
        return 204;
    });
    if (clucked==409) clucked=impl->act(Phase::Race,[&](Impl::Game&,double) {
        if (impl->touched-impl->lastBok>std::chrono::milliseconds(120)) {
            impl->lastBok=impl->touched;
            impl->cue(slotsound::Cluck,impl->touched,.6f,.8+.1*impl->random(9));
        }
        return 204;
    });
    // Every cheer for the winner is a rocket.
    if (clucked==409) clucked=impl->act(Phase::Winner,[&](Impl::Game& g,double at) {
        for (int i=0; i<taps; ++i) g.cheeredAt[size_t(g.cheer++%cheers)]=at+.05*i;
        if (impl->touched-impl->lastBok>std::chrono::milliseconds(200)) {
            impl->lastBok=impl->touched;
            impl->cue(slotsound::Foomp,impl->touched,.22f,1.2+.1*impl->random(6));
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

int SlotMachine::hop() {
    int done=impl->act(Phase::Tower,[&](Impl::Game& g,double at) {
        if (g.dropped==towerHens || (g.dropped && !Impl::lastHen(g).good) || at<Impl::hangsFrom(g)) return 204;
        auto& hen=g.tower[size_t(g.dropped)];
        double below=g.dropped ? Impl::lastHen(g).x : 0;
        hen.x=Impl::swingAt(g,at);
        hen.at=at;
        hen.good=std::abs(hen.x-below)<=(g.dropped ? towerLean : hayWidth);
        ++g.dropped;
        auto lands=Impl::after(impl->touched,dropSeconds);
        impl->cue(slotsound::Bok,impl->touched,.6f,1.3);
        if (hen.good) {
            impl->cue(slotsound::Boing,lands,.5f,.9+.12*g.dropped);
            impl->cue(slotsound::Cluck,Impl::after(lands,.1),.6f,.9+.1*g.dropped);
        } else {
            impl->hush(slotsound::Tune,lands);
            impl->cue(slotsound::Panic,impl->touched,.7f,1.3);
            impl->cue(slotsound::Splat,Impl::after(lands,.25),.8f);
        }
        return 204;
    });
    if (done!=409) return done;
    return impl->act(Phase::Road,[&](Impl::Game& g,double at) {
        if (g.step>roads || at-g.hoppedAt<.15) return 204;
        ++g.step;
        g.hoppedAt=at;
        g.hitAt=g.step>roads ? never : Impl::carAt(g,g.step-1,at);
        impl->cue(slotsound::Boing,impl->touched,.4f,1+.12*g.step);
        impl->cue(slotsound::Bok,impl->touched,.6f,.9+.08*g.step);
        return 204;
    });
}

int SlotMachine::move(int lane) {
    if (lane<0 || lane>=lanes) return 400;
    int done=impl->act(Phase::Whack,[&](Impl::Game& g,double at) {
        g.lane=lane;
        g.movedAt=at;
        for (auto& p:g.pops) if (p.lane==lane && p.hit<0 && at>=p.at && at<=p.at+p.up+.12) {
            p.hit=at;
            g.hits=std::max(0,g.hits+(p.fox ? 1 : -1));
            impl->cue(slotsound::Bonk,impl->touched,.9f,p.fox ? 1 : 1.4);
            impl->cue(p.fox ? slotsound::Squelch : slotsound::Panic,Impl::after(impl->touched,.08),.6f,1.3);
            return 204;
        }
        impl->cue(slotsound::Clack,impl->touched,.6f,.6);
        return 204;
    });
    if (done==409) done=impl->act(Phase::Race,[&](Impl::Game& g,double at) {
        if (at>=raceBet) return 409;
        g.lane=lane;
        g.movedAt=at;
        impl->cue(slotsound::Cluck,impl->touched,.8f,.8+.2*lane);
        return 204;
    });
    if (done==409) done=impl->act(Phase::Buckets,[&](Impl::Game& g,double at) {
        if (at<bucketsOpen) return 409;
        g.picked=lane;
        g.movedAt=at;
        impl->endMini(impl->touched);
        return 204;
    });
    if (done==409) done=impl->act(Phase::Choir,[&](Impl::Game& g,double at) {
        if (g.overAt<never || at<Impl::answerFrom(g)) return 409;
        g.sang=lane;
        g.sangAt=at;
        impl->cue(slotsound::Sing,impl->touched,1.1f,Impl::pitch(lane));
        if (g.melody[size_t(g.sung)]!=lane) {
            g.wrong=true;
            g.overAt=at+1.1;
            impl->cue(slotsound::Boook,Impl::after(impl->touched,.12),.9f,.7);
            impl->cue(slotsound::Panic,Impl::after(impl->touched,.35),.5f);
        } else if (++g.sung==firstNotes+g.verse) {
            if (++g.verse==verses) {
                g.overAt=at+1.1;
                impl->cue(slotsound::Crowd,Impl::after(impl->touched,.3),.8f);
            } else impl->singVerse(impl->started,at+.45);
        }
        return 204;
    });
    if (done!=409) return done;
    return impl->act(Phase::Catch,[&](Impl::Game& g,double at) {
        if (lane==g.lane) return 204;
        g.laneBefore=g.lane;
        g.lane=lane;
        g.movedAt=at;
        return 204;
    });
}

int SlotMachine::digit(int index) {
    auto v=view();
    if (index<0 || index>=fruits) return 400;
    if (!v) return 409;
    if (v->phase==Phase::Catch || v->phase==Phase::Choir || (v->phase>=Phase::Whack && v->phase<=Phase::Buckets)) return move(index);
    if (v->choosing && index<3) return hold(index,!v->reels[size_t(index)].held);
    // Without a phone: weaker, stronger, flatter and steeper
    if (v->phase==Phase::Aim && index<4)
        return aim(std::clamp(v->power+(index==0 ? -10 : index==1 ? 10 : 0),0,100),
                   std::clamp(v->angle+(index==2 ? -5 : index==3 ? 5 : 0),10,80));
    if (v->phase!=Phase::Idle) return 409;
    // A third fruit replaces the other two, so four buttons can always choose.
    unsigned bit=1u<<index, picks=v->picks^bit;
    return select(count(picks)>2 ? bit : picks,v->stake);
}

int SlotMachine::main(const View& v) {
    switch (v.phase) {
    case Phase::Idle: return v.picks ? spin(v.picks,v.stake) : 409;
    case Phase::Fox: return shoo();
    case Phase::Fry: return take();
    case Phase::Aim: return launch(v.power,v.angle);
    case Phase::Push: case Phase::Overrun: case Phase::Race: case Phase::Winner: return push(1);
    case Phase::Road: case Phase::Tower: return hop();
    default: return 409;
    }
}

int SlotMachine::button(int number) {
    if (number<0 || number>4) return 400;
    auto v=view();
    if (!v) {
        if (number) return 409;
        open();
        return 204;
    }
    if (number) return digit(number-1);
    // The last hits of one game must not start something in the next one.
    double wait=v->phase==Phase::Idle && v->played ? 1.2 : v->phase==Phase::Fry || v->phase==Phase::Aim ? .7 : 0;
    return v->at<wait ? 409 : main(*v);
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
        if (v->phase==Phase::Catch || (v->phase==Phase::Race && v->picking)) {
            move(std::clamp(v->lane+(key==Key::Right ? 1 : -1),0,lanes-1));
            return true;
        }
        if (v->phase!=Phase::Idle) return true;
        int index=int(std::find(std::begin(stakes),std::end(stakes),v->stake)-std::begin(stakes));
        select(v->picks,stakes[std::clamp(index+(key==Key::Right ? 1 : -1),0,int(std::size(stakes))-1)]);
        return true;
    }
    main(*v);
    return true;
}

int SlotMachine::trigger(const std::string& name) {
    auto event=std::find_if(std::begin(events),std::end(events),[&](const Event& e) { return name==e.name; });
    if (event==std::end(events)) return 400;
    if (event->kind!=Kind::Stop) open();
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    if (!p.alive()) return 409;
    auto at=p.touched=p.now();
    if (p.game) p.breakOff();
    if (event->kind==Kind::Stop) return 204;
    Impl::Game g;
    g.trial=true;
    unsigned picks=p.account.picks;
    g.price=g.base=game*p.account.stake*std::max(1,count(picks));
    g.from=p.light;
    g.landing=ring[size_t(wrap(g.from))];
    g.before=g.first=g.second=p.rest;
    g.held=7;
    int value=event->value;
    switch (event->kind) {
    case Kind::Surprise: case Kind::Light: case Kind::Fruit: case Kind::Reels: {
        // These need a turn of the machine. Only what was asked for is not left to chance.
        g.held=0;
        for (auto* stops:{&g.first,&g.second}) for (auto& stop:*stops) stop=p.random(fields);
        if (event->kind==Kind::Reels) for (int i=0; i<3; ++i) {
            int stop=p.random(fields);
            while (strip[size_t(stop)]!=value) stop=(stop+1)%fields;
            g.first[size_t(i)]=stop;
        }
        g.steps=4*fields+p.random(fields);
        if (event->kind==Kind::Fruit) {
            value=Lemon;
            while (picks && !(picks>>(value-Lemon)&1)) ++value;
        }
        if (event->kind==Kind::Light || event->kind==Kind::Fruit) while (ring[size_t(wrap(g.from+g.steps))]!=value) ++g.steps;
        g.landing=ring[size_t(wrap(g.from+g.steps))];
        if (event->kind==Kind::Surprise) g.surprise=Surprise(value);
        if (event->kind==Kind::Fruit) { g.won=true; g.ringWin=game*p.account.stake*fruitTenths/10; }
        else if (g.landing==Cherry) g.ringWin=g.price;
        if (g.ringWin) p.promise(g.ringWin);
        p.turn(g,at);
        break;
    }
    case Kind::Quick:
        g.resolved=g.offered=true;
        g.mini=Mini(value);
        p.begin(g,at);
        p.promise(p.prizeOf(averageTreat));
        p.enter(Phase::Ready,at);
        break;
    case Kind::Party:
        g.resolved=g.offered=true;
        g.party=Party(value);
        p.begin(g,at);
        p.promise(p.prizeOf(averageTenths));
        p.enter(Phase::Show,at);
        break;
    case Kind::Winner:
        g.resolved=g.offered=true;
        g.party=Party::Overrun;
        g.spins=mostSpins;
        for (auto& spin:g.free) for (auto& stop:spin) stop=p.random(fields);
        p.begin(g,at);
        p.enter(Phase::Winner,at);
        break;
    default:                                        // The golden egg. The pot stays where it is
        g.resolved=g.offered=true;
        g.party=Party::Egg;
        g.laid=Laid::Golden;
        g.tenths=goldenTenths;
        p.begin(g,at);
        p.promise(p.prizeOf(g.tenths));
        p.enter(Phase::Hatch,at);
    }
    return 204;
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
    constexpr const char* phases[]={"idle","spin","fox","show","intro","fry","aim","flight","push","hatch","wheel","overrun","winner","catch",
                                    "ready","whack","race","buckets","road","tower","choir","treat","prize"};
    constexpr const char* minis[]={"none","whack","race","buckets","road","tower","choir"};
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
       <<",\"spins\":"<<v.spins<<",\"points\":"<<v.points<<",\"lane\":"<<v.lane<<",\"score\":"<<v.score<<",\"party\":\""<<parties[int(v.party)]
       <<"\",\"mini\":\""<<minis[int(v.mini)]<<"\",\"picking\":"<<v.picking<<",\"hits\":"<<v.hits<<",\"step\":"<<v.step<<",\"stacked\":"<<v.stacked<<",\"treat\":"<<v.treat<<",\"prize\":"<<v.prize<<",\"result\":";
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
        a.behind=!p.opened || p.phase<Phase::Show ? 1 : p.phase==Phase::Winner ? 0 : .35f;
        if (a.epoch!=p.epoch) {
            a.epoch=p.epoch;
            a.heard=p.cut;
            a.mixer.stop();
        }
        if (p.issued-a.heard>p.cues.size()) a.heard=p.issued-unsigned(p.cues.size());
        for (; a.heard!=p.issued; ++a.heard) a.mixer.add(p.cues[a.heard%p.cues.size()]);
    }
    if (!a.sounds || (!a.opened && a.mixer.silent())) return;
    a.mixer.mix(stereo,frames,*a.sounds,p.now(),a.level,a.behind);
}
