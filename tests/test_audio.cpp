#include "audio.hpp"
#include "music.hpp"
#include <cstdlib>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

void check(bool condition,const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void checkMusic() {
    // 350 ms mono 44.1 kHz sine, converted to the shared 48 kHz stereo output.
    auto dir=(std::filesystem::temp_directory_path()/"fireplace-audio-XXXXXX").string();
    check(mkdtemp(dir.data())!=nullptr,"test directory");
    struct Cleanup {
        std::string path;
        ~Cleanup() { std::filesystem::remove_all(path); }
    } cleanup{dir};
    for (auto name:{"a.mp3","b.mp3"})
        std::filesystem::copy_file("tests/tone.mp3",std::filesystem::path(dir)/name);
    Music music(dir);
    auto has=[&](const char* value){return music.status().find(value)!=std::string::npos;};
    auto render=[&] {
        std::array<float,1024> buffer{};
        music.mix(buffer.data(),512);
        float peak=0;
        for (float s:buffer) peak=std::max(peak,std::abs(s));
        SDL_Delay(1);
        return peak;
    };
    check(!render() && has(R"("playing":0)"),"silent music startup");
    music.control("repeat","one");
    music.control("play","");
    int audible=0;
    for (int n=0;n<300 && audible<80;++n) if (render()>0.001f) ++audible;
    check(audible==80 && has(R"("track":"a.mp3")"),"decode and repeat one");
    music.control("pause","");
    check(!render() && has(R"("paused":1)"),"pause music");
    music.volume(0);
    music.control("play","");
    for (int i=0;i<10;++i) check(!render(),"music mute");
    music.volume(100);
    music.control("repeat","all");
    music.control("next","");
    check(has(R"("track":"b.mp3")"),"next song");
    for (int n=0;n<200 && has(R"("track":"b.mp3")");++n) render();
    check(has(R"("track":"a.mp3")") && has(R"("playing":1)"),"repeat all wraps");
    music.control("repeat","off");
    for (int n=0;n<300 && has(R"("playing":1)");++n) render();
    check(has(R"("playing":0)") && has(R"("failed":0)"),"stop at playlist end");
    FireAudio device(&music);
    music.control("play","");
    for (int n=0;n<150 && has(R"("playing":1)");++n) SDL_Delay(10);
    check(has(R"("playing":0)"),"SDL callback consumes music even with no crackle");
}

int main() {
    // Compare identical random streams, independently of the SDL device.
    Crackle quiet(876), loud(876), busy(876);
    constexpr int frames=480;
    std::array<float,frames*2> a{}, b{}, c{};
    int sparse=0, dense=0;
    float peak=0;
    double filtered=0, lowEnergy=0, totalEnergy=0;
    bool stereo=false;
    for (int n=0;n<3000;++n) {
        quiet.render(a.data(),frames,16,22);
        loud.render(b.data(),frames,16,44);
        busy.render(c.data(),frames,100,100);
        sparse+=std::any_of(a.begin(),a.end(),[](float s){return std::abs(s)>0.001f;});
        dense+=std::any_of(c.begin(),c.end(),[](float s){return std::abs(s)>0.001f;});
        for (int i=0;i<frames*2;++i) {
            check(std::abs(a[i]*2-b[i])<1e-5f,"volume changed the timing");
            check(std::abs(c[i])<1,"invalid output or clipping");
            // Compare bass and low mids against total energy across many
            // bursts. A pronounced woody knock dominated the original mix.
            if (i%2==0) {
                filtered+=0.107*(c[i]-filtered); // ~850 Hz at 48 kHz
                lowEnergy+=filtered*filtered;
                totalEnergy+=c[i]*c[i];
            }
            peak=std::max(peak,std::abs(a[i]));
            if (i%2 && a[i]!=a[i-1]) stereo=true;
        }
    }
    check(stereo && peak>0.005f && peak<0.18f,"default stereo level");
    check(lowEnergy<0.25*totalEnergy,"excessive low resonance");
    check(sparse>0 && sparse<450 && dense>sparse*3,"crackle activity");
    for (int i=0;i<20;++i) {
        quiet.render(a.data(),frames,0,100);
        busy.render(c.data(),frames,100,0);
    }
    for (int i=0;i<frames*2;++i) check(a[i]==0 && c[i]==0,"mute or pause leaked sound");

    check(SDL_Init(0)==0,"SDL startup");
    {
        FireAudio player;
        check(player.available(),"dummy audio output");
        player.set(100,100);
        SDL_Delay(160);
        player.set(0,0);
        SDL_Delay(90);
    }
    checkMusic();
    SDL_Quit();
    std::cout<<"Crackle and music tests passed.\n";
}
