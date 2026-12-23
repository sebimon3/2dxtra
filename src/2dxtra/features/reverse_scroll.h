#pragma once
#include <cstdint>

namespace iidxtra::reverse_scroll {
    // Coordinates are lane-local edges, not rows of the 724px cover texture.
    constexpr std::int32_t field = 723;
    constexpr std::int32_t edge(std::int32_t y) {
        return field - y;
    }
    constexpr std::int32_t rect(std::int32_t y, std::int32_t height) {
        return edge(y) - height;
    }
    constexpr float tall(float top, float v, std::int32_t height) {
        return top + v * height;
    }
    inline std::int32_t mode = 0; // 2 = rising, 0 or legacy 1 = normal; sampled at field load
    inline bool ready = false;
    void install_hook(bool effects_available);
    void shutdown();
    void begin_play();
    void end_play();
    bool rising();
    void hold_sprite(std::uintptr_t sprite, std::uintptr_t caller);
    void invert_scale(std::uintptr_t sprite);
    std::int32_t beam(std::uintptr_t sprite, std::int32_t y, std::int32_t column,
                      std::uint32_t player);
    std::int32_t burst(std::int32_t y);
}
