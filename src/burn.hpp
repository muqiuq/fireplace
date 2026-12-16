#pragma once

#include <algorithm>
#include <array>

// Energy is measured in full loads. Share the burn equally across the
// remaining pieces, so smaller logs disappear first and free their places.
struct Burn {
    static constexpr int capacity=5;
    struct Piece {
        double remaining, initial;
        double seconds=0;
        bool fresh=false;
        float spent() const { return initial ? float(1-remaining/initial) : 1.f; }
    };
    std::array<Piece,capacity> pieces{{{.28,.28},{.32,.32},{.23,.23},{.17,.17},{0,0}}};
    bool power=true, manual=false;
    int minutes=20;
    double fuel=1;
    double sinceLog=100, sinceDust=100;

    int count() const {
        return int(std::count_if(pieces.begin(),pieces.end(),[](const Piece& p){return p.remaining>0;}));
    }
    float level() const {
        // Continuous mode sustains the coals even if switched on just before
        // burnout. Preserve the remaining wood for a return to Burn down.
        return float(manual ? std::min(fuel,1.) : (fuel>0 ? 1. : 0.));
    }
    double fullSeconds(int heat,int speed) const {
        return minutes*60.0*10000/(heat*speed);
    }
    double advance(double seconds,int heat,int speed,bool paused) {
        if (!power) return 0;
        if (paused) return seconds;
        double duration=fullSeconds(heat,speed);
        double active=manual ? std::min(seconds,fuel*duration) : seconds;
        double elapsed=active*speed*0.01;
        sinceLog+=elapsed;
        sinceDust+=elapsed;
        for (auto& p:pieces) if (p.remaining>0) p.seconds+=elapsed;
        if (!manual) return active;
        double used=active/duration;
        fuel=std::max(0.,fuel-used);
        // At most five passes, including after a long sleep.
        while (used>0) {
            int n=count();
            if (!n) break;
            double share=used/n;
            for (auto& p:pieces) if (p.remaining>0) share=std::min(share,p.remaining);
            for (auto& p:pieces) p.remaining=std::max(0.,p.remaining-share);
            if (share>=used/n) break;
            used-=share*n;
        }
        if (fuel<1e-12 || !count()) {
            for (auto& p:pieces) p.remaining=0;
            power=false;
            fuel=0;
        }
        return active;
    }
    bool addWood() {
        power=true;
        // Fill the low, central position first when relighting an empty bed.
        for (int i:{2,3,0,1,4}) if (!pieces[i].remaining) {
            pieces[i]={.25,.25,0,true};
            fuel+=.25;
            sinceLog=0;
            return true;
        }
        sinceDust=0;
        return false;
    }
};
