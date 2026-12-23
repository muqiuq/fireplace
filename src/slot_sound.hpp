#pragma once

#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <vector>

// The slot machine's sounds: calculated voices and tunes, plus recorded chickens.
namespace slotsound {
constexpr int sampleRate=48000;
using Time=std::chrono::steady_clock::time_point;

enum Id {
    TickA, TickB, TickC, Whirr, Clack, Win, Cherry, Munch, Trombone, Sniff, Siren, Slam, Spa, Sizzle, Rise, Heart, Foomp,
    Ding, March, Stretch, Twang, Fall, Splat, Rustle, Squelch, Boing, Crash, Church, Plane, Drums, Strain, Pop, Plop,
    Choir, Fanfare, Alarm, Frenzy, Scramble,
    Gallop, Shuffle, Traffic, Honk, Bonk, Whoosh, Ufo, PowerDown, Bok, BokBok, Boook, Cluck, Cackle, Panic, Crowd, Crow, Chatter, Count
};
// Everything in one group can be stopped together. Loops always need that.
enum Group { Free, Reels, Tease, Tune, Scene };

struct Cue {
    int sound=-1;                   // -1 stops the group
    Time at{};
    float gain=1;
    double rate=1;                  // Playback speed, and with it the pitch
    double slide=0, swell=0;        // Octaves and doublings of the volume per second
    bool loop=false;
    Group group=Free;
};

struct Clip {
    std::vector<float> data;
    double rate=1;                  // Clip samples per output sample
};

class Library {
public:
    explicit Library(const std::filesystem::path& clucks);
    const Clip& operator[](int id) const { return clips[size_t(id)]; }
private:
    std::array<Clip,Count> clips;
    void record(const std::filesystem::path& file);
};

// Plays cues at their time. Used by the audio callback only and never allocates.
class Mixer {
public:
    void add(const Cue& cue);
    // Forget everything that waits and fade out what is playing.
    void stop();
    // Adds one block and scales what is already there by `behind`.
    void mix(float* stereo,int frames,const Library& library,Time now,float level,float behind);
    // Nothing to play, and the music behind is back at its full volume.
    bool silent() const { return gain<0.0001f && duck==1; }
private:
    struct Voice {
        const Clip* clip=nullptr;
        double position=0, rate=1, slide=1;
        float gain=0, swell=1, fade=1, fading=1;
        int delay=0;
        bool loop=false;
        Group group=Free;
    };
    std::array<Voice,28> voices{};
    std::array<Cue,256> waiting{};
    int count=0;
    // The callback's own clock. It follows the real one without its jitter.
    Time cursor{};
    float gain=0, duck=1;
};
}
