#include "fire.hpp"
#include "audio.hpp"
#include "library.hpp"
#include "autostart.hpp"
#include "music.hpp"
#include "renderer.hpp"
#include "slot.hpp"
#include "screen.hpp"
#include "video.hpp"
#include "video_library.hpp"
#include "ytdlp.hpp"

#include <SDL.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <fcntl.h>
#include <pwd.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
#if defined(__linux__) && (defined(__aarch64__) || defined(__arm__))
constexpr bool armLinux = true;
#else
constexpr bool armLinux = false;
#endif

struct Options {
    int width = 1434, height = 600;
    bool fullscreen = armLinux;
    int maxWidth = armLinux ? 1280 : 0;
    int fps = armLinux ? 30 : 60;
    int port = 8080;
    bool loopback = false;
    int frames = 0;
    float heat = 1.0f;
    std::string output, slot;
    std::vector<std::pair<int,int>> chemicals;
};

constexpr const char* scenes[]={"idle","spin","hold","win","lose","feathers","wild","fox","shoo","show","intro","fry","crisp",
    "taken","burnt","aim","flight","land","push","pop","hatch","fried","boiled","easter","golden","triumph",
    "smoke","basket","full","hens","wheel","spins","overrun","stampede","finale","points","rain","eggs",
    "pair","mark","ready","whack","race","finish","buckets","found","road","crossed","honk","tower","timber","choir","sing",
    "chop","chopped","table","roll","lucky","party","lastbets","winners","champion","crown","world","papers","blackout","ufo","giant","parade","parachute","disco","splats","quake"};

void help() {
    std::cout << R"(Usage: fireplace [options]
  --fullscreen          Fill the current display
  --windowed            Open in a resizable window
  --size WxH            Window dimensions, e.g. 1280x720
  --max-width N         Render at up to N pixels wide, 0 for native
  --fps N               Presentation rate limit (1-120)
  --port N              HTTP remote port (1024-65535, default 8080)
  --local-only          Accept browser connections on this machine only
  --no-web              Disable the HTTP remote
  --heat X              Initial fire intensity (0.5-1.4)
  --chemical NAME[:N]   Start with N scoops (1-5) of strontium, sodium, boron,
                        copper or potassium in the fire. Repeat for more
  --slot SCENE          With --snapshot, start at a scene of the slot machine: idle,
                        spin, hold, win, lose, feathers, wild, fox, shoo, show, intro,
                        fry, crisp, taken, burnt, aim, flight, land, push, pop, hatch,
                        fried, boiled, easter, golden, smoke, basket, full, hens,
                        overrun, stampede, champion, crown, world, papers,
                        finale, points, rain, eggs, wheel, spins,
                        pair, mark, ready, whack, race, finish, buckets, found, road,
                        crossed, honk, tower, timber, choir, sing, chop, chopped, blackout,
                        ufo, giant, parade, parachute, disco, splats or quake, or of the
                        roulette table: table, roll, lucky. The triumph of the golden
                        egg can start anywhere: triumph:SONG:SECONDS, such as triumph:3:12.5
  --frames N            Exit after N frames and print performance
  --snapshot FILE.png   Render offscreen at window size and save the last frame
  --version             Print the app version and exit
  --help                Show this text
Keys: W show remote URL, F fullscreen, Space pause, Up/Down heat, 1-5 flame colors,
      C clean up colors, V close video, S slot machine, R reload shader, Q/Esc quit
Slot machine: 1-5 fruits, Left/Right bet, Space spin, 1-3 hold, S close.
      In its games, Space acts, the arrows aim and 1-4 hit or choose
Roulette (open it with a phone): 1-5 red, black, odd, even, 1 to 18, Right same bets,
      Left no bets, Space spin, S close
)";
}

Options parse(int argc, char** argv) {
    Options o;
    for (int i=1; i<argc; ++i) {
        std::string key = argv[i];
        auto argument = [&]() -> std::string {
            if (++i == argc) throw std::runtime_error("Missing value for "+key);
            return argv[i];
        };
        auto number = [&](int low,int high) {
            auto value = argument();
            std::size_t end;
            int n = std::stoi(value,&end);
            if (end!=value.size() || n<low || n>high)
                throw std::runtime_error("Invalid "+key+" value");
            return n;
        };
        if (key=="--fullscreen") o.fullscreen = true;
        else if (key=="--windowed") o.fullscreen = false;
        else if (key=="--max-width") o.maxWidth = number(0,16384);
        else if (key=="--port") o.port = number(1024,65535);
        else if (key=="--no-web") o.port = 0;
        else if (key=="--local-only") o.loopback = true;
        else if (key=="--fps") o.fps = number(1,120);
        else if (key=="--frames") o.frames = number(1,1000000000);
        else if (key=="--snapshot") {
            o.output = argument();
            if (o.output.empty()) throw std::runtime_error("Empty output path");
        } else if (key=="--size") {
            char tail;
            if (std::sscanf(argument().c_str(),"%dx%d%c",&o.width,&o.height,&tail)!=2 ||
                o.width<64 || o.width>8192 || o.height<64 || o.height>8192)
                throw std::runtime_error("Expected --size WIDTHxHEIGHT, each 64-8192");
        } else if (key=="--heat") {
            auto value = argument();
            std::size_t end;
            o.heat = std::stof(value,&end);
            if (end!=value.size() || !(o.heat>=0.5f && o.heat<=1.4f))
                throw std::runtime_error("Expected --heat between 0.5 and 1.4");
        } else if (key=="--chemical") {
            auto value = argument();
            auto colon = value.find(':');
            int kind = Chemistry::find(value.substr(0,colon));
            int scoops = 1;
            if (colon!=std::string::npos) {
                auto amount = value.substr(colon+1);
                scoops = amount.size()==1 && amount[0]>='1' && amount[0]<='5' ? amount[0]-'0' : 0;
            }
            if (kind<0 || !scoops)
                throw std::runtime_error("Expected --chemical strontium|sodium|boron|copper|potassium[:1-5]");
            o.chemicals.emplace_back(kind,scoops);
        } else if (key=="--slot") {
            o.slot = argument();
            if (o.slot.rfind("triumph:",0)!=0 && std::find(std::begin(scenes),std::end(scenes),o.slot)==std::end(scenes))
                throw std::runtime_error("Unknown --slot scene. See --help");
        } else if (key=="--version") {
            std::cout << "Fireplace " << FIREPLACE_VERSION << '\n';
            std::exit(0);
        } else if (key=="--help" || key=="-h") {
            help();
            std::exit(0);
        } else throw std::runtime_error("Unknown option "+key);
    }
    if (!o.slot.empty() && o.output.empty()) throw std::runtime_error("--slot needs --snapshot");
    if (!o.output.empty()) {
        o.fullscreen = false;
        if (!o.frames) o.frames = 1;
    }
    return o;
}

// A TV needs no pointer. The Pi hides it over a window as well.
void showPointer(bool fullscreen) {
#ifdef __linux__
    static const bool pi=desktop::raspberryPi();
#else
    constexpr bool pi=false;
#endif
    SDL_ShowCursor(fullscreen || pi ? SDL_DISABLE : SDL_ENABLE);
}

struct Platform {
    SDL_Window* window = nullptr;
    SDL_GLContext context = nullptr;
    ~Platform() {
        if (context) SDL_GL_DeleteContext(context);
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
    }
    void open(const Options& options) {
        if (SDL_Init(SDL_INIT_VIDEO)!=0) throw std::runtime_error(SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);
#ifdef __APPLE__
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS,SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#else
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,0);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES);
#endif
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,0);
        Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE;
        flags |= options.output.empty() ? SDL_WINDOW_ALLOW_HIGHDPI : SDL_WINDOW_HIDDEN;
        if (options.fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
        window = SDL_CreateWindow("Fireplace",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
                                  options.width,options.height,flags);
        if (!window) throw std::runtime_error(SDL_GetError());
        context = SDL_GL_CreateContext(window);
        if (!context) throw std::runtime_error(SDL_GetError());
        SDL_GL_SetSwapInterval(options.output.empty() ? 1 : 0);
        showPointer(options.fullscreen);
        if (options.output.empty()) SDL_DisableScreenSaver();
    }
};

std::string assetPath() {
    char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    std::string path(base);
    SDL_free(base);
    if (std::ifstream(path + "assets/embers.png")) return path + "assets/";
    return path + "../../assets/"; // Running directly from build/debug or build/release.
}

std::vector<std::filesystem::path> winnerSongs(const std::string& assets) {
    std::vector<std::filesystem::path> songs;
    for (int i=1; i<=4; ++i) songs.push_back(assets+"king-"+std::to_string(i)+".mp3");
    return songs;
}
std::vector<std::filesystem::path> emperorSongs(const std::string& assets) {
    std::vector<std::filesystem::path> songs;
    for (int i=1; i<=4; ++i) songs.push_back(assets+"eternal-"+std::to_string(i)+".mp3");
    return songs;
}

// A repeatable machine for snapshots. It plays up to a scene, and from there its
// clock follows the frame number.
void prepareSlot(std::optional<SlotMachine>& slot,const Options& options,const std::string& assets,const int& frames) {
    struct Script {
        std::deque<int> numbers;
        double skipped=1000;
    };
    auto script=std::make_shared<Script>();
    SlotMachine::Options demo;
    demo.random=[script](int n) {
        if (script->numbers.empty()) return 0;
        int value=script->numbers.front();
        script->numbers.pop_front();
        return value%n;
    };
    demo.clock=[script,&frames,fps=options.fps] {
        return SlotMachine::Clock::time_point{}+std::chrono::duration_cast<SlotMachine::Clock::duration>(
            std::chrono::duration<double>(script->skipped+double(frames)/fps));
    };
    // The five acts of the winner's show, and what comes after it
    constexpr const char* acts[]={"champion","crown","world","papers","finale","points"};
    auto act=std::find(std::begin(acts),std::end(acts),options.slot);
    if (act!=std::end(acts)) demo.songs=winnerSongs(assets);
    if (options.slot.rfind("triumph",0)==0) demo.anthems=emperorSongs(assets);
    slot.emplace(std::filesystem::path{},demo);
    auto wait=[&](double seconds) { script->skipped+=seconds+.001; slot->view(); }; // Safely past the change
    auto spin=[&](int field,int first,int second,int third) {
        int light=slot->view()->light;
        script->numbers={(field-light+20)%20,first,second,third,0,6,4};
        slot->spin(1|16,2);
    };
    const auto& scene=options.slot;
    constexpr int feather=0, egg=1, pan=3, sling=4;
    slot->credit(100000);
    slot->credit(23400);
    slot->open();
    slot->select(1|16,2);
    if (scene=="idle") return;
    if (scene=="party" || scene=="lastbets" || scene=="winners") {
        // Friends with accounts of their own at one table
        namespace rl=roulette;
        const int friends=scene=="winners" ? 3 : scene=="party" ? 7 : 4;
        slot->close();
        slot->personalise(true,"0");
        for (int i=0; i<friends; ++i) {
            auto who=std::to_string(i);
            slot->play(SlotMachine::Machine::Roulette,who);
            if (i) slot->credit(20000,i+1);
            slot->bet(rl::Red,100*(1+i%4*5),who);
            if (i%2) slot->bet(17,500,who);
            slot->bet(i%3 ? 8+3*i : 17,1000+100*i,who);
            slot->bet(rl::Dozen1+i%3,300,who);
        }
        if (scene=="party") return;
        if (scene=="lastbets") { slot->roll("1"); slot->roll("2"); wait(11.4); return; }
        script->numbers={17};
        for (int i=0; i<friends; ++i) slot->roll(std::to_string(i));
        wait(SlotMachine::rollSeconds+1);
        return;
    }
    if (scene=="table" || scene=="roll" || scene=="lucky") {
        namespace rl=roulette;
        slot->play(SlotMachine::Machine::Roulette);
        for (int pocket:{7,0,22,rl::doubleZero,31,18}) {
            script->numbers={pocket};
            slot->bet(rl::Red,100);
            slot->roll();
            wait(SlotMachine::rollSeconds);
        }
        for (auto [spot,amount]:{std::pair{17,500},{int(rl::Black),1000},{int(rl::Dozen2),1500},{int(rl::Column3),100},{32,5000},{int(rl::doubleZero),100}}) slot->bet(spot,amount);
        wait(9);
        if (scene=="table") return;
        script->numbers={17};
        slot->roll();
        wait(scene=="roll" ? 3 : SlotMachine::rollSeconds+1);
        return;
    }
    if (scene=="spin" || scene=="hold") {
        spin(1,egg,pan,egg);
        if (scene=="hold") wait(2.5);
        return;
    }
    if (scene=="win" || scene=="lose" || scene=="feathers" || scene=="wild" || scene=="fox" || scene=="shoo") {
        bool bare=scene=="feathers";
        spin(scene=="win" ? 12 : scene=="wild" ? 10 : scene[0]=='f' && !bare ? 15 : scene=="shoo" ? 15 : 13,
             bare ? feather : egg,bare ? feather : pan,bare ? feather : sling);
        wait(6.5);
        if (scene=="shoo") {
            wait(1.2);
            slot->shoo();
        }
        return;
    }
    // Quick games and the nonsense during a spin
    constexpr const char* odd[]={"blackout","ufo","giant","parade","parachute","disco","splats","quake"};
    if (auto found=std::find(std::begin(odd),std::end(odd),scene); found!=std::end(odd)) {
        script->numbers={1,egg,pan,egg,0,6,4,0,31,8+int(found-std::begin(odd))};
        slot->spin(1|16,2);
        return;
    }
    if (scene=="pair") {
        spin(13,egg,pan,egg);
        wait(6.5);
        return;
    }
    if (act!=std::end(acts)) {
        for (int i=0; i<36; ++i) script->numbers.push_back((i*7+i/3)%20);
        slot->trigger("winner");
        double song=slot->view()->song;
        constexpr double when[]={.05,.2,.43,.62,.82,1};
        wait(song*when[act-std::begin(acts)]+(scene=="points" ? .8 : 0));
        if (scene=="finale") slot->push(3);
        return;
    }
    constexpr const char* quick[]={"mark","ready","whack","race","finish","buckets","found","road","crossed","honk",
                                   "tower","timber","choir","sing","chop","chopped"};
    if (std::find(std::begin(quick),std::end(quick),scene)!=std::end(quick)) {
        auto start=[&](int kind) {
            int light=slot->view()->light;
            script->numbers={(33-light)%20,feather,egg,pan,0,1,3,19,31,0,kind};
            slot->spin(1|16,2);
            wait(6.5);
        };
        bool road=scene=="road" || scene=="crossed" || scene=="honk";
        bool tower=scene=="tower" || scene=="timber", choir=scene=="choir" || scene=="sing", chop=scene=="chop" || scene=="chopped";
        start(scene=="race" || scene=="finish" ? 1 : scene=="buckets" || scene=="found" ? 2 : road ? 3 : tower ? 4 : choir ? 5 : chop ? 6 : 0);
        if (scene=="mark") return;
        if (scene=="ready") { wait(1); return; }
        if (scene=="whack") script->numbers={1,1, 0,0, 0,1, 1,1, 2,1, 0,1, 1,0, 1,1, 0,1};
        else if (road) for (int i=0; i<SlotMachine::roads; ++i) script->numbers.push_back(int(1000*std::fmod((1.15+.3*i)/SlotMachine::roadPeriod[i]+1.5,1.)));
        else if (chop) script->numbers={0,4,2,1,3,0,1};
        else script->numbers={2,1,0,1,2,0,1,1,2,0,3,1,2};
        wait(3.4);
        if (scene=="whack") {
            wait(.95); slot->move(1);
            wait(.8); slot->move(2);
            wait(.8); slot->move(3);
        } else if (scene=="race") { wait(1); slot->move(2); wait(5); }
        else if (scene=="finish") { slot->move(1); wait(12); }
        else if (scene=="buckets") wait(3);
        else if (scene=="found") {
            wait(5.4);
            auto v=*slot->view();
            for (int i=0; i<4; ++i) if (i==2) slot->move(int(std::lround(v.bucket[size_t(i)])));
        } else if (tower) {
            for (int i=0; i<(scene=="tower" ? 4 : 3); ++i) for (int k=0; k<900; ++k) {
                auto v=*slot->view();
                double below=v.dropped ? v.tower[size_t(v.dropped-1)].x : 0;
                if (v.hanging && std::abs(v.swinging-below-(i==2 && scene=="timber" ? .8 : i%2 ? .25 : -.15))<.06) { slot->hop(); break; }
                wait(.01);
            }
            wait(scene=="tower" ? .9 : .55);
        } else if (chop) {
            for (int left=scene=="chop" ? 2 : 7; left && slot->view()->phase==SlotMachine::Phase::Slaughter; wait(.01)) {
                auto v=*slot->view();
                for (const auto& hen:v.herd)
                    if (hen.hit<0 && std::abs(SlotMachine::runnerAt(hen.gait,v.at+SlotMachine::chopSeconds-hen.at))<.1) { slot->hop(); --left; break; }
            }
            wait(scene=="chop" ? .3 : 1.2);
        } else if (choir) {
            wait(.85);
            if (scene=="sing") {
                wait(1.7);
                for (int lane:{2,0,1}) { slot->move(lane); wait(.3); }
                wait(3.2);
                slot->move(2);
            }
        } else {
            wait(1);
            for (int i=0; i<(scene=="crossed" ? 6 : 3); ++i) { slot->hop(); wait(.3); }
            if (scene=="crossed") wait(.6);
            if (scene=="honk") wait(1.3);
        }
        return;
    }
    if (scene=="basket" || scene=="full" || scene=="rain" || scene=="eggs") {
        // 27 games for a look at the basket, or enough to fill it
        for (int i=0; i<(scene=="basket" ? 26 : 39); ++i) {
            spin(13,feather,egg,pan);
            wait(6.6);
        }
        spin(scene=="basket" ? 12 : 13,feather,egg,pan);
        wait(6.5);
        if (scene=="basket" || scene=="full") return;
        wait(1.8);
        script->numbers.clear();
        for (int i=0; i<40; ++i) for (int n:{(i*7+i/3)%4,(i*11)%20}) script->numbers.push_back(n);
        wait(2.8);
        for (int i=0; i<(scene=="rain" ? 18 : 40); ++i) {
            auto v=*slot->view();
            slot->move(v.rain[size_t(i)].kind==SlotMachine::Rain::Rotten && i%4 ? (v.rain[size_t(i)].lane+1)%4 : i%7==5 ? 0 : v.rain[size_t(i)].lane);
            wait(v.rain[size_t(i)].at-v.at+.02);
        }
        if (scene=="eggs") wait(3);
        return;
    }
    if (scene=="hens" || scene=="wheel" || scene=="spins" || scene=="overrun" || scene=="stampede") {
        spin(13,2,2,2);
        wait(6.5);
        if (scene=="hens") return;
        // Twelve free spins, or eight in the stampede
        script->numbers={scene=="spins" ? 6 : 5,500, 0,1,3, 1,1,3, 2,2,2, 0,1,3, 4,4,3, 0,1,3, 2,1,2, 0,3,4};
        wait(1.8);
        wait(2.8);
        if (scene=="wheel" || scene=="spins") { wait(scene=="wheel" ? 6 : 13.9); return; }
        wait(SlotMachine::wheelSeconds);
        if (scene!="overrun") wait(17);
        return;
    }
    if (scene.rfind("triumph",0)==0) {
        // triumph:SONG:SECONDS
        int song=1;
        double seconds=0;
        std::sscanf(scene.c_str(),"triumph:%d:%lf",&song,&seconds);
        script->numbers={std::clamp(song,1,4)-1};
        slot->trigger("golden");
        wait(SlotMachine::hatchSeconds);
        wait(std::max(0.,triumph::revealSeconds+seconds));
        return;
    }
    bool fry=scene=="show" || scene=="intro" || scene=="fry" || scene=="crisp" || scene=="taken" || scene=="burnt" || scene=="smoke";
    bool toss=scene=="aim" || scene=="flight" || scene=="land";
    int symbol=fry ? pan : toss ? sling : egg;
    spin(13,symbol,symbol,symbol);
    wait(6.5);
    if (scene=="show") return;
    wait(1.8);
    if (scene=="intro") return;
    if (fry) script->numbers={scene=="burnt" || scene=="smoke" ? 300000 : 0};
    if (toss) script->numbers={22};
    wait(2.8);
    if (scene=="crisp") wait(11);
    if (scene=="burnt" || scene=="smoke") wait(std::log(1.8*std::pow(.300001,-1/2.6))/.15-(scene=="smoke" ? 1.8 : 0));
    if (scene=="taken") {
        wait(8.3);
        slot->take();
    }
    if (toss) slot->aim(80,48);
    if (scene=="flight" || scene=="land") {
        script->numbers={999999,0};
        slot->launch(80,48);
        if (scene=="land") wait(2.4);
    }
    if (fry || toss) return;
    slot->push(8);
    if (scene=="push") {
        for (int i=0; i<40; ++i) {
            wait(.1);
            while (slot->view()->pressure<.7) slot->push(1);
        }
        return;
    }
    if (scene=="pop") {
        wait(3);
        slot->push(14);
        return;
    }
    script->numbers={scene=="golden" ? 0 : scene=="easter" ? 1000 : scene=="boiled" ? 3000 : 9999};
    wait(9.5);
    if (scene!="hatch") wait(3.2);
}

std::filesystem::path dataDirectory() {
    auto home=std::getenv("HOME");
    if (!home || !*home) {
        auto user=getpwuid(getuid());
        if (!user) return {};
        home=user->pw_dir;
    }
    return std::filesystem::path(home)/".fireplace";
}

// Where this program lives. Ask early: Linux forgets it once an update replaces the file.
std::filesystem::path programPath() {
    std::error_code error;
#ifdef __APPLE__
    char path[4096];
    uint32_t size=sizeof path;
    if (_NSGetExecutablePath(path,&size)!=0) return {};
    auto file=std::filesystem::canonical(path,error);
#else
    auto file=std::filesystem::read_symlink("/proc/self/exe",error);
#endif
    return error ? std::filesystem::path{} : file;
}

// Continue as the program that is installed now, with the same arguments and display mode.
void startAgain(const std::filesystem::path& program,int argc,char** argv,bool fullscreen) {
    std::vector<std::string> args{program.string()};
    for (int i=1; i<argc; ++i)
        if (std::strcmp(argv[i],"--fullscreen")!=0 && std::strcmp(argv[i],"--windowed")!=0) args.push_back(argv[i]);
    args.push_back(fullscreen ? "--fullscreen" : "--windowed");
    std::vector<char*> list;
    for (auto& arg:args) list.push_back(arg.data());
    list.push_back(nullptr);
    // Libraries may have left files open or signals blocked.
    long most=std::min(sysconf(_SC_OPEN_MAX),4096L);
    for (int fd=3; fd<most; ++fd) if (int flags=fcntl(fd,F_GETFD); flags>=0) fcntl(fd,F_SETFD,flags|FD_CLOEXEC);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK,&none,nullptr);
    std::cout<<std::flush;
    execv(program.c_str(),list.data());
    throw std::runtime_error("Can't start "+program.string()+": "+std::strerror(errno));
}

// Returns true to start the installed program again.
bool run(Options& options,const std::filesystem::path& program) {
#ifdef __linux__
    desktop::initThreads();
#endif
    Platform platform;
    platform.open(options);
    SDL_Window* window = platform.window;
    auto assets=assetPath();
    Renderer renderer(assets);
    Fire fire;
    fire.setHeat(options.heat);
    // Start with an established fire.
    for (int i=0; i<90; ++i) fire.advance();
    bool snapshot = !options.output.empty();
    auto home=dataDirectory();
    bool online=!snapshot && options.port;
    // Declared in dependency order. Destruction stops the remote first, then
    // the downloader, playback and finally the libraries they all use.
    std::optional<Library> library;
    std::optional<Music> player;
    std::optional<VideoLibrary> videos;
    std::optional<VideoPlayer> video;
    std::optional<Ytdlp> ytdlp;
    std::optional<SlotMachine> slot;
    int frames = 0;
    if (!options.slot.empty()) prepareSlot(slot,options,assets,frames);
    if (online) {
        library.emplace(home.empty() ? home : home/"music",home);
        player.emplace(*library);
        if (!home.empty()) {
            // Decoding and drawing larger pictures is wasted work on the Pi.
            VideoPlayer::Options picture;
            if (armLinux) picture={1280,720,30,{}};
            videos.emplace(home/"videos",home);
            video.emplace(*videos,picture);
            Ytdlp::Options downloads;
            downloads.videos=&*videos;
            downloads.videoHeight=picture.height;
            downloads.videoFps=picture.fps;
            ytdlp.emplace(home/"yt-dlp",*library,downloads);
            SlotMachine::Options casino;
            casino.clucks=assets+"chicken.wav";
            casino.songs=winnerSongs(assets);
            casino.anthems=emperorSongs(assets);
            slot.emplace(home/"slot.tsv",casino);
        }
    }
    Music* music=player ? &*player : nullptr;
    std::optional<FireAudio> audio;
    if (!snapshot) audio.emplace(music,video ? &*video : nullptr,slot ? &*slot : nullptr);
    if (video) video->output(audio && audio->available());
    std::unique_ptr<ScreenPower> screen;
    std::optional<Autostart> autostart;
#ifdef __linux__
    if (online && desktop::raspberryPi()) {
        screen=std::make_unique<ScreenPower>(home.empty() ? home : home/"screen.conf",desktop::screenPower);
        std::filesystem::path config;
        if (auto xdg=std::getenv("XDG_CONFIG_HOME")) config=xdg;
        if (!config.is_absolute()) config=home.parent_path()/".config";
        autostart.emplace(config,program,options.port,options.loopback);
    }
#endif
    Remote remote(assets,snapshot ? 0 : options.port,fire.heat(),options.loopback,music,screen.get(),home,
                  autostart ? &*autostart : nullptr,library ? &*library : nullptr,ytdlp ? &*ytdlp : nullptr,
                  videos ? &*videos : nullptr,video ? &*video : nullptr,slot ? &*slot : nullptr,
                  {program,FIREPLACE_VERSION});
    SDL_Rect windowed{SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,options.width,options.height};
    // A Pi may start fullscreen on a panel smaller than the default window.
    SDL_Rect bounds{};
    if (options.fullscreen && SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(window),&bounds)==0 &&
        bounds.w>0 && bounds.h>0 && (windowed.w>=bounds.w || windowed.h>=bounds.h)) {
        double scale=0.9*std::min(double(bounds.w)/windowed.w,double(bounds.h)/windowed.h);
        windowed.w=int(windowed.w*scale);
        windowed.h=int(windowed.h*scale);
    }
    // The pointer disappears only after a move. Nobody may ever touch the mouse, so
    // move it when the window is new, changes or comes back from standby.
    using Steady=std::chrono::steady_clock;
    int nudges=0;
    Steady::time_point nudgeAt{};
    auto settle=[&] {
        nudges=3;
        nudgeAt=Steady::now()+std::chrono::milliseconds(500);
    };
    if (!snapshot) settle();
    auto hidePointer=[&] {
        if (!nudges || Steady::now()<nudgeAt) return;
        --nudges;
        nudgeAt=Steady::now()+std::chrono::seconds(3);
#ifdef __linux__
        if (SDL_ShowCursor(SDL_QUERY)==SDL_DISABLE) desktop::nudgePointer();
#endif
    };
    auto syncWindow=[&] {
        bool actual=SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN;
        bool desired=remote.syncWindow(actual,audio && audio->available(),
                                       audio ? audio->quietMs() : 0,audio ? audio->recoveries() : 0);
        if (desired!=actual) {
            if (desired) {
                SDL_GetWindowPosition(window,&windowed.x,&windowed.y);
                SDL_GetWindowSize(window,&windowed.w,&windowed.h);
            }
            if (SDL_SetWindowFullscreen(window,desired ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0)!=0)
                std::cerr<<"Fullscreen change failed: "<<SDL_GetError()<<'\n';
            else if (!desired) {
                // Some X11 setups leave the window at desktop dimensions.
                SDL_SetWindowSize(window,windowed.w,windowed.h);
                SDL_SetWindowPosition(window,windowed.x,windowed.y);
            }
            actual=SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN;
        }
        if (actual!=options.fullscreen) {
            showPointer(actual);
            options.fullscreen=actual;
            settle();
        }
    };
    syncWindow();
    for (auto [kind,scoops] : options.chemicals) remote.addChemical(kind,scoops);
    auto url=remote.address();
    if (!url.empty()) SDL_SetWindowTitle(window,("Fireplace  —  "+url).c_str());
    using Clock = std::chrono::steady_clock;
    Clock::time_point addressUntil{};
    auto start = Clock::now(), last = start, deadline = start;
    auto interval = std::chrono::duration_cast<Clock::duration>(
        std::chrono::duration<double>(1.0/options.fps));
    // Half a step of tolerance prevents small presentation jitter from
    // alternating between a stationary frame and a double step at 60 Hz.
    double accumulator = snapshot ? 0.0 : Fire::step * 0.5;
    for (;;) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type==SDL_QUIT) return false;
            if (event.type!=SDL_KEYDOWN) continue;
            auto key=event.key.keysym.sym;
            if (event.key.repeat && key!=SDLK_UP && key!=SDLK_DOWN && key!=SDLK_LEFT && key!=SDLK_RIGHT)
                continue;
            using Press=SlotMachine::Key;
            bool playing=slot && slot->active();
            switch (key) {
            case SDLK_ESCAPE: case SDLK_q: return false;
            case SDLK_f: case SDLK_F11: remote.toggleFullscreen(); break;
            case SDLK_w:
                if (screen && screen->asleep()) screen->power(true);
                addressUntil = Clock::now()+std::chrono::seconds(10);
                break;
            case SDLK_SPACE:
                if (playing) slot->press(Press::Main);
                else if (!video || !video->control("toggle")) remote.togglePause();
                break;
            case SDLK_s:
                // A player of the game master is not interrupted. Admins can do that on their phones.
                if (playing) { if (!slot->occupied()) slot->close(); }
                else if (slot && !(video && video->active())) {
                    if (screen && screen->asleep()) screen->power(true);
                    slot->open();
                }
                break;
            case SDLK_LEFT: if (playing) slot->press(Press::Left); break;
            case SDLK_RIGHT: if (playing) slot->press(Press::Right); break;
            case SDLK_v: if (video) video->control("stop"); break;
            case SDLK_UP: if (!playing || !slot->press(Press::Up)) remote.changeHeat(10); break;
            case SDLK_DOWN: if (!playing || !slot->press(Press::Down)) remote.changeHeat(-10); break;
            case SDLK_1: case SDLK_2: case SDLK_3: case SDLK_4: case SDLK_5:
                if (playing) slot->digit(int(key-SDLK_1));
                else remote.addChemical(int(key-SDLK_1));
                break;
            case SDLK_c: remote.clearChemicals(); break;
            case SDLK_r:
                try { renderer.reload(); }
                catch (const std::exception& e) { std::cerr << e.what() << '\n'; }
                break;
            default: break;
            }
        }
        if (remote.restarting()) return true;
        syncWindow();
        auto state=remote.state();
        bool watching=video && video->active();
        auto game=slot && !watching ? slot->view() : std::nullopt;
        if (audio) audio->set(watching || game ? 0 : state.crackleActivity(),state.volume);
        int width, height;
        SDL_GL_GetDrawableSize(window,&width,&height);
        if ((screen && screen->asleep()) || width<=0 || height<=0 || (SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED)) {
            SDL_Delay(80);
            last = Clock::now();
            settle();
            continue;
        }
        hidePointer();
        auto now = Clock::now();
        double dt = std::chrono::duration<double>(now-last).count();
        last = now;
        if (now<addressUntil && state.pin.empty())
            state.pin=url.empty() ? "Remote off" : url;
        if (!state.pin.empty() && state.pin.size()==6) state.pin.insert(3," ");
        // The fire stays on screen until the first picture is ready.
        auto picture=watching ? video->frame() : nullptr;
        // The chicken fries over the real fire, if there is one.
        bool frying=game && game->party==SlotMachine::Party::Fry &&
            (game->phase==SlotMachine::Phase::Fry || game->phase==SlotMachine::Phase::Prize) &&
            state.burn.power && !state.paused && state.burn.level()>0.05f;
        if (frying) {
            state.heat=game->phase==SlotMachine::Phase::Fry ? std::min(140,75+int(game->multiplier*9)) : 70;
            state.brightness=100;
            state.flames=state.embers=state.smoke={};
        }
        if (!game && slot && slot->celebrate()) remote.addChemical(Chemistry::find("sodium"),5);
        fire.setHeat(state.heat*0.01f);
        fire.setBurn(state.burn);
        fire.setChemistry(state.chemistry);
        fire.setSparks(state.sparks*0.01f*state.burn.level());
        if (state.burn.power && !state.paused && !picture && (!game || frying)) {
            if (snapshot) accumulator += frames ? 1.0/options.fps : 0.0;
            // Avoid catching up an entire debugger stop after continuing.
            else accumulator += std::min(dt,std::max(0.1,1.5/options.fps))*state.speed*0.01;
            while (accumulator + 1e-10 >= Fire::step) {
                fire.advance();
                accumulator -= Fire::step;
            }
        }
        if (picture) renderer.drawVideo(*picture,width,height,state.pin);
        else if (game) {
            if (frying) {
                auto behind=state;
                behind.pin.clear();
                renderer.draw(fire,width,height,options.maxWidth,behind);
            }
            renderer.drawSlot(*game,width,height,options.maxWidth,state.pin,frying);
        }
        else renderer.draw(fire,width,height,options.maxWidth,state);
        if (!snapshot) SDL_GL_SwapWindow(window);
        if (++frames == options.frames) {
            if (snapshot) renderer.saveFrame(options.output,width,height);
            double seconds = std::chrono::duration<double>(Clock::now()-start).count();
            std::cout << width << "x" << height << " - " << frames << " frames in "
                      << seconds << " s";
            if (!snapshot) std::cout << " (" << frames/seconds << " fps)";
            std::cout << '\n';
            return false;
        }
        if (!snapshot) {
            deadline += interval;
            if (deadline < Clock::now()-interval) deadline = Clock::now();
            std::this_thread::sleep_until(deadline);
        }
    }
}
} // namespace

int main(int argc, char** argv) {
    try {
        auto program=programPath();
        auto options=parse(argc,argv);
        if (run(options,program)) startAgain(program,argc,argv,options.fullscreen);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Fireplace: " << error.what() << '\n';
        return 1;
    }
}
