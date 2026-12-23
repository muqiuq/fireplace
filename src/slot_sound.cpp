#include "slot_sound.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <future>
#include <iterator>
#include <random>
#include <utility>

#include "vendor/dr_mp3.h"

namespace slotsound {
namespace {
constexpr double pi=3.14159265358979323846;
enum class Wave { Sine, Triangle, Saw, Square };
struct Partial { double ratio, gain; Wave wave; bool glide=true; };

double note(int midi) { return 440*std::pow(2.,(midi-69)/12.); }

// Tones with a soft attack and exponential decay, and noise through a sweeping filter.
struct Synth {
    std::vector<float> out;
    std::minstd_rand noiseState{7};

    float* at(double start,double length) {
        size_t end=size_t((start+length)*sampleRate)+1;
        if (out.size()<end) out.resize(end);
        return out.data()+size_t(start*sampleRate);
    }
    // Multiplying by a constant is much cheaper than a power per sample.
    struct Envelope {
        double value=.0001, rise, fall;
        int attack;
        Envelope(double attackTime,double length,double peak,double end)
            : rise(std::pow(peak/.0001,1/std::max(1.,attackTime*sampleRate))),
              fall(std::pow(end/peak,1/std::max(1.,(length-attackTime)*sampleRate))), attack(int(attackTime*sampleRate)) {}
        double next(int i) { return value*=i<attack ? rise : fall; }
    };
    void tone(double start,double freq,Wave wave,double length,double peak,double attack=.005,
              std::vector<Partial> partials={},double glideTo=0,double vibrato=0) {
        auto* samples=at(start,length);
        partials.insert(partials.begin(),{1,1,wave});
        int n=int(length*sampleRate);
        for (const auto& p:partials) {
            Envelope envelope(attack,length,peak*p.gain,.0006);
            double phase=0, step=freq*p.ratio/sampleRate;
            double glide=glideTo && p.glide ? std::pow(glideTo/freq,1./n) : 1;
            for (int i=0; i<n; ++i) {
                phase+=vibrato ? step*(1+vibrato*std::sin(2*pi*6*i/sampleRate)) : step;
                step*=glide;
                phase-=std::floor(phase);
                double v=p.wave==Wave::Sine ? std::sin(2*pi*phase) : p.wave==Wave::Saw ? 2*phase-1
                    : p.wave==Wave::Square ? (phase<.5 ? .7 : -.7) : 1-4*std::abs(phase-0.5);
                samples[i]+=float(v*envelope.next(i));
            }
        }
    }
    enum class Filter { Low, High, Band };
    // An end level close to the peak gives a steady noise, for loops.
    void noise(double start,double length,double peak,Filter filter,double from,double to,double q,double end=.0005,
               double attack=.006) {
        auto* samples=at(start,length);
        Envelope envelope(attack,length,peak,end);
        double x1=0,x2=0,y1=0,y2=0,b0=0,b1=0,b2=0,c=0,alpha=0,a0=1;
        for (int i=0; i<int(length*sampleRate); ++i) {
            if (i%32==0) {
                double w=2*pi*from*std::pow(to/from,i/(length*sampleRate))/sampleRate;
                alpha=std::sin(w)/(2*q); c=std::cos(w); a0=1+alpha;
                b0=filter==Filter::Low ? (1-c)/2 : filter==Filter::High ? (1+c)/2 : alpha;
                b1=filter==Filter::Low ? 1-c : filter==Filter::High ? -(1+c) : 0;
                b2=filter==Filter::Band ? -alpha : b0;
            }
            double x=2.0*noiseState()/std::minstd_rand::max()-1;
            double y=(b0*x+b1*x1+b2*x2+2*c*y1-(1-alpha)*y2)/a0;
            x2=x1; x1=x; y2=y1; y1=y;
            samples[i]+=float(y*envelope.next(i));
        }
    }
    void drum(double at,double loud) {
        tone(at,150,Wave::Sine,.22,.7*loud,.002,{},45);
        noise(at,.05,.25*loud,Filter::Low,1800,400,.7);
    }
    void snare(double at,double loud) {
        tone(at,210,Wave::Triangle,.1,.22*loud,.001,{},150);
        noise(at,.13,.3*loud,Filter::High,1500,2400,.7);
    }
    void bell(double at,double freq,double length,double loud) {
        tone(at,freq,Wave::Sine,length,loud,.002,{{2,.5,Wave::Sine},{2.4,.35,Wave::Sine},{3,.25,Wave::Sine},{4.5,.12,Wave::Sine}});
    }
    // Cut to an exact length and blend what follows into the start, so a loop has no seam.
    Clip loop(double seconds) {
        size_t n=size_t(seconds*sampleRate);
        if (out.size()<n) out.resize(n);
        for (size_t i=n; i<out.size(); ++i) out[(i-n)%n]+=out[i];
        out.resize(n);
        return finish();
    }
    // Noise has no quiet end. Fade the last part over the first one instead.
    Clip blend(double overlap) {
        size_t m=size_t(overlap*sampleRate), n=out.size()-m;
        for (size_t i=0; i<m; ++i) {
            float part=float(i)/float(m);
            out[i]=out[i]*std::sqrt(part)+out[n+i]*std::sqrt(1-part);
        }
        out.resize(n);
        return finish();
    }
    Clip finish() {
        // Round off peaks where many voices meet.
        for (auto& s:out) s=0.9f*std::tanh(s);
        return {std::move(out),{},1};
    }
};
} // namespace

Library::Library(const std::filesystem::path& clucks,const std::vector<std::filesystem::path>& kings,
                 const std::vector<std::filesystem::path>& emperors) {
    using F=Synth::Filter;
    auto make=[&](Id id,auto fill) {
        Synth s;
        fill(s);
        clips[id]=s.finish();
    };
    double pitch[]={900,955,1020};
    for (int i=0; i<3; ++i) make(Id(TickA+i),[&](Synth& s) {
        s.tone(0,pitch[i],Wave::Triangle,0.045,0.14,0.001,{{1800/pitch[i],0.35,Wave::Sine}});
        s.noise(0,0.03,0.06,F::Band,2600,1600,1.2);
    });
    {
        Synth s;                                            // Teeth of the reels
        for (int i=0; i<12; ++i) {
            s.noise(i*.025,.02,.09,F::Band,1500+90*(i%3),900,2);
            s.tone(i*.025,170+12*(i%2),Wave::Square,.02,.035,.002);
        }
        clips[Whirr]=s.loop(.3);
    }
    make(Clack,[](Synth& s) {
        s.noise(0,.05,.6,F::Band,2100,700,1.1);
        s.tone(0,190,Wave::Sine,.16,.6,.001,{{2.7,.25,Wave::Triangle}},75);
        s.tone(.045,1250,Wave::Triangle,.05,.1,.001);
    });
    make(Win,[](Synth& s) {
        double at=0;
        for (double f:{523.25,659.25,783.99,1046.5,1318.5}) {
            s.tone(at,f,Wave::Triangle,0.5,0.22,0.006,{{2,0.28,Wave::Sine},{0.5,0.18,Wave::Sine}});
            at+=0.09;
        }
        at+=0.02;
        for (double f:{1046.5,1318.5,1568.0}) s.tone(at,f,Wave::Triangle,1,0.16,0.01,{{2,0.2,Wave::Sine}});
        at+=0.12;
        for (double f:{2093.0,2637.0,3136.0}) {
            s.tone(at,f,Wave::Sine,0.35,0.1,0.004);
            at+=0.06;
        }
    });
    make(Cherry,[](Synth& s) {
        double at=0;
        for (double f:{1318.5,1760.0,2093.0}) {
            s.tone(at,f,Wave::Sine,0.55,0.26,0.003,{{3,0.12,Wave::Sine}});
            at+=0.1;
        }
    });
    make(Munch,[](Synth& s) {
        for (int i=0; i<9; ++i) {
            s.noise(i*.13,.07,.5,F::Band,1900-(i%2)*600,600,1.4);
            s.noise(i*.13+.03,.04,.3,F::High,2600,3600,.8);
        }
        s.tone(1.3,95,Wave::Saw,.4,.3,.02,{{1.5,.4,Wave::Saw}},62);   // Burp
    });
    make(Trombone,[](Synth& s) {
        double at=0;
        for (int i=0; i<4; ++i) {
            double length=i<3 ? .3 : 1.1;
            s.tone(at,note(58-i),Wave::Saw,length,.2,.03,{{2,.3,Wave::Sine},{.5,.4,Wave::Sine}},
                   i<3 ? 0 : note(53),i<3 ? 0 : .025);
            at+=.31;
        }
    });
    make(Sniff,[](Synth& s) {                               // Tiptoes
        int steps[]={45,48,51,48,45,48,51,54};
        for (int i=0; i<8; ++i) s.tone(i*.28,note(steps[i]),Wave::Triangle,.14,.42,.004,{{2,.4,Wave::Sine},{3,.2,Wave::Sine}});
    });
    make(Siren,[](Synth& s) {
        for (int i=0; i<3; ++i) {
            s.tone(i*.42,520,Wave::Square,.22,.16,.01,{{1.01,.7,Wave::Saw}},980);
            s.tone(i*.42+.21,980,Wave::Square,.22,.16,.01,{{1.01,.7,Wave::Saw}},520);
        }
    });
    make(Slam,[](Synth& s) {
        s.drum(0,1.3);
        s.noise(0,.5,.4,F::Low,2600,120,.8);
        for (int m:{48,55,60,64,67}) s.tone(0,note(m),Wave::Saw,.55,.09,.004);
    });
    {
        Synth s;                                            // Lazy bossa for the spa
        constexpr double beat=.3;
        int chords[4][3]={{60,64,71},{57,60,67},{62,65,72},{59,65,67}}, bass[]={48,45,50,43};
        int melody[]={76,0,74,71,0,72,0,67, 69,0,72,76,0,74,0,0, 77,0,76,74,0,72,0,69, 71,0,74,0,67,0,0,0};
        for (int bar=0; bar<4; ++bar) {
            double at=bar*8*beat;
            for (int k:{0,3,4,7}) s.tone(at+k*beat,note(bass[bar]+(k%4 ? 7 : 0)-(k==7 ? 0 : 0)),Wave::Triangle,.5,.2,.008);
            for (int k:{1,3,6}) for (int m:chords[bar]) s.tone(at+k*beat,note(m),Wave::Sine,.32,.06,.006,{{2,.3,Wave::Triangle}});
            for (int k=0; k<8; ++k) {
                s.noise(at+k*beat,.045,k%2 ? .07 : .04,F::High,6000,7000,.8);
                if (int m=melody[bar*8+k]) s.tone(at+k*beat,note(m),Wave::Sine,.55,.13,.02,{{2,.18,Wave::Sine}},0,.006);
            }
        }
        clips[Spa]=s.loop(32*beat);
    }
    {
        Synth s;
        s.noise(0,2.3,.16,F::High,3600,4200,.7,.15);
        s.noise(0,2.3,.07,F::Band,900,1100,.8,.068);
        std::minstd_rand r(5);
        for (int i=0; i<70; ++i) s.noise(.05+2.15*(r()%1000)/1000.,.012,.35,F::Band,2500+r()%3000,1800,2);
        clips[Sizzle]=s.blend(.3);
    }
    {
        Synth s;                                            // One tone. The cue lets it climb
        float* data=s.at(0,.5);
        for (int i=0; i<sampleRate/2; ++i) {
            double t=double(i)/sampleRate, throb=.7+.3*std::sin(2*pi*8*t);
            data[i]=float(throb*(.22*std::sin(2*pi*220*t)+.09*std::sin(2*pi*440*t)+.05*std::sin(2*pi*662*t)));
        }
        s.out.resize(sampleRate/2);
        clips[Rise]=s.finish();
    }
    {
        Synth s;
        s.tone(0,75,Wave::Sine,.16,.8,.004,{},45);
        s.tone(.22,65,Wave::Sine,.2,.6,.004,{},40);
        clips[Heart]=s.loop(.85);
    }
    make(Foomp,[](Synth& s) {
        s.noise(0,.12,.6,F::High,3000,1200,.5);
        s.noise(.01,1.6,.65,F::Low,1800,50,.8);
        s.tone(0,130,Wave::Sine,1.8,.65,.004,{{.5,.5,Wave::Sine,false}},32);
        s.noise(.5,1.4,.12,F::High,4000,2500,.7);
    });
    make(Ding,[](Synth& s) { s.bell(0,1568,1.4,.3); s.bell(.12,2093,1.4,.25); });
    {
        Synth s;                                            // Circus gallop
        constexpr double beat=.17;
        int melody[]={72,71,72,71,72,71,68,67, 67,66,67,66,67,64,60,0, 65,64,65,69,74,72,71,69, 67,71,74,79,72,0,72,0};
        int bass[]={48,43,48,43, 48,43,48,43, 41,48,41,48, 43,50,48,48};
        for (int k=0; k<32; ++k) {
            double at=k*beat;
            if (melody[k]) s.tone(at,note(melody[k]),Wave::Square,.17,.13,.004,{{2,.3,Wave::Triangle}});
            if (k%2==0) s.tone(at,note(bass[k/2]),Wave::Triangle,.2,.32,.004);
            else for (int m:{60,64,67}) s.tone(at,note(m-(k/8==2 ? 3 : 0)),Wave::Triangle,.09,.06,.004);
            if (k%4==0) s.drum(at,.45);
            if (k%4==2) s.snare(at,.45);
        }
        clips[March]=s.loop(32*beat);
    }
    make(Stretch,[](Synth& s) {
        for (int i=0; i<14; ++i) s.tone(i*.055,170+i*21,Wave::Saw,.06,.1,.01,{{1.5,.4,Wave::Square}},185+i*21);
    });
    make(Twang,[](Synth& s) {
        s.tone(0,165,Wave::Saw,.7,.42,.001,{{2.02,.4,Wave::Saw},{3.05,.2,Wave::Triangle}},118,.09);
        s.noise(0,.08,.4,F::Band,1800,500,1);
        s.noise(.05,.6,.22,F::Band,600,2600,1.1);
    });
    make(Fall,[](Synth& s) { s.tone(0,1900,Wave::Sine,1.5,.2,.08,{{1.5,.12,Wave::Sine}},330,.02); });
    make(Splat,[](Synth& s) {
        s.noise(0,.25,.8,F::Low,2800,250,1.2);
        s.noise(.06,.7,.3,F::Band,1100,3200,1.6);
        s.tone(0,120,Wave::Sine,.2,.6,.002,{},50);
    });
    make(Rustle,[](Synth& s) {
        s.drum(0,.6);
        for (int i=0; i<9; ++i) s.noise(i*.055,.12,.3-.028*i,F::High,2500+400*(i%3),5000,.7);
    });
    make(Squelch,[](Synth& s) {
        s.drum(0,.6);
        for (int i=0; i<5; ++i) s.tone(.03+i*.09,150-14*i,Wave::Saw,.1,.4-.06*i,.012,{{1.4,.5,Wave::Sine}},70+30*(i%2));
        s.noise(0,.5,.45,F::Low,900,150,3);
    });
    make(Boing,[](Synth& s) {
        for (int i=0; i<5; ++i) s.tone(i*.16,190+18*i,Wave::Triangle,.17,.5-.08*i,.003,{{2,.35,Wave::Sine}},430+18*i);
    });
    make(Crash,[](Synth& s) {
        s.noise(0,.5,.7,F::High,2600,5200,.7);
        std::minstd_rand r(11);
        for (int i=0; i<22; ++i) s.tone(.02+.7*(r()%1000)/1000.,2200+r()%4200,Wave::Sine,.14,.12,.001);
        s.drum(0,.8);
    });
    make(Church,[](Synth& s) { s.bell(0,523.25,2.2,.42); s.bell(.55,392,2.6,.42); s.drum(0,.4); });
    make(Plane,[](Synth& s) {
        s.tone(0,105,Wave::Saw,2.2,.3,.7,{{1.02,.8,Wave::Saw},{2,.4,Wave::Square}},74);
        s.noise(0,2.2,.15,F::Band,500,300,1);
    });
    {
        Synth s;
        for (int i=0; i<40; ++i) s.noise(i*.05,.09,.2+.04*(i%2),F::Band,1900+130*(i%3),1100,.8);
        for (int i=0; i<4; ++i) s.drum(i*.5,.5);
        clips[Drums]=s.loop(2);
    }
    make(Strain,[](Synth& s) {
        s.tone(0,150,Wave::Saw,1.7,.16,1.3,{{1.5,.5,Wave::Square},{2.01,.4,Wave::Saw}},420,.05);
        for (int i=0; i<24; ++i) s.noise(i*.068,.07,.09+.009*i,F::Band,1900,1200,.8);
    });
    make(Pop,[](Synth& s) {
        s.tone(0,380,Wave::Sine,.09,.8,.001,{},1300);
        s.noise(.02,.9,.25,F::High,1800,3000,.7);
    });
    make(Plop,[](Synth& s) {
        s.tone(0,240,Wave::Sine,.13,.8,.003,{},900);
        s.tone(.12,700,Wave::Sine,.1,.25,.003,{},340);
    });
    make(Choir,[](Synth& s) {
        int chords[3][5]={{48,60,64,67,72},{53,60,65,69,77},{48,64,67,72,79}};
        for (int c=0; c<3; ++c) for (int m:chords[c]) for (double off:{.995,1.,1.006}) {
            double length=c<2 ? 1.5 : 3;
            s.tone(c*1.15,note(m)*off,Wave::Triangle,length,.05,.35,{{2,.35,Wave::Sine},{3,.12,Wave::Sine}},0,.007);
        }
    });
    make(Fanfare,[](Synth& s) {
        struct { double at; int midi; double length; } notes[]={{0,67,.16},{.15,67,.16},{.3,67,.16},{.45,72,.6},{.9,69,.3},
            {1.15,72,.3},{1.4,76,.9},{2.05,74,.3},{2.25,76,.3},{2.45,79,1.8}};
        for (auto& n:notes) for (int below:{0,5,9})
            s.tone(n.at,note(n.midi-below),Wave::Saw,n.length,below ? .07 : .14,.012,{{2,.3,Wave::Sine}},0,.006);
        for (double at:{0.,.45,1.4,2.45}) s.drum(at,.8);
        for (int i=0; i<14; ++i) s.tone(2.5+i*.09,note(84+(i*5)%17),Wave::Sine,.4,.07,.003);
    });
    {
        Synth s;                                            // He is smoking
        for (int i=0; i<2; ++i) s.tone(i*.16,1480,Wave::Square,.11,.2,.003,{{.5,.5,Wave::Triangle}},1240);
        clips[Alarm]=s.loop(.42);
    }
    {
        // A polka that had too much corn. Eight bars, and the cue makes it faster and higher.
        Synth s;
        constexpr double beat=.1765;                        // Eighths at 170 beats per minute
        int melody[]={76,76,79,76, 74,72,74,0, 74,74,77,74, 72,71,72,0, 76,79,84,79, 81,79,77,74, 71,74,79,77, 76,72,72,0,
                      84,0,83,84, 81,0,79,0, 77,77,81,77, 79,76,72,0, 76,79,84,79, 81,84,86,84, 83,79,81,83, 84,84,84,0};
        int bass[]={48,53,43,48, 48,53,43,48}, chord[][3]={{60,64,67},{60,65,69},{59,62,67},{60,64,67}};
        for (int k=0; k<64; ++k) {
            double at=k*beat;
            int bar=k/8, harmony=bar%4;
            if (int m=melody[k]) s.tone(at,note(m),Wave::Square,.2,.13,.004,{{2,.35,Wave::Triangle},{1.005,.5,Wave::Saw}});
            if (k%2==0) {
                s.tone(at,note(bass[bar]-(k%4 ? 5 : 0)),Wave::Triangle,.22,.4,.004);
                s.drum(at,.8);
            } else {
                for (int m:chord[harmony]) s.tone(at,note(m),Wave::Saw,.08,.06,.004);
                s.snare(at,k%8==7 ? .9 : .5);
            }
            s.noise(at+beat/2,.03,.08,F::High,7000,8000,.8);
            if (k%16==15) for (int i=0; i<3; ++i) s.tone(at+i*.055,700+260*i,Wave::Sine,.05,.35,.002,{},1300+260*i); // Hiccup
        }
        clips[Frenzy]=s.loop(64*beat);
    }
    {
        Synth s;                                            // Nervous tiptoes for the falling eggs
        constexpr double beat=.15;
        int melody[]={67,0,70,0, 72,0,70,67, 65,0,68,0, 70,0,68,65, 63,0,67,0, 70,0,72,75, 74,72,71,0, 67,0,79,0};
        int bass[]={48,48,53,53,51,51,43,43};
        for (int k=0; k<32; ++k) {
            double at=k*beat;
            if (int m=melody[k]) s.tone(at,note(m),Wave::Triangle,.17,.3,.003,{{2,.3,Wave::Sine},{3,.15,Wave::Square}});
            if (k%2==0) s.tone(at,note(bass[k/4]-(k%4 ? 0 : 12)),Wave::Square,.12,.16,.003,{{.5,.6,Wave::Sine}});
            if (k%4==0) s.drum(at,.5);
            s.noise(at,.025,k%2 ? .1 : .05,F::High,6500,7500,.8);
        }
        clips[Scramble]=s.loop(32*beat);
    }
    {
        // The end of Rossini's overture to William Tell, for hens.
        Synth s;
        constexpr double beat=.108;                         // Sixteenths
        int melody[]={71,0,71,71, 71,0,71,71, 76,0,78,0, 80,0,71,71, 71,0,71,71, 71,0,71,71, 76,0,80,80, 78,0,75,0,
                      71,0,71,71, 71,0,71,71, 76,0,78,0, 80,0,76,80, 83,0,0,0, 0,0,81,80, 78,0,75,0, 76,0,76,0};
        int bass[]={52,52,52,52, 52,52,47,47, 52,52,52,52, 47,47,52,52};
        for (int k=0; k<64; ++k) {
            double at=k*beat;
            if (int m=melody[k]) s.tone(at,note(m),Wave::Square,k==48 ? .6 : .13,.14,.003,{{2,.35,Wave::Triangle},{1.004,.5,Wave::Saw}});
            if (k%4==0) { s.tone(at,note(bass[k/4]),Wave::Triangle,.17,.42,.003); s.drum(at,.6); }
            if (k%4==2) for (int m:{64,68,71}) s.tone(at,note(m-(bass[k/4]==47 ? 1 : 0)),Wave::Triangle,.08,.07,.003);
            s.noise(at,.03,k%4==0 ? .2 : k%2 ? .1 : .14,F::Band,1300-200*(k%4),700,1.6);    // Hooves, more or less
        }
        clips[Gallop]=s.loop(64*beat);
    }
    {
        Synth s;                                            // A street corner, three buckets and somebody's cousin
        constexpr double beat=.16;
        int melody[]={64,65,68,0, 71,0,68,65, 64,0,0,0, 76,75,76,0, 74,72,71,0, 68,0,71,68, 65,64,65,68, 64,0,64,0};
        int bass[]={40,47,40,47, 45,40,47,40};
        for (int k=0; k<32; ++k) {
            double at=k*beat;
            if (int m=melody[k]) s.tone(at,note(m),Wave::Triangle,.2,.28,.004,{{3,.25,Wave::Square},{2,.3,Wave::Sine}},0,.008);
            if (k%4==0) s.tone(at,note(bass[k/4]),Wave::Triangle,.25,.42,.004);
            if (k%4==2) for (int m:{64,68,71}) s.tone(at,note(m),Wave::Saw,.09,.06,.004);
            s.noise(at,.04,k%2 ? .12 : .05,F::High,5200,6500,.8);
            if (k%8==4) s.snare(at,.35);
        }
        clips[Shuffle]=s.loop(32*beat);
    }
    {
        Synth s;                                            // A main road with a bass line
        s.noise(0,3.9,.3,F::Low,260,420,.8,.29);
        s.noise(0,3.9,.1,F::Band,900,700,.8,.095);
        int bass[]={40,40,43,45, 40,40,47,45};
        for (int k=0; k<16; ++k) {
            double at=k*.225;
            s.tone(at,note(bass[k/2]-(k%2 ? 0 : 0)),Wave::Saw,.2,.2,.005,{{.5,.6,Wave::Sine}});
            if (k%4==0) s.drum(at,.6);
            if (k%4==2) s.snare(at,.4);
        }
        s.out.resize(size_t(3.9*sampleRate));
        clips[Traffic]=s.blend(.3);
    }
    make(Honk,[](Synth& s) {
        for (double at:{0.,.2}) s.tone(at,349,Wave::Square,at ? .4 : .13,.2,.008,{{1.26,.9,Wave::Saw},{2,.3,Wave::Sine}});
    });
    make(Bonk,[](Synth& s) {
        s.tone(0,520,Wave::Sine,.22,.8,.001,{{2.76,.4,Wave::Sine},{.5,.6,Wave::Triangle}},190);
        s.noise(0,.05,.6,F::Band,1500,500,1);
        for (int i=0; i<4; ++i) s.tone(.16+i*.09,1700+180*(i%2),Wave::Sine,.09,.12,.004);   // Little birds
    });
    make(Whoosh,[](Synth& s) { s.noise(0,.42,.5,F::Band,500,2600,1.3,.02,.16); });
    make(Ufo,[](Synth& s) {
        s.tone(0,420,Wave::Sine,3.2,.35,.4,{{1.5,.25,Wave::Sine},{2,.12,Wave::Triangle}},760,.09);
        s.tone(.2,95,Wave::Saw,2.8,.12,.5,{},150,.05);
    });
    make(Sing,[](Synth& s) {                                // A hen with a singing lesson: middle C
        s.tone(0,247,Wave::Saw,.06,.3,.004,{{2,.5,Wave::Square}},262);
        s.tone(.05,262,Wave::Triangle,.36,.55,.012,{{2,.5,Wave::Square},{3,.3,Wave::Saw},{4,.2,Wave::Sine}},0,.012);
        s.noise(0,.03,.25,F::Band,1800,900,1);
    });
    make(PowerDown,[](Synth& s) {
        s.noise(0,.04,.7,F::Band,2600,900,1);
        s.tone(.02,310,Wave::Saw,1.1,.3,.004,{{.5,.7,Wave::Square}},38);
    });
    record(clucks);
    // Bring everything to a similar loudness. Loops stay behind, and the ticks are quiet by design.
    for (int i=Whirr; i<Songs; ++i) {
        auto& data=clips[size_t(i)].data;
        float peak=0;
        double energy=0;
        for (float v:data) {
            peak=std::max(peak,std::abs(v));
            energy+=double(v)*v;
        }
        if (peak<=0) continue;
        bool behind=i==Whirr || i==Spa || i==Sizzle || i==March || i==Drums || i==Frenzy || i==Scramble ||
            i==Gallop || i==Shuffle || i==Traffic;
        float scale=std::min(.9f/peak,float((behind ? .06 : .1)/std::sqrt(energy/double(data.size()))));
        for (auto& v:data) v*=scale;
    }
    // The songs take a moment on a small computer, so they are read at the same time.
    struct Job { std::filesystem::path file; Set set; int number; Clip clip; std::vector<float> beat; };
    std::vector<Job> jobs;
    for (auto set:{Set::King,Set::Emperor}) {
        int number=0;
        for (const auto& file:set==Set::King ? kings : emperors) if (jobs.size()<size_t(Count-Songs)) jobs.push_back({file,set,number++,{},{}});
    }
    std::vector<std::future<bool>> work;
    for (auto& job:jobs) work.push_back(std::async(std::launch::async,[&job] { return decode(job.file,job.clip,job.beat); }));
    int next=Songs;
    for (size_t i=0; i<jobs.size(); ++i) if (work[i].get()) {
        clips[size_t(next)]=std::move(jobs[i].clip);
        music[size_t(jobs[i].set)].push_back({next++,jobs[i].number,std::move(jobs[i].beat)});
    }
}

float Library::beat(int song,double seconds,Set set) const {
    if (song<0 || song>=songs(set) || seconds<0) return 0;
    const auto& all=of(set)[size_t(song)].beat;
    double at=seconds*50;
    size_t i=size_t(at);
    return i+1<all.size() ? all[i]+(all[i+1]-all[i])*float(at-double(i)) : 0;
}

bool Library::decode(const std::filesystem::path& file,Clip& clip,std::vector<float>& beat) {
    drmp3_config format{};
    drmp3_uint64 frames=0;
    std::unique_ptr<float,void(*)(float*)> pcm(drmp3_open_file_and_read_pcm_frames_f32(file.c_str(),&format,&frames,nullptr),
                                               [](float* p) { drmp3_free(p,nullptr); });
    // Three minutes at most. Nobody is a winner for longer than that.
    if (!pcm || !frames || !format.channels || format.sampleRate<8000 || format.sampleRate>96000 || frames>180ull*format.sampleRate) return false;
    double step=double(format.sampleRate)/sampleRate;
    const float* p=pcm.get();
    size_t last=size_t(frames);
    // The silence at the end doesn't count.
    auto loud=[&](size_t i) { return std::max(std::abs(p[i*format.channels]),std::abs(p[(i+1)*format.channels-1])); };
    while (last && loud(last-1)<.004f) --last;
    size_t size=size_t(double(last)/step);
    if (size<sampleRate) return false;
    clip.data.resize(size);
    clip.right.resize(size);
    float peak=0;
    double energy=0;
    for (size_t i=0; i<size; ++i) {
        double at=double(i)*step;
        size_t k=size_t(at), next=std::min(k+1,last-1);
        float part=float(at-double(k));
        for (unsigned c=0; c<2; ++c) {
            unsigned from=std::min(c,format.channels-1);
            float v=p[k*format.channels+from]*(1-part)+p[next*format.channels+from]*part;
            (c ? clip.right : clip.data)[i]=v;
            peak=std::max(peak,std::abs(v));
            energy+=double(v)*v/2;
        }
    }
    float scale=std::min(.92f/peak,float(.17/std::sqrt(energy/double(size))));
    // Drums live below 150 Hz. Every hit jumps up and fades within a fifth of a second.
    constexpr size_t block=sampleRate/50;
    std::vector<float> bass(size/block+1);
    float low=0, lower=0;
    for (size_t i=0; i<size; ++i) {
        low+=.0194f*((clip.data[i]+clip.right[i])/2-low);
        lower+=.0194f*(low-lower);
        bass[i/block]+=lower*lower;
        clip.data[i]*=scale;
        clip.right[i]*=scale;
        // The very end fades, in case the song was cut.
        if (size-i<sampleRate/20) for (auto* v:{&clip.data[i],&clip.right[i]}) *v*=float(size-i)/(sampleRate/20);
    }
    beat.resize(bass.size());
    float mean=0, held=0, most=.000001f;
    for (size_t i=0; i<bass.size(); ++i) {
        float now=std::sqrt(bass[i]/block), jump=std::max(0.f,now-mean);
        mean+=.12f*(now-mean);
        held=std::max(jump,held*.84f);
        beat[i]=held;
    }
    auto sorted=beat;
    auto near=sorted.begin()+long(sorted.size()*19/20);
    std::nth_element(sorted.begin(),near,sorted.end());
    most=std::max(most,*near);
    for (auto& v:beat) v=std::min(1.f,v/most);
    return true;
}

// The recordings are one small file: 16 bits, mono, with the clips in a row.
void Library::record(const std::filesystem::path& file) {
    constexpr struct { Id id; size_t from, length; } cuts[]={{Bok,0,6240},{BokBok,6240,4800},{Boook,11040,7200},
        {Cluck,18240,5280},{Cackle,23520,39841},{Panic,63361,38880},{Crowd,102241,48000},{Crow,150241,62400},{Chatter,212641,32640}};
    if (file.empty()) return;
    std::ifstream input(file,std::ios::binary);
    std::vector<unsigned char> bytes(std::istreambuf_iterator<char>{input},{});
    auto number=[&](size_t at,int size) {
        std::uint32_t value=0;
        for (int i=0; i<size; ++i) value|=std::uint32_t(bytes[at+size_t(i)])<<(8*i);
        return value;
    };
    if (bytes.size()<44 || std::memcmp(bytes.data(),"RIFF",4) || std::memcmp(bytes.data()+36,"data",4) ||
        number(22,2)!=1 || number(34,2)!=16) return;
    double rate=double(number(24,4))/sampleRate;
    size_t samples=(bytes.size()-44)/2;
    for (const auto& cut:cuts) {
        if (rate<=0 || cut.from+cut.length>samples) return;
        clips[cut.id].rate=rate;
        auto& data=clips[cut.id].data;
        data.resize(cut.length);
        for (size_t i=0; i<cut.length; ++i) data[i]=float(std::int16_t(number(44+2*(cut.from+i),2)))/36000;
    }
}

void Mixer::add(const Cue& cue) {
    if (count<int(waiting.size())) waiting[size_t(count++)]=cue;
}

void Mixer::stop() {
    count=0;
    for (auto& v:voices) v.fading=.9992f;
}

void Mixer::mix(float* stereo,int frames,const Library& library,Time now,float level,float behind) {
    using Seconds=std::chrono::duration<double>;
    // A block is about 10 ms. Follow the clock only if the two drift apart.
    if (std::abs(Seconds(now-cursor).count())>.04) cursor=now;
    Seconds block(double(frames)/sampleRate);
    int kept=0;
    for (int i=0; i<count; ++i) {
        const auto& cue=waiting[size_t(i)];
        double wait=Seconds(cue.at-cursor).count();
        if (wait>=block.count()) {
            if (kept!=i) waiting[size_t(kept)]=cue;
            ++kept;
            continue;
        }
        if (cue.sound<0) {
            for (auto& v:voices) if (v.group==cue.group) v.fading=.9985f;
            // Also drop what was planned before this stop and has not started yet.
            auto group=cue.group;
            kept=int(std::remove_if(waiting.begin(),waiting.begin()+kept,
                [&](const Cue& c) { return c.sound>=0 && c.group==group; })-waiting.begin());
            continue;
        }
        const auto& clip=library[cue.sound];
        // Nobody looked at the machine for a while. Loops still have to start.
        if (clip.data.empty() || (wait<-.6 && !cue.loop)) continue;
        // Take a free voice, or the one that has played longest. A song always plays to its end.
        Voice* voice=nullptr;
        for (auto& v:voices) {
            if (voice && !voice->clip) break;
            if (v.clip && v.group==Song) continue;
            if (!voice || !v.clip || (!v.loop && v.position>voice->position)) voice=&v;
        }
        if (!voice) continue;
        Voice v;
        v.clip=&clip;
        v.rate=cue.rate*clip.rate;
        v.slide=std::exp2(cue.slide/sampleRate);
        v.gain=cue.gain;
        v.swell=float(std::exp2(cue.swell/sampleRate));
        v.loop=cue.loop;
        v.group=cue.group;
        v.delay=std::max(0,int(wait*sampleRate));
        *voice=v;
    }
    count=kept;
    cursor+=std::chrono::duration_cast<Time::duration>(block);
    for (int i=0; i<frames; ++i) {
        gain+=.004f*(level-gain);
        duck+=.00006f*(behind-duck);
        if (std::abs(behind-duck)<.0005f) duck=behind;
        float sum=0, side=0;                                // Everything, and what only the right side has
        for (auto& v:voices) {
            if (!v.clip) continue;
            if (v.delay>0) { --v.delay; continue; }
            const auto& data=v.clip->data;
            size_t k=size_t(v.position), next=k+1<data.size() ? k+1 : v.loop ? 0 : k;
            float part=float(v.position-double(k));
            float left=data[k]*(1-part)+data[next]*part, strength=v.gain*v.fade;
            sum+=left*strength;
            if (const auto& right=v.clip->right; !right.empty()) side+=(right[k]*(1-part)+right[next]*part-left)*strength;
            v.position+=v.rate;
            v.rate*=v.slide;
            v.gain=std::min(1.5f,v.gain*v.swell);
            v.fade*=v.fading;
            if (v.position>=double(data.size())) {
                if (v.loop) v.position-=double(data.size());
                else v.clip=nullptr;
            }
            if (v.fade<.0005f) v.clip=nullptr;
        }
        // Many voices can meet in a party game. Bend their peaks instead of cutting them.
        for (int c=0; c<2; ++c) stereo[2*i+c]=std::clamp(stereo[2*i+c]*duck+gain*std::tanh(sum+side*float(c)),-1.f,1.f);
    }
}
}
