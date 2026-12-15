#pragma once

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
    void setFuel(float value) { fuelLeft=std::clamp(value,0.f,1.f); }
    void addWood() { burnTime=0; stack.update(0); }
    void setHeat(float value);
    void setSparks(float value) { sparkRate=std::clamp(value,0.0f,2.0f); }
    float heat() const { return intensity; }
    double seconds() const { return tick * step; }
    double burnSeconds() const { return burnTime; }
    const std::vector<Spark>& sparks() const { return particles; }
    const Pixels& texture();
    const hearth::Stack& wood() const { return stack; }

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
    float fuelLeft=1;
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
};
