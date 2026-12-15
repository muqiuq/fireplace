#include "audio.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

void check(bool condition,const char* message) {
    if (!condition) throw std::runtime_error(message);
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
    SDL_Quit();
    std::cout<<"Crackle audio tests passed.\n";
}
