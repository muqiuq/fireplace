#pragma once
#include "fire.hpp"
#include "remote.hpp"
#include "slot.hpp"
#include "video.hpp"

#include <chrono>
#include <map>
#include <memory>
#include <string>

class Space;

class Renderer {
public:
    explicit Renderer(const std::string& assetPath);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    void reload();
    void draw(Fire& fire, int width, int height, int limit, const DisplayState& state);
    // Fill the window with a video instead of the fire. Only the PIN stays on top.
    void drawVideo(const VideoFrame& frame,int width,int height,const std::string& label);
    // Draw the slot machine instead of the fire, or on top of it while the chicken is frying.
    void drawSlot(const SlotMachine::View& view,int width,int height,int limit,const std::string& label,bool overFire);
    static void saveFrame(const std::string& path, int width, int height);
private:
    void drawSparks(const Fire& fire, float sx, float sy);
    void drawColorSparks(const Fire& fire, float sx, float sy);
    struct Label {
        unsigned texture = 0;
        std::string text;
        Effect effect = Effect::Plain;
    };
    Label note, embers, smoke, pairing;
    std::string sequence;
    std::vector<std::string> letters;
    int lastBeat = -1;
    float flameX = 0, flameY = 0, lastTime = 0;
    void bindFlame(const Caption& state,const Fire::Pixels& field,
                   const hearth::Stack& stack,float sx,float sy);
    void bindLabel(Label& label,const std::string& text,Effect effect);
    unsigned labelProgram = 0;
    void drawLabel(Label& label, const std::string& text, Effect effect,
                   float position, float time, float fade, int w, int h);
    void resizeTarget(int w, int h);

    std::string assets;
    unsigned vao = 0, buffer = 0, program = 0, sparkProgram = 0;
    // The chemistry variant renders only while colored dye remains.
    unsigned chemistryProgram = 0, colorSparkProgram = 0, active = 0;
    unsigned textures[4]{}, tintTexture = 0;
    unsigned videoProgram = 0, planes[3]{};
    int videoWidth = 0, videoHeight = 0;
    unsigned long uploaded = 0;
    struct Text {
        unsigned texture=0;
        int width=0, height=0;
        int unused=0;                       // Frames since it was last drawn
    };
    struct SlotPainter;
    struct SlotScene;
    std::map<std::string,Text> texts;       // Keyed by size and content
    unsigned slotProgram = 0, slotArray = 0, slotBuffer = 0, slotTexture = 0;
    std::unique_ptr<Space> space;           // Only while an egg is being laid
    std::chrono::steady_clock::time_point skyDrawn;
    unsigned target = 0, framebuffer = 0;
    int targetWidth = 0, targetHeight = 0;
};
