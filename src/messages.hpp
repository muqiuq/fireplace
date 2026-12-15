#pragma once

#include <cstdint>
#include <string>
#include <vector>

enum class Effect { Plain, Flames, Embers, Smoke };

struct MessageSchedule {
    int seconds = 0, frequency = 100, appearances = 1;
    MessageSchedule() = default;
    MessageSchedule(int duration, int percent, Effect effect, int characters);
    struct Window { float elapsed = 0, remaining = 0; };
    Window at(double elapsed) const;
};

struct Caption {
    std::string message;
    float elapsed = 0, remaining = 0;
};

struct Message {
    int id, owner;
    std::string text;
    Effect effect;
    MessageSchedule schedule;
    bool paused=false, playing=false, gap=false;
    int turn=0, turnsPerAppearance;
    double elapsed=0, shownSince=0;
    std::uint64_t ticket=0;

    Message(int id,int owner,std::string text,Effect effect,int characters,int seconds,int frequency);
    double boundary() const;
    const char* status() const;
};

// Each effect has its own place on the fire. Within one effect only the
// current message and messages between appearances spend their timers.
class Messages {
public:
    static constexpr size_t limit=32;
    std::vector<Message> items;
    Message* find(int id);
    void put(Message message);
    void remove(int id);
    void pause(Message& message,bool paused);
    void advance(double seconds);
    Caption caption(Effect effect) const;
private:
    std::uint64_t nextTicket=1;
    void run(Effect effect,double seconds);
};
