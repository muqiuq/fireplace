#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

struct ScreenSchedule {
    bool enabled=false;
    int on=7*60, off=23*60;

    bool activeAt(int minute) const {
        return on<off ? minute>=on && minute<off : minute>=on || minute<off;
    }
    static int parse(const std::string& time);
    static std::string format(int minute);
};

// A device reads the current power state, optionally setting it first.
// An empty result means the desktop could not report the display's state.
class ScreenPower {
public:
    using Device=std::function<std::optional<bool>(std::optional<bool>)>;
    using Clock=std::function<int()>;
    ScreenPower(std::filesystem::path file,Device device,Clock clock={});
    ~ScreenPower();
    void power(bool on);
    bool configure(ScreenSchedule schedule);
    void pairing(bool visible);
    std::string status();
    bool asleep() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

#ifdef __linux__
namespace desktop {
    bool raspberryPi();
    void initThreads();
    std::optional<bool> screenPower(std::optional<bool> requested);
    // Move the pointer one step and back. A Wayland desktop asks the window below
    // for a cursor only when the pointer moves, so until then it shows its own.
    void nudgePointer();
}
#endif
