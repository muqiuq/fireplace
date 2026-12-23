#pragma once

#include <SDL.h>
#include <array>
#include <atomic>
#include <cstdint>

class Crackle {
public:
    static constexpr int sampleRate=48000;
    explicit Crackle(std::uint32_t seed) : randomState(seed ? seed : 1) {}
    // Interleaved stereo. Returns true if the generator had to be reset.
    bool render(float* output,int frames,int activity,int volume);
    int quietMs() const { return quietFrames/(sampleRate/1000); }
private:
    friend struct CrackleTest;
    struct Grain {
        int delay=0, age=0, length=0;
        float left=0, right=0;
        float rise=0, decay=0, envelope=1;
        float low=0, mid=0, high=0, cutoff=0, highpass=0;
    };
    std::array<Grain,48> grains{};
    std::uint32_t randomState;
    float gain=0;
    double untilBurst=0;
    int quietFrames=0;
    double quietFraction=0;
    float random();
    void burst();
};

class Music;
class VideoPlayer;
class SlotMachine;

class FireAudio {
public:
    // Music waits at its position while a video is open. The slot machine plays
    // over it, and for its own songs the music waits as well.
    explicit FireAudio(Music* music=nullptr,VideoPlayer* video=nullptr,SlotMachine* slot=nullptr);
    ~FireAudio();
    FireAudio(const FireAudio&)=delete;
    FireAudio& operator=(const FireAudio&)=delete;
    bool available() const { return device!=0; }
    int quietMs() const { return quiet.load(std::memory_order_relaxed); }
    unsigned recoveries() const { return resets.load(std::memory_order_relaxed); }
    void set(int activity,int volume);
private:
    friend struct CrackleTest;
    static void SDLCALL mix(void* userdata,Uint8* bytes,int length);
    SDL_AudioDeviceID device=0;
    Music* music;
    VideoPlayer* video;
    SlotMachine* slot;
    Crackle crackle;
    std::atomic<int> activity{0}, volume{0};
    std::atomic<int> quiet{0};
    std::atomic<unsigned> resets{0};
};
