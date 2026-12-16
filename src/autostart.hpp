#pragma once

#include <filesystem>
#include <optional>
#include <string>

// One XDG desktop login entry for the user running Fireplace on the Pi.
class Autostart {
public:
    Autostart(const std::filesystem::path& config,const std::filesystem::path& executable,
              int port,bool loopback);
    // A missing value means the entry is inaccessible or belongs to someone else.
    std::optional<bool> enabled() const;
    bool set(bool on) const;
private:
    std::filesystem::path file;
    std::string entry;
};
