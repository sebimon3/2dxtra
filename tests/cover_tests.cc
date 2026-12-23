#include "../src/2dxtra/features/cover_assets.h"
#include "../src/2dxtra/features/covers.h"
#include "offset_fixture.h"
#include <iostream>
#include <cstdlib>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            std::cerr << __FILE__ << ":" << __LINE__ << ": " << #expr << '\n';                     \
            std::exit(EXIT_FAILURE);                                                               \
        }                                                                                          \
        ++checks;                                                                                  \
    } while (false)

int main(int argc, char** argv) {
    using namespace iidxtra::covers;
    std::int32_t checks = 0;
    CHECK(argc == 2);
    std::error_code ec;
    const auto files = scan(argv[1], ec);
    CHECK(!ec && files.size() == 32);
    std::array<std::string, names.size()> tall{};
    for (std::int32_t i = 11; i <= 14; ++i) {
        tall[i] = "arrow" + std::to_string(i) + ".png";
        auto f = files.at(tall[i]);
        CHECK(f.fits(i));
        f.gif = true;
        CHECK(!f.fits(i));
        f.gif = false;
        for (std::int32_t h : {0, 14, 15, 16, 40, 52, 90, 128, 129, 65535}) {
            f.h = h;
            CHECK(f.fits(i) == (h >= 15 && h <= 128));
        }
        f.h = 52;
        ++f.w;
        CHECK(!f.fits(i));
    }
    auto arrows = load(files, tall);
    for (std::int32_t i = 11; i <= 14; ++i) {
        std::int32_t w = sizes[i].w;
        CHECK(arrows.clips[i] && arrows.clips[i]->canvas_size.h == w);
        CHECK(arrows.images[i]->size() == 4 * w * w);
    }
    for (std::int32_t h = 15; h <= 128; ++h) {
        for (float bottom : {-0.5f, 15.5f, 722.5f}) {
            CHECK(note_y(bottom - 15, bottom, 0, h) == bottom - h);
            CHECK(note_y(bottom, bottom, 1, h) == bottom);
        }
    }
    CHECK(files.at("J06.png").fits(9) && !files.at("J06.png").fits(4));
    CHECK(files.at("L01.gif").fits(3) && !files.at("L01.gif").fits(bomb));
    CHECK(!files.at("invalid/cover/hidden.png").fits(0));
    auto all =
        load(files, {"L01.gif", "L01.png", "L01.gif", "L01.gif", "J01.png", "J02.png", "J03.png",
                     "J04.png", "J05.png", "J06.png", "F01.png", "N01.png", "N02.png", "N03.png",
                     "N04.png", "B01.png", "B02.png", "B03.png", "E01.gif"});
    if (!all.message.empty()) {
        std::cerr << all.message << '\n';
    }
    CHECK(all.message.empty());
    for (std::int32_t i = 0; i < 19; ++i) {
        CHECK(all.images[i] && all.images[i]->size() == sizes[i].w * sizes[i].h * 4);
    }
    CHECK(all.clips[0] == all.clips[2] && all.clips[0] == all.clips[3]);
    CHECK(all.clips[0]->at(1279, true) == 15 && all.clips[0]->at(1280, true) == 0);
    CHECK(all.clips[18]->at(19, false) == 0 && all.clips[18]->at(20, false) == 1);
    hit_clock one{100, true}, two{130, true};
    CHECK(one.frame(*all.clips[18], 150, true) == 2 && two.frame(*all.clips[18], 150, true) == 1);
    CHECK(one.frame(*all.clips[18], 330, true) == -1 && two.frame(*all.clips[18], 330, false) == 7);
    auto disposal = load(files, {"", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "",
                                 "", "dispose.gif"});
    CHECK(disposal.clips[18] && disposal.clips[18]->ends.back() == 100);
    auto compare = [&](const char* name, const clip& a) {
        std::ifstream reference(std::filesystem::path(argv[1]) / name, std::ios::binary);
        for (auto& frame : a->frames) {
            pixels expected(frame->size());
            reference.read(reinterpret_cast<char*>(expected.data()), expected.size());
            CHECK(reference.good() && expected == *frame);
        }
        CHECK(reference.peek() == EOF);
    };
    compare("L01.bgra", all.clips[0]);
    compare("E01.bgra", all.clips[18]);
    compare("dispose.bgra", disposal.clips[18]);
    for (std::int32_t row = 0; row < 4; ++row) {
        for (std::int32_t n = 0; n < 10; ++n) {
            auto c = route(std::string("judge_combo_") + char('0' + n) + "rgby"[row]);
            CHECK(c.index == 9 && c.x == n && c.y == row && c.rows == 4 && c.columns == 10);
            auto art = artwork(c, 47, "combo");
            CHECK(art.w == 740 && art.h == 400 && art.uv[0] == n / 10.f &&
                  art.uv[3] == (row + 1) / 4.f);
        }
    }
    CHECK(route("judge_p_great_white").x == 0 && route("judge_p_great_pink").x == 1 &&
          route("judge_p_great_blue").x == 2);
    CHECK(route("judge_great_yellow").index == 5 && route("judge_combo_4x").index == -1);
    CHECK(route("notes_auto_turn").index == 14 && route("notes_white").index == 11 &&
          route("notes_white_cn").index == -1);
    CHECK(!load(files, {"E01.gif"}).images[0]);
    const auto common = load(files, {"custom.PNG", "custom.PNG", "custom.PNG"});
    CHECK(common.message.empty() && common.images[0]);
    CHECK(common.images[0] == common.images[1] && common.images[1] == common.images[2]);
    const auto& buf = *common.images[0];
    CHECK(buf.size() == stride * height);
    CHECK(buf[0] == 3 && buf[1] == 2 && buf[2] == 1 && buf[3] == 127);
    CHECK(buf[buf.size() - 4] == 17 && buf.back() == 201);
    auto other =
        load(files, {"mixed/cover/sudden.png", "mixed/cover/hidden.png", "mixed/cover/lift.png"});
    CHECK(other.images[0] && other.images[1] && other.images[2]);
    CHECK((*other.images[0])[0] == 11 && (*other.images[1])[0] == 12 &&
          (*other.images[2])[0] == 13);
    auto bad = load(files, {"invalid/cover/sudden.png", "invalid/cover/hidden.png",
                            "invalid/cover/lift.png", "missing.png"});
    CHECK(!bad.images[0] && !bad.images[1] && !bad.images[2] && !bad.images[graph_index]);
    for (std::int32_t i = 0; i < 4; ++i) {
        CHECK(bad.message.find(names[i]) != std::string::npos);
    }
    CHECK(!load(files, {}).images[0]);
    CHECK(!load(files, {"../custom.PNG"}).images[0]);
    auto mixed = load(files, {"", "mixed/cover/lift.png", "shared/cover/cover.png"});
    CHECK(!mixed.images[0] && mixed.images[1] && mixed.images[2] && mixed.message.empty());
    CHECK((*mixed.images[1])[0] == 13 && (*mixed.images[2])[0] == 3);
    auto missing = load(files, {"missing.png", "custom.PNG", "invalid/cover/lift.png"});
    CHECK(!missing.images[0] && missing.images[1] && !missing.images[2]);
    CHECK(missing.message.find("HIDDEN+") == std::string::npos);
    auto graph_only = load(files, {"", "", "", "custom.PNG"});
    CHECK(!graph_only.images[0] && !graph_only.images[1] && !graph_only.images[2]);
    CHECK(graph_only.images[graph_index] && graph_only.message.empty());
    auto shared = load(files, {"custom.PNG", "", "", "custom.PNG"});
    CHECK(shared.images[0] && shared.images[0] == shared.images[graph_index]);
    auto invalid_graph = load(files, {"custom.PNG", "", "", "invalid/cover/sudden.png"});
    CHECK(invalid_graph.images[0] && !invalid_graph.images[graph_index]);
    graph_binding graph;
    for (std::int32_t w : {250, 204}) {
        for (std::int32_t n = 1; n <= 5; ++n) {
            std::int32_t word = 293 - (w + 55 * n - 16) / 2 - 16 + word_shift(n);
            std::int32_t first = word + w + 55 * n - 291 + (5 - n) * 55 - digit_shift(w, n);
            CHECK(word + w / 2 == 293);
            CHECK(first + 37 + (n - 1) * 55 / 2 == 293);
        }
    }
    std::int32_t calls_made = 0;
    auto setter = [&](std::int32_t clip, const descriptor* art, bool flag) {
        ++calls_made;
        return clip == 9 && art->id == 2085 && art->w == 432 && art->h == 724 && art->uv[0] == 0 &&
                       art->uv[1] == 1 && art->uv[2] == 0 && art->uv[3] == 1 && !flag
                   ? 0
                   : -1;
    };
    CHECK(!graph.bind(1, 9, setter));
    graph.owner = 1;
    graph.art.id = 2085;
    CHECK(!graph.bind(2, 9, setter) && !graph.bind(1, -1, setter) && !calls_made);
    CHECK(graph.bind(1, 9, setter) && graph.bind(1, 9, setter));
    CHECK(!graph.bind(1, 10, setter));
    CHECK(!graph.bind(2, 10, setter, true) && !graph.bind(1, -1, setter, true));
    for (std::int32_t i = 0; i < 1200; ++i) {
        CHECK(graph.bind(1, 10 + i % 17, setter, true));
    }
    CHECK(calls_made == 3);
    CHECK(graph.bind(1, 9, setter) && calls_made == 4);
    graph = {};
    CHECK(!graph.active(1) && graph.art.id == -1);
    CHECK(!guarded_address{}.matches());
    for (const auto& version : fixture::september) {
        auto image = fixture::make_image(version);
        CHECK(image);
        const auto resolved = resolve_offsets(image.get());
        CHECK(resolved && resolved->GAME_VERSION == version.name);
        const auto& art = resolved->ARTWORK;
        CHECK(art.POOL_DRAW.address == resolved->SPRITE_DRAW_FN);
        const auto& bind = art.SPRITE_BIND;
        CHECK(bind.address && !bind.matches());
        std::memcpy(bind.address, bind.bytes.data(), bind.bytes.size());
        CHECK(bind.matches() && bind.target()[0] == 0xff);
        bind.address[bind.bytes.size() - 1] ^= 1;
        CHECK(!bind.matches());
        std::array<std::uintptr_t, 0x130 / 8> stack{};
        stack[0x88 / 8] = art.SPRITE_CALL.after_call();
        stack[0xc8 / 8] = art.LANE_CALL.after_call();
        CHECK(slot(stack.data(), art) == -1);
        const std::array calls{art.SUDDEN_CALL, art.HIDDEN_CALL, art.LIFT_CALL};
        for (std::int32_t i = 0; i < 3; ++i) {
            stack.back() = calls[i].after_call();
            CHECK(slot(stack.data(), art) == i);
        }
        stack[0xc8 / 8]++;
        CHECK(slot(stack.data(), art) == -1);
        stack[0xc8 / 8]--;
        stack[0x88 / 8]++;
        CHECK(slot(stack.data(), art) == -1);
    }
    descriptor sprite{8, 432, 724, {.1f, .5f, .2f, .7f}, 33, "lane000"};
    CHECK(!replace(sprite, -1) && sprite.id == 8);
    sprite.w++;
    CHECK(!replace(sprite, 2) && sprite.id == 8);
    sprite.w--;
    CHECK(replace(sprite, 2) && sprite.id == 2 && sprite.reserved == 33);
    CHECK(sprite.uv[0] == 0 && sprite.uv[1] == 1 && sprite.uv[2] == 0 && sprite.uv[3] == 1);
    CHECK(std::string(sprite.name) == "lane000" && sprite.w == 432 && sprite.h == 724);
    // Replay the backing size, name and ID recorded by the first live trace.
    descriptor atlas{244482048, 512,      1024, {1.f / 512, 433.f / 512, 1.f / 1024, 725.f / 1024},
                     33,        "lane000"};
    CHECK(compatible(atlas));
    CHECK(!replace(atlas, -1) && atlas.w == 512 && atlas.id == 244482048);
    auto other_atlas = atlas;
    other_atlas.name = "lane000x";
    CHECK(!replace(other_atlas, 42));
    other_atlas.name = reinterpret_cast<const char*>(1);
    CHECK(!compatible(other_atlas));
    other_atlas = atlas;
    other_atlas.h = 512;
    CHECK(!compatible(other_atlas));
    CHECK(replace(atlas, 42) && atlas.id == 42 && atlas.w == 432 && atlas.h == 724);
    CHECK(atlas.uv[0] == 0 && atlas.uv[1] == 1 && atlas.uv[2] == 0 && atlas.uv[3] == 1);
    CHECK(atlas.reserved == 33 && std::string(atlas.name) == "lane000");
    std::cout << checks << " cover checks passed\n";
}
