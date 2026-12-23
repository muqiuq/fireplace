#pragma once

#include <iosfwd>
#include <string>
#include <vector>

// One purse of play money for every browser. The key belongs to its pairing and never
// leaves this computer. Phones only see the number and the name.
struct Purse {
    int id=0;
    std::string key, name;
    int balance=0;
    long long games=0, played=0, won=0;
};

// Credits that left the fireplace as a code. Open until the other system has agreed.
struct Voucher {
    std::string key, code, date;                    // The key of the purse, as above
    int amount=0;
    bool open=true;
};

struct Purses {
    bool personal=false;                            // Everybody plays with their own purse
    int player=0;                                   // Whose money is in the machine, or 0
    std::vector<Purse> all;
    std::vector<Voucher> vouchers;                  // The oldest first
    int serial=-1;                                  // Of the last code, or -1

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
    Voucher* waiting(const std::string& key);
    const Voucher* waiting(const std::string& key) const;
    // Forgets the oldest ones that are paid.
    void trim();
    // Lines for the machine's file. Unknown and damaged lines are left out.
    void write(std::ostream& out) const;
    void read(std::istream& in,int limit);
};
