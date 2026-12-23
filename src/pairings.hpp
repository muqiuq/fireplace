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

// An optional four-digit PIN protects a few controls. The file "admin" holds a random
// salt and the salted digest of the PIN. A paired browser becomes an admin when its
// pairing file holds the same salt, so a new PIN ends every older admin login.
class Admins {
public:
    explicit Admins(const std::filesystem::path& home);
    static bool valid(const std::string& pin);
    // Also true for a damaged file. It protects until somebody deletes it.
    bool active() const;
    bool matches(const std::string& pin) const;
    bool activate(const std::string& pin,const std::string& salt) const;
    bool deactivate() const;
    // The current login, or empty.
    std::string ticket() const;
    bool enter(const std::string& pairing,bool in) const;
    bool includes(const std::string& pairing) const;
private:
    std::filesystem::path file, folder;
};
