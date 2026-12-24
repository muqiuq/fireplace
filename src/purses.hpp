#pragma once

#include <iosfwd>
#include <set>
#include <string>
#include <vector>

// A purse of play money. It belongs to one browser, or to several that were linked. Their
// keys belong to the pairings and never leave this computer. Phones only see the number and
// the name.
struct Purse {
    int id=0;
    std::vector<std::string> keys;
    std::string name;
    int balance=0;
    int pending=0;                                  // A prize while the ball still rolls
    long long games=0, played=0, won=0;
    bool owns(const std::string& key) const;
};

// Credits that left the fireplace as a code. Open until the other system has agreed.
struct Voucher {
    int purse=0;
    std::string code, date;
    int amount=0;
    bool open=true;
};

struct Purses {
    bool personal=false;                            // Everybody plays with their own purse
    int player=0;                                   // Whose money is in the slot machine, or 0
    std::vector<Purse> all;
    std::vector<Voucher> vouchers;                  // The oldest first
    std::set<std::string> apart;                    // Admins' browsers that keep a purse of their own
    int serial=-1;                                  // Of the last code, or -1

    static constexpr const char* admin="admin";     // The key that all other admins' browsers share
    static constexpr size_t plenty=100;             // From here on, new ones replace old empty ones
    static constexpr int nameLimit=20;
    static constexpr size_t memory=200;             // Vouchers to remember
    Purse* find(int id);
    const Purse* find(int id) const;
    Purse* find(const std::string& key);
    const Purse* find(const std::string& key) const;
    // Finds the purse of this browser, or makes one with a funny name.
    Purse& enroll(const std::string& key);
    void remove(int id);
    // Everything in `from` moves to `into`: browsers, money, history and codes.
    void fuse(int from,int into);
    // This browser has no purse any more. The purse stays, even without a browser.
    void detach(const std::string& key);
    // Nothing would be lost without it.
    bool blank(const Purse& purse) const;
    Voucher* waiting(int id);
    const Voucher* waiting(int id) const;
    // Forgets the oldest ones that are paid.
    void trim();
    // Lines for the machine's file. Unknown and damaged lines are left out.
    void write(std::ostream& out) const;
    void read(std::istream& in,int limit);
};
