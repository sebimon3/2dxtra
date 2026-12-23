#pragma once
#include <cstdint>
#include <array>
#include <string>

namespace iidxtra::covers {
    inline std::array<std::string, 19> selections;
    inline constexpr std::array keys{"pgreat",     "great",        "good",      "bad",
                                     "poor",       "combo",        "disc",      "white_note",
                                     "black_note", "scratch_note", "auto_note", "white_beam",
                                     "black_beam", "scratch_beam", "bomb"};
    void tick();
    struct note_art {
        void* texture;
        float uv[4];
        std::int32_t height;
    };
    constexpr float note_y(float native_y, float bottom, float v, std::int32_t height) {
        return height > 15 ? bottom - (1.f - v) * height : native_y;
    }
    // The draw callback releases one reference per non-null texture.
    bool note_batch(std::int32_t player, std::int32_t count, note_art* out);
    void install_hook();
    bool effects_available();
    void reload();
    void end_play();
    void render();
    bool shutdown();
}
