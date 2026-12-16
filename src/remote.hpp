#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include "messages.hpp"
#include "burn.hpp"

class Music;
class ScreenPower;

struct DisplayState {
    Burn burn;
    int heat = 100, speed = 100, brightness = 100, sparks = 100;
    int crackle = 16, volume = 22;
    bool fullscreen = false, audioAvailable = false;
    bool paused = false;
    std::string pin;
    Caption flames, embers, smoke;
};

// The HTTP workers only touch the shared model. All drawing stays on SDL's
// main thread. A zero port leaves the keyboard controls available offline.
class Remote {
public:
    Remote(const std::string& assets, int port, float heat, bool loopback = false,
           Music* music = nullptr, ScreenPower* screen = nullptr,
           const std::filesystem::path& home = {});
    ~Remote();
    DisplayState state();
    void changeHeat(int delta);
    void togglePause();
    void toggleFullscreen();
    bool syncWindow(bool fullscreen,bool audioAvailable);
    std::string address() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
