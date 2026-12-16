#pragma once

#include "chemistry.hpp"
#include "hearth.hpp"
#include <array>
#include <cstdint>
#include <random>
#include <vector>

struct Spark {
    float x, y, vx, vy, life, lifetime, size;
    bool cinder = false;
};

class Fire {
public:
    static constexpr int width = 288, height = 120;
    static constexpr double step = 1.0 / 60.0;
    using Pixels = std::array<std::uint8_t, width * height * 4>;

    explicit Fire(unsigned seed = 42);
    void advance();
    void setBurn(const Burn& value) { burn=value; }
    void setHeat(float value);
    void setSparks(float value) { sparkRate=std::clamp(value,0.0f,2.0f); }
    void setChemistry(const Chemistry& value);
    float heat() const { return intensity; }
    double seconds() const { return tick * step; }
    double burnSeconds() const { return burnTime; }
    const std::vector<Spark>& sparks() const { return particles; }
    const Pixels& texture();
    const hearth::Stack& wood() const { return stack; }

    // Flame colors from chemicals. The dye only reads the flow, so the gas,
    // sparks and wood above stay exactly the same with or without it.
    struct ColorSpark { Spark spark; int kind; };
    bool tinted() const { return dyeLeft || roomTint[3]>0.004f; }
    const std::uint8_t* tint();
    const std::array<float,4>& tintLight() const { return roomTint; }
    const std::vector<ColorSpark>& colorSparks() const { return colored; }

private:
    // Velocity in grid cells per step. Each depth has its own burning gas
    // density. All three travel in the same buoyant air current.
    struct Cell { float u, v, gas[3]; };
    static constexpr int count = width * height;
    using Grid = std::vector<Cell>;
    using Field = std::vector<float>;

    std::mt19937 rng;
    Grid air, next;
    Field pressure, divergence, curl, glow;
    Pixels pixels{};
    std::vector<Spark> particles;
    std::uint64_t tick = 0;
    float intensity = 1.0f;
    Burn burn;
    float sparkRate = 1.0f;
    float gust = 0.0f;
    double burnTime = 0;
    hearth::Stack stack;

    float random();
    Cell sample(float x, float y) const;
    void advect();
    void inject();
    void project();
    void driftSparks();
    void shedCinders(const hearth::Stack& previous);

    // Premultiplied color and coverage, allocated with the first throw.
    struct Dye { float r, g, b, a; };
    std::vector<Dye> dye, dyeNext;
    std::vector<std::uint8_t> tintPixels;
    Chemistry chemistry;
    std::array<unsigned,Chemistry::kinds> seen{};
    std::array<float,Chemistry::kinds> burst{100,100,100,100,100};
    std::array<bool,Chemistry::kinds> handful{};
    std::array<float,4> roomTint{};
    std::vector<ColorSpark> colored;
    // A separate generator keeps the regular sparks identical.
    std::mt19937 colorRng{7};
    bool dyeLeft = false;

    float colorRandom();
    void advanceColors();
    void advectDye();
    void injectDye();
    void driftColors();
};
