#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

// Metal salts on the coals color the flames until their charge is spent.
// The coals hold a limited amount of all kinds together, measured in scoops.
struct Chemistry {
    static constexpr int kinds=5;
    static constexpr double capacity=5;
    // Seconds per scoop at normal heat and speed. The final quarter fades out.
    static constexpr double scoopSeconds=120;
    static constexpr double fade=0.25;

    struct Kind {
        const char* key;
        float hue[3];     // flame color
        float powder[3];  // color of the falling crystals
        float weight;     // sodium masks potassium in a real flame
    };
    static constexpr Kind table[kinds]={
        {"strontium",{1.00f,0.12f,0.16f},{0.93f,0.91f,0.88f},1.0f},
        {"sodium",{1.00f,0.80f,0.12f},{0.95f,0.94f,0.92f},1.6f},
        {"boron",{0.30f,1.00f,0.18f},{0.92f,0.93f,0.90f},1.0f},
        {"copper",{0.12f,0.50f,1.00f},{0.35f,0.75f,0.80f},1.0f},
        {"potassium",{0.60f,0.34f,1.00f},{0.93f,0.92f,0.92f},0.7f}
    };

    struct Charge {
        double scoops=0;
        float x=0;          // landing position in hearth pixels
        unsigned serial=0;  // counts throws, so the simulation sees each new one
    };
    std::array<Charge,kinds> charges{};
    unsigned throws=0;

    static int find(const std::string& key) {
        for (int i=0; i<kinds; ++i) if (key==table[i].key) return i;
        return -1;
    }
    double load() const {
        double total=0;
        for (const auto& c:charges) total+=c.scoops;
        return total;
    }
    // A partly spent scoop keeps its place until it has burned away.
    int room() const { return std::max(0,int(std::floor(capacity-load()+1e-9))); }
    int used() const { return int(capacity)-room(); }
    bool empty() const { return load()<=0; }

    // Returns the number of scoops that fit, zero when the coals are full.
    int add(int kind,int scoops) {
        if (kind<0 || kind>=kinds || scoops<=0) return 0;
        int added=std::min(scoops,room());
        if (!added) return 0;
        auto& c=charges[kind];
        if (c.scoops<=0) {
            // Land in the middle, or as far as possible from the other colors.
            constexpr float spots[]={970,690,1250,640,1300,830,1110,760,1180,900,1040};
            float best=-1;
            for (float x:spots) {
                float gap=1e6f;
                for (int k=0; k<kinds; ++k)
                    if (k!=kind && charges[k].scoops>0) gap=std::min(gap,std::abs(x-charges[k].x));
                if (gap>best+1) {
                    best=gap;
                    c.x=x;
                }
            }
        }
        c.scoops+=added;
        ++c.serial;
        ++throws;
        return added;
    }
    // Seconds of burning fire, already scaled by the speed setting.
    void advance(double seconds,int heat) {
        if (seconds<=0) return;
        double used=seconds*heat/(100*scoopSeconds);
        for (auto& c:charges) c.scoops=c.scoops-used>1e-9 ? c.scoops-used : 0;
    }
    void clear() {
        for (auto& c:charges) c.scoops=0;
    }
    float strength(int kind) const {
        float t=float(std::clamp(charges[kind].scoops/fade,0.,1.));
        return t*t*(3-2*t);
    }
    double secondsLeft(int kind,int heat,int speed) const {
        return charges[kind].scoops*scoopSeconds*10000/(heat*speed);
    }
};
