#include "audio.hpp"
#include "music.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>

float Crackle::random() {
    randomState^=randomState<<13;
    randomState^=randomState>>17;
    randomState^=randomState<<5;
    return float(randomState>>8)/16777216.0f;
}

void Crackle::burst() {
    // A patch of embers fizzes briefly. Scatter fine ticks across it,
    // with a soft onset and no single loud strike at the front.
    float pan=0.25f+0.5f*random();
    float strength=0.38f+0.28f*random();
    float span=0.38f+0.61f*random();
    int ticks=7+int(11*random());
    int n=0;
    for (auto& g:grains) {
        if (g.age<g.length) continue;
        g={};
        bool fizz=n==0;
        float t=fizz ? 0 : 0.04f+0.96f*random();
        float level=fizz ? 0.072f : (0.19f+0.55f*random()*random())*(0.56f+1.76f*t*(1-t));
        float p=pan+0.16f*(random()-0.5f);
        g.left=strength*level*std::sqrt(1-p);
        g.right=strength*level*std::sqrt(p);
        g.delay=int(sampleRate*span*t);
        float attack=fizz ? span*0.31f : 0.00026f+0.00071f*random();
        float tail=fizz ? span*0.64f : 0.00088f+0.0043f*random()*random();
        g.length=int(sampleRate*tail*6);
        g.rise=1/(sampleRate*attack);
        g.decay=std::exp(-1/(sampleRate*tail));
        g.cutoff=fizz ? 0.088f : 0.34f+0.32f*random();
        g.highpass=fizz ? 0.015f : 0.14f+0.12f*random();
        if (++n>ticks) break;
    }
}

void Crackle::render(float* output,int frames,int activity,int volume) {
    float amount=activity*0.01f;
    double rate=(0.45*amount+4.2*amount*amount)/sampleRate;
    float target=activity ? volume*0.01f : 0;
    for (int i=0;i<frames;++i) {
        // Smooth changes over a few milliseconds, including pause and mute.
        gain+=0.004f*(target-gain);
        if (!target && gain<0.00001f) {
            gain=0;
            grains={};
            std::fill(output+2*i,output+2*frames,0.f);
            return;
        }
        if (target && (untilBurst-=rate)<=0) {
            burst();
            untilBurst=0.18+1.65*random();
        }
        float left=0, right=0;
        for (auto& g:grains) {
            if (g.age>=g.length) continue;
            if (g.delay>0) { --g.delay; continue; }
            float noise=2*random()-1;
            // Two low-pass stages round off the treble. Subtract the
            // slower component to keep bass thumps out of the crackle.
            g.high+=g.cutoff*(noise-g.high);
            g.mid+=g.cutoff*(g.high-g.mid);
            g.low+=g.highpass*(g.mid-g.low);
            float t=std::min(1.f,++g.age*g.rise);
            float sample=(g.mid-g.low)*g.envelope*t*t*(3-2*t);
            g.envelope*=g.decay;
            left+=sample*g.left;
            right+=sample*g.right;
        }
        output[2*i]=gain*std::clamp(left,-0.95f,0.95f);
        output[2*i+1]=gain*std::clamp(right,-0.95f,0.95f);
    }
}

FireAudio::FireAudio(Music* library)
    : music(library), crackle(std::uint32_t(std::chrono::steady_clock::now().time_since_epoch().count())) {
    SDL_AudioSpec spec{};
    spec.freq=Crackle::sampleRate;
    spec.format=AUDIO_F32SYS;
    spec.channels=2;
    spec.samples=512;
    spec.callback=mix;
    spec.userdata=this;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)==0)
        device=SDL_OpenAudioDevice(nullptr,0,&spec,nullptr,0);
    if (device) SDL_PauseAudioDevice(device,0);
    else std::cerr<<"Fireplace audio unavailable: "<<SDL_GetError()<<'\n';
}

FireAudio::~FireAudio() {
    if (device) SDL_CloseAudioDevice(device);
}

void FireAudio::set(int amount,int level) {
    activity.store(amount,std::memory_order_relaxed);
    volume.store(level,std::memory_order_relaxed);
}

void SDLCALL FireAudio::mix(void* userdata,Uint8* bytes,int length) {
    auto& player=*static_cast<FireAudio*>(userdata);
    player.crackle.render(reinterpret_cast<float*>(bytes),length/(2*sizeof(float)),
        player.activity.load(std::memory_order_relaxed),player.volume.load(std::memory_order_relaxed));
    if (player.music) player.music->mix(reinterpret_cast<float*>(bytes),length/(2*sizeof(float)));
}
