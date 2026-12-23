#include "reverse_scroll.h"
#include "note_colors.h"
#include "../game.h"
#include <array>
#include <atomic>
#include <cstring>
#include <safetyhook.hpp>

namespace iidxtra::reverse_scroll {
    namespace {
        using Context = SafetyHookContext;
        std::atomic_bool active{};
        std::array<std::uintptr_t, 16> inverted_beams{};

        void note(Context& c) {
            if (!active) {
                return;
            }
            const std::int32_t y = std::int32_t(c.r9);
            // After both native visibility decisions. Switch bottom to top alignment.
            c.r9 = std::uint32_t(edge(y));
            *reinterpret_cast<std::int32_t*>(c.rsp + 0x30) = 1;
        }

        void clip(Context& c) {
            const auto& art = bm2dx::addr->ARTWORK;
            // The renderer has copied its clip into this player's batch.
            if (!active || (c.rbx && c.rbx != art.NOTE_BATCH_STRIDE) ||
                c.rax != reinterpret_cast<std::uintptr_t>(art.NOTE_BATCH_DATA)) {
                return;
            }
            auto* box = reinterpret_cast<std::int32_t*>(c.rax + c.rbx + 8);
            box[1] = rect(box[1], box[3]);
        }

        void hold_rects(Context& c) {
            if (!active) {
                return;
            }
            // Span, overlap correction and culling have finished. Three independent
            // stack-local clips are consumed by the cap, body and release sprites.
            for (auto offset : {0x60, 0x70, 0x80}) {
                auto* box = reinterpret_cast<std::int32_t*>(c.rsp + offset);
                box[1] = rect(box[1], box[3]);
            }
        }

        bool is_cap(std::uintptr_t caller) {
            const auto& s = bm2dx::addr->UPSCROLL;
            return caller == s.HEAD_A.after_call() || caller == s.HEAD_B.after_call() ||
                   caller == s.HEAD_C.after_call() || caller == s.TAIL_A.after_call() ||
                   caller == s.TAIL_B.after_call();
        }

        void hold_position(Context& c) {
            if (!active) {
                return;
            }
            const auto caller = *reinterpret_cast<const std::uintptr_t*>(c.rsp + 0x58);
            if (is_cap(caller) || caller == bm2dx::addr->UPSCROLL.BODY.after_call()) {
                c.rax = static_cast<std::uint32_t>(edge(static_cast<std::int32_t>(c.rax)));
            }
        }

        // Both layers brighten toward their bottom pivot. Keep that pivot on
        // the line and reflect the fade, preserving the native beat envelope.
        void bpm_base(Context& c) {
            if (rising()) {
                invert_scale(c.rcx);
            }
        }
        void bpm_pulse(Context& c) {
            if (rising()) {
                c.xmm2.f32[0] *= -1.f;
            }
        }
        void artwork(Context& c) {
            if (active) {
                c.r8 = std::uint32_t(rect(std::int32_t(c.r8), field));
            }
        }

        // The number layers are separate movie clips. Retain their upright glyphs
        // and move the readout band to the other edge of its 723-unit container.
        constexpr std::int32_t readout = 32;
        void upper_label(Context& c) {
            if (rising()) {
                c.r8 = std::uint32_t(edge(std::int32_t(c.r8) + field) - field + readout);
            }
        }
        void lower_label(Context& c) {
            if (rising()) {
                c.r8 = std::uint32_t(edge(std::int32_t(c.r8)) - readout);
            }
        }

        using map = upscroll_offsets;
        using location = guarded_address map::*;
        struct site {
            location member;
            void (*callback)(Context&);
        };

        constexpr site sites[] = {
            {&map::TAP, note},
            {&map::CLIP, clip},
            {&map::MEASURE,
             [](Context& c) {
                 if (active) {
                     c.r9 = static_cast<std::uint32_t>(rect(static_cast<std::int32_t>(c.r9), 2));
                 }
             }},
            // Keep the bottom pivot. The next instruction after its setter is
            // independently patched by play_visuals::no_bpm_gradient.
            {&map::RED_LINE,
             [](Context& c) {
                 if (active) {
                     c.rbx = static_cast<std::uint32_t>(edge(static_cast<std::int32_t>(c.rbx)) + 7);
                 }
             }},
            {&map::BPM_POSITION,
             [](Context& c) {
                 if (active) {
                     c.rbx = static_cast<std::uint32_t>(edge(static_cast<std::int32_t>(c.rbx)));
                 }
             }},
            {&map::BPM_BASE, bpm_base},
            {&map::BPM_PULSE, bpm_pulse},
            {&map::SUDDEN, artwork},
            {&map::HIDDEN, artwork},
            {&map::LIFT, artwork},
            {&map::UPPER_LABEL, upper_label},
            {&map::HIDDEN_LABEL, lower_label},
            {&map::LIFT_LABEL, lower_label},
            {&map::HOLD_CLIPS, hold_rects},
            {&map::HOLD_POSITION, hold_position},
            {&map::HOLD_SCALE,
             [](Context& c) {
                 if (active) {
                     c.xmm10.f32[0] *= -1.f;
                 }
             }},
        };
        std::array<SafetyHookMid, std::size(sites)> hooks;
        constexpr location dependencies[] = {
            &map::TAP_ALIGN,   &map::COPY_CLIP, &map::BATCH_LOOKUP, &map::HOLD_WRAPPER,
            &map::HOLD_FRAME,  &map::RED_DRAW,  &map::TAIL_A,       &map::HEAD_A,
            &map::HEAD_B,      &map::HEAD_C,    &map::TAIL_B,       &map::BODY,
            &map::BOMB_ANCHOR,
        };
    }

    bool rising() {
        return active;
    }

    static void set_vertical_scale(std::uintptr_t sprite, float factor) {
        // AFP's native scale setter, also used by the game's inverted covers.
        auto table = *reinterpret_cast<const std::uintptr_t* const*>(sprite);
        reinterpret_cast<void (*)(std::uintptr_t, float, float)>(table[0xd0 / 8])(sprite, 1.f,
                                                                                  factor);
    }
    void invert_scale(std::uintptr_t sprite) {
        set_vertical_scale(sprite, -1.f);
    }

    void hold_sprite(std::uintptr_t sprite, std::uintptr_t caller) {
        // The body has its own length-dependent scale at HOLD_SCALE.
        if (rising() && is_cap(caller)) {
            invert_scale(sprite);
        }
    }

    std::int32_t beam(std::uintptr_t sprite, std::int32_t y, std::int32_t column,
                      std::uint32_t player) {
        if (player > 1 || std::uint32_t(column) >= 8) {
            return y;
        }
        // Restore a reused movie layer only on its next live update.
        auto& owned = inverted_beams[player * 8 + column];
        if (rising()) {
            invert_scale(sprite);
            owned = sprite;
        } else if (owned) {
            if (owned == sprite) {
                set_vertical_scale(sprite, 1.f);
            }
            owned = 0;
        }
        return rising() ? edge(y) : y;
    }

    std::int32_t burst(std::int32_t y) {
        return rising() ? edge(y) : y;
    }

    void end_play() {
        active = false;
    }

    void begin_play() {
        const bool supported = ready && bm2dx::state && bm2dx::state->game_type != 9 &&
                               bm2dx::state->play_style == 0 &&
                               !(bm2dx::state->p1_active && bm2dx::state->p2_active);
        active = supported && mode == 2;
    }

    void shutdown() {
        end_play();
        ready = false;
        for (auto& h : hooks) {
            h.reset();
        }
    }

    void install_hook(bool effects_available) {
        if (!effects_available || !note_colors::available()) {
            return;
        }
        const auto& layout = bm2dx::addr->UPSCROLL;
        for (auto dependency : dependencies) {
            if (!(layout.*dependency).matches()) {
                return;
            }
        }
        for (const auto& site : sites) {
            if (!(layout.*site.member).matches()) {
                return;
            }
        }
        for (std::size_t i = 0; i < hooks.size(); ++i) {
            const auto& site = sites[i];
            hooks[i] = safetyhook::create_mid((layout.*site.member).address, site.callback);
            if (!hooks[i]) {
                shutdown();
                return;
            }
        }
        ready = true;
    }
}
