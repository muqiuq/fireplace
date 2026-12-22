#include "fire.hpp"
#include "audio.hpp"
#include "library.hpp"
#include "autostart.hpp"
#include "music.hpp"
#include "renderer.hpp"
#include "screen.hpp"
#include "video.hpp"
#include "video_library.hpp"
#include "ytdlp.hpp"

#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <pwd.h>
#include <unistd.h>
#include <iostream>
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
    std::string output;
    std::vector<std::pair<int,int>> chemicals;
};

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
  --frames N            Exit after N frames and print performance
  --snapshot FILE.png   Render offscreen at window size and save the last frame
  --version             Print the app version and exit
  --help                Show this text
Keys: W show remote URL, F fullscreen, Space pause, Up/Down heat, 1-5 flame colors,
      C clean up colors, V close video, R reload shader, Q/Esc quit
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
        } else if (key=="--version") {
            std::cout << "Fireplace " << FIREPLACE_VERSION << '\n';
            std::exit(0);
        } else if (key=="--help" || key=="-h") {
            help();
            std::exit(0);
        } else throw std::runtime_error("Unknown option "+key);
    }
    if (!o.output.empty()) {
        o.fullscreen = false;
        if (!o.frames) o.frames = 1;
    }
    return o;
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
        SDL_ShowCursor(options.fullscreen ? SDL_DISABLE : SDL_ENABLE);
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

std::filesystem::path dataDirectory() {
    auto home=std::getenv("HOME");
    if (!home || !*home) {
        auto user=getpwuid(getuid());
        if (!user) return {};
        home=user->pw_dir;
    }
    return std::filesystem::path(home)/".fireplace";
}

void run(Options options) {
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
        }
    }
    Music* music=player ? &*player : nullptr;
    std::optional<FireAudio> audio;
    if (!snapshot) audio.emplace(music,video ? &*video : nullptr);
    if (video) video->output(audio && audio->available());
    std::unique_ptr<ScreenPower> screen;
    std::optional<Autostart> autostart;
#ifdef __linux__
    if (online && desktop::raspberryPi()) {
        screen=std::make_unique<ScreenPower>(home.empty() ? home : home/"screen.conf",desktop::screenPower);
        std::filesystem::path config;
        if (auto xdg=std::getenv("XDG_CONFIG_HOME")) config=xdg;
        if (!config.is_absolute()) config=home.parent_path()/".config";
        std::error_code error;
        auto executable=std::filesystem::read_symlink("/proc/self/exe",error);
        autostart.emplace(config,executable,options.port,options.loopback);
    }
#endif
    Remote remote(assets,snapshot ? 0 : options.port,fire.heat(),options.loopback,music,screen.get(),home,
                  autostart ? &*autostart : nullptr,library ? &*library : nullptr,ytdlp ? &*ytdlp : nullptr,
                  videos ? &*videos : nullptr,video ? &*video : nullptr);
    SDL_Rect windowed{SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,options.width,options.height};
    // A Pi may start fullscreen on a panel smaller than the default window.
    SDL_Rect bounds{};
    if (options.fullscreen && SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(window),&bounds)==0 &&
        bounds.w>0 && bounds.h>0 && (windowed.w>=bounds.w || windowed.h>=bounds.h)) {
        double scale=0.9*std::min(double(bounds.w)/windowed.w,double(bounds.h)/windowed.h);
        windowed.w=int(windowed.w*scale);
        windowed.h=int(windowed.h*scale);
    }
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
            SDL_ShowCursor(actual ? SDL_DISABLE : SDL_ENABLE);
            options.fullscreen=actual;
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
    int frames = 0;
    for (;;) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type==SDL_QUIT) return;
            if (event.type!=SDL_KEYDOWN) continue;
            if (event.key.repeat && event.key.keysym.sym!=SDLK_UP && event.key.keysym.sym!=SDLK_DOWN)
                continue;
            switch (event.key.keysym.sym) {
            case SDLK_ESCAPE: case SDLK_q: return;
            case SDLK_f: case SDLK_F11: remote.toggleFullscreen(); break;
            case SDLK_w:
                if (screen && screen->asleep()) screen->power(true);
                addressUntil = Clock::now()+std::chrono::seconds(10);
                break;
            case SDLK_SPACE:
                if (!video || !video->control("toggle")) remote.togglePause();
                break;
            case SDLK_v: if (video) video->control("stop"); break;
            case SDLK_UP: remote.changeHeat(10); break;
            case SDLK_DOWN: remote.changeHeat(-10); break;
            case SDLK_1: case SDLK_2: case SDLK_3: case SDLK_4: case SDLK_5:
                remote.addChemical(int(event.key.keysym.sym-SDLK_1));
                break;
            case SDLK_c: remote.clearChemicals(); break;
            case SDLK_r:
                try { renderer.reload(); }
                catch (const std::exception& e) { std::cerr << e.what() << '\n'; }
                break;
            default: break;
            }
        }
        syncWindow();
        auto state=remote.state();
        bool watching=video && video->active();
        if (audio) audio->set(watching ? 0 : state.crackleActivity(),state.volume);
        int width, height;
        SDL_GL_GetDrawableSize(window,&width,&height);
        if ((screen && screen->asleep()) || width<=0 || height<=0 || (SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED)) {
            SDL_Delay(80);
            last = Clock::now();
            continue;
        }
        auto now = Clock::now();
        double dt = std::chrono::duration<double>(now-last).count();
        last = now;
        if (now<addressUntil && state.pin.empty())
            state.pin=url.empty() ? "Remote off" : url;
        if (!state.pin.empty() && state.pin.size()==6) state.pin.insert(3," ");
        // The fire stays on screen until the first picture is ready.
        auto picture=watching ? video->frame() : nullptr;
        fire.setHeat(state.heat*0.01f);
        fire.setBurn(state.burn);
        fire.setChemistry(state.chemistry);
        fire.setSparks(state.sparks*0.01f*state.burn.level());
        if (state.burn.power && !state.paused && !picture) {
            if (snapshot) accumulator += frames ? 1.0/options.fps : 0.0;
            // Avoid catching up an entire debugger stop after continuing.
            else accumulator += std::min(dt,std::max(0.1,1.5/options.fps))*state.speed*0.01;
            while (accumulator + 1e-10 >= Fire::step) {
                fire.advance();
                accumulator -= Fire::step;
            }
        }
        if (picture) renderer.drawVideo(*picture,width,height,state.pin);
        else renderer.draw(fire,width,height,options.maxWidth,state);
        if (!snapshot) SDL_GL_SwapWindow(window);
        if (++frames == options.frames) {
            if (snapshot) renderer.saveFrame(options.output,width,height);
            double seconds = std::chrono::duration<double>(Clock::now()-start).count();
            std::cout << width << "x" << height << " - " << frames << " frames in "
                      << seconds << " s";
            if (!snapshot) std::cout << " (" << frames/seconds << " fps)";
            std::cout << '\n';
            return;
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
        run(parse(argc,argv));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Fireplace: " << error.what() << '\n';
        return 1;
    }
}
