#include "slot.hpp"
#include "purses.hpp"
#include "slot_sound.hpp"
#include "store.hpp"
#include "text.hpp"
#include "visits.hpp"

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
constexpr int cornTenths=15, comfortTenths=5;       // Tenths of the bet
constexpr int pairTenths=1;
constexpr int averageTenths=20, averageTreat=3;     // For a game that was interrupted
// The quick games, by hits, place, a wrong or right bucket, and lanes crossed.
constexpr int raceTenths[]={8,3,1,1}, bucketTenths[]={1,5}, roadTenths[]={1,1,2,3,5,8};
constexpr int towerTenths[]={1,1,1,2,3,5,8}, choirTenths[]={1,2,3,6};
constexpr int chopTenths[]={1,1,1,2,3,4,5,8};
constexpr int boiledTenths=12, easterTenths=25, goldenTenths=100;
constexpr double fryRate=.15;                       // 20 times the bet after 20 seconds
constexpr double burnLeast=1.8, burnShape=2.6;      // He never burns below 1.8 times
constexpr double pushStep=.1, pushDecay=.42, popLimit=1.1, popRest=.3;
constexpr int goldenCatch=5, rottenCatch=-3;        // In eggs. Two eggs are a tenth of the bet
// Points in thousandths of the bet: nothing, a pair, three of a kind, the crowd, and all taps.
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
    {"whack",Kind::Quick,1},{"race",Kind::Quick,2},{"buckets",Kind::Quick,3},{"road",Kind::Quick,4},{"tower",Kind::Quick,5},{"choir",Kind::Quick,6},{"slaughter",Kind::Quick,7},
    {"fry",Kind::Party,1},{"throw",Kind::Party,2},{"egg",Kind::Party,3},{"overrun",Kind::Party,4},{"basket",Kind::Party,5},
    {"winner",Kind::Winner},{"golden",Kind::Golden},
    {"blackout",Kind::Surprise,1},{"ufo",Kind::Surprise,2},{"giant",Kind::Surprise,3},{"parade",Kind::Surprise,4},
    {"parachute",Kind::Surprise,5},{"disco",Kind::Surprise,6},{"splats",Kind::Surprise,7},{"quake",Kind::Surprise,8},
    {"fruit",Kind::Fruit},{"cherry",Kind::Light,SlotMachine::Cherry},{"fox",Kind::Light,SlotMachine::Fox},
    {"rotten",Kind::Light,SlotMachine::Rotten},{"joker",Kind::Light,SlotMachine::Carmelo},
    {"corn",Kind::Reels,SlotMachine::Corn},{"feathers",Kind::Reels,SlotMachine::Feather}};

constexpr const char* phaseNames[]={"idle","spin","fox","show","intro","fry","aim","flight","push","hatch","wheel","overrun","winner","emperor","catch",
                                    "ready","whack","race","buckets","road","tower","choir","slaughter","treat","prize","roll"};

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
        int song=-1, anthem=-1;                     // The last ones
    };
    // What one player has on the roulette table
    struct Stake { int id=0; roulette::Bets bets{}; int price=0, win=0; std::string wager{}; };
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
        std::array<Runner,runners> herd{};
        double choppedAt=-10;
        std::vector<Stake> stakes;                  // Only at the roulette table
        int pocket=-1;
        bool trial=false;                           // An admin started it
        std::string wager;                          // Its number at the game master, at the slot machine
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
    Purses purses;
    Machine machine=Machine::Slot;
    // Everybody at the roulette table. Without personal accounts, there is only one with the id 0.
    struct Seat {
        int id=0, color=0;
        bool ready=false;
        roulette::Bets bets{}, last{};              // On the table, and those of the last game
        Clock::time_point touched{};
    };
    std::vector<Seat> table;
    std::optional<Clock::time_point> closing;       // When the ball rolls at the latest
    bool rolling=false;                             // The game is on its way to the disk
    std::vector<int> past;
    struct Offer { std::string code; int purse; Clock::time_point until; };
    std::vector<Offer> offers;                      // To link two browsers
    // The controller mode. The normal money stays here until it is over.
    struct Aside { Account account; Purses purses; std::vector<int> past; bool changed=false; } aside;
    bool controlled=false, leaving=false;
    std::vector<Visit> visits;                      // Each has a purse, and at the table a seat
    std::vector<Wager> wagers;                      // Everything that is not settled
    Unit unit;                                      // Of the latest visit
    int lastPurse=0;
    // The bets of one round are booked together: asked, answered (`due`), saved (`launching`), started.
    std::optional<Clock::time_point> asked;
    bool due=false, launching=false;
    std::optional<Clock::time_point> heard;         // The last question of the game master
    bool writable=true, recovered=false;            // The disk took the last change
    long long change=std::stoll(visits::secret(7),nullptr,16);  // Another one after every restart
    std::string told;
    unsigned pulses=0;
    std::condition_variable news;
    int misses=0;
    Clock::time_point locked{};                     // After too many wrong codes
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
    // The same for the normal money while it waits for the end of the controller mode.
    void note() {
        (controlled ? aside.changed : changed)=!file.empty();
        wake.notify_all();
    }
    void earn(int amount) {
        if (controlled) {
            // The game master pays, and always the whole amount.
            account.won+=amount;
            account.pending=std::max(0,account.pending-amount);
            game->paid+=amount;
            mark();
            return;
        }
        amount=std::min(amount,limit-account.balance);
        account.balance+=amount;
        if (!game->trial) {
            account.won+=amount;
            if (auto* mine=purses.find(purses.player)) mine->won+=amount;
        }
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
        case Phase::Emperor: return triumph::revealSeconds+game->songSeconds+.4;
        case Phase::Catch: return catchSeconds;
        case Phase::Ready: return readySeconds;
        case Phase::Whack: return whackSeconds;
        case Phase::Race: return raceSeconds;
        case Phase::Buckets: return bucketsSeconds;
        case Phase::Road: return std::min(roadSeconds,game->step>roads ? game->hoppedAt+.7 : game->hitAt);
        case Phase::Tower: return !game->dropped || (lastHen(*game).good && game->dropped<towerHens) ? towerSeconds : lastHen(*game).at+dropSeconds+1;
        case Phase::Choir: return game->overAt<never ? game->overAt : answerFrom(*game)+answerSeconds(firstNotes+game->verse);
        case Phase::Slaughter: {
            // Until everybody has either lost her head or found the exit
            double last=0;
            for (const auto& hen:game->herd) last=std::max(last,hen.hit>=0 ? hen.hit+1 : outAt(hen));
            return last;
        }
        case Phase::Roll: return rollSeconds;
        case Phase::Treat: return treatSeconds;
        case Phase::Prize:
            if (game->party==Party::Egg && game->laid==Laid::Golden) return goldenSeconds;
            return game->tenths>=goldenTenths ? bigSeconds : prizeSeconds;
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
        case Phase::Emperor: ascend(at); break;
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
        case Phase::Slaughter:
            for (int i=0; i<runners; ++i) {
                auto& hen=g.herd[size_t(i)];
                hen.at=.5+runEvery*i;
                hen.gait=Gait(random(5));
                hen.hit=-1;
                cue(hen.gait==Gait::Sprints ? slotsound::Panic : hen.gait==Gait::Sneaks ? slotsound::Bok : Cluck,after(at,hen.at),.5f,1+.07*(i*3%5));
            }
            g.choppedAt=-10;
            loop(Scramble,at,.7f,Tune,.012,0,1.08);
            cue(Cackle,after(at,.1),.6f,.75);
            break;
        case Phase::Idle:
            if (!g.trial) losses=g.paid ? 0 : losses+1;
            conclude(g.wager,g.paid);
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
            cue(sounds->sound(g.song),at,1,1,Song);
        } else for (int i=0; i<4; ++i) {
            cue(i%2 ? Choir : Fanfare,after(at,.2+5*i),.9f);
            cue(Crowd,after(at,1+5*i),.7f);
        }
        cue(Crowd,at,.35f);
        cue(Crowd,after(at,g.songSeconds-1.5),.6f);
    }

    // The golden egg: a short look at it, and then a song that ends beyond the universe.
    void ascend(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        golden=true;
        hush(Tune,at);
        hush(Scene,at);
        g.cheeredAt.fill(-10);
        g.songSeconds=triumph::silentSeconds;
        cue(Choir,at,.9f,1,Tune);
        cue(Crow,after(at,1.2),.7f);
        auto start=after(at,triumph::revealSeconds);
        hush(Tune,start);
        if (int all=sounds ? sounds->songs(Set::Emperor) : 0) {
            int last=account.anthem;
            g.song=all>1 && last>=0 && last<all ? (last+1+random(all-1))%all : random(all);
            g.songSeconds=sounds->songSeconds(g.song,Set::Emperor);
            account.anthem=g.song;
            mark();
            cue(sounds->sound(g.song,Set::Emperor),start,1,1,Song);
        } else for (int i=0; i<4; ++i) cue(i%2 ? Fanfare : Choir,after(start,.2+5*i),.9f);
        cue(Crowd,after(start,g.songSeconds-2),.6f);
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
            hush(Song,at);
            cue(slotsound::Win,at);
            cue(Crowd,after(at,.2),.9f);
            cue(Crow,after(at,2.2),.8f);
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

    // The slaughterhouse: when she reaches the exit.
    static double outAt(const Runner& hen) {
        static const auto needs=[] {
            std::array<double,5> all{};
            for (int i=0; i<5; ++i) while (runnerAt(Gait(i),all[size_t(i)])<runTo) all[size_t(i)]+=.02;
            return all;
        }();
        return hen.at+needs[size_t(hen.gait)];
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
        case Mini::Slaughter: good=g.hits>=4; g.treatTenths=chopTenths[std::min(g.hits,runners)]; break;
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
        if (phase==Phase::Idle) {
            if (asked) { review(t); return false; }
            if (!closing || rolling || (t<*closing && !agreed())) return false;
            // The time for the last bets is over. The render loop can't wait for the disk, but
            // it is done long before the ball tells anything.
            auto at=std::min(t,*closing);
            closing.reset();
            if (controlled) { askTable(); return true; }
            if (auto g=draw(); g.price) roll(g,at);
            return true;
        }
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
        case Phase::Hatch:
            if (g.laid==Laid::Golden) enter(Phase::Emperor,end);
            else award(end);
            break;
        case Phase::Winner: case Phase::Emperor: award(end); break;
        case Phase::Catch:
            g.tenths=eggTenths(g.score);
            award(end);
            break;
        case Phase::Ready:
            enter(Phase(int(Phase::Whack)+int(g.mini)-1),end);
            break;
        case Phase::Whack: case Phase::Race: case Phase::Buckets: case Phase::Road: case Phase::Tower: case Phase::Choir:
        case Phase::Slaughter: endMini(end); break;
        case Phase::Roll: settleTable(end); break;
        case Phase::Treat: goOn(end); break;
        case Phase::Prize: finish(end); break;
        case Phase::Idle: break;
        }
        return true;
    }
    // The ball lies still.
    void settleTable(Clock::time_point at) {
        using namespace slotsound;
        auto& g=*game;
        past.insert(past.begin(),g.pocket);
        if (past.size()>size_t(pastLimit)) past.pop_back();
        payTable();
        for (auto& s:table) if (staked(s.id)) s.touched=at;
        int win=g.paid;
        enter(Phase::Idle,at);
        hush(Tune,at);
        if (win>=10*g.price) { cue(Fanfare,at,.9f); cue(Crowd,after(at,.2),.9f); cue(Crow,after(at,1.2),.7f); }
        else if (win) { cue(slotsound::Win,at); cue(Cackle,after(at,.5),.7f); }
        else { cue(Trombone,after(at,.1),.45f); cue(Cluck,after(at,.4),.5f); }
    }
    const Stake* staked(int id) const {
        if (game) for (const auto& s:game->stakes) if (s.id==id) return &s;
        return nullptr;
    }
    // Everybody gets what the ball has brought them, also when it can't finish.
    void payTable() {
        if (controlled) {
            if (game) for (const auto& s:game->stakes) if (conclude(s.wager,s.win)) {
                game->paid+=s.win;
                account.won+=s.win;
            }
            return;
        }
        if (account.pending) earn(account.pending);
        for (auto& w:purses.all) if (int win=std::exchange(w.pending,0)) {
            w.balance=std::min(limit,w.balance+win);
            w.won+=win;
            account.won+=win;
            if (game) game->paid+=win;
        }
        mark();
    }
    // Takes the bets. The prizes are known from here on, so they are saved with them.
    static void charge(Account& a,Purses& w,const Game& g) {
        ++a.games;
        a.played+=g.price;
        for (const auto& s:g.stakes) {
            if (!s.id) { a.balance-=s.price; a.pending=s.win; }
            else if (auto* purse=w.find(s.id)) {
                purse->balance-=s.price;
                purse->pending+=s.win;
                ++purse->games;
                purse->played+=s.price;
            }
        }
    }
    static std::string json(const Unit& u) {
        return "{\"price\":"+std::to_string(u.price)+",\"symbol\":"+jsonString(u.symbol)+",\"position\":\""+(u.before ? "before" : "after")+"\"}";
    }
    // This player is ready. 0 if the ball can roll now, otherwise the answer for the phone.
    int agree(const std::string& who) {
        if (int ready=atTable(); ready!=204) return ready;
        const auto* mine=purses.find(who);
        auto* s=purses.personal ? mine ? seat(mine->id) : nullptr : seat(0);
        bool croupier=purses.personal && who.empty();
        int chips=croupier ? total() : s ? roulette::total(s->bets) : 0;
        if (!chips) return 400;
        if (!croupier && chips>wealth(s->id)) return 402;
        if (controlled && !croupier) {
            tap(who);
            if (!connected()) return 504;
            if (!clear(who)) return 425;
        }
        touched=now();
        if (s) { s->ready=true; s->touched=touched; }
        if (!purses.personal || agreed()) return 0;
        if (!closing) {
            closing=after(touched,lastBetsSeconds);
            cue(slotsound::Ding,touched,.8f);
            cue(slotsound::Cackle,after(touched,.3),.4f);
        }
        return 204;
    }
    // All chips on the table, and where the ball will stop.
    Game draw() {
        Game g;
        g.pocket=random(roulette::pockets);
        for (const auto& s:table) if (int price=roulette::total(s.bets); price && price<=wealth(s.id)) {
            g.stakes.push_back({s.id,s.bets,price,roulette::payout(s.bets,g.pocket)});
            g.price+=price;
        }
        return g;
    }
    void roll(const Game& g,Clock::time_point at) {
        using namespace slotsound;
        if (!controlled) charge(account,purses,g);
        closing.reset();
        begin(g,at);
        for (auto& s:table) {
            if (staked(s.id)) s.last=s.bets;
            s.bets.fill(0);
            s.ready=false;
        }
        enter(Phase::Roll,at);
        auto then=[&](double part) { return after(at,part*ballStops); };
        cue(Whoosh,at,.7f,.8);
        loop(Whirr,at,.4f,Tune,-.09,-.12,1.5);
        hush(Tune,then(.8));
        cue(Cackle,then(.3),.5f,1.1);
        // The ball hits the frets, faster and softer.
        for (auto [part,gain]:{std::pair{.74,.7f},{.78,.8f},{.8,1.f},{.835,.5f},{.875,.45f},{.91,.7f},{.945,.35f},{.98,.5f}})
            cue(TickB,then(part),1.8f*gain,1.3);
        mark();
    }

    // The table with personal accounts
    int wealth(int id) const {
        const auto* w=purses.find(id);
        return !id ? account.balance : w ? w->balance+(id==purses.player ? account.balance : 0) : 0;
    }
    Seat* seat(int id) {
        for (auto& s:table) if (s.id==id) return &s;
        return nullptr;
    }
    bool present(const Seat& s,double during=seatSeconds) const { return seconds(now()-s.touched)<during; }
    int total() const {
        int sum=0;
        for (const auto& s:table) sum+=roulette::total(s.bets);
        return sum;
    }
    // Whether this player may close the machine or change to the other one
    bool free(const Purse* mine) const {
        int id=mine ? mine->id : -1;
        if (!controlled && machine==Machine::Roulette) return !crowded(id);
        if (controlled) return visits.empty();
        return !purses.player || purses.player==id || (phase==Phase::Idle && seatLeft()<=0);
    }
    // Everybody who plays has agreed, and nobody else is still there.
    bool agreed() const {
        bool any=false;
        for (const auto& s:table) {
            bool chips=roulette::total(s.bets);
            if (!s.ready && (chips || present(s))) return false;
            any=any || (s.ready && chips);
        }
        return any;
    }
    // Somebody else is there and doesn't want to be interrupted.
    bool crowded(int id) const {
        if (phase==Phase::Roll) for (const auto& s:game->stakes) if (s.id!=id) return true;
        return std::any_of(table.begin(),table.end(),[&](const Seat& s) { return s.id!=id && present(s); });
    }
    // Whom a payment without a name is for: the only player who is there, or 0.
    int only() const {
        if (!opened || machine==Machine::Slot) return purses.player;
        int id=0;
        for (const auto& s:table) if (present(s,2*seatSeconds) || roulette::total(s.bets) || (phase==Phase::Roll && staked(s.id))) {
            if (id) return 0;
            id=s.id;
        }
        return id;
    }
    // Finds a place at the table, or null when it is full.
    Seat* welcome(int id) {
        if (auto* known=seat(id)) return known;
        auto gone=[&](const Seat& s) { return !roulette::total(s.bets) && !staked(s.id) && !present(s); };
        if (table.size()>=size_t(guestLimit)) {
            auto old=std::find_if(table.begin(),table.end(),gone);
            if (old==table.end()) return nullptr;
            table.erase(old);
        }
        Seat s;
        s.id=id;
        while (std::any_of(table.begin(),table.end(),[&](const Seat& other) { return other.color==s.color; })) ++s.color;
        s.touched=now();
        table.push_back(s);
        return &table.back();
    }
    // The chips go back. Everybody can still repeat their last bets.
    void clearTable() {
        for (auto& s:table) {
            s.bets.fill(0);
            s.ready=false;
            s.touched=Clock::time_point{}-std::chrono::hours(1);
        }
        closing.reset();
    }
    void sweep(int id) {
        if (auto* s=seat(id)) { s->bets.fill(0); s->ready=false; }
        if (!total()) closing.reset();
    }
    void leaveTable(int id) {
        table.erase(std::remove_if(table.begin(),table.end(),[&](const Seat& s) { return s.id==id; }),table.end());
        if (!total()) closing.reset();
    }
    // For everything a player does with their chips.
    template<class Action> int chips(const std::string& who,Action action) {
        std::lock_guard<std::mutex> guard(lock);
        if (int ready=atTable(); ready!=204) return ready;
        if (purses.personal && who.empty()) return 409; // Whose chips would that be?
        if (controlled && !tap(who)) return 423;
        auto* s=welcome(purses.personal ? purses.enroll(who).id : 0);
        if (!s) return 422;
        int result=action(*s);
        if (result!=204) return result;
        s->touched=touched=now();
        s->ready=false;
        if (!total()) closing.reset();
        return 204;
    }

    // Two accounts become one. Needs `saving` as well.
    int fuse(int from,int into) {
        const auto *a=purses.find(from), *b=purses.find(into);
        if (!a || !b) return 404;
        if (a==b) return 204;
        bool seated=purses.player==from || purses.player==into;
        if (a->balance+a->pending+b->balance+b->pending+(seated ? account.balance+account.pending : 0)>limit) return 409;
        purses.fuse(from,into);
        if (seated) account.balance+=std::exchange(purses.find(into)->balance,0);
        // At the table, the chips of the old account go back.
        if (seat(into)) leaveTable(from);
        else if (auto* s=seat(from)) s->id=into;
        if (game) for (auto& s:game->stakes) if (s.id==from) s.id=into;
        offers.erase(std::remove_if(offers.begin(),offers.end(),[&](const Offer& o) { return o.purse==from; }),offers.end());
        mark();
        return 204;
    }
    const Offer* offered(const std::string& code,int& result) {
        auto t=now();
        if (t<locked) { result=429; return nullptr; }
        for (const auto& o:offers) if (o.code==code && t<o.until && purses.find(o.purse)) { misses=0; return &o; }
        if (++misses>=10) { misses=0; locked=after(t,30); }
        result=404;
        return nullptr;
    }

    // The ball's angle on the wheel, against its direction, and how far out it runs.
    static double ballAngle(int pocket,double t) {
        double left=1-std::clamp(t/ballStops,0.,1.);
        return 2*pi*roulette::place(pocket)/roulette::pockets-58*std::pow(left,2.2);
    }
    static double ballOut(double t) {
        double u=t/ballStops;
        if (u<.68) return 1;
        if (u<.8) { double v=(u-.68)/.12; return 1-v*v; }
        // Two hops over the frets
        if (u<.91) { double v=(u-.8)/.11; return .34*4*v*(1-v); }
        if (u<.98) { double v=(u-.91)/.07; return .13*4*v*(1-v); }
        return 0;
    }

    // End whatever is running, pay what it owes and silence it.
    void breakOff() {
        if (controlled) {
            if (game && conclude(game->wager,game->paid+account.pending)) account.won+=account.pending;
            account.pending=0;
        } else if (account.pending) {
            account.balance=std::min(limit,account.balance+account.pending);
            if (!game || !game->trial) {
                account.won+=account.pending;
                if (auto* mine=purses.find(purses.player)) mine->won+=account.pending;
            }
            account.pending=0;
        }
        payTable();
        phase=Phase::Idle;
        game.reset();
        cut=issued;
        ++epoch;
    }
    void shut() {
        breakOff();
        vacate();
        clearTable();
        opened=false;
        if (!controlled) return;
        for (const auto& w:wagers) if (undecided(w)) cancel(w.id);
        if (!launching) { asked.reset(); due=false; }
        visits.clear();
        table.clear();
        purses.all.clear();
        tell();
    }
    // The sounds are made when they are needed for the first time. This needs `saving`, not `lock`.
    void prepare() {
        if (sounds) return;
        auto made=std::make_unique<const slotsound::Library>(options.clucks,options.songs,options.anthems);
        std::lock_guard<std::mutex> guard(lock);
        sounds=std::move(made);
    }
    bool prepared() {
        std::lock_guard<std::mutex> guard(lock);
        return controlled && sounds;
    }
    void start() {
        opened=true;
        openedAt=touched=now();
        losses=naked=tanned=0;
        cue(slotsound::Cluck,touched,.6f);
    }
    void change_to(Machine next) {
        machine=next;
        game.reset();
        clearTable();
        cut=issued;
        ++epoch;
        cue(slotsound::Cluck,now(),.6f,next==Machine::Roulette ? .85 : 1);
    }

    // The controller mode. Visits and wagers are only touched with `lock`, like everything else.

    void tell() { ++pulses; news.notify_all(); }
    Visit* visit(const std::string& id) {
        for (auto& v:visits) if (v.id==id) return &v;
        return nullptr;
    }
    const Visit* visitOf(int purse) const {
        for (const auto& v:visits) if (v.purse==purse) return &v;
        return nullptr;
    }
    Wager* wager(const std::string& id) {
        for (auto& w:wagers) if (w.id==id) return &w;
        return nullptr;
    }
    // A player is here and has touched something.
    bool tap(const std::string& id) {
        auto* v=visit(id);
        if (v) v->touched=now();
        return v;
    }
    // Keyboard and button URLs act for whoever sits at the slot machine.
    void keyed() {
        std::lock_guard<std::mutex> guard(lock);
        if (controlled && machine==Machine::Slot) if (const auto* v=visitOf(purses.player)) tap(v->id);
    }
    bool connected() const { return heard && seconds(now()-*heard)<silenceSeconds; }
    // Everything of this visit is settled.
    bool clear(const std::string& id) const { return std::none_of(wagers.begin(),wagers.end(),[&](const Wager& w) { return w.visit==id; }); }
    bool playing(const std::string& id) const {
        return std::any_of(wagers.begin(),wagers.end(),[&](const Wager& w) { return w.visit==id && w.state<Wager::State::Finished; });
    }
    // Its game can still be called off, because nothing about it is on the way to the disk.
    bool undecided(const Wager& w) const { return w.state==Wager::State::Asked || (w.state==Wager::State::Accepted && !launching); }
    void credit(const std::string& id,int balance) {
        if (const auto* v=visit(id)) purses.find(v->purse)->balance=balance;
    }
    // The bet did not count. Chips go back, and the phone says why.
    void giveBack(const std::string& id,const std::string& why) {
        auto* v=visit(id);
        if (!v) return;
        v->notice=why;
        ++v->notices;
        auto* s=seat(v->purse);
        if (!s) return;
        if (roulette::total(s->bets)) s->last=s->bets;
        s->bets.fill(0);
        s->ready=false;
    }
    // A game that never starts. The game master may have booked its bet, so it stays listed.
    void cancel(const std::string& id,const std::string& why={}) {
        auto* w=wager(id);
        w->state=Wager::State::Void;
        if (!why.empty()) giveBack(w->visit,why);
        tell();
    }
    // A game is over. False if that was known already.
    bool conclude(const std::string& id,int win) {
        auto* w=id.empty() ? nullptr : wager(id);
        if (!w || w->state!=Wager::State::Running) return false;
        w->state=Wager::State::Finished;
        w->win=win;
        mark();
        return true;
    }
    void ask(const Visit& v,int bet,std::string on) {
        Wager w;
        w.id=visits::secret(32);
        w.visit=v.id;
        w.name=purses.find(v.purse)->name;
        w.roulette=machine==Machine::Roulette;
        w.bet=bet;
        w.on=std::move(on);
        wagers.push_back(std::move(w));
        asked=now();
        tell();
    }
    int askSpin(unsigned picks,int stake,const std::string& who) {
        int result=check(picks,stake);
        if (result!=204) return result;
        const auto* mine=visitOf(purses.player);
        if (!mine) return 409;
        // The seat may have changed hands since the tap.
        if (!who.empty() && who!=mine->id) return 423;
        if (!picks) return 400;
        if (mine->ending || leaving) return 409;
        if (!connected()) return 504;
        if (!clear(mine->id)) return 425;
        int price=SlotMachine::game*stake*count(picks);
        if (wealth(mine->purse)<price) return 402;
        account.picks=picks;
        account.stake=stake;
        touched=now();
        std::string on;
        for (int i=0; i<fruits; ++i) if (picks>>i&1) on+=(on.empty() ? "" : ", ")+std::string(SlotMachine::name(Lemon+i));
        ask(*mine,price,on);
        return 204;
    }
    // Everybody with chips on the table. The bets of a round are booked together.
    void askTable() {
        closing.reset();
        for (auto& s:table) {
            int price=roulette::total(s.bets);
            const auto* v=visitOf(s.id);
            if (price && v) {
                const char* why=leaving || !connected() ? "connection" : !clear(v->id) ? "unsettled" : price>wealth(s.id) ? "balance" : nullptr;
                if (why) giveBack(v->id,why);
                else {
                    std::string on;
                    for (int i=0; i<roulette::spots; ++i) if (s.bets[size_t(i)]) on+=(on.empty() ? "" : ", ")+roulette::name(i);
                    ask(*v,price,on);
                }
            }
        }
        touched=now();
        tell();
    }
    // Goes on as soon as everybody has an answer, and after three seconds without the others.
    void review(Clock::time_point t) {
        if (!asked || due || launching) return;
        bool late=seconds(t-*asked)>=bookingSeconds, accepted=false;
        for (const auto& w:wagers) {
            if (w.state==Wager::State::Asked) {
                if (!late) return;
                cancel(w.id,"connection");
            } else accepted=accepted || w.state==Wager::State::Accepted;
        }
        if (accepted) {
            // Not here: this may be the render loop, and the disk comes first.
            due=true;
            wake.notify_all();
        } else {
            asked.reset();
            tell();
        }
    }
    // What the disk has to know. An interrupted game pays what it owes by now.
    std::vector<Wager> ledger() const {
        auto all=wagers;
        if (game) for (auto& w:all) if (w.state==Wager::State::Running && w.id==game->wager) w.win=game->paid+account.pending;
        return all;
    }
    // These ends are on the disk, so the game master may hear of them.
    void written(const std::vector<Wager>& all,bool saved) {
        writable=saved;
        if (saved) for (const auto& done:all) if (done.state==Wager::State::Finished)
            if (auto* w=wager(done.id)) w->written=true;
        tell();
    }
    // Starts a round once every bet has its answer: first the disk, then the light or the ball.
    // It waits for the disk, so never call it from the render loop. False if the disk failed.
    bool launch() {
        std::lock_guard<std::mutex> order(saving);
        Account next;
        std::vector<Wager> all;
        Unit coins;
        Game g;
        auto accepted=[](const Wager& w) { return w.state==Wager::State::Accepted; };
        {
            std::lock_guard<std::mutex> guard(lock);
            if (!due) return true;
            due=false;
            if (std::none_of(wagers.begin(),wagers.end(),accepted)) { asked.reset(); tell(); return true; }
            launching=true;
            next=account;
            all=ledger();
            coins=unit;
            if (machine==Machine::Roulette) {
                g.pocket=random(roulette::pockets);
                for (auto& w:all) if (accepted(w)) if (const auto* s=seat(visit(w.visit)->purse)) {
                    g.stakes.push_back({s->id,s->bets,w.bet,roulette::payout(s->bets,g.pocket),w.id});
                    g.price+=w.bet;
                    w.win=g.stakes.back().win;
                    w.result=roulette::name(g.pocket);
                }
                ++next.games;
                next.played+=g.price;
            } else {
                g=deal(next,next.picks,next.stake);
                next.balance=0;
                auto w=std::find_if(all.begin(),all.end(),accepted);
                g.wager=w->id;
                w->win=next.pending;
                w->result=SlotMachine::name(g.landing);
            }
            for (auto& w:all) if (accepted(w)) w.state=Wager::State::Running;
        }
        bool saved=keep(next,all,coins);
        std::lock_guard<std::mutex> guard(lock);
        launching=false;
        asked.reset();
        if (!saved) {
            // Nobody has seen anything yet, and the bets go back.
            for (const auto& w:all) if (auto* mine=wager(w.id); mine && accepted(*mine)) cancel(w.id,"disk");
            writable=false;
            mark();
            tell();
            return false;
        }
        // The disk is back, so there is no reason to wait with the rest.
        recovered=true;
        wake.notify_all();
        account=next;
        for (const auto& w:all) if (auto* mine=wager(w.id); mine && accepted(*mine)) *mine=w;
        written(all,true);
        if (g.pocket<0) turn(g,now());
        else roll(g,now());
        // Closed or left in the meantime. The game has started, so it ends like every interrupted one.
        if (!opened || (g.pocket<0 && !purses.player)) breakOff();
        tell();
        return true;
    }
    // The end of a visit. Bets without an answer are void, and a game at the slot machine is
    // interrupted. The ball keeps rolling, and pays when it lies still.
    void dismiss(const std::string& id) {
        const auto* v=visit(id);
        if (!v) return;
        int purse=v->purse;
        for (const auto& w:wagers) if (w.visit==id && undecided(w)) cancel(w.id);
        if (purses.player==purse) {
            if (phase!=Phase::Idle) breakOff();
            purses.player=0;
            game.reset();
        }
        leaveTable(purse);
        purses.remove(purse);
        visits.erase(std::remove_if(visits.begin(),visits.end(),[&](const Visit& x) { return x.id==id; }),visits.end());
        review(now());
        tell();
    }
    // Ends the visits that are over: after their last game, or five minutes after the last tap.
    void tidy(Clock::time_point t) {
        std::vector<std::string> over;
        for (const auto& v:visits) if (!playing(v.id) && (v.ending || t-v.touched>=idleLimit)) over.push_back(v.id);
        for (const auto& id:over) dismiss(id);
    }
    // Somebody else may have this place now: no chips, no game and no tap for 30 seconds.
    bool gone(const Seat& s) const {
        return !asked && !roulette::total(s.bets) && !(phase==Phase::Roll && staked(s.id)) && !present(s);
    }
    int spare() const { return guestLimit-int(std::count_if(table.begin(),table.end(),[&](const Seat& s) { return !gone(s); })); }
    // The answer for a new player: 200, or why there is no place.
    int room(bool roulette) const {
        if (!opened) return launching ? 409 : 200;
        if (machine==Machine::Slot) {
            bool taken=phase!=Phase::Idle || asked || (purses.player && seatLeft()>0);
            return !taken ? 200 : roulette ? 409 : 423;
        }
        if (roulette) return spare()>0 ? 200 : 422;
        return phase==Phase::Idle && !asked && spare()==guestLimit ? 200 : 409;
    }
    // Without the mode: somebody would be interrupted.
    bool busy() const {
        if (!opened) return false;
        if (phase!=Phase::Idle || rolling || closing || total()) return true;
        if (!purses.personal) return game && seconds(now()-std::max(touched,started))<seatSeconds;
        return machine==Machine::Slot ? seatLeft()>0 : std::any_of(table.begin(),table.end(),[&](const Seat& s) { return present(s); });
    }

    // The seat. A player's whole money is in the machine as long as they sit there, so
    // every game is saved together with it.
    void vacate() {
        auto* mine=purses.personal ? purses.find(purses.player) : nullptr;
        purses.player=0;
        if (!mine || controlled) return;
        mine->balance=std::min(limit,mine->balance+std::exchange(account.balance,0));
        mark();
    }
    double seatLeft() const {
        if (!purses.player || phase!=Phase::Idle) return 0;
        auto since=game ? std::max(touched,started) : touched;
        return std::max(0.,seatSeconds-seconds(now()-since));
    }
    int sit(const std::string& who) {
        if (!purses.personal) return 204;
        if (who.empty()) return 400;
        int id=purses.enroll(who).id;
        if (purses.player==id) return 204;
        if (phase!=Phase::Idle || seatLeft()>0) return 423;
        vacate();
        purses.player=id;
        account.balance=std::exchange(purses.find(id)->balance,0);
        game.reset();                               // The last result was somebody else's
        losses=0;
        touched=now();
        mark();
        return 204;
    }
    int atTable() { return alive() && phase==Phase::Idle && machine==Machine::Roulette && !rolling && !asked ? 204 : 409; }
    void begin(const Game& g,Clock::time_point at) {
        game=g;
        if (g.pocket<0) light=wrap(g.from+g.steps);
        phase=Phase::Spin;
        started=touched=at;
        ++serial;
    }
    // Draws a game at the slot machine and takes its bet.
    Game deal(Account& next,unsigned picks,int stake) {
        Game g;
        g.price=SlotMachine::game*stake*count(picks);
        g.from=light;
        g.steps=4*fields+random(fields);
        g.landing=ring[size_t(wrap(g.from+g.steps))];
        g.before=rest;
        for (auto& stop:g.first) stop=random(fields);
        for (auto& stop:g.second) stop=random(fields);
        g.wild=next.wild;
        // Five fields are marked. The light stops on one of them in 6 of 25 games.
        bool bonus=random(25)>=25-quickOf25;
        unsigned seed=unsigned(random(1000000)), free=marked-bonus;
        if (bonus) g.marks=1u<<wrap(g.from+g.steps);
        for (unsigned left=fields-1, i=0; i<fields; ++i) if (int(i)!=wrap(g.from+g.steps)) {
            seed=seed*1103515245u+12345u;
            if ((seed>>16)%left--<free) { g.marks|=1u<<i; --free; }
        }
        if (int kind=random(16); kind>=8) g.surprise=Surprise(kind-7);
        if (bonus) {
            // The same one at most twice in a row
            int another=lastMini && lastMini==beforeLast ? (lastMini+random(minis-1))%minis+1 : random(minis)+1;
            beforeLast=std::exchange(lastMini,another);
            g.mini=Mini(another);
        }
        if (g.landing>=Lemon && g.landing<=Bell && picks>>(g.landing-Lemon)&1) {
            g.won=true;
            g.ringWin=SlotMachine::game*stake*fruitTenths/10;
        } else if (g.landing==Cherry) g.ringWin=g.price;

        next.balance-=g.price;
        next.pending=g.ringWin;
        next.pot=std::min(limit,next.pot+g.price*potPercent/100);
        next.wild=false;
        next.picks=picks;
        next.stake=stake;
        ++next.games;
        next.played+=g.price;
        return g;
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
        if (controlled) tidy(t);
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
        if (!alive() || phase!=Phase::Idle || machine!=Machine::Slot || asked) return 409;
        return picks>=1u<<fruits || count(picks)>2 || !validStake(stake) ? 400 : 204;
    }

    View look() {
        const auto& a=account;
        auto t=now();
        View v;
        v.machine=machine;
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
        v.controlled=controlled;
        v.asking=asked.has_value();
        v.unit=unit;
        // Nobody learns from the display whether somebody has enough.
        v.ready=phase==Phase::Idle && a.picks && (controlled ? purses.player && !asked : a.balance>=v.cost);
        v.naked=naked>0;
        v.tanned=tanned>0;
        v.losses=losses;
        v.wild=phase==Phase::Idle && a.wild;
        for (size_t i=0; i<3; ++i) {
            v.reels[i].position=rest[i];
            v.reels[i].symbol=symbolAt(rest[i]);
            v.reels[i].still=v.time;
        }
        v.personal=purses.personal;
        if (const auto* mine=purses.find(purses.player)) v.player=mine->name;
        v.solo=solo();
        if (machine==Machine::Roulette) lookAtTable(v);
        else if (game) lookAtGame(v,*game);
        if (v.wild) v.reels[1].symbol=Carmelo;
        v.message=describe(v);
        return v;
    }
    // The hens sing alone, and nothing disturbs an overrun or an emperor.
    bool solo() const {
        if (!opened || !game || phase==Phase::Idle) return false;
        if (game->mini==Mini::Choir && (phase==Phase::Ready || phase==Phase::Choir || phase==Phase::Treat)) return true;
        if (game->party==Party::Egg && game->laid==Laid::Golden && (phase==Phase::Emperor || phase==Phase::Prize)) return true;
        return game->party==Party::Overrun && (phase==Phase::Show || phase==Phase::Intro || phase==Phase::Wheel ||
            phase==Phase::Overrun || phase==Phase::Winner || phase==Phase::Prize);
    }
    // The table as one of the players sees it
    void focus(View& v,int id) const {
        Guest mine;
        for (const auto& guest:v.guests) if (guest.id==id) mine=guest;
        v.bets=mine.bets;
        v.total=v.cost=mine.total;
        v.lastTotal=mine.lastTotal;
        v.payout=mine.payout;
        v.credit=wealth(id);
        v.ready=mine.ready;
        const auto* purse=purses.find(id);
        v.player=purse ? purse->name : "";
        if (const auto* mine=visitOf(id)) v.unit=mine->unit;
        v.message=describe(v,mine.staked);
    }
    void lookAtTable(View& v) const {
        bool rolls=phase==Phase::Roll;
        auto put=[](roulette::Bets& all,const roulette::Bets& more) { for (size_t i=0; i<all.size(); ++i) all[i]+=more[i]; };
        for (const auto& s:table) {
            const auto* stake=staked(s.id);
            const auto& chips=rolls ? stake ? stake->bets : roulette::Bets{} : s.bets;
            int sum=roulette::total(chips), last=roulette::total(s.last);
            put(v.bets,chips);
            v.lastTotal+=last;
            const auto* purse=purses.find(s.id);
            if (!purse || (!sum && !stake && !present(s,2*seatSeconds))) continue;
            Guest guest;
            guest.name=purse->name;
            guest.id=s.id;
            guest.color=s.color;
            if (!controlled) guest.credit=purse->balance;
            else if (const auto* theirs=visitOf(s.id)) guest.unit=theirs->unit;
            guest.total=sum;
            guest.lastTotal=last;
            guest.staked=stake ? stake->price : 0;
            guest.payout=stake && !rolls ? stake->win : 0;
            guest.ready=s.ready;
            guest.bets=chips;
            v.guests.push_back(std::move(guest));
        }
        v.total=v.cost=roulette::total(v.bets);
        if (closing) v.left=v.closing=std::max(0.,seconds(*closing-now()));
        v.wild=false;
        v.ready=!rolls && v.total;
        v.pasts=int(std::min(past.size(),v.past.size()));
        std::copy_n(past.begin(),v.pasts,v.past.begin());
        if (!game) return;
        const auto& g=*game;
        v.played=true;
        v.payout=g.paid;
        double t=rolls ? v.at : rollSeconds;
        v.ball=ballAngle(g.pocket,t);
        v.ballOut=ballOut(t);
        if (rolls) v.left=rollSeconds-v.at;
        // Everybody can see where it lies, but not a moment earlier.
        if (t>=ballStops) v.pocket=g.pocket;
    }
    void lookAtCheers(View& v,const Game& g) const {
        v.cheer=g.cheer;
        v.cheered.fill(-1);
        for (size_t i=0; i<cheers; ++i) if (g.cheeredAt[i]>=0) v.cheered[i]=v.at-g.cheeredAt[i];
    }
    void lookAtGame(View& v,const Game& g) const {
        v.played=true;
        v.base=g.base ? g.base : g.price;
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
                lookAtCheers(v,g);
                v.beat=sounds && g.song>=0 ? sounds->beat(g.song,v.at) : float(std::pow(1-std::fmod(v.at*2,1.),3));
            }
            if (phase==Phase::Overrun && v.at>=freeFrom) lookAtFreeSpin(v,g);
        }
        if (phase==Phase::Emperor) {
            lookAtCheers(v,g);
            v.song=g.songSeconds;
            v.music=v.at-triumph::revealSeconds;
            bool real=sounds && g.song>=0;
            v.anthem=real ? sounds->number(g.song,slotsound::Set::Emperor) : -1;
            v.beat=v.music<0 ? 0 : real ? sounds->beat(g.song,v.music,slotsound::Set::Emperor) : float(std::pow(1-std::fmod(v.music*2,1.),3));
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
        if (phase==Phase::Hatch || phase==Phase::Emperor) v.pot+=g.potWon;
        if (phase==Phase::Emperor) v.laid=g.laid;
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
        if (g.mini==Mini::Slaughter) {
            v.herd=g.herd;
            for (auto& hen:v.herd) hen.x=runnerAt(hen.gait,(hen.hit>=0 ? std::min(hen.hit,t) : t)-hen.at);
            v.chopped=t-g.choppedAt;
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

    static std::string pocketName(int pocket) {
        return roulette::name(pocket)+(pocket<1 || pocket>36 ? " GREEN" : roulette::red(pocket) ? " RED" : " BLACK");
    }
    // `staked` is what this player had in the last game, or -1 for the display that everybody sees.
    static std::string describe(const View& v,int staked=-1) {
        auto money=[&](int amount) { return v.unit.money(amount); };
        if (v.machine==Machine::Roulette && v.personal && v.phase==Phase::Idle) {
            auto fell=v.played ? pocketName(v.pocket) : "";
            if (v.asking) return "No more bets!";
            if (staked>=0) {
                if (v.ready) return "You’re in. Waiting for the others";
                if (v.closing>=0) return "Last bets!";
                if (v.played && !v.total && v.at<8) return v.payout ? fell+"! You win "+money(v.payout)+"!" : staked ? fell+". The house thanks you" : fell;
                return v.total ? money(v.total)+" on the table" : v.credit<SlotMachine::game ? v.controlled ? "Your balance is too low to play" : "Ask for credits to play" : "Place your bets!";
            }
            if (v.closing>=0) return "Last bets! "+std::to_string(int(std::ceil(v.closing)));
            if (v.played && !v.total && v.at<8) {
                int winners=0;
                const Guest* best=nullptr;
                for (const auto& guest:v.guests) if (guest.payout) { ++winners; best=&guest; }
                return !winners ? fell+". The house thanks you" : winners>1 ? fell+"! "+std::to_string(winners)+" winners!" : fell+"! "+best->name+" wins "+best->unit.money(best->payout)+"!";
            }
            return v.total ? v.sum()+" on the table" : "Place your bets on your phones!";
        }
        if (v.asking) return "One moment…";
        if (v.personal && v.player.empty() && v.phase==Phase::Idle) return v.controlled ? "Who plays? Start on your phone" : "Who plays? Tap PLAY on your phone";
        if (v.machine==Machine::Roulette) {
            if (v.phase==Phase::Roll) return v.at<2.5 ? "Round and round she goes…" : v.pocket<0 ? "No more bets!" : pocketName(v.pocket)+"!";
            if (v.played && !v.total && v.at<8) return pocketName(v.pocket)+(v.payout ? "! You win "+money(v.payout)+"!" : ". The house thanks you");
            return v.total ? money(v.total)+" on the table" : v.credit<SlotMachine::game ? "Add credits to play" : "Place your bets!";
        }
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
        case Phase::Emperor: {
            const auto& s=triumph::score(v.anthem);
            if (auto* line=triumph::lineAt(s,v.music)) return line->words;
            switch (triumph::actAt(s,v.music)) {
            case triumph::Act::Reveal: return "THE GOLDEN EGG!!!";
            case triumph::Act::King: return "KING OF KINGS!";
            case triumph::Act::Queen: return "QUEEN OF QUEENS!";
            case triumph::Act::Champion: return "CHAMPION OF CHAMPIONS!";
            case triumph::Act::Eternal: return std::string("ETERNAL ")+s.eternally+"!";
            case triumph::Act::Emperor: if (v.music>=s.crowned) return "CROWNED IN FLAME!"; break;
            case triumph::Act::Earth: case triumph::Act::Space: return "One small egg for a hen…";
            case triumph::Act::Finale: break;
            }
            return "THE SUPREME GALACTIC CHICKEN EMPEROR!";
        }
        case Phase::Catch: return v.at<2.4 ? "Your 40 eggs are coming back. Catch them!" : std::to_string(v.score)+(v.score==1 ? " egg" : " eggs")+" · Dodge the rotten ones!";
        case Phase::Ready: return v.at<titleFrom ? "A quick game!" : v.mini==Mini::Whack ? "WHACK THE FOX!" : v.mini==Mini::Race ? "CHICKEN RACE!" :
            v.mini==Mini::Buckets ? "WHERE IS CARMELO?" : v.mini==Mini::Road ? "CROSS THE ROAD!" : v.mini==Mini::Tower ? "CHICKEN TOWER!" : v.mini==Mini::Choir ? "CHICKEN CHOIR!" : "SLAUGHTERHOUSE!";
        case Phase::Whack: return "Hit the fox! Never Carmelo!";
        case Phase::Race: return v.picking ? "Bet on a hen! You have number "+std::to_string(v.lane+1) : "RUN, NUMBER "+std::to_string(v.lane+1)+"!";
        case Phase::Buckets: return v.picking ? "Which bucket?" : v.at<shuffleFrom ? "Watch him closely…" : "Round and round…";
        case Phase::Road: return v.step ? std::to_string(std::max(0,v.step-1))+" of "+std::to_string(roads)+" lanes. HOP!" : "HOP when it is clear!";
        case Phase::Tower: return v.stacked ? std::to_string(v.stacked)+" of "+std::to_string(towerHens)+" hens. DROP!" : "DROP her when she is above the hay!";
        case Phase::Choir: return v.wrong ? "Ouch! My ears!" : v.verse==verses ? "BRAVO! BRAVO!" : v.picking ? "Your turn! Sing it back!" : "Listen to the hens…";
        case Phase::Slaughter: return v.hits ? std::to_string(v.hits)+" of "+std::to_string(runners)+" hens. CHOP!" : "CHOP when one runs over the block!";
        case Phase::Roll: break;                    // See above
        case Phase::Treat: {
            auto win=" "+money(v.treat);
            if (v.mini==Mini::Whack) return std::to_string(v.hits)+(v.hits==1 ? " fox!" : " foxes!")+win;
            if (v.mini==Mini::Race) return (v.place==1 ? "YOUR HEN WINS!" : v.place==2 ? "Second! Not bad." : v.place==3 ? "Third of four." : "Last. She stopped for corn.")+win;
            if (v.mini==Mini::Buckets) return (v.treatTenths>1 ? "Found him!" : "Not there.")+win;
            if (v.mini==Mini::Tower) return (v.stacked==towerHens ? "Six hens! An architect!" : v.stacked ? "A tower of "+std::to_string(v.stacked)+"!" : std::string("TIMBER!"))+win;
            if (v.mini==Mini::Choir) return (v.verse==verses ? "Standing ovation!" : v.verse ? "A lovely voice!" : "Sing in the shower, please.")+win;
            if (v.mini==Mini::Slaughter) return (v.hits>=runners ? "Nobody got away!" : v.hits ? std::to_string(v.hits)+" of "+std::to_string(runners)+"! The others moved to the country." : std::string("They all escaped. Good for them!"))+win;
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
        return !v.controlled && (v.credit<SlotMachine::game || (v.picks && v.credit<v.cost)) ? "Add credits to play" : "Pick one or two fruits";
    }

    // The controller mode is on as long as its file exists.
    std::filesystem::path modeFile() const { return file.parent_path()/"controller.tsv"; }

    // In the constructor only.
    void load() {
        if (std::ifstream input(file); read(input,account)) {
            purses.read(input,limit);
            // Nobody sits at the machine any more.
            if (purses.personal) vacate();
        }
        std::error_code error;
        if (std::filesystem::symlink_status(modeFile(),error).type()==std::filesystem::file_type::not_found) return;
        // Even if it is damaged: the normal credits must not come into play unnoticed.
        swap();
        if (std::ifstream input(modeFile()); read(input,account)) visits::read(input,wagers,unit);
        account.balance=0;
        changed=true;                               // Some games may be over now
    }
    // Into the controller mode, with an empty machine
    void swap() {
        aside={account,std::move(purses),std::move(past),std::exchange(changed,false)};
        account=Account{};
        purses=Purses{};
        purses.personal=true;
        past.clear();
        offers.clear();
        controlled=true;
    }
    static bool read(std::istream& input,Account& account) {
        std::string head,row;
        if (!std::getline(input,head) || !std::getline(input,row)) return false;
        auto f=store::split(row,'\t');
        auto value=[&](size_t i,long long low,long long high,long long other) {
            auto n=store::number(f[i],other);
            return n<low || n>high ? other : n;
        };
        constexpr long long most=1000000000000000;
        Account a;
        size_t at=0;
        long long extra=0;
        if ((head=="fireplace-slot\t2" || head=="fireplace-controller\t1") && f.size()>=9) {
            extra=value(1,0,limit,0);                   // The last game never ended
            a.pot=int(value(2,0,limit,0));
            a.wild=value(3,0,1,0);
            at=4;
            if (f.size()>=11) {
                a.eggs=int(value(9,0,2*basketSize,0));
                a.eggMoney=value(10,0,(long long)(a.eggs)*2*5*game_,(long long)(a.eggs)*game_);
                if (f.size()>=12) a.song=int(value(11,-1,99,-1));
                if (f.size()>=13) a.anthem=int(value(12,-1,99,-1));
            }
        } else if (head=="fireplace-slot\t1" && f.size()>=9) {
            // The first version had free spins. Pay out what they were worth.
            extra=value(1,0,1000,0)*game_*value(2,1,2,1)*value(3,1,5,1);
            at=4;
        } else return false;
        a.balance=int(value(0,0,limit,0));
        a.picks=unsigned(value(at,0,(1<<fruits)-1,0));
        a.stake=int(value(at+1,1,5,1));
        a.games=value(at+2,0,most,0);
        a.played=value(at+3,0,most,0);
        a.won=value(at+4,0,most,0);
        extra=std::min<long long>(extra,limit-a.balance);
        a.balance+=int(extra);
        if (head!="fireplace-slot\t1") a.won+=extra;
        if (!validStake(a.stake)) a.stake=1;
        if (count(a.picks)>2) a.picks=0;
        account=a;
        return true;
    }
    static constexpr int game_=SlotMachine::game;       // `game` is the running game here

    // Needs `saving`, not `lock`.
    bool save(const Account& a,const Purses& w) const {
        if (file.empty()) return true;
        std::ostringstream out;
        out<<"fireplace-slot\t2\n";
        write(out,a);
        w.write(out);
        return store::write(file,out.str());
    }
    static void write(std::ostream& out,const Account& a) {
        out<<a.balance<<'\t'<<a.pending<<'\t'<<a.pot<<'\t'<<a.wild<<'\t'
           <<a.picks<<'\t'<<a.stake<<'\t'<<a.games<<'\t'<<a.played<<'\t'<<a.won<<'\t'<<a.eggs<<'\t'<<a.eggMoney<<'\t'<<a.song<<'\t'<<a.anthem<<'\n';
    }
    // The same for the controller mode. A bet of real money has to survive a power cut.
    bool keep(const Account& a,const std::vector<Wager>& all,const Unit& coins) const {
        std::ostringstream out;
        out<<"fireplace-controller\t1\n";
        write(out,a);
        out<<"unit\t"<<coins.price<<'\t'<<coins.before<<'\t'<<store::encode(coins.symbol)<<'\n';
        visits::write(out,all);
        return store::write(modeFile(),out.str(),true);
    }
    bool saveChanges() {
        std::lock_guard<std::mutex> order(saving);
        Account copy;
        Purses money;
        std::vector<Wager> all;
        Unit coins;
        Aside other;
        bool mode;
        {
            std::lock_guard<std::mutex> guard(lock);
            if (!changed && !aside.changed) return true;
            mode=controlled;
            copy=account;
            if (mode) {
                all=ledger();
                coins=unit;
                if (aside.changed) other=aside;
            } else money=purses;
            changed=aside.changed=false;
        }
        bool saved=mode ? keep(copy,all,coins) : save(copy,money);
        bool rest=!other.changed || save(other.account,other.purses);
        std::lock_guard<std::mutex> guard(lock);
        if (mode) written(all,saved);
        changed=changed || !saved;
        aside.changed=aside.changed || !rest;
        return saved && rest;
    }
    // Results appear while the display draws, which must never wait for the disk.
    void saveInBackground() {
        for (;;) {
            {
                std::unique_lock<std::mutex> guard(lock);
                wake.wait(guard,[this]{ return changed || aside.changed || due || ending; });
                if (ending) return;
                recovered=false;
            }
            launch();
            if (saveChanges()) continue;
            std::unique_lock<std::mutex> guard(lock);
            wake.wait_for(guard,std::chrono::seconds(10),[this]{ return recovered || due || ending; });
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

double SlotMachine::runnerAt(Gait gait,double t) {
    if (t<=0) return -runFrom;
    // Runs, and then does something else from a place in front of the block.
    auto then=[&](double speed,double until,double wait,double back,double dash) {
        double first=(runFrom+until)/speed;
        if (t<first) return -runFrom+speed*t;
        double rest=t-first;
        if (rest<wait) return until-back*std::sin(pi/2*rest/wait);
        return until-back+dash*(rest-wait);
    };
    switch (gait) {
    case Gait::Runs: return -runFrom+4*t;
    case Gait::Sprints: return -runFrom+6.5*t;
    case Gait::Stops: return then(4.2,-1.6,.6,0,6);
    case Gait::Turns: return then(4.6,-1.2,.7,2,6);
    case Gait::Sneaks: return -runFrom+2.6*t;
    }
    return 0;
}

void SlotMachine::open() {
    auto& p=*impl;
    std::unique_lock<std::mutex> order(p.saving,std::defer_lock);
    // The keyboard opens it from the render loop, which can't wait while a bet is saved.
    if (!p.prepared()) {
        order.lock();
        p.prepare();
    }
    std::lock_guard<std::mutex> guard(p.lock);
    // Asking for a seat that is taken must not keep it taken.
    if (!p.alive()) p.start();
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

int SlotMachine::spin(unsigned picks,int stake,const std::string& who) {
    auto& p=*impl;
    if (std::lock_guard<std::mutex> guard(p.lock); p.controlled) return p.askSpin(picks,stake,who);
    std::lock_guard<std::mutex> order(p.saving);
    Impl::Account next;
    Purses money;
    Impl::Game g;
    {
        std::lock_guard<std::mutex> guard(p.lock);
        int result=p.controlled ? 409 : p.check(picks,stake);
        if (result!=204) return result;
        if (!picks) return 400;
        next=p.account;
        money=p.purses;
        if (next.balance<game*stake*count(picks)) return 402;
        g=p.deal(next,picks,stake);
        if (auto* mine=money.find(money.player)) { ++mine->games; mine->played+=g.price; }
    }
    // Save before the light starts, so a power cut can't lose or repeat a game.
    if (!p.save(next,money)) return 500;
    std::lock_guard<std::mutex> guard(p.lock);
    if (!p.opened) {
        // Closed in the meantime. The game can't be shown, so forget what was saved.
        p.mark();
        return 409;
    }
    p.account=next;
    if (auto* mine=p.purses.find(p.purses.player)) { ++mine->games; mine->played+=g.price; }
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
    for (auto phase:{Phase::Winner,Phase::Emperor}) if (clucked==409) clucked=impl->act(phase,[&](Impl::Game& g,double at) {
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
    if (done==409) done=impl->act(Phase::Slaughter,[&](Impl::Game& g,double at) {
        if (at-g.choppedAt<chopRest) return 204;
        g.choppedAt=at;
        double lands=at+chopSeconds;
        auto then=Impl::after(impl->touched,chopSeconds);
        int all=0;
        for (auto& hen:g.herd) if (hen.hit<0 && std::abs(runnerAt(hen.gait,lands-hen.at))<=chopWidth) {
            hen.hit=lands;
            ++all;
        }
        g.hits+=all;
        impl->cue(slotsound::Whoosh,impl->touched,.6f,1.6);
        impl->cue(slotsound::Clack,then,1.4f,.55);
        if (all) {
            impl->cue(slotsound::Pop,then,.9f);
            impl->cue(slotsound::Panic,Impl::after(then,.08),.6f,1.4);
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
    impl->keyed();
    if (index<0 || index>=fruits) return 400;
    if (!v) return 409;
    if (v->machine==Machine::Roulette) {
        constexpr int simple[]={roulette::Red,roulette::Black,roulette::Odd,roulette::Even,roulette::Low};
        return bet(simple[index],game);
    }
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
    impl->keyed();
    if (v.machine==Machine::Roulette) return v.phase!=Phase::Idle ? 409 : v.total ? roll() : again();
    switch (v.phase) {
    case Phase::Idle: return v.picks ? spin(v.picks,v.stake) : 409;
    case Phase::Fox: return shoo();
    case Phase::Fry: return take();
    case Phase::Aim: return launch(v.power,v.angle);
    case Phase::Push: case Phase::Overrun: case Phase::Race: case Phase::Winner: case Phase::Emperor: return push(1);
    case Phase::Road: case Phase::Tower: case Phase::Slaughter: return hop();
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
    impl->keyed();
    if (key==Key::Left || key==Key::Right) {
        if (v->phase==Phase::Catch || (v->phase==Phase::Race && v->picking)) {
            move(std::clamp(v->lane+(key==Key::Right ? 1 : -1),0,lanes-1));
            return true;
        }
        if (v->phase!=Phase::Idle) return true;
        if (v->machine==Machine::Roulette) {
            if (key==Key::Left) wipe(); else again();
            return true;
        }
        int index=int(std::find(std::begin(stakes),std::end(stakes),v->stake)-std::begin(stakes));
        select(v->picks,stakes[std::clamp(index+(key==Key::Right ? 1 : -1),0,int(std::size(stakes))-1)]);
        return true;
    }
    main(*v);
    return true;
}

int SlotMachine::trigger(const std::string& name,const std::string& who) {
    auto event=std::find_if(std::begin(events),std::end(events),[&](const Event& e) { return name==e.name; });
    if (event==std::end(events)) return 400;
    if (controlled()) return 409;
    if (event->kind!=Kind::Stop) open();
    auto& p=*impl;
    std::lock_guard<std::mutex> order(p.saving);
    std::lock_guard<std::mutex> guard(p.lock);
    if (p.controlled || !p.alive()) return 409;
    auto at=p.touched=p.now();
    if (p.game) p.breakOff();
    if (event->kind==Kind::Stop) return 204;
    if (p.machine==Machine::Roulette) p.clearTable();
    p.machine=Machine::Slot;
    // The prize needs an owner.
    if (!p.purses.player && !who.empty()) p.sit(who);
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

int SlotMachine::play(Machine machine,const std::string& who) {
    auto& p=*impl;
    if (controlled()) return 409;
    open();
    std::lock_guard<std::mutex> order(p.saving);
    std::lock_guard<std::mutex> guard(p.lock);
    if (p.controlled || !p.alive()) return 409;
    bool personal=p.purses.personal;
    if (personal && who.empty()) return 400;
    int id=personal ? p.purses.enroll(who).id : 0;
    if (personal && p.machine==Machine::Roulette && machine==Machine::Slot) {
        if (p.crowded(id)) return 423;
        if (p.phase!=Phase::Idle) return 409;
    } else if (personal && p.machine==Machine::Slot && machine==Machine::Roulette) {
        // The slot machine belongs to one player, the table doesn't.
        if (p.purses.player && p.purses.player!=id && (p.phase!=Phase::Idle || p.seatLeft()>0)) return 423;
        if (p.phase!=Phase::Idle) return 409;
        p.vacate();
    }
    if (machine==Machine::Slot) if (int seated=p.sit(who); seated!=204) return seated;
    if (machine!=p.machine) {
        if (p.phase!=Phase::Idle) return 409;
        p.change_to(machine);
    }
    p.touched=p.now();
    if (machine==Machine::Roulette) {
        auto* seat=p.welcome(id);
        if (!seat) return 422;
        seat->touched=p.touched;
    }
    return 204;
}

int SlotMachine::leave(const std::string& who,bool force) {
    auto& p=*impl;
    std::lock_guard<std::mutex> order(p.saving);
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    if (p.controlled) return 409;
    const auto* mine=p.purses.find(who);
    if (p.purses.personal && p.machine==Machine::Roulette) {
        if (!mine || !p.seat(mine->id) || (p.phase!=Phase::Idle && p.staked(mine->id))) return 409;
        p.leaveTable(mine->id);
        return 204;
    }
    if (!p.purses.player || p.phase!=Phase::Idle) return 409;
    if (!force && (!mine || mine->id!=p.purses.player)) return 423;
    p.vacate();
    p.game.reset();
    return 204;
}

int SlotMachine::allowed(const std::string& who,bool cheering) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    if (!p.purses.personal || !p.alive() || (!p.controlled && p.machine==Machine::Roulette)) return 204;
    if (cheering && (p.phase==Phase::Overrun || p.phase==Phase::Race || p.phase==Phase::Winner || p.phase==Phase::Emperor)) return 204;
    const auto* mine=p.purses.find(who);
    // At the table of the game master, everybody who was sent has a seat.
    if (!mine || (p.machine==Machine::Slot && mine->id!=p.purses.player)) return 423;
    p.tap(who);
    // Nobody can take the seat between this answer and the action.
    p.touched=p.now();
    return 204;
}

bool SlotMachine::mayClose(const std::string& who) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    if (!p.purses.personal || !p.alive()) return true;
    return p.free(p.purses.find(who));
}

int SlotMachine::payOut(const std::string& who) {
    auto& p=*impl;
    if (who.empty()) return 400;
    std::lock_guard<std::mutex> order(p.saving);
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    if (p.controlled || p.purses.personal || p.phase!=Phase::Idle) return 409;
    auto& mine=p.purses.enroll(who);
    int amount=std::min(p.account.balance,limit-mine.balance);
    if (!amount) return 402;
    p.account.balance-=amount;
    mine.balance+=amount;
    p.sweep(0);
    p.touched=p.now();
    p.cue(slotsound::Cherry,p.touched,.8f);
    p.mark();
    return 204;
}

int SlotMachine::payIn(const std::string& who) {
    auto& p=*impl;
    std::lock_guard<std::mutex> order(p.saving);
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    if (p.controlled || p.purses.personal) return 409;
    auto* mine=p.purses.find(who);
    int amount=mine ? std::min(mine->balance,limit-p.account.balance) : 0;
    if (!amount) return 402;
    mine->balance-=amount;
    p.account.balance+=amount;
    p.touched=p.now();
    p.cue(slotsound::Cherry,p.touched,.8f,.9);
    p.mark();
    return 204;
}

int SlotMachine::rename(const std::string& who,const std::string& name) {
    if (who.empty() || !visibleLength(name,Purses::nameLimit)) return 400;
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    if (p.controlled) return 409;
    auto& mine=p.purses.enroll(who);
    for (const auto& other:p.purses.all) if (other.id!=mine.id && other.name==name) return 409;
    mine.name=name;
    p.mark();
    return 204;
}

int SlotMachine::personalise(bool on,const std::string& who) {
    auto& p=*impl;
    std::lock_guard<std::mutex> order(p.saving);
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    if (p.controlled) return 409;
    if (on==p.purses.personal) return 204;
    if (p.phase!=Phase::Idle) return 409;
    if (on) {
        if (who.empty()) return 400;
        auto& mine=p.purses.enroll(who);
        if (mine.balance+p.account.balance>limit) return 409;
        mine.balance+=std::exchange(p.account.balance,0);
    } else p.vacate();
    p.purses.personal=on;
    p.table.clear();
    p.closing.reset();
    p.game.reset();
    p.mark();
    return 204;
}

int SlotMachine::remove(int account) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    if (p.controlled) return 409;
    if (!p.purses.find(account)) return 404;
    if (account==p.purses.player || p.purses.waiting(account) || (p.phase!=Phase::Idle && p.staked(account))) return 409;
    p.leaveTable(account);
    p.purses.remove(account);
    p.mark();
    return 204;
}

std::string SlotMachine::account(const std::string& browser,bool admin) {
    if (!admin || browser.empty()) return browser;
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    if (p.controlled) return browser;
    auto& w=p.purses;
    if (w.apart.count(browser)) return browser;
    auto* own=w.find(browser);
    if (const auto* shared=w.find(Purses::admin)) {
        if (own && own!=shared && w.blank(*own)) {
            p.leaveTable(own->id);
            w.remove(own->id);
            p.mark();
        }
    } else if (own) {
        // The first admin brings the purse that all of them share from now on.
        std::replace(own->keys.begin(),own->keys.end(),browser,std::string(Purses::admin));
        p.mark();
    }
    return Purses::admin;
}

void SlotMachine::separate(const std::string& browser,bool on) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    auto& w=p.controlled ? p.aside.purses : p.purses;
    if (on ? w.apart.insert(browser).second : w.apart.erase(browser)>0) p.note();
}

int SlotMachine::absorb(const std::string& browser) {
    auto& p=*impl;
    std::lock_guard<std::mutex> order(p.saving);
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    if (p.controlled) return 409;
    const auto *own=p.purses.find(browser), *shared=p.purses.find(Purses::admin);
    if (!own || !shared || own==shared) return 404;
    int result=p.fuse(own->id,shared->id);
    // After the logout, this browser must not find the admins' money.
    if (result==204) p.purses.detach(browser);
    return result;
}

void SlotMachine::dissolve(const std::string& browser) {
    auto& p=*impl;
    std::lock_guard<std::mutex> order(p.saving);
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    if (p.controlled) return;
    p.purses.apart.clear();
    p.mark();
    const auto *own=p.purses.find(browser), *shared=p.purses.find(Purses::admin);
    if (!shared) return;
    const int id=shared->id;
    // If both don't fit into one, the admins' purse waits for the next admin.
    if (own && p.fuse(own->id,id)!=204) return;
    p.purses.detach(Purses::admin);
    if (auto* mine=p.purses.find(id); !mine->owns(browser)) mine->keys.push_back(browser);
}

void SlotMachine::forget(const std::string& browser) {
    auto& p=*impl;
    std::unique_lock<std::mutex> guard(p.lock);
    if (p.controlled) {
        // Nobody plays with these accounts at the moment.
        auto& w=p.aside.purses;
        bool known=w.apart.erase(browser)>0;
        if (const auto* mine=w.find(browser)) {
            if (w.blank(*mine)) w.remove(mine->id);
            else if (mine->keys.size()>1) w.detach(browser);
            known=true;
        }
        if (known) p.note();
        return;
    }
    p.purses.apart.erase(browser);
    const auto* mine=p.purses.find(browser);
    if (!mine) return;
    bool alone=mine->keys.size()<2;
    if (alone) {
        guard.unlock();
        leave(browser);                             // Another browser would keep the seat
        guard.lock();
        mine=p.purses.find(browser);
        if (!mine) return;
    }
    if (!alone) p.purses.detach(browser);
    else if (p.purses.blank(*mine)) { p.leaveTable(mine->id); p.purses.remove(mine->id); }
    p.mark();
}

std::string SlotMachine::offer(const std::string& who) {
    auto& p=*impl;
    if (who.empty()) return {};
    std::lock_guard<std::mutex> guard(p.lock);
    if (p.controlled) return {};
    auto t=p.now();
    int id=p.purses.enroll(who).id;
    p.offers.erase(std::remove_if(p.offers.begin(),p.offers.end(),[&](const Impl::Offer& o) { return o.purse==id || t>=o.until; }),p.offers.end());
    std::string code;
    for (int i=0; i<8; ++i) code+=char('0'+p.random(10));
    p.offers.push_back({code,id,Impl::after(t,linkSeconds)});
    p.mark();
    return code;
}

int SlotMachine::inspect(const std::string& who,const std::string& code,std::string& name) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    if (p.controlled) return 409;
    int result=204;
    const auto* offer=p.offered(code,result);
    if (!offer) return result;
    const auto* other=p.purses.find(offer->purse);
    name=other->name;
    return other->owns(who) ? 409 : 204;
}

int SlotMachine::link(const std::string& who,const std::string& code) {
    auto& p=*impl;
    if (who.empty()) return 400;
    std::lock_guard<std::mutex> order(p.saving);
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    if (p.controlled) return 409;
    int result=204;
    const auto* offer=p.offered(code,result);
    if (!offer) return result;
    int into=offer->purse;
    result=p.fuse(p.purses.enroll(who).id,into);
    // It works once.
    if (result==204) p.offers.erase(std::remove_if(p.offers.begin(),p.offers.end(),[&](const Impl::Offer& o) { return o.purse==into; }),p.offers.end());
    return result;
}

int SlotMachine::unlink(const std::string& who) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    const auto* mine=p.purses.find(who);
    if (p.controlled || !mine || mine->keys.size()<2) return 409;
    p.purses.detach(who);
    p.mark();
    return 204;
}

int SlotMachine::cash(const std::string& who,int serials,const std::function<std::string(int,int)>& sign,const std::string& date,Voucher& out) {
    auto& p=*impl;
    if (who.empty()) return 400;
    std::lock_guard<std::mutex> order(p.saving);
    // Whoever plays has their money in the machine.
    auto own=[&](Impl::Account& a,Purses& w) -> int& {
        auto& mine=w.enroll(who);
        return mine.id==w.player ? a.balance : mine.balance;
    };
    auto take=[&](Impl::Account& a,Purses& w) {
        own(a,w)-=out.amount;
        w.serial=(w.serial+1)%serials;
        w.vouchers.push_back(out);
        w.trim();
    };
    Impl::Account next;
    Purses money;
    {
        std::lock_guard<std::mutex> guard(p.lock);
        p.alive();
        if (p.controlled) return 409;
        int id=p.purses.enroll(who).id;
        if (const auto* old=p.purses.waiting(id)) { out=*old; return 200; }
        if (p.phase!=Phase::Idle && (id==p.purses.player || p.staked(id))) return 409;
        out=Voucher{id,{},date,own(p.account,p.purses),true};
        if (!out.amount) return 402;
        // A lost file must not start with the same codes again.
        if (p.purses.serial<0) p.purses.serial=p.random(serials);
        out.code=sign(out.amount,(p.purses.serial+1)%serials);
        next=p.account;
        money=p.purses;
    }
    take(next,money);
    if (!p.save(next,money)) return 500;
    std::lock_guard<std::mutex> guard(p.lock);
    // The machine may have closed meanwhile. Then the same money is in the purse.
    if (own(p.account,p.purses)<out.amount) { p.mark(); return 409; }
    take(p.account,p.purses);
    p.sweep(out.purse);
    if (out.purse==p.purses.player || p.seat(out.purse)) {
        p.touched=p.now();
        p.cue(slotsound::Cherry,p.touched,.8f);
    }
    p.mark();
    return 204;
}

int SlotMachine::settle(const std::string& code,bool paid) {
    auto& p=*impl;
    std::lock_guard<std::mutex> order(p.saving);
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    if (p.controlled) return 409;
    auto& all=p.purses.vouchers;
    auto v=std::find_if(all.begin(),all.end(),[&](const Voucher& x) { return x.open && x.code==code; });
    if (v==all.end()) return 404;
    if (paid) v->open=false;
    else {
        auto& balance=v->purse==p.purses.player ? p.account.balance : p.purses.find(v->purse)->balance;
        if (balance+v->amount>limit) return 409;     // It waits until there is room
        balance+=v->amount;
        all.erase(v);
    }
    p.mark();
    return 204;
}

std::string SlotMachine::waiting(int account) {
    std::lock_guard<std::mutex> guard(impl->lock);
    const auto* v=impl->purses.waiting(account);
    return v ? v->code : std::string{};
}

std::string SlotMachine::vouchers(const std::string& who) {
    std::lock_guard<std::mutex> guard(impl->lock);
    std::ostringstream out;
    out<<"{\"vouchers\":[";
    bool first=true;
    const auto& all=impl->purses.vouchers;
    const auto* mine=impl->purses.find(who);
    for (auto v=all.rbegin(); v!=all.rend(); ++v) if (mine && v->purse==mine->id) {
        // Nobody sees a code before the other side knows it.
        out<<(first ? "" : ",")<<"{\"open\":"<<v->open<<",\"amount\":"<<v->amount<<",\"date\":"<<jsonString(v->date)
           <<",\"code\":"<<(v->open ? "null" : jsonString(v->code))<<'}';
        first=false;
    }
    out<<"]}";
    return out.str();
}

std::string SlotMachine::accounts(const std::string& who) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    if (p.controlled) return "{\"personal\":1,\"accounts\":[]}";
    const auto* mine=p.purses.find(who);
    std::ostringstream out;
    out<<"{\"personal\":"<<p.purses.personal<<",\"accounts\":[";
    bool first=true;
    for (const auto& w:p.purses.all) {
        const auto* seat=p.purses.personal && p.opened && p.machine==Machine::Roulette ? p.seat(w.id) : nullptr;
        bool plays=w.id==p.purses.player || (seat && (p.present(*seat) || p.staked(w.id)));
        out<<(first ? "" : ",")<<"{\"id\":"<<w.id<<",\"name\":"<<jsonString(w.name)<<",\"credit\":"<<p.wealth(w.id)
           <<",\"games\":"<<w.games<<",\"played\":"<<w.played<<",\"won\":"<<w.won<<",\"playing\":"<<plays<<",\"me\":"<<(&w==mine);
        const auto* open=p.purses.waiting(w.id);
        out<<",\"devices\":"<<w.keys.size()<<",\"admin\":"<<w.owns(Purses::admin);
        out<<",\"waiting\":"<<(open ? open->amount : 0)<<'}';
        first=false;
    }
    out<<"]}";
    return out.str();
}

int SlotMachine::bet(int spot,int amount,const std::string& who) {
    auto& p=*impl;
    if (spot<0 || spot>=roulette::spots || amount<0 || amount%game || amount>tableLimit) return 400;
    return p.chips(who,[&](Impl::Seat& s) {
        int total=roulette::total(s.bets);
        if (amount && total+amount>tableLimit) return 422;
        if (amount && total+amount>p.wealth(s.id)) return 402;
        auto& chips=s.bets[size_t(spot)];
        chips=amount ? chips+amount : 0;
        p.cue(slotsound::Clack,p.now(),.5f,amount ? 1.9 : 1.4);
        return 204;
    });
}

int SlotMachine::wipe(const std::string& who) {
    return impl->chips(who,[&](Impl::Seat& s) {
        s.bets.fill(0);
        impl->cue(slotsound::Whoosh,impl->now(),.5f,1.3);
        return 204;
    });
}

int SlotMachine::again(const std::string& who) {
    return impl->chips(who,[&](Impl::Seat& s) {
        int total=roulette::total(s.last);
        if (!total) return 400;
        if (total>impl->wealth(s.id)) return 402;
        s.bets=s.last;
        impl->cue(slotsound::Clack,impl->now(),.5f,1.7);
        return 204;
    });
}

int SlotMachine::roll(const std::string& who) {
    auto& p=*impl;
    if (std::lock_guard<std::mutex> guard(p.lock); p.controlled) {
        int result=p.agree(who);
        if (result) return result;
        p.askTable();
        return 204;
    }
    std::lock_guard<std::mutex> order(p.saving);
    Impl::Account next;
    Purses money;
    Impl::Game g;
    {
        std::lock_guard<std::mutex> guard(p.lock);
        if (p.controlled) return 409;
        if (int result=p.agree(who)) return result;
        g=p.draw();
        next=p.account;
        money=p.purses;
        p.rolling=true;
    }
    Impl::charge(next,money,g);
    // As with the reels: first the disk, then the ball.
    bool saved=p.save(next,money);
    std::lock_guard<std::mutex> guard(p.lock);
    p.rolling=false;
    if (!saved || !p.opened) {
        // Closed in the meantime, or no disk. Nobody has seen anything yet.
        for (auto& s:p.table) s.ready=false;
        p.mark();
        return saved ? 409 : 500;
    }
    p.roll(g,p.now());
    return 204;
}

int SlotMachine::credit(int amount,int account) {
    auto& p=*impl;
    if (amount<game || amount>limit/10 || amount%game || account<0) return 400;
    std::lock_guard<std::mutex> order(p.saving);
    // Where this money goes: the machine, or somebody's purse.
    if (controlled()) return 409;
    int to=account;
    auto pocket=[&](Impl::Account& a,Purses& w) -> int* {
        if (!to) return w.personal ? nullptr : &a.balance;
        if (to==w.player) return &a.balance;
        auto* purse=w.find(to);
        return purse ? &purse->balance : nullptr;
    };
    Impl::Account next;
    Purses money;
    {
        std::lock_guard<std::mutex> guard(p.lock);
        p.alive();
        if (!to && p.purses.personal) to=p.only();
        next=p.account;
        money=p.purses;
    }
    int* target=pocket(next,money);
    if (!target) return account ? 404 : 409;
    if (*target+amount>limit) return 409;
    *target+=amount;
    if (!p.save(next,money)) return 500;
    std::lock_guard<std::mutex> guard(p.lock);
    // A prize may have arrived while the disk was busy, or the account is gone.
    target=pocket(p.account,p.purses);
    if (!target) { p.mark(); return 409; }
    *target=std::min(limit,*target+amount);
    p.mark();
    if (target==&p.account.balance) p.touched=p.now();
    return 204;
}

int SlotMachine::reset(int account) {
    auto& p=*impl;
    std::lock_guard<std::mutex> order(p.saving);
    if (controlled()) return 409;
    Impl::Account next;
    Purses money;
    bool machine;
    {
        std::lock_guard<std::mutex> guard(p.lock);
        p.alive();
        machine=account ? account==p.purses.player : !p.purses.personal || p.purses.player;
        if (account ? !p.purses.find(account) : !machine) return account ? 404 : 409;
        if (p.phase!=Phase::Idle && (machine || p.staked(account))) return 409;
        next=p.account;
        money=p.purses;
    }
    auto empty=[&](Impl::Account& a,Purses& w) {
        if (machine) a.balance=0;
        else if (auto* purse=w.find(account)) purse->balance=0;
    };
    empty(next,money);
    if (!p.save(next,money)) return 500;
    std::lock_guard<std::mutex> guard(p.lock);
    empty(p.account,p.purses);
    p.sweep(account);
    if (machine) p.touched=p.now();
    p.mark();
    return 204;
}

void SlotMachine::volume(int percent) {
    std::lock_guard<std::mutex> guard(impl->lock);
    impl->level=std::clamp(percent,0,100);
}

bool SlotMachine::alone() const { return impl->audio.behind==0 && impl->audio.mixer.hushed(); }

std::string SlotMachine::status(const std::string& who,const std::string& browser) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    bool open=p.alive();
    // Everybody gets a purse as soon as they need one.
    const Purse* mine=who.empty() ? nullptr : p.purses.personal && !p.controlled ? &p.purses.enroll(who) : p.purses.find(who);
    auto v=p.look();
    const Visit* visit=p.controlled && mine ? p.visitOf(mine->id) : nullptr;
    bool shared=p.purses.personal && p.machine==Machine::Roulette;
    if (shared && mine) p.focus(v,mine->id);
    else if (visit) {
        // Only the player learns whether it is enough.
        v.unit=visit->unit;
        v.credit=p.wealth(mine->id);
        if (v.phase==Phase::Idle && !v.asking && (v.credit<game || v.credit<v.cost)) {
            v.ready=false;
            if (!v.played || v.at>=6) v.message="Your balance is too low to play";
        }
    }
    const auto& a=p.account;
    std::ostringstream out;
    constexpr const char* minis[]={"none","whack","race","buckets","road","tower","choir","slaughter"};
    constexpr const char* parties[]={"none","fry","throw","egg","overrun","basket"};
    constexpr const char* eggs[]={"fried","boiled","easter","golden"};
    out<<"{\"open\":"<<open<<",\"phase\":\""<<phaseNames[int(v.phase)]<<"\",\"at\":"<<int(1000*v.at*(open && v.played))
       <<",\"left\":"<<int(std::ceil(1000*std::max(0.,v.left)))
       <<",\"credit\":"<<v.credit<<",\"limit\":"<<limit<<",\"game\":"<<game<<",\"pot\":"<<v.pot
       <<",\"eggs\":"<<v.eggs<<",\"basket\":"<<basketSize
       <<",\"stake\":"<<v.stake<<",\"volume\":"<<p.level<<",\"fruits\":[";
    bool first=true;
    for (int i=0; i<fruits; ++i) if (v.picks>>i&1) {
        out<<(first ? "\"" : ",\"")<<name(Lemon+i)<<'"';
        first=false;
    }
    out<<"],\"games\":"<<a.games<<",\"played\":"<<a.played<<",\"won\":"<<a.won<<",\"message\":"<<jsonString(v.message)<<",\"reels\":[";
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
       <<"\",\"mini\":\""<<minis[int(v.mini)]<<"\",\"picking\":"<<v.picking<<",\"hits\":"<<v.hits<<",\"step\":"<<v.step<<",\"stacked\":"<<v.stacked<<",\"treat\":"<<v.treat<<",\"prize\":"<<v.prize<<",\"base\":"<<v.base<<",\"solo\":"<<v.solo
       <<",\"machine\":\""<<(v.machine==Machine::Roulette ? "roulette" : "slot")<<"\",\"bets\":{";
    first=true;
    for (int i=0; i<roulette::spots; ++i) if (int amount=v.bets[size_t(i)]) {
        out<<(first ? "\"" : ",\"")<<roulette::name(i)<<"\":"<<amount;
        first=false;
    }
    out<<"},\"total\":"<<v.total<<",\"lastTotal\":"<<v.lastTotal<<",\"tableLimit\":"<<tableLimit<<",\"past\":[";
    for (int i=0; i<v.pasts; ++i) out<<(i ? ",\"" : "\"")<<roulette::name(v.past[size_t(i)])<<'"';
    out<<"],\"pocket\":";
    if (v.pocket<0) out<<"null";
    else out<<'"'<<roulette::name(v.pocket)<<'"';
    out<<",\"personal\":"<<v.personal<<",\"player\":";
    if (v.player.empty()) out<<"null";
    else out<<jsonString(v.player);
    out<<",\"seat\":"<<int(std::ceil(p.seatLeft()))<<",\"closing\":"<<int(std::ceil(1000*std::max(0.,v.closing)))
       <<",\"free\":"<<(!open || !p.purses.personal || p.free(mine))<<",\"guests\":[";
    first=true;
    for (const auto& guest:v.guests) {
        out<<(first ? "" : ",")<<"{\"id\":"<<guest.id<<",\"name\":"<<jsonString(guest.name)<<",\"color\":"<<guest.color<<",\"total\":"<<guest.total
           <<",\"payout\":"<<guest.payout;
        if (p.controlled) out<<",\"unit\":"<<Impl::json(guest.unit);
        out<<",\"ready\":"<<guest.ready<<",\"me\":"<<(mine && guest.id==mine->id)<<",\"spots\":[";
        bool empty=true;
        for (int i=0; i<roulette::spots; ++i) if (guest.bets[size_t(i)]) {
            out<<(empty ? "\"" : ",\"")<<roulette::name(i)<<'"';
            empty=false;
        }
        out<<"]}";
        first=false;
    }
    out<<']';
    if (p.controlled) out<<",\"controller\":1,\"asking\":"<<v.asking<<",\"unit\":"<<Impl::json(v.unit);
    if (visit) out<<",\"visit\":{\"name\":"<<jsonString(mine->name)<<",\"back\":"<<jsonString(visit->back)
        <<",\"unsettled\":"<<!p.clear(visit->id)<<",\"connected\":"<<p.connected()<<",\"ending\":"<<visit->ending
        <<",\"notice\":{\"id\":"<<visit->notices<<",\"why\":"<<jsonString(visit->notice)<<"}}";
    if (!who.empty()) {
        bool seated=visit || (mine && (shared ? std::any_of(v.guests.begin(),v.guests.end(),[&](const Guest& guest) { return guest.id==mine->id; }) : mine->id==p.purses.player));
        const auto* waits=mine ? p.purses.waiting(mine->id) : nullptr;
        out<<",\"me\":{\"id\":"<<(mine ? mine->id : 0)<<",\"name\":"<<jsonString(mine ? mine->name : "")
           <<",\"credit\":"<<(mine ? p.wealth(mine->id) : 0)<<",\"seated\":"<<seated
           <<",\"waiting\":"<<(waits ? waits->amount : 0)<<",\"devices\":"<<(mine ? mine->keys.size() : 1)<<'}';
        if (!browser.empty() && !p.controlled) {
            // An admin's browser may have a purse of its own as well.
            const auto* own=p.purses.find(browser);
            out<<",\"admins\":{\"shared\":"<<(who==Purses::admin)<<",\"own\":";
            if (own && own!=mine) out<<"{\"name\":"<<jsonString(own->name)<<",\"credit\":"<<p.wealth(own->id)<<'}';
            else out<<"null";
            out<<'}';
        }
    }
    out<<",\"result\":";
    if (open && v.played && v.phase==Phase::Idle && v.machine==Machine::Roulette) {
        out<<"{\"pocket\":\""<<roulette::name(v.pocket)<<"\",\"payout\":"<<v.payout<<'}';
    } else if (open && v.played && v.phase==Phase::Idle) {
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
        a.behind=p.solo() ? 0 : !p.opened || p.phase<Phase::Show ? 1 : p.phase==Phase::Roll ? .6f : .35f;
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

std::string SlotMachine::View::sum() const {
    // Players of the same time have the same unit, unless it has just been changed.
    struct Part { Unit unit; long long amount; };
    std::vector<Part> parts;
    for (const auto& guest:guests) if (guest.total) {
        auto same=std::find_if(parts.begin(),parts.end(),[&](const Part& p) { return p.unit.symbol==guest.unit.symbol && p.unit.before==guest.unit.before && !p.unit.price==!guest.unit.price; });
        auto amount=guest.unit.price ? guest.unit.cents(guest.total) : guest.total;
        if (same==parts.end()) parts.push_back({guest.unit,amount});
        else same->amount+=amount;
    }
    if (!controlled || parts.empty()) return unit.money(total);
    std::string all;
    for (const auto& p:parts) all+=(all.empty() ? "" : " + ")+(p.unit.price ? p.unit.sum(p.amount) : p.unit.money(p.amount));
    return all;
}

// The controller mode

bool SlotMachine::controlled() const {
    std::lock_guard<std::mutex> guard(impl->lock);
    return impl->controlled;
}

bool SlotMachine::occupied() {
    std::lock_guard<std::mutex> guard(impl->lock);
    impl->alive();
    return impl->controlled && !impl->visits.empty();
}

int SlotMachine::control(bool on,const std::vector<std::string>& lost) {
    auto& p=*impl;
    if (p.file.empty()) return 500;
    // Until the end. No game can start in between, because each one has to be saved first.
    std::lock_guard<std::mutex> order(p.saving);
    {
        std::lock_guard<std::mutex> guard(p.lock);
        p.alive();
        if (on==p.controlled) return 204;
        if (on ? p.busy() : std::any_of(p.wagers.begin(),p.wagers.end(),[&](const Wager& w) { return std::find(lost.begin(),lost.end(),w.id)==lost.end(); })) return 409;
        p.leaving=!on;                              // Nobody can bet any more
    }
    std::error_code error;
    bool done=on ? p.keep(Impl::Account{},{},Unit{}) : std::filesystem::remove(p.modeFile(),error) || !error;
    if (!on && done) store::syncFolder(p.modeFile().parent_path());
    std::lock_guard<std::mutex> guard(p.lock);
    p.leaving=false;
    if (!done) return 500;
    p.alive();
    if (on && p.busy()) {
        std::filesystem::remove(p.modeFile(),error);
        return 409;
    }
    if (p.opened) p.shut();
    p.game.reset();
    p.table.clear();
    p.wagers.clear();
    p.unit=Unit{};
    p.heard.reset();
    p.writable=true;
    if (on) p.swap();
    else {
        p.account=p.aside.account;
        p.purses=std::move(p.aside.purses);
        p.past=std::move(p.aside.past);
        p.changed=p.aside.changed;
        p.aside=Impl::Aside{};
        p.controlled=false;
    }
    p.wake.notify_all();
    p.tell();
    return 204;
}

std::string SlotMachine::books() {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    std::ostringstream out;
    out<<"{\"on\":"<<p.controlled<<",\"connected\":"<<p.connected()<<",\"playing\":"<<p.visits.size()<<",\"games\":[";
    bool first=true;
    for (const auto& w:p.wagers) {
        auto state=w.told();
        out<<(first ? "" : ",")<<"{\"id\":"<<jsonString(w.id)<<",\"name\":"<<jsonString(w.name)<<",\"game\":\""<<(w.roulette ? "roulette" : "slot")
           <<"\",\"state\":\""<<Wager::name_of(state)<<"\",\"bet\":"<<jsonString(p.unit.money(w.bet))<<",\"win\":";
        if (state==Wager::State::Finished) out<<jsonString(p.unit.money(w.win));
        else out<<"null";
        out<<'}';
        first=false;
    }
    out<<"]}";
    return out.str();
}

int SlotMachine::arrive(const Arrival& player) {
    auto& p=*impl;
    const bool roulette=player.machine==Machine::Roulette;
    // 0 if this player needs a place, and there is one.
    auto look=[&] {
        if (!p.controlled) return 403;
        p.alive();
        if (const auto* known=p.visit(player.id)) {
            auto* purse=p.purses.find(known->purse);
            purse->name=player.name;
            purse->balance=player.balance;
            p.tell();
            return 200;
        }
        int room=p.leaving ? 409 : p.room(roulette);
        return room==200 ? 0 : room;
    };
    bool ready;
    {
        std::lock_guard<std::mutex> guard(p.lock);
        if (int result=look()) return result;
        ready=p.sounds!=nullptr;
    }
    if (!ready) {
        std::lock_guard<std::mutex> order(p.saving);
        p.prepare();
    }
    std::lock_guard<std::mutex> guard(p.lock);
    if (int result=look()) return result;
    if (!p.opened) p.start();
    // Whoever had this place has left it, or has not touched anything for a while.
    std::vector<int> over;
    if (p.machine==Machine::Slot) over.push_back(p.purses.player);
    else if (!roulette || p.table.size()>=size_t(guestLimit)) {
        for (const auto& s:p.table) if (p.gone(s)) over.push_back(s.id);
        auto since=[&](int id) { return p.seat(id)->touched; };
        std::sort(over.begin(),over.end(),[&](int a,int b) { return since(a)<since(b); });
        if (roulette) over.resize(1);
    }
    for (int purse:over) if (const auto* old=p.visitOf(purse)) p.dismiss(std::string(old->id));
    if (p.machine!=player.machine) p.change_to(player.machine);
    auto& purse=p.purses.enroll(player.id);
    purse.id=++p.lastPurse;                         // Never again the same, because a ball may still roll for the old one
    purse.name=player.name;
    purse.balance=player.balance;
    Visit v;
    v.id=player.id;
    v.purse=purse.id;
    v.roulette=roulette;
    v.unit=p.unit=player.unit;
    v.back=player.back;
    v.touched=p.touched=p.now();
    p.visits.push_back(std::move(v));
    if (roulette) p.welcome(p.lastPurse);
    else {
        p.purses.player=p.lastPurse;
        p.game.reset();                             // The last result was somebody else's
        p.losses=0;
    }
    p.mark();
    p.tell();
    return 200;
}

int SlotMachine::depart(const std::string& id,bool now) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    auto* v=p.visit(id);
    if (!v) return 404;
    if (now || !p.playing(id)) p.dismiss(id);
    else {
        v->ending=true;
        p.tell();
    }
    return 200;
}

int SlotMachine::accept(const std::string& id,int balance) {
    auto& p=*impl;
    bool last;
    {
        std::lock_guard<std::mutex> guard(p.lock);
        p.alive();                                  // It may be too late by now
        auto* w=p.wager(id);
        if (!w) return 404;
        if (w->state==Wager::State::Void) return 409;
        if (w->state!=Wager::State::Asked) return 200;
        w->state=Wager::State::Accepted;
        p.credit(w->visit,balance);
        p.review(p.now());
        p.tell();
        last=p.due;
    }
    if (!last) return 200;
    p.launch();
    std::lock_guard<std::mutex> guard(p.lock);
    const auto* w=p.wager(id);
    return !w || w->state!=Wager::State::Void ? 200 : p.writable ? 409 : 500;
}

int SlotMachine::refuse(const std::string& id,const std::string& reason,int balance) {
    auto& p=*impl;
    {
        std::lock_guard<std::mutex> guard(p.lock);
        p.alive();
        auto* w=p.wager(id);
        if (!w) return 404;
        if (w->state==Wager::State::Void) return 200;
        if (w->state!=Wager::State::Asked) return 409;
        p.credit(w->visit,balance);
        p.giveBack(w->visit,reason);
        p.wagers.erase(p.wagers.begin()+(w-p.wagers.data()));
        p.review(p.now());
        p.tell();
        if (!p.due) return 200;
    }
    // The others at the table have waited for this answer.
    p.launch();
    return 200;
}

int SlotMachine::settled(const std::string& id,int balance) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    const auto* w=p.wager(id);
    if (!w) return 200;
    if (w->told()<Wager::State::Finished) return 409;
    p.credit(w->visit,balance);
    p.wagers.erase(p.wagers.begin()+(w-p.wagers.data()));
    p.mark();
    p.tell();
    return 200;
}

void SlotMachine::hear() {
    std::lock_guard<std::mutex> guard(impl->lock);
    impl->heard=impl->now();
}

SlotMachine::Report SlotMachine::report(bool video,const std::string& version) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    bool open=p.alive();
    auto v=p.look();
    // Every open game counts, but the seconds since the last tap are no news.
    auto state=[&](bool idle) {
        std::ostringstream out;
        out<<"\"open\":"<<(open ? "true" : "false")<<",\"busy\":"<<(video ? "\"video\"" : "null")<<",\"disk\":"<<(p.writable ? "true" : "false")
           <<",\"pot\":"<<v.pot<<",\"game\":"<<(!open ? "null" : p.machine==Machine::Roulette ? "\"roulette\"" : "\"slot\"")
           <<",\"phase\":\""<<phaseNames[int(v.phase)]<<"\",\"seats\":{\"slot\":"<<int(!video && p.room(false)==200)
           <<",\"roulette\":"<<(video || p.room(true)!=200 ? 0 : open && p.machine==Machine::Roulette ? p.spare() : guestLimit)<<"},\"visits\":[";
        bool first=true;
        for (const auto& visit:p.visits) {
            out<<(first ? "" : ",")<<"{\"id\":"<<jsonString(visit.id)<<",\"game\":\""<<(visit.roulette ? "roulette" : "slot")<<'"';
            if (idle) out<<",\"idle\":"<<int(Impl::seconds(p.now()-visit.touched));
            out<<'}';
            first=false;
        }
        out<<"],\"games\":[";
        first=true;
        for (const auto& w:p.wagers) {
            auto known=w.told();
            bool over=known==Wager::State::Finished;
            out<<(first ? "" : ",")<<"{\"id\":\""<<w.id<<"\",\"visit\":"<<jsonString(w.visit)<<",\"game\":\""<<(w.roulette ? "roulette" : "slot")
               <<"\",\"state\":\""<<Wager::name_of(known)<<"\",\"bet\":"<<w.bet<<",\"win\":"<<(over ? std::to_string(w.win) : "null")
               <<",\"on\":"<<jsonString(w.on)<<",\"result\":"<<(over ? jsonString(w.result) : "null")<<'}';
            first=false;
        }
        out<<"]}";
        return out.str();
    };
    auto fresh=state(false);
    if (fresh!=p.told) {
        p.told=std::move(fresh);
        ++p.change;
    }
    return {p.change,"{\"version\":"+jsonString(version)+",\"change\":"+std::to_string(p.change)+","+state(true)};
}

unsigned SlotMachine::pulse() const {
    std::lock_guard<std::mutex> guard(impl->lock);
    return impl->pulses;
}

void SlotMachine::await(unsigned seen,std::chrono::milliseconds most) {
    std::unique_lock<std::mutex> guard(impl->lock);
    impl->news.wait_for(guard,most,[&]{ return impl->pulses!=seen; });
}

int SlotMachine::invite(const std::string& id,const std::string& code) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    auto* v=p.visit(id);
    if (!v) return 404;
    auto t=p.now();
    auto& links=v->links;
    links.erase(std::remove_if(links.begin(),links.end(),[&](const Visit::Link& l) { return t>=l.until; }),links.end());
    if (links.size()>=Visit::phones) links.erase(links.begin());
    links.push_back({code,Impl::after(t,linkSeconds)});
    return 200;
}

bool SlotMachine::enter(const std::string& code,const std::string& key) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    for (auto& v:p.visits) for (auto link=v.links.begin(); link!=v.links.end(); ++link) if (link->code==code && p.now()<link->until) {
        v.links.erase(link);                        // It works once.
        if (v.keys.size()>=Visit::phones) v.keys.erase(v.keys.begin());
        v.keys.push_back(key);
        return true;
    }
    return false;
}

std::string SlotMachine::visitor(const std::string& key,int* serial) {
    auto& p=*impl;
    std::lock_guard<std::mutex> guard(p.lock);
    p.alive();
    if (!key.empty()) for (const auto& v:p.visits) if (std::find(v.keys.begin(),v.keys.end(),key)!=v.keys.end()) {
        if (serial) *serial=v.purse;
        return v.id;
    }
    return {};
}
