#pragma once

#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// The slot machine's sounds: calculated voices and tunes, recorded chickens, and the songs for the winner.
namespace slotsound {
constexpr int sampleRate=48000;
using Time=std::chrono::steady_clock::time_point;

enum Id {
    TickA, TickB, TickC, Whirr, Clack, Win, Cherry, Munch, Trombone, Sniff, Siren, Slam, Spa, Sizzle, Rise, Heart, Foomp,
    Ding, March, Stretch, Twang, Fall, Splat, Rustle, Squelch, Boing, Crash, Church, Plane, Drums, Strain, Pop, Plop,
    Choir, Fanfare, Alarm, Frenzy, Scramble,
    Gallop, Shuffle, Traffic, Honk, Bonk, Whoosh, Ufo, PowerDown, Sing, Bok, BokBok, Boook, Cluck, Cackle, Panic, Crowd, Crow, Chatter,
    Songs, Count=Songs+8            // Up to eight songs of both kinds
};
// Everything in one group can be stopped together. Loops always need that.
enum Group { Free, Reels, Tease, Tune, Scene, Song };
// Songs for the winner of an overrun, and for the golden egg.
enum class Set { King, Emperor };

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
    std::vector<float> right;       // Empty for one channel
    double rate=1;                  // Clip samples per output sample
};

class Library {
public:
    // Songs that can't be read are left out.
    explicit Library(const std::filesystem::path& clucks,const std::vector<std::filesystem::path>& kings={},
                     const std::vector<std::filesystem::path>& emperors={});
    const Clip& operator[](int id) const { return clips[size_t(id)]; }
    int songs(Set set=Set::King) const { return int(of(set).size()); }
    int sound(int song,Set set=Set::King) const { return of(set)[size_t(song)].clip; }
    // Its place in the list that the constructor got.
    int number(int song,Set set=Set::King) const { return of(set)[size_t(song)].number; }
    double songSeconds(int song,Set set=Set::King) const { return double(clips[size_t(sound(song,set))].data.size())/sampleRate; }
    // How hard the drums hit at this moment of a song, from 0 to 1.
    float beat(int song,double seconds,Set set=Set::King) const;
private:
    std::array<Clip,Count> clips;
    struct Music { int clip=0, number=0; std::vector<float> beat; };    // 50 values a second
    std::array<std::vector<Music>,2> music;
    const std::vector<Music>& of(Set set) const { return music[size_t(set)]; }
    static bool decode(const std::filesystem::path& file,Clip& clip,std::vector<float>& beat);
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
    // Nobody hears what is behind.
    bool hushed() const { return duck<0.02f; }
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
