#include "audio.hpp"
#include "library.hpp"
#include "music.hpp"
#include "slot.hpp"
#include <cstdlib>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

void check(bool condition,const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// Force failures without putting fault injection in the production audio path.
struct CrackleTest {
    static void stall(Crackle& c) { c.untilBurst=1000; }
    static void corrupt(Crackle& c) { c.gain=std::numeric_limits<float>::quiet_NaN(); }
    static void stall(FireAudio& device) {
        SDL_LockAudioDevice(device.device);
        device.crackle=Crackle(42);
        stall(device.crackle);
        device.set(100,100);
        SDL_UnlockAudioDevice(device.device);
    }
};

void checkRecovery() {
    constexpr int frames=480;
    std::array<float,frames*2> buffer{};
    Crackle c(42);
    auto render=[&](int activity,int volume){ return c.render(buffer.data(),frames,activity,volume); };
    auto audible=[&]{ return std::any_of(buffer.begin(),buffer.end(),[](float s){ return std::abs(s)>0.001f; }); };
    CrackleTest::stall(c);
    for (int i=0;i<1100;++i) check(!render(16,22),"reset during a normal gap");
    check(c.quietMs()==11000,"quiet duration");
    int resets=0;
    for (int i=0;i<30;++i) resets+=render(16,22);
    check(resets==1,"stalled generator did not restart");
    bool heard=false;
    for (int i=0;i<100;++i) {
        check(!render(16,22),"repeated restart");
        heard|=audible();
    }
    check(heard,"silent after restart");
    CrackleTest::corrupt(c);
    check(render(16,22) && std::all_of(buffer.begin(),buffer.end(),[](float s){return s==0;}),
          "non-finite output leaked to music");
    for (int i=0;i<4000;++i) {
        check(!render(0,100) && !render(100,0) && !c.quietMs(),"restarted while muted");
    }
    int last=-1;
    for (int i=0;i<9000;++i) {
        check(!render(1,22),"false recovery at minimum intensity");
        if (audible()) last=i;
        check(i-last<3100,"excessive quiet at minimum intensity");
        if (i==99) check(last>=0,"slow resume after mute");
    }
    // Switching from a dying fire to Continuous at full intensity must
    // shorten the remaining wait, even in the middle of a long quiet gap.
    for (int i=0;i<3100 && c.quietMs()<2000;++i)
        check(!render(1,22),"restart before intensity change");
    check(c.quietMs()>=2000,"expected a low-intensity gap");
    heard=false;
    for (int i=0;i<100;++i) {
        check(!render(100,100),"intensity change caused a false restart");
        heard|=audible();
    }
    check(heard,"silent after switching to full intensity");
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
    Library library(dir,{});
    Music music(library);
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
    {
        // The song waits while the hens sing, and then continues.
        SlotMachine slot({});
        FireAudio stage(&music,nullptr,&slot);
        check(slot.trigger("choir")==204,"start the choir");
        for (int n=0;n<500 && !slot.alone();++n) SDL_Delay(10);
        check(slot.alone(),"the hens sing alone");
        music.control("play","");
        SDL_Delay(900);
        check(slot.alone() && has(R"("playing":1)") && has(R"("elapsed":0.0)"),"music waits for the choir");
        slot.close();
        for (int n=0;n<300 && has(R"("playing":1)");++n) SDL_Delay(10);
        check(!slot.alone() && has(R"("playing":0)") && has(R"("failed":0)"),"music continues after the choir");
    }
    FireAudio device(&music);
    music.control("play","");
    for (int n=0;n<150 && has(R"("playing":1)");++n) SDL_Delay(10);
    check(has(R"("playing":0)"),"SDL callback consumes music even with no crackle");
    music.control("repeat","one");
    music.control("play","");
    CrackleTest::stall(device);
    for (int n=0;n<350 && !device.recoveries();++n) SDL_Delay(10);
    check(device.recoveries()==1 && has(R"("playing":1)"),"playing music masked a stalled effect");
    SDL_Delay(350);
    check(device.quietMs()<300 && device.recoveries()==1,"no signal after recovery");
    music.control("repeat","off");
    for (int n=0;n<150 && has(R"("playing":1)");++n) SDL_Delay(10);
    check(has(R"("playing":0)") && has(R"("failed":0)"),"music still drains after recovery");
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
        check(!quiet.render(a.data(),frames,16,22) && !loud.render(b.data(),frames,16,44) &&
              !busy.render(c.data(),frames,100,100),"unexpected crackle restart");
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

    checkRecovery();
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
