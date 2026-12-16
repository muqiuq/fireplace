#pragma once

#include "burn.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace hearth {
constexpr int width = 1939, height = 811;
constexpr float aspect = float(width) / height;

// Coordinates in the firebox, in pixels from the lower left. Each piece
// pivots around the end resting in the coals as the other end loses support.
struct Log {
    float x, y, cosine, sine;
    float length, radius, atlasY, age;

    float top(float atX) const {
        if (age>=1) return 0;
        float along = (atX-x)/cosine;
        // Approximate the same rounded, eroding profile as timber() in
        // the shader, including the loss of material near both ends.
        float edge=std::sqrt((1-age)/0.52f);
        float u=std::abs(along)*1.72f/length;
        float v=std::min(edge-0.26f*u,(edge-u)/0.26f);
        float thickness=radius*std::clamp(v/0.83f,0.f,1.f);
        float end=std::min(0.5f,edge/1.72f)*length;
        float taper=std::clamp((end-std::abs(along))/50.f,0.f,1.f);
        return (y+along*sine+thickness)*taper;
    }
};

struct Stack {
    std::array<Log,Burn::capacity> logs{};
    void update(double elapsed,const Burn& burn={});
    float sourceHeight(int layer, float x) const {
        if (layer == 2) return 51;
        int first = layer*2;
        float y=std::max({78.0f,logs[first].top(x),logs[first+1].top(x)});
        return layer==1 ? std::max(y,logs[4].top(x)) : y;
    }
};
} // namespace hearth
