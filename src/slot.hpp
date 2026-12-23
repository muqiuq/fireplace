#pragma once

#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

// Carmelo's Chicken Casino: a slot machine with play money. A light runs around
// a ring of 20 fields while three reels turn. Three of a kind start a party
// game. Amounts are in Rappen. All chances are drawn when a game starts or when
// the player acts, and every field and reel position is equally likely.
class SlotMachine {
public:
    using Clock=std::chrono::steady_clock;
    // The first pictures in assets/slot.png. Lemon to Bell can be picked.
    enum Symbol { Cherry, Lemon, Grapes, Melon, Strawberry, Bell, Rotten, Fox, Egg, Pan, Sling, Corn, Feather, Carmelo, Hen=64 };
    enum class Phase { Idle, Spin, Fox, Show, Intro, Fry, Aim, Flight, Push, Hatch, Overrun, Catch, Prize };
    enum class Party { None, Fry, Throw, Egg, Overrun, Basket };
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
    static constexpr double prizeSeconds=4.5, goldenSeconds=10, countSeconds=9;
    static constexpr double smokeSeconds=2;         // He smokes this long before he burns
    // The chicken overrun: five free spins in a stampede. A million points are CHF 1.
    static constexpr double overrunSeconds=34, freeFrom=3.5, freeEvery=5.2;
    static constexpr double freeStop[]={1.6,2.3,3.1};
    static constexpr int freeSpins=5, pointsPerRappen=10000;
    // Every game puts an egg into the basket. When it is full, all of them rain down.
    static constexpr int basketSize=40, lanes=4;
    static constexpr double catchSeconds=36;
    // The zone's distance in metres and its prize in tenths of the price.
    struct Landing { double until; int tenths; };
    static constexpr Landing zones[]={{30,0},{50,3},{68,6},{80,10},{90,17},{96,0},{104,26},{1e9,0}};
    static constexpr double greenLow=.5, greenHigh=.9;

    struct Options {
        std::function<int(int)> random;             // 0 to n-1. Empty uses the operating system
        std::function<Clock::time_point()> clock;   // Empty uses the steady clock
        std::filesystem::path clucks;               // chicken.wav. Without it, the chicken is silent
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
    struct View {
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
        // The party game
        Party party=Party::None;
        double multiplier=1;
        bool burned=false, smoking=false;           // Smoke is the last warning
        int attempt=0, power=0, angle=0, wind=0;    // Attempt is 0 or 1
        std::array<double,2> distance{};
        std::array<int,2> zone{-1,-1};              // -1 until he has landed
        double pressure=0, green=0;                 // Green counts from 0 to 1
        double popped=-1;                           // Seconds since he lost his feathers, or -1
        Laid laid=Laid::Fried;
        int freeSpin=-1;                            // In the overrun, 0 to 4
        long long points=0, gain=0;                 // The gain once the free spin has stopped
        std::array<Drop,basketSize> rain{};
        int lane=0, laneBefore=0;                   // Where the basket stands and where it came from
        double laneSince=0;
        int score=0;
        int tenths=0, prize=0, potWon=0;            // Only once the prize is shown
        // Money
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
    int select(unsigned picks,int stake);
    int spin(unsigned picks,int stake);
    int credit(int amount);
    int reset();
    int hold(int reel,bool on);
    int shoo();
    int take();
    int aim(int power,int angle);
    int launch(int power,int angle);
    int push(int taps);                             // Also clucks along in the overrun
    int move(int lane);
    // The keyboard. Digits pick fruits or hold reels, and Main does what the phase asks for.
    enum class Key { Main, Left, Right, Up, Down };
    void digit(int index);
    // False if the machine has no use for the key.
    bool press(Key key);

    void volume(int percent);
    void mix(float* stereo,int frames);
    std::string status();

    // "lemon,bell" as a bit mask, or -1.
    static int parse(const std::string& names);
    static const char* name(int symbol);
    static std::string francs(int rappen);
    static std::string grouped(long long number);   // 1’234’567
    // When the light reaches a step, and how many steps it has taken by then.
    static double stepTime(int step,int steps);
    static double stepsAt(double seconds,int steps);
    static int zoneAt(double metres);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
