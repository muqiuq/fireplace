#pragma once

#include <algorithm>

// A full load lasts 'minutes' at normal heat and speed. Use elapsed time
// rather than frame count so a slow display doesn't extend the burn.
struct Burn {
    bool power=true, manual=false;
    int minutes=20;
    double fuel=1;
    unsigned loads=0;

    double fullSeconds(int heat,int speed) const {
        return minutes*60.0*10000/(heat*speed);
    }
    double advance(double seconds,int heat,int speed,bool paused) {
        if (!power) return 0;
        if (!manual || paused) return seconds;
        double duration=fullSeconds(heat,speed);
        double remaining=fuel*duration;
        fuel=std::max(0.0,(remaining-seconds)/duration);
        if (!fuel) power=false;
        return std::min(seconds,remaining);
    }
    void addWood() {
        fuel=1;
        power=true;
        ++loads;
    }
};
