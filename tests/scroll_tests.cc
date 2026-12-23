#include "../src/2dxtra/features/reverse_scroll.cc"
#include "offset_fixture.h"
#include <iostream>
#include <cstdlib>

namespace bm2dx {
    std::uint8_t* base;
    std::optional<offsets> addr;
    state_t* state;
}
namespace iidxtra::note_colors {
    bool available() {
        return true;
    }
}

namespace {
    std::uint32_t checks;
    float scale_x, scale_y;
    void scale(std::uintptr_t, float x, float y) {
        scale_x = x;
        scale_y = y;
    }
#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            std::cerr << __FILE__ << ":" << __LINE__ << ": " << #expr << '\n';                     \
            std::exit(EXIT_FAILURE);                                                               \
        }                                                                                          \
        ++checks;                                                                                  \
    } while (false)
}

void run(const fixture::version& version) {
    using namespace iidxtra::reverse_scroll;
    bm2dx::state_t state{};
    bm2dx::state = &state;
    auto image = fixture::make_image(version);
    CHECK(image);
    bm2dx::base = image.get();
    bm2dx::addr = resolve_offsets(bm2dx::base);
    CHECK(bm2dx::addr && bm2dx::addr->GAME_VERSION == version.name);
    const auto& layout = bm2dx::addr->UPSCROLL;
    CHECK(layout.TAIL_A.after_call() == std::uintptr_t(bm2dx::addr->BSS_END_SPRITE_RETURN));
    CHECK(layout.TAIL_B.after_call() == std::uintptr_t(bm2dx::addr->CN_END_SPRITE_RETURN));
    const auto span = version.code + 4096;
    std::memset(bm2dx::base + 4096, 0x90, version.code);
    auto seed = [&](location member) {
        const auto& guard = layout.*member;
        CHECK(guard.address && guard.bytes.size() == 12);
        CHECK(guard.address + guard.bytes.size() <= bm2dx::base + span);
        std::memcpy(guard.address, guard.bytes.data(), guard.bytes.size());
    };
    for (auto s : sites) {
        seed(s.member);
    }
    for (auto member : dependencies) {
        seed(member);
    }
    const auto original = std::vector<std::uint8_t>(bm2dx::base, bm2dx::base + span);
    auto mismatch = [&](location member) {
        auto& byte = *(layout.*member).address;
        byte ^= 1;
        install_hook(true);
        CHECK(!ready);
        byte ^= 1;
    };
    for (auto s : sites) {
        mismatch(s.member);
    }
    for (auto member : dependencies) {
        mismatch(member);
    }
    DWORD previous;
    CHECK(VirtualProtect(bm2dx::base, span, PAGE_EXECUTE_READ, &previous));
    install_hook(false);
    CHECK(!ready);
    install_hook(true);
    CHECK(ready);
    for (auto s : sites) {
        CHECK(*(layout.*s.member).address == 0xe9);
    }
    alignas(16) std::uint8_t stack[256]{};
    Context c{};
    c.rsp = std::uintptr_t(stack);
    auto at = [&](std::int32_t n) -> std::int32_t& {
        return *reinterpret_cast<std::int32_t*>(stack + n);
    };
    auto fire = [&](location member) {
        for (auto& s : sites) {
            if (s.member == member) {
                s.callback(c);
                return;
            }
        }
        CHECK(false);
    };
    std::uintptr_t table[28]{};
    table[26] = std::uintptr_t(&scale);
    auto* vt = table;
    auto sprite = std::uintptr_t(&vt);
    mode = 2;
    state.play_style = 1;
    begin_play();
    CHECK(!rising());
    state.play_style = 0;
    state.p1_active = state.p2_active = 1;
    begin_play();
    CHECK(!rising());
    state.p2_active = 0;
    state.game_type = 9;
    begin_play();
    CHECK(!rising());
    state.game_type = 0;
    for (std::int32_t m : {0, 1, 2}) {
        mode = m;
        begin_play();
        mode = 0;
        CHECK(rising() == (m == 2));
        for (std::int32_t y = 0; y <= 723; ++y) {
            std::int32_t leading = m == 2 ? 723 - y : y;
            c.r9 = y;
            at(0x30) = 2;
            fire(&map::TAP);
            CHECK(std::int32_t(c.r9) == leading && at(0x30) == (m == 2 ? 1 : 2));
            for (std::int32_t h : {15, 40, 52, 90, 128}) {
                CHECK(tall(leading - .5f, 0, h) == leading - .5f &&
                      tall(leading - .5f, 1, h) == leading + h - .5f);
            }
            c.r9 = std::uint32_t(y - 2);
            fire(&map::MEASURE);
            CHECK(std::int32_t(c.r9) == (m == 2 ? 723 - y : y - 2));
            c.rbx = y;
            fire(&map::RED_LINE);
            CHECK(std::int32_t(c.rbx) == leading + (m == 2 ? 7 : 0));
            c.rbx = y;
            fire(&map::BPM_POSITION);
            CHECK(std::int32_t(c.rbx) == leading);
            c.rcx = sprite;
            c.r8 = 2;
            scale_y = 0;
            fire(&map::BPM_BASE);
            CHECK(c.r8 == 2 && scale_y == (m == 2 ? -1.f : 0.f));
            float phase = y / 723.f;
            c.xmm2.f32[0] = phase;
            c.xmm6.f32[0] = phase;
            fire(&map::BPM_PULSE);
            CHECK(c.xmm2.f32[0] == (m == 2 ? -phase : phase) && c.xmm6.f32[0] == phase);
            CHECK(burst(y - 3) == (m == 2 ? leading + 3 : y - 3));
            CHECK(beam(sprite, y - 723, y % 8, 0) == (m == 2 ? 1446 - y : y - 723));
            for (auto r : {&map::SUDDEN, &map::HIDDEN, &map::LIFT}) {
                const std::int32_t before = r == &map::SUDDEN ? y - 723 : y;
                c.r8 = std::uint32_t(before);
                fire(r);
                CHECK(std::int32_t(c.r8) == (m == 2 ? -before : before));
            }
        }
        CHECK(scale_y == (m == 2 ? -1.f : 0.f));
        for (auto offset : {0x60, 0x70, 0x80}) {
            at(offset + 4) = 93;
            at(offset + 12) = 211;
        }
        fire(&map::HOLD_CLIPS);
        for (auto offset : {0x60, 0x70, 0x80}) {
            CHECK(at(offset + 4) == (m == 2 ? 419 : 93) && at(offset + 12) == 211);
        }
        for (auto ret : {layout.HEAD_A.after_call(), layout.HEAD_B.after_call(),
                         layout.HEAD_C.after_call(), layout.TAIL_A.after_call(),
                         layout.TAIL_B.after_call(), layout.BODY.after_call(), std::uintptr_t(0)}) {
            *reinterpret_cast<std::uintptr_t*>(stack + 0x58) = ret;
            c.rax = std::uint32_t(-200);
            fire(&map::HOLD_POSITION);
            CHECK(std::int32_t(c.rax) == (m == 2 && ret ? 923 : -200));
            scale_y = 0;
            hold_sprite(sprite, ret);
            CHECK(scale_y == (m == 2 && ret && ret != layout.BODY.after_call() ? -1.f : 0.f));
        }
        c.xmm10.f32[0] = 3.25f;
        fire(&map::HOLD_SCALE);
        CHECK(c.xmm10.f32[0] == (m == 2 ? -3.25f : 3.25f));
        auto& batch = bm2dx::addr->ARTWORK.NOTE_BATCH_DATA;
        auto saved = batch;
        batch = stack;
        c.rax = std::uintptr_t(stack);
        c.rbx = 0;
        at(12) = 0;
        at(20) = 292;
        fire(&map::CLIP);
        CHECK(at(12) == (m == 2 ? 431 : 0));
        batch = saved;
        end_play();
        CHECK(!rising());
        if (m == 2) {
            CHECK(beam(sprite, 0, 0, 0) == 0);
            CHECK(scale_y == 1.f);
        }
    }
    shutdown();
    CHECK(!ready && !std::memcmp(bm2dx::base, original.data(), span));
    std::cout << version.name << " hooks installed and restored: " << std::size(sites) << '\n';
}

int main() {
    for (const auto& version : fixture::september) {
        run(version);
    }
    std::cout << checks << " scroll checks passed\n";
}
