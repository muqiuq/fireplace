#include "hearth.hpp"

namespace hearth {
namespace {
struct Rest {
    float center, length, radius, atlasY;
    // Heights at the two ends of the centerline, in hearth pixels.
    float left, right;
    float initialChar, finalChar, timeScale;
};

// Two pieces at the back and two nestled lower in the coals.
constexpr Rest places[] = {
    { 610, 836, 70, 415, 110, 201, 0.29f, 0.57f, 382},
    {1226, 898, 76, 895, 224, 110, 0.16f, 0.52f, 475},
    { 891, 934, 77, 159, 150,  87, 0.50f, 0.68f, 310},
    {1388, 612, 56, 660,  68,  95, 0.59f, 0.73f, 280}
};

// A coal gives way under one end at a time. The load transfers to the
// next support over a short, damped fall. No reverse travel or bounce.
struct Collapse { float start, distance; };
constexpr Collapse supports[4][6] = {
    {{16,8}, {73,11}, {169,6}, {268,9}, {486,7}, {897,5}},
    {{43,11}, {128,8}, {223,12}, {377,6}, {692,9}, {1082,7}},
    {{ 8,6}, {94,7}, {184,5}, {328,7}, {541,4}, {764,3}},
    {{31,4}, {61,3}, {150,5}, {286,3}, {428,3}, {836,2}}
};

float fall(double elapsed, Collapse event) {
    float duration=0.067f*std::sqrt(event.distance);
    float t=std::clamp(float(elapsed-event.start)/duration,0.0f,1.0f);
    // Accelerate under gravity, then compress the soft ash on contact.
    return event.distance*(t<0.8f ? 1.25f*t*t : 1-5*(1-t)*(1-t));
}
} // namespace

void Stack::update(double elapsed,float fuel) {
    float rearLoss=0;
    for (int i=0; i<4; ++i) {
        const auto& rest=places[i];
        // Leave a charred core for an indefinite burn. The cross section
        // wears away progressively while the grain stays attached.
        float wear=1-std::exp(-elapsed/rest.timeScale);
        float age=rest.initialChar+(rest.finalChar-rest.initialChar)*wear;
        float bed=rest.radius*0.24f*wear;
        // Small pieces finish first and settle into the bed of ash.
        float spent=std::min(1.f,(1-fuel)*(1+0.055f*i));
        age=std::min(1.f,age+(1-age)*spent*spent);
        bed+=rest.radius*0.68f*spent*spent;
        float drop=0;
        for (auto event : supports[i]) drop+=fall(elapsed,event);
        // The left end of the front piece shares some of the load at
        // the near side of the rear log, about a third along its length.
        if (i==0) rearLoss=bed+0.34f*drop;
        if (i==2) drop+=0.75f*rearLoss;

        bool leftHigh=rest.left>rest.right;
        float left=rest.left-bed-(leftHigh ? drop : 0);
        float right=rest.right-bed-(leftHigh ? 0 : drop);
        float sine=(right-left)/rest.length;
        float cosine=std::sqrt(1-sine*sine);
        // Keep the lower contact planted as the raised end pivots down.
        float initial=rest.right-rest.left;
        float span=std::sqrt(rest.length*rest.length-initial*initial);
        float shift=(cosine*rest.length-span)*0.5f;
        logs[i]={rest.center+(leftHigh ? -shift : shift),(left+right)*0.5f,
                 cosine,sine,rest.length,rest.radius,rest.atlasY,age};
    }
}
} // namespace hearth
