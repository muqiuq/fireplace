#pragma once
#include "remote.hpp"
#include <vector>

namespace lettering {
constexpr int width = 2048;
constexpr int height = 512;
constexpr int maskWidth(Effect effect) { return effect==Effect::Flames ? height : width; }

// A single beat in the timed sequence. Keep the absolute index so repeated
// letters can occupy different flames even when the same mask is reused.
struct Beat {
    int index;
    float phase;
};
Beat beat(int count,float elapsed,float remaining);
std::vector<std::string> splitLetters(const std::string& text);
std::vector<unsigned char> rasterize(const std::string& text, Effect effect);
}
