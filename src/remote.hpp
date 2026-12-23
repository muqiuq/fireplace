#pragma once

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>

#include "messages.hpp"
#include "burn.hpp"
#include "chemistry.hpp"

class Music;
class ScreenPower;
class Autostart;
class Library;
class Ytdlp;
class VideoLibrary;
class VideoPlayer;
class SlotMachine;

// The executable to start again after an update. An empty path rules that out.
struct Program {
    std::filesystem::path path;
    std::string version;
};

struct DisplayState {
    Burn burn;
    Chemistry chemistry;
    int heat = 100, speed = 100, brightness = 100, sparks = 100;
    int crackle = 16, volume = 22;
    bool fullscreen = false, audioAvailable = false;
    bool paused = false;
    std::string pin;
    Caption flames, embers, smoke;

    int crackleActivity() const {
        if (paused || !burn.power || burn.fuel<=0 || !crackle) return 0;
        // A dying fire should get quieter without rounding down to mute.
        return std::max(1,int(crackle*std::sqrt(burn.level())));
    }
};

// The HTTP workers only touch the shared model. All drawing stays on SDL's
// main thread. A zero port leaves the keyboard controls available offline.
class Remote {
public:
    Remote(const std::string& assets, int port, float heat, bool loopback = false,
           Music* music = nullptr, ScreenPower* screen = nullptr,
           const std::filesystem::path& home = {},const Autostart* autostart = nullptr,
           Library* library = nullptr,Ytdlp* ytdlp = nullptr,
           VideoLibrary* videos = nullptr,VideoPlayer* video = nullptr,
           SlotMachine* slot = nullptr,Program program = {});
    ~Remote();
    DisplayState state();
    void changeHeat(int delta);
    void togglePause();
    void toggleFullscreen();
    // Returns the scoops that fit. Zero when the fire is off or the coals are full.
    int addChemical(int kind,int scoops=1);
    void clearChemicals();
    bool syncWindow(bool fullscreen,bool audioAvailable,int quietMs=0,unsigned recoveries=0);
    std::string address() const;
    // True once somebody has asked for a restart and received the answer.
    bool restarting() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
