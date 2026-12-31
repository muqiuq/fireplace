#pragma once

#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "roulette.hpp"
#include "triumph.hpp"
#include "unit.hpp"

// Carmelo's Chicken Casino: a slot machine with play money. A light runs around
// a ring of 20 fields while three reels turn. Three of a kind start a party
// game. Amounts are in credits, "C". All chances are drawn when a game starts or when
// the player acts, and every field and reel position is equally likely.
// Next to it stands a roulette table. Both share the money, the sounds and the display, and
// only one of them is open.
struct Voucher;

class SlotMachine {
public:
    using Clock=std::chrono::steady_clock;
    // The first pictures in assets/slot.png. Lemon to Bell can be picked.
    enum Symbol { Cherry, Lemon, Grapes, Melon, Strawberry, Bell, Rotten, Fox, Egg, Pan, Sling, Corn, Feather, Carmelo, Hen=64 };
    enum class Machine { Slot, Roulette };
    enum class Phase { Idle, Spin, Fox, Show, Intro, Fry, Aim, Flight, Push, Hatch, Wheel, Overrun, Winner, Emperor, Catch,
                       Ready, Whack, Race, Buckets, Road, Tower, Choir, Slaughter, Treat, Prize, Roll };
    enum class Party { None, Fry, Throw, Egg, Overrun, Basket };
    // Quick games for small prizes. They start on the ring's marked fields.
    enum class Mini { None, Whack, Race, Buckets, Road, Tower, Choir, Slaughter };
    static constexpr int minis=7;
    // Nonsense during a spin. It never changes a result.
    enum class Surprise { None, Blackout, Ufo, Giant, Parade, Parachute, Disco, Eggs, Quake };
    enum Zone { Puddle, Hay, Dung, Scarecrow, Henhouse, Window, Church, Beyond };
    enum class Laid { Fried, Boiled, Easter, Golden };
    static constexpr int fields=20, fruits=5, game=100, limit=1000000;
    static constexpr int stakes[]={1,2,5};
    static constexpr std::array<int,fields> ring{Carmelo,Lemon,Grapes,Melon,Strawberry,Cherry,Bell,Lemon,Grapes,Melon,
                                                 Carmelo,Strawberry,Bell,Lemon,Grapes,Fox,Melon,Strawberry,Bell,Rotten};
    static constexpr std::array<int,fields> strip{Feather,Egg,Hen,Pan,Sling,Feather,Corn,Egg,Feather,Pan,
                                                  Hen,Sling,Corn,Feather,Egg,Pan,Hen,Sling,Feather,Corn};
    // Seconds. The reels stop, wait for the player's holds, and turn once more.
    static constexpr double spinSeconds=6.5, holdFrom=2.4, holdUntil=5;
    static constexpr double firstStop[]={1.4,1.9,2.4}, secondStop[]={5.5,5.8,6.1};
    static constexpr double foxSeconds=2.5, showSeconds=1.8, introSeconds=2.8, frySeconds=20, aimSeconds=15;
    static constexpr double airSeconds=2.4, flightSeconds=4.6, warmupSeconds=1.5, pushSeconds=9.5, hatchSeconds=3.2;
    static constexpr double prizeSeconds=4.5, bigSeconds=10, goldenSeconds=6;
    static constexpr double smokeSeconds=2;         // He smokes this long before he burns
    // The chicken overrun: free spins in a stampede. A million points are 100 credits.
    // First a wheel with one field for each number of spins decides how many.
    static constexpr int leastSpins=3, mostSpins=12, wheelFields=mostSpins-leastSpins+1, pointsPerCredit=10000;
    static constexpr std::array<int,wheelFields> wheel{3,9,5,11,4,8,12,6,10,7};  // As they pass the pointer
    static constexpr double wheelFrom=3, wheelStop=wheelFrom+10, wheelSeconds=wheelStop+2.2;
    static constexpr double freeFrom=3.5, freeStop[]={1.6,2.3,3.1};
    // Many free spins follow each other faster. All times of one spin shrink with it.
    static constexpr double freePace(int spins) { return spins>5 ? 1-.04*(spins-5) : 1; }
    static constexpr double freeEvery(int spins) { return 5.2*freePace(spins); }
    static constexpr double overrunSeconds(int spins) { return freeFrom+spins*freeEvery(spins)+4.5; }
    // After it, the player is the biggest winner of all time for as long as a song plays.
    // The credits only appear when it is over.
    static constexpr double silentSeconds=20;       // Without a song
    static constexpr int cheers=12;                 // The latest ones are on the display
    // Every game puts an egg into the basket. When it is full, all of them rain down.
    static constexpr int basketSize=40, lanes=4;
    static constexpr double catchSeconds=36;
    // The quick games
    static constexpr int marked=5;                  // Fields that start one, out of 20
    static constexpr int quickOf25=6;               // The light stops on one in 6 of 25 games
    static constexpr double readySeconds=3.4, titleFrom=1, treatSeconds=2.8;
    static constexpr int popups=9;
    static constexpr double whackSeconds=8.4;
    static constexpr double raceBet=4, raceSeconds=12;
    static constexpr int swaps=6;
    static constexpr double shuffleFrom=1.8, bucketsOpen=5.3, bucketsSeconds=10.3;
    static constexpr int roads=5;
    static constexpr double roadPeriod[]={2.6,2.2,2.9,2.1,2}, roadDanger=.34, roadSeconds=14;
    // The tower. Hens swing from side to side, and all distances are in hens.
    static constexpr int towerHens=6;
    static constexpr double towerSeconds=17, dropSeconds=.35, nextHen=.55, towerReach=1.55, towerLean=.5, hayWidth=1;
    // The choir sings 3, 4 and 5 notes of one melody, and the player repeats them.
    static constexpr int verses=3, firstNotes=3, notes=firstNotes+verses-1;
    static constexpr double choirLead=.8, noteEvery=.52, noteSeconds=.4;
    static constexpr double answerSeconds(int n) { return 1.8+.9*n; }
    // The slaughterhouse. Hens run for the exit, over the block. Distances are in hens again.
    static constexpr int runners=7;
    static constexpr double runEvery=1.5, runFrom=6, runTo=5.5, chopSeconds=.12, chopRest=.5, chopWidth=.85;
    static constexpr double slaughterSeconds=.5+runEvery*(runners-1)+4.7;  // At the longest
    // The roulette table
    static constexpr double rollSeconds=9, ballStops=8.3;
    static constexpr int tableLimit=20000, pastLimit=12;
    static constexpr double seatSeconds=30;         // Then somebody else may play
    // With personal accounts, everybody has their own chips on the same table. The ball rolls when
    // all of them are ready, and this long after the first one at the latest.
    static constexpr int guestLimit=8;
    static constexpr double lastBetsSeconds=15;
    static constexpr double linkSeconds=180;        // A code that links two browsers is good for this long
    // The zone's distance in metres and its prize in tenths of the bet.
    struct Landing { double until; int tenths; };
    static constexpr Landing zones[]={{30,0},{50,3},{68,5},{80,8},{90,13},{96,0},{104,20},{1e9,0}};
    static constexpr double greenLow=.5, greenHigh=.9;

    struct Options {
        std::function<int(int)> random;             // 0 to n-1. Empty uses the operating system
        std::function<Clock::time_point()> clock;   // Empty uses the steady clock
        std::filesystem::path clucks;               // chicken.wav. Without it, the chicken is silent
        std::vector<std::filesystem::path> songs;   // For the winner of a chicken overrun
        std::vector<std::filesystem::path> anthems{}; // For the golden egg, in the order of triumph::scores
    };
    struct Reel {
        double position=0;                          // On the strip. Whole numbers are stops
        bool moving=false, held=false;
        double still=0;                             // Seconds since it stopped
        int symbol=Feather;                         // Only meaningful when it stands still
    };
    enum class Rain { Normal, Golden, Rotten };
    struct Drop {
        double at=0;                                // Reaches the basket, in seconds of the phase
        double fall=0;                              // Seconds in the air before that
        int lane=0;
        Rain kind=Rain::Normal;
        bool caught=false;                          // Known once `at` has passed
    };
    struct Popup {                                  // Somebody looks out of a hole
        double at=0, up=1;
        int lane=0;
        bool fox=true;                              // Or Carmelo
        double hit=-1;                              // When he was hit, or -1
    };
    struct Perch {                                  // One of the tower
        double at=0, x=0;                           // When she was let go, and where
        bool good=true;                             // She lands on the others
    };
    enum class Gait { Runs, Sprints, Stops, Turns, Sneaks };
    struct Runner {                                 // One who wants to get out
        double at=0;                                // When she starts
        Gait gait=Gait::Runs;
        double x=0;                                 // The block is at 0. Only up to date in the view
        double hit=-1;                              // When the cleaver came down on her, or -1
    };
    struct Guest {                                  // Somebody at the roulette table
        std::string name;
        int id=0, color=0;                          // Of the account, and 0 to guestLimit-1 for the chips
        int credit=0, total=0, lastTotal=0;
        int staked=0, payout=0;                     // In the last game
        Unit unit;                                  // How their amounts are written
        bool ready=false;
        roulette::Bets bets{};
    };
    struct View {
        Machine machine=Machine::Slot;
        Phase phase=Phase::Idle;
        double time=0, at=0;                        // Seconds since opening and into the phase
        double left=0;                              // Seconds until the next timed change, or 0
        unsigned serial=0;                          // Changes with every game
        // The board
        double elapsed=0;                           // Seconds into the spin
        int light=0, steps=0;                       // The lit field, and the fields it passes
        std::array<Reel,3> reels{};
        bool choosing=false, wild=false;            // Holds are open. Carmelo is the middle reel
        bool landed=false, played=false;            // The light has stopped. A game is on the board
        int landing=0, ringWin=0, three=-1, reelWin=0;
        bool won=false;                             // A picked fruit
        double shooed=-1;                           // Seconds since the fox was chased away, or -1
        int pair=-1;                                // Two equal reels, or -1
        unsigned marks=0;                           // Fields that start a quick game
        Surprise surprise=Surprise::None;
        // The quick game
        Mini mini=Mini::None;
        bool picking=false;                         // The player may choose a lane
        double playing=0;                           // Seconds into the quick game. It stands still afterwards
        std::array<Popup,popups> pops{};
        int hits=0;
        std::array<double,lanes> run{};             // The race, from 0 to 1 at the finish
        int place=0;                                // Of the chosen hen, 1 to 4, once the race is over
        std::array<double,lanes> bucket{}, swing{}; // Where each bucket stands, and how far it swings forward
        int under=-1;                               // The bucket with Carmelo, while he can be seen
        int step=0;                                 // On the road: 0 is this side, 6 the other
        double hopped=0;                            // Seconds since the last hop
        std::array<double,roads> cars{};            // Seconds since the last car in each lane passed
        bool flat=false;
        std::array<Perch,towerHens> tower{};
        int dropped=0, stacked=0;                   // Hens that were let go, and those that stand
        bool hanging=false;                         // One is waiting to be dropped, at `swinging`
        double swinging=0;
        int verse=0, sung=0;                        // The choir: verses done, and right notes in this one
        int singer=-1;                              // The hen that sings right now
        double note=0;                              // Seconds since she started
        bool wrong=false;
        std::array<Runner,runners> herd{};
        double chopped=0;                           // Seconds since the cleaver was let go
        int treatTenths=0, treat=0;                 // Its prize
        // The party game
        Party party=Party::None;
        double multiplier=1;
        int base=0;                                 // The bet that all prizes multiply
        bool burned=false, smoking=false;           // Smoke is the last warning
        int attempt=0, power=0, angle=0, wind=0;    // Attempt is 0 or 1
        std::array<double,2> distance{};
        std::array<int,2> zone{-1,-1};              // -1 until he has landed
        double pressure=0, green=0;                 // Green counts from 0 to 1
        double popped=-1;                           // Seconds since he lost his feathers, or -1
        Laid laid=Laid::Fried;
        double wheel=0, wheelSpeed=0;               // Fields that have passed the pointer, and fields per second
        int spins=0;                                // Free spins, once the wheel has stopped
        int freeSpin=-1;                            // The current one, from 0
        long long points=0, gain=0;                 // The gain once the free spin has stopped
        double song=0;                              // Seconds that the winner's song takes
        double music=0;                             // Seconds into the song of the golden egg, first negative
        int anthem=-1;                              // Which one it is, or -1 for silence
        float beat=0;                               // Its drums, from 0 to 1
        std::array<double,cheers> cheered{};        // Seconds since the latest cheers, or -1
        int cheer=0;                                // All of them
        std::array<Drop,basketSize> rain{};
        int lane=0, laneBefore=0;                   // Where the basket stands and where it came from
        double laneSince=0;
        int score=0;
        int tenths=0, prize=0, potWon=0;            // Only once the prize is shown
        // The roulette table
        roulette::Bets bets{};                      // What lies on it. While the ball rolls, of this game
        int total=0, lastTotal=0;
        int pocket=-1;                              // Once the ball lies still
        double ball=0, ballOut=-1;                  // Its angle on the wheel, and 1 is the rim, 0 the pocket
        std::array<int,pastLimit> past{};           // The newest first
        int pasts=0;
        std::vector<Guest> guests;                  // With personal accounts. Their bets add up to `bets`
        double closing=-1;                          // Seconds until the last bets are over, or -1
        // Money
        bool personal=false;                        // Everybody has their own account
        std::string player;                         // Whose turn it is then, or empty
        bool controlled=false;                      // The game master sends the players. No balance is shown
        bool asking=false;                          // It is booking the bets right now
        Unit unit;                                  // For everything that belongs to nobody in particular
        std::string sum() const;                    // Everything on the table, also with different units
        bool solo=false;                            // The music behind waits
        int payout=0;                               // Everything this game has paid so far
        int credit=0, pot=0;
        int eggs=0, added=0;                        // In the basket, and how many this game added
        unsigned picks=0;                           // Bit 0 is the lemon
        int stake=1, cost=0;
        bool ready=false;                           // Fruits picked and enough money
        bool naked=false, tanned=false;
        int losses=0;                               // Games without a win in a row
        std::string message;                        // For the display and the phones
    };

    // An empty path keeps the balance in memory only.
    explicit SlotMachine(std::filesystem::path file);
    SlotMachine(std::filesystem::path file,Options options);
    ~SlotMachine();

    void open();
    void close();
    // Also closes a machine that nobody has touched for five minutes.
    bool active();
    std::optional<View> view();
    // True once after a golden egg, when the fire is back.
    bool celebrate();

    // These return HTTP status codes.
    // Opens one of the machines, or changes to it. With personal accounts, `who` takes the seat.
    int play(Machine machine,const std::string& who={});
    // The seat at the slot machine goes to whoever comes first. 423 while somebody else has it.
    // The roulette table has room for several. 422 when it is full.
    int leave(const std::string& who,bool force=false);
    // 204 if this browser may do something in the game. Cheering is for everybody.
    int allowed(const std::string& who,bool cheering=false);
    bool mayClose(const std::string& who);
    // Without personal accounts, the credit moves between the machine and a browser's own purse.
    int payOut(const std::string& who);
    int payIn(const std::string& who);
    int rename(const std::string& who,const std::string& name);
    // For admins. Money in the machine goes to `who` when personal accounts begin.
    int personalise(bool on,const std::string& who);
    int remove(int account);

    // Whose purse a browser uses: its own, or the one of the admins. They share one unless a
    // browser was told to keep its own. This is the `who` of all other methods.
    std::string account(const std::string& browser,bool admin);
    void separate(const std::string& browser,bool on);
    // Moves the browser's own purse into the one of the admins.
    int absorb(const std::string& browser);
    // There are no admins any more. Their purse goes to the browser that has decided so.
    void dissolve(const std::string& browser);
    // A browser has signed out. Money stays.
    void forget(const std::string& browser);
    // Two browsers become one player: one shows a code, and the other one brings it.
    std::string offer(const std::string& who);
    // Whom the code belongs to. 404 for a wrong or old one, 409 if it is the same account
    // and 429 after too many wrong ones.
    int inspect(const std::string& who,const std::string& code,std::string& name);
    int link(const std::string& who,const std::string& code);
    // This browser starts over with an empty account.
    int unlink(const std::string& who);
    // Takes everything this browser owns out of the game, for a code that `sign` makes from
    // the amount and a running number below `serials`. The disk has it before this returns.
    // While an older code still waits for its answer, that one comes back instead, with 200.
    int cash(const std::string& who,int serials,const std::function<std::string(int,int)>& sign,const std::string& date,Voucher& out);
    // The answer: gone for good, or back into the purse.
    int settle(const std::string& code,bool paid);
    // The code of an account that waits, or empty.
    std::string waiting(int account);
    std::string vouchers(const std::string& who);
    std::string accounts(const std::string& who={});
    // Roulette. An amount of 0 takes all chips off this spot.
    int bet(int spot,int amount,const std::string& who={});
    int wipe(const std::string& who={});
    int again(const std::string& who={});
    // This player is ready. Without a name, the croupier asks for the last bets.
    int roll(const std::string& who={});
    int select(unsigned picks,int stake);
    // With the game master, `who` is the visit. Without one, it is whoever sits at the machine. There,
    // spin() and roll() only ask for the bets: 402 for a low balance, 425 while the last game is
    // not settled and 504 without a connection.
    int spin(unsigned picks,int stake,const std::string& who={});
    // Account 0 is the machine, or the only player who is there.
    int credit(int amount,int account=0);
    int reset(int account=0);
    int hold(int reel,bool on);
    int shoo();
    int take();
    int aim(int power,int angle);
    int launch(int power,int angle);
    int push(int taps);                             // Also clucks along in the overrun and cheers
    int move(int lane);                             // Run, hit, bet on a hen, lift a bucket or sing
    int hop();                                      // Also lets a hen or the cleaver go
    // For trying things out: starts an event, or "stop". It opens the machine and ends what is
    // running. These games cost nothing, pay as usual and stay out of the statistics.
    int trigger(const std::string& event,const std::string& who={});
    // The keyboard. Digits pick fruits, hold reels, choose or aim. Main does what the phase asks for.
    enum class Key { Main, Left, Right, Up, Down };
    int digit(int index);
    // A real button: 0 is Main and opens a closed machine, 1 to 4 are digits.
    int button(int number);
    // False if the machine has no use for the key.
    bool press(Key key);

    // The controller mode. Only players sent by the game master can play, and every bet and
    // every win is booked there. Fireplace keeps no money: the normal credits wait in their own file.
    static constexpr double bookingSeconds=3;       // For the game master to book a bet
    static constexpr double silenceSeconds=5;       // Without a question from it, no bet can start
    struct Arrival {
        std::string id, name, back;
        Machine machine=Machine::Slot;
        int balance=0;
        Unit unit;
    };
    bool controlled() const;
    // In this mode: somebody has a place at one of the machines.
    bool occupied();
    // 409 while somebody plays, or while a game is not settled that is missing in `lost`.
    int control(bool on,const std::vector<std::string>& lost={});
    // The games that are not settled, for an admin.
    std::string books();
    // These answer the game master with the status codes of the agreement.
    int arrive(const Arrival& player);
    int depart(const std::string& visit,bool now);
    int accept(const std::string& wager,int balance);
    int refuse(const std::string& wager,const std::string& reason,int balance);
    int settled(const std::string& wager,int balance);
    void hear();                                    // It has asked for something
    struct Report { long long change=0; std::string json; };
    Report report(bool video,const std::string& version);
    // Waits for the next news after `seen`, without holding a lock.
    unsigned pulse() const;
    void await(unsigned seen,std::chrono::milliseconds most);
    // A phone exchanges a one-time code for its own key. Both end with the visit.
    int invite(const std::string& visit,const std::string& code);
    bool enter(const std::string& code,const std::string& key);
    // The visit, or empty. `serial` is a number that no other visit gets, not even one with the same ID.
    std::string visitor(const std::string& key,int* serial=nullptr);

    void volume(int percent);
    void mix(float* stereo,int frames);
    // For the audio callback: other music should wait, and has faded out.
    bool alone() const;
    // With what only this player should know about their money. `browser` is for admins.
    std::string status(const std::string& who={},const std::string& browser={});

    // "lemon,bell" as a bit mask, or -1.
    static int parse(const std::string& names);
    static const char* name(int symbol);
    static std::string credits(int amount);         // 1’250 C
    static std::string grouped(long long number);   // 1’234’567
    // When the light reaches a step, and how many steps it has taken by then.
    static double stepTime(int step,int steps);
    static double stepsAt(double seconds,int steps);
    static int zoneAt(double metres);
    // Where a runner is, some seconds after her start.
    static double runnerAt(Gait gait,double seconds);
    // The five acts of the winner's show, by the part of the song that has passed.
    static int winnerAct(double part);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    int main(const View& v);
};
