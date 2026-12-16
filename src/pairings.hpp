#pragma once

#include <filesystem>
#include <string>

// The browser holds a random secret. Only its SHA-256 digest appears on disk.
// A file per browser lets concurrent Fireplace instances share revocations.
class Pairings {
public:
    explicit Pairings(std::filesystem::path home);
    bool remember(const std::string& secret) const;
    std::string identify(const std::string& secret) const;
    bool revoke(const std::string& digest) const;
private:
    std::filesystem::path folder;
};
