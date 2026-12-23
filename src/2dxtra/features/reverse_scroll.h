#pragma once
#include <cstdint>

namespace iidxtra::reverse_scroll
{
    // Coordinates are lane-local edges, not rows of the 724px cover texture.
    constexpr int field = 723;
    constexpr int edge(int y) { return field - y; }
    constexpr int rect(int y, int height) { return edge(y) - height; }
    constexpr float tall(float top, float v, int height) { return top + v * height; }
    constexpr int hold_part(std::uintptr_t caller)
    {
        switch (caller) {
        case 0x82f540: case 0x82f62a: case 0x82f6a1: return 1;
        case 0x82f5ab: case 0x82f789: return 2;
        case 0x82f887: return 3;
        default: return 0;
        }
    }
    inline int mode = 0; // 2 = rising, 0 or legacy 1 = normal; sampled at field load
    inline bool ready = false;
    void install_hook(bool effects_available);
    void shutdown();
    void begin_play();
    void end_play();
    bool rising();
    void hold_sprite(std::uintptr_t sprite, std::uintptr_t caller);
    void invert_scale(std::uintptr_t sprite);
    int beam(std::uintptr_t sprite, int y, int column, unsigned player);
    int burst(int y);
}
