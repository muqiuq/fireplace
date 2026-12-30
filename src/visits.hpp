#pragma once

#include <chrono>
#include <iosfwd>
#include <string>
#include <vector>

#include "unit.hpp"

// The controller mode. Another program, the game master, sends the players and books every bet
// and every win. Its side of the agreement is in docs/development.md.

// Somebody whom the game master has sent. A visit ends with the seat, and never survives a restart.
struct Visit {
    using Clock=std::chrono::steady_clock;
    struct Link { std::string code; Clock::time_point until; };
    std::string id;                                 // From the game master, and the key of the purse
    int purse=0;                                    // Holds the name and the balance for the page
    bool roulette=false;
    Unit unit;
    std::string back;                               // Where the player came from
    bool ending=false;                              // After the running game
    Clock::time_point touched{};                    // The last tap
    std::string notice;                             // Why the last bet did not count
    int notices=0;                                  // Changes with every notice
    std::vector<Link> links;                        // One-time codes for phones
    std::vector<std::string> keys;                  // Digests of the cookies they were exchanged for
    static constexpr size_t phones=20;              // The oldest ones have to go
};

// What one player has staked in one game. It is forgotten when the game master has settled it.
struct Wager {
    enum class State { Asked, Accepted, Running, Finished, Void };
    std::string id, visit, name;
    bool roulette=false;
    State state=State::Asked;
    int bet=0;
    int win=0;                                      // Until it is finished: what it pays if it is interrupted
    std::string on, result;                         // "lemon, bell" or "red, 17", and "lemon" or "17"
    bool written=false;                             // The end is on the disk, so it may be told
    // What the game master may know by now
    State told() const { return state==State::Finished && !written ? State::Running : state; }
    static const char* name_of(State state);
};

namespace visits {
// Lines for the file. Only games that have started are worth keeping.
void write(std::ostream& out,const std::vector<Wager>& all);
// After a restart nobody can play a running game to its end, so it is over.
void read(std::istream& in,std::vector<Wager>& all,Unit& unit);
// Random hexadecimal digits from the operating system
std::string secret(int digits);
bool uuid(const std::string& text);
// A complete http or https address without anything that doesn't belong into a link
bool address(const std::string& text);
}
