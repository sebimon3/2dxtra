#include "covers.h"
#include "cover_assets.h"
#include "live_timing.h"
#include "reverse_scroll.h"
#include <atomic>
#include <mutex>
#include <d3d9.h>
#include <safetyhook.hpp>
#include <imgui.h>

namespace iidxtra::covers {
    namespace {
        using Microsoft::WRL::ComPtr;
        SafetyHookMid hook;
        const artwork_offsets& artwork_sites() {
            return bm2dx::addr->ARTWORK;
        }
        std::filesystem::path root;
        catalog files;
        std::mutex mutex;
        std::atomic_bool enabled = false;
        assets requested;
        std::string error;

        // Keep borrowed registry IDs stable during play. Classic
        // managed textures survive Reset; Ex uses the reset-persistent default pool.
        struct texture {
            IDirect3DDevice9* owner = nullptr;
            ComPtr<IDirect3DTexture9> gpu;
            ComPtr<IDirect3DTexture9> staging;
            clip playing;
            std::uint64_t start = 0;
            image uploaded;
            std::int32_t id = -1;
            size allocation{};

            bool upload(IDirect3DDevice9* device, const image& data, size dim = sizes[0]) {
                const std::int32_t width = dim.w, height = dim.h, stride = width * 4;
                if (!data || data->size() != std::size_t(stride * height)) {
                    return false;
                }
                if (!device || (owner && owner != device)) {
                    return false;
                }
                if (uploaded == data) {
                    return true;
                }
                ComPtr<IDirect3DDevice9Ex> ex;
                const auto query = device->QueryInterface(IID_PPV_ARGS(&ex));
                if (query != E_NOINTERFACE && FAILED(query)) {
                    return false;
                }
                auto create = [&](D3DPOOL pool, ComPtr<IDirect3DTexture9>& out) {
                    return SUCCEEDED(device->CreateTexture(width, height, 1, 0, D3DFMT_A8R8G8B8,
                                                           pool, out.ReleaseAndGetAddressOf(),
                                                           nullptr));
                };
                // A queued batch may still reference this allocation. Resize only after end_play.
                if (gpu && (allocation.w != width || allocation.h != height)) {
                    return false;
                }
                if (!gpu && !create(ex ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED, gpu)) {
                    return false;
                }
                allocation = dim;
                owner = device;
                if (ex && !staging && !create(D3DPOOL_SYSTEMMEM, staging)) {
                    return false;
                }
                auto* target = ex ? staging.Get() : gpu.Get();
                D3DLOCKED_RECT lock{};
                if (FAILED(target->LockRect(0, &lock, nullptr, 0))) {
                    return false;
                }
                for (std::int32_t y = 0; y < height; ++y) {
                    std::memcpy(static_cast<std::byte*>(lock.pBits) + y * lock.Pitch,
                                data->data() + y * stride, stride);
                }
                if (FAILED(target->UnlockRect(0)) ||
                    (ex && FAILED(device->UpdateTexture(staging.Get(), gpu.Get())))) {
                    return false;
                }
                if (id < 0) {
                    id = reinterpret_cast<std::int32_t (*)(IDirect3DTexture9*)>(
                        bm2dx::addr->TEXTURE_REGISTER_FN)(gpu.Get());
                }
                if (id < 0) {
                    return false;
                }
                uploaded = data;
                return true;
            }
        };
        std::array<texture, names.size()> textures;
        SafetyHookMid graph_load, graph_name, graph_draw;
        SafetyHookMid graph_submit, word_position, digit_position;
        thread_local const descriptor* pending_graph = nullptr;
        thread_local bool submitted = false;
        graph_binding graph;
        thread_local std::uintptr_t drawing_graph = 0;
        std::int32_t (*set_graph_texture)(std::int32_t, const descriptor*, bool) = nullptr;
        std::int32_t (*set_graph_property)(std::int32_t, std::int32_t, std::uintptr_t) = nullptr;
        constexpr std::uint32_t static_lane =
            1; // lane001.ifs: one 432x724 sprite, no animated layer

        std::array<SafetyHookMid, 8> extra;
        std::array<std::array<note_art, 512>, 2> notes{};
        std::array<hit_clock, 16> clocks{};
        std::array<texture, 16> explosions;
        std::atomic_bool art_enabled = false;
        auto device9() {
            return *reinterpret_cast<IDirect3DDevice9**>(bm2dx::addr->D3D9_DEVICE);
        }

        bool prepare(std::int32_t i) {
            auto& t = textures[i];
            auto& a = requested.clips[i];
            if (!a) {
                return false;
            }
            if (t.playing == a) {
                return t.owner == device9();
            }
            if (!t.upload(device9(), a->frames[0], a->canvas_size)) {
                return false;
            }
            t.playing = a;
            t.start = GetTickCount64();
            return true;
        }

        void assign(descriptor* dst) {
            if (pending_graph) {
                *dst = *pending_graph;
                pending_graph = nullptr;
                submitted = true;
                return;
            }
            if (!art_enabled || !dst->name || dst->id <= 0) {
                return;
            }
            auto c = route(dst->name);
            if (c.index < 0) {
                return;
            }
            const std::lock_guard guard(mutex);
            if (!prepare(c.index)) {
                return;
            }
            *dst = artwork(c, textures[c.index].id, dst->name);
        }

        void batch_note(SafetyHookContext& ctx) {
            if (!art_enabled) {
                return;
            }
            const auto& sites = artwork_sites();
            const auto delta = ctx.rbx - reinterpret_cast<std::uintptr_t>(sites.NOTE_BATCH_DATA);
            if (delta && delta != sites.NOTE_BATCH_STRIDE) {
                return;
            }
            std::uint32_t n = *reinterpret_cast<std::uint32_t*>(ctx.rbx);
            if (n >= 512) {
                return;
            }
            const std::lock_guard guard(mutex);
            auto& item = notes[delta != 0][n];
            item = {};
            auto raw = reinterpret_cast<const char*>(ctx.rsp + 0x20);
            auto name = *reinterpret_cast<const char* const*>(raw + 0x30);
            if (!name) {
                return;
            }
            std::int32_t i = route(name).index;
            if (i < 11 || i > 14) {
                return;
            }
            if (!prepare(i)) {
                return;
            }
            std::memcpy(item.uv, raw + 0x1c, sizeof(item.uv));
            if (item.uv[1] <= item.uv[0] || item.uv[3] <= item.uv[2]) {
                return;
            }
            item.texture = textures[i].gpu.Get();
            item.height = textures[i].allocation.h;
        }

        bool pooled(std::int32_t i, texture& t, std::int32_t x, std::int32_t y, float alpha,
                    std::int32_t layer) {
            using draw_fn = std::uintptr_t (*)(void*, const char*, std::int32_t, std::int32_t,
                                               float, std::int32_t, std::int32_t);
            auto manager = reinterpret_cast<void* (*)()>(artwork_sites().POOL_MANAGER.address)();
            auto sprite = reinterpret_cast<draw_fn>(artwork_sites().POOL_DRAW.address)(
                manager, "playm_line", x, y, alpha, layer, 0);
            if (!sprite) {
                return false;
            }
            std::int32_t id = *reinterpret_cast<std::int32_t*>(sprite + 0x210);
            auto art = artwork({i}, t.id, "2dxtra_effect");
            if (id < 0) {
                return false;
            }
            if (set_graph_texture(id, &art, false) < 0) {
                set_graph_property(id, 4103, 0);
                return false;
            }
            if (i >= 15 && i <= 17 && reverse_scroll::rising()) {
                reverse_scroll::invert_scale(sprite);
            }
            return true;
        }

        void beam(SafetyHookContext& ctx) {
            if (ctx.rsi >= 8 || !ctx.rcx) {
                return;
            }
            ctx.r8 = std::uint32_t(
                reverse_scroll::beam(ctx.rcx, std::int32_t(ctx.r8), std::int32_t(ctx.rsi),
                                     *reinterpret_cast<std::uint32_t*>(ctx.r14)));
            if (!art_enabled) {
                return;
            }
            std::int32_t i = ctx.rsi == 7 ? 17 : 15 + std::int32_t(ctx.rsi % 2);
            const std::lock_guard guard(mutex);
            if (!prepare(i)) {
                return;
            }
            std::int32_t age = *reinterpret_cast<std::int32_t*>(ctx.r15);
            float phase = ctx.xmm6.f32[0];
            bool custom =
                age == 0 || pooled(i, textures[i], std::int32_t(ctx.rdx), std::int32_t(ctx.r8),
                                   std::clamp(1.f - phase, 0.1f, 1.f), 159);
            using show_fn = void (*)(std::uintptr_t, bool);
            auto table = *reinterpret_cast<std::uintptr_t**>(ctx.rcx);
            reinterpret_cast<show_fn>(table[5])(ctx.rcx, !custom);
        }

        void hit(SafetyHookContext& ctx) {
            if (!art_enabled || ctx.rdi >= 8) {
                return;
            }
            auto player = *reinterpret_cast<std::uint32_t*>(ctx.rbx);
            if (player > 1) {
                return;
            }
            const std::lock_guard guard(mutex);
            clocks[8 * player + ctx.rdi] = {GetTickCount64(), true};
        }

        void burst(SafetyHookContext& ctx) {
            if (ctx.r14 >= 8) {
                return;
            }
            ctx.rbx = std::uint32_t(reverse_scroll::burst(std::int32_t(ctx.rbx)));
            if (!art_enabled) {
                return;
            }
            auto player = *reinterpret_cast<std::uint32_t*>(ctx.r12);
            if (player > 1) {
                return;
            }
            const std::lock_guard guard(mutex);
            auto& a = requested.clips[bomb];
            if (!a) {
                return;
            }
            auto k = player * 8 + ctx.r14;
            bool native = *reinterpret_cast<std::int32_t*>(ctx.rdi) >= 0;
            std::int32_t f = clocks[k].frame(*a, GetTickCount64(), native);
            auto& t = explosions[k];
            if (f >= 0 && (!t.upload(device9(), a->frames[f], sizes[bomb]) ||
                           !pooled(bomb, t, std::int32_t(ctx.r15) - 85, std::int32_t(ctx.rbx) - 77,
                                   *reinterpret_cast<float*>(ctx.r12 + 0x288), 101))) {
                return;
            }
            // Layer was hidden at the top of the loop. Skip only its show call;
            // let the game advance its timer and process all other effects.
            if (native && t.uploaded) {
                ctx.rip = reinterpret_cast<std::uintptr_t>(artwork_sites().BOMB_SHOW.target());
            }
        }

        void lane_branch(SafetyHookContext& ctx) {
            if (!enabled) {
                return;
            }
            const auto ret = *reinterpret_cast<std::uintptr_t*>(ctx.rsp + 0x58);
            const auto i = lane_slot(ret, artwork_sites());
            if (i < 0) {
                return;
            }
            const std::lock_guard guard(mutex);
            if (prepare(i)) {
                ctx.rax = 0;
            }
        }

        void on_graph_load(SafetyHookContext& ctx) {
            const std::lock_guard guard(mutex);
            graph = {};
            const auto& data = requested.images[graph_index];
            if (!data || !ctx.rsi) {
                return;
            }
            auto& target = textures[graph_index];
            if (!prepare(graph_index)) {
                error = "Graph background: upload failed; using stock.";
                return;
            }
            // Index zero skips the graph image entirely. Use a static native resource
            // for this instance only; never modify the profile or the lane cover IDs.
            graph.owner = ctx.rsi;
            graph.art.id = target.id;
            ctx.rax = static_lane;
        }

        void on_graph_name(SafetyHookContext& ctx) {
            submitted = false;
            const std::lock_guard guard(mutex);
            drawing_graph = graph.active(ctx.rdi) ? ctx.rdi : 0;
            if (drawing_graph) {
                ctx.rbx = static_lane;
            }
        }

        // Use the archive-aware pool overload. Both fresh and recycled slots
        // consume the custom descriptor before AFP sees the named lane sprite.
        void submit_graph(SafetyHookContext& ctx) {
            if (!drawing_graph || !extra[2]) {
                return;
            }
            const std::lock_guard guard(mutex);
            if (!graph.active(drawing_graph) || device9() != textures[graph_index].owner) {
                return;
            }
            auto archive = *reinterpret_cast<void**>(drawing_graph);
            if (!archive) {
                return;
            }
            using draw_fn = std::uintptr_t (*)(std::uintptr_t, void*, std::uintptr_t, std::int32_t,
                                               std::int32_t, float, std::int32_t, std::int32_t);
            pending_graph = &graph.art;
            ctx.rax = reinterpret_cast<draw_fn>(artwork_sites().ARCHIVE_DRAW.address)(
                ctx.rcx, archive, ctx.rdx, std::int32_t(ctx.r8), std::int32_t(ctx.r9),
                ctx.xmm6.f32[0], 0x91, 0);
            pending_graph = nullptr;
            ctx.rip = reinterpret_cast<std::uintptr_t>(artwork_sites().GRAPH_DRAW.target());
        }

        void on_graph_draw(SafetyHookContext& ctx) {
            const auto instance = drawing_graph;
            drawing_graph = 0;
            if (!instance) {
                return;
            }
            const std::lock_guard guard(mutex);
            if (!graph.active(instance)) {
                return;
            }
            // POOL_DRAW returns the pooled sprite. GRAPH_CLIP reads its movie clip at +210h.
            const std::int32_t clip =
                ctx.rax ? *reinterpret_cast<const std::int32_t*>(ctx.rax + 0x210) : -1;
            auto* device = *reinterpret_cast<IDirect3DDevice9**>(bm2dx::addr->D3D9_DEVICE);
            if (device != textures[graph_index].owner ||
                !graph.bind(instance, clip, set_graph_texture, submitted)) {
                // Hide only the temporary artwork if AFP rejects the binding.
                if (clip >= 0) {
                    set_graph_property(clip, 4103, 0);
                }
                error = "Graph background: native texture binding failed.";
                return;
            }
        }

        void on_sprite(SafetyHookContext& ctx) {
            if (!enabled.load(std::memory_order_relaxed)) {
                return;
            }
            const std::int32_t index = slot(reinterpret_cast<void*>(ctx.rsp), artwork_sites());
            if (index < 0) {
                assign(reinterpret_cast<descriptor*>(ctx.rsp + 0x20));
                return;
            }
            const std::lock_guard guard(mutex);
            const auto& data = requested.images[index];
            if (!data) {
                return;
            }
            auto* destination = reinterpret_cast<void*>(ctx.rsp + 0x20);
            descriptor sprite;
            std::memcpy(&sprite, destination, sizeof(sprite));
            auto& target = textures[index];
            const bool valid = compatible(sprite) || (extra[0] && target.playing &&
                                                      target.playing == requested.clips[index]);
            if (!valid || !prepare(index)) {
                error = std::string(names[index]) +
                        (valid ? ": texture replacement failed; using stock."
                               : ": incompatible sprite; using stock.");
                return;
            }
            sprite = artwork({index}, target.id, "2dxtra_lane");
            std::memcpy(destination, &sprite, sizeof(sprite));
        }

        void combo(const char* label, std::string& value) {
            ImGui::PushID(label);
            ImGui::TextUnformatted(label);
            ImGui::SameLine(285);
            ImGui::SetNextItemWidth(240);
            if (ImGui::BeginCombo("##Cover", value.empty() ? "Stock" : value.c_str())) {
                auto option = [&](const std::string& name) {
                    const bool selected = value == name;
                    const char* text = name.empty() ? "Stock" : name.c_str();
                    if (ImGui::Selectable(text, selected) && !selected) {
                        value = name;
                        reload();
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                    if ((ImGui::IsItemFocused() || ImGui::IsItemHovered()) &&
                        ImGui::CalcTextSize(text).x > ImGui::GetContentRegionAvail().x) {
                        ImGui::SetTooltip("%s", text);
                    }
                };
                option("");
                for (const auto& [name, file] : files) {
                    if (file.fits(&value - selections.data())) {
                        option(name);
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::PopID();
        }
    }

    void reload() {
        if (!hook) {
            return;
        }
        auto next = load(files, selections);
        const std::lock_guard guard(mutex);
        requested = std::move(next);
        error.clear();
        art_enabled =
            std::any_of(requested.images.begin() + 4, requested.images.end(), [](auto& p) {
                return bool(p);
            });
        enabled = art_enabled || requested.images[0] || requested.images[1] || requested.images[2];
    }

    void install_hook() {
        const auto& a = *bm2dx::addr;
        const auto& sites = a.ARTWORK;
        if (!sites.NOTE_BATCH_DATA || !sites.NOTE_BATCH_STRIDE || !a.D3D9_DEVICE ||
            !a.TEXTURE_REGISTER_FN || !a.TEXTURE_UNREGISTER_FN) {
            return;
        }
        const auto module = GetModuleHandleW(L"bm2dx.dll");
        wchar_t path[32768]{};
        const auto n = GetModuleFileNameW(module, path, 32768);
        if (!module || !n || n >= 32768) {
            return;
        }
        if (reinterpret_cast<std::uint8_t*>(module) != bm2dx::base) {
            return;
        }
        if (!sites.SPRITE_CREATE.matches() || !sites.POOL_FRAME.matches() ||
            !sites.LANE_FRAME.matches() || !sites.SPRITE_CALL.matches() ||
            !sites.LANE_CALL.matches() || !sites.SUDDEN_CALL.matches() ||
            !sites.LIFT_CALL.matches() || !sites.HIDDEN_CALL.matches() ||
            !sites.SPRITE_BIND.matches()) {
            return;
        }
        root = std::filesystem::path(path).parent_path().parent_path() / L"2dxtra_custom/gameplay";
        std::error_code ec;
        files = scan(root, ec);
        hook = safetyhook::create_mid(sites.SPRITE_BIND.target(), on_sprite);
        const auto afp = GetModuleHandleW(L"afp-core.dll");
        if (afp && hook && sites.GRAPH_LOAD.matches() && sites.GRAPH_NAME.matches() &&
            sites.GRAPH_DRAW.matches() && sites.GRAPH_CLIP.matches()) {
            set_graph_texture = reinterpret_cast<decltype(set_graph_texture)>(
                GetProcAddress(afp, "XCd229cc000088"));
            set_graph_property = reinterpret_cast<decltype(set_graph_property)>(
                GetProcAddress(afp, "XCd229cc000073"));
            // Enable the resource override last, after both draw hooks are installed.
            if (set_graph_texture && set_graph_property) {
                graph_draw = safetyhook::create_mid(sites.GRAPH_DRAW.target(), on_graph_draw);
            }
            if (graph_draw) {
                graph_name = safetyhook::create_mid(sites.GRAPH_NAME.target(), on_graph_name);
            }
            if (graph_name) {
                graph_load = safetyhook::create_mid(sites.GRAPH_LOAD.target(), on_graph_load);
            }
            if (!graph_load) {
                graph_name.reset();
                graph_draw.reset();
            }
        }
        if (hook && sites.LANE_BRANCH.matches()) {
            extra[0] = safetyhook::create_mid(sites.LANE_BRANCH.address, lane_branch);
        }
        if (sites.SPRITE_ASSIGN.matches()) {
            extra[1] = safetyhook::create_mid(
                sites.SPRITE_ASSIGN.address, +[](SafetyHookContext& c) {
                    assign(reinterpret_cast<descriptor*>(c.rsp + 0x20));
                });
        }
        if (sites.POOL_ASSIGN.matches()) {
            extra[2] = safetyhook::create_mid(
                sites.POOL_ASSIGN.address, +[](SafetyHookContext& c) {
                    assign(reinterpret_cast<descriptor*>(c.rsp + 0x30));
                });
        }
        if (sites.NOTE_ASSIGN.matches()) {
            extra[3] = safetyhook::create_mid(sites.NOTE_ASSIGN.address, batch_note);
        }
        if (sites.DISC_BIND.matches() && sites.SET_TEXTURE.matches()) {
            extra[4] = safetyhook::create_mid(
                sites.DISC_BIND.address, +[](SafetyHookContext& c) {
                    if (!c.rax || !art_enabled) {
                        return;
                    }
                    const std::lock_guard guard(mutex);
                    if (!prepare(10)) {
                        return;
                    }
                    auto art = artwork({10}, textures[10].id, "2dxtra_disc");
                    using setter = void (*)(std::uintptr_t, const descriptor*);
                    reinterpret_cast<setter>(artwork_sites().SET_TEXTURE.address)(c.rax, &art);
                });
        }
        if (graph_load && sites.POOL_MANAGER.matches() && sites.POOL_DRAW.matches()) {
            if (sites.BEAM_DRAW.matches()) {
                extra[5] = safetyhook::create_mid(sites.BEAM_DRAW.address, beam);
            }
            if (sites.BOMB_HIT.matches() && sites.BOMB_DRAW.matches() &&
                sites.BOMB_SHOW.matches()) {
                extra[6] = safetyhook::create_mid(sites.BOMB_HIT.address, hit);
                if (extra[6]) {
                    extra[7] = safetyhook::create_mid(sites.BOMB_DRAW.address, burst);
                }
            }
        }
        if (graph_load && extra[2] && sites.ARCHIVE_DRAW.matches() &&
            sites.ARCHIVE_LOOKUP.matches()) {
            graph_submit = safetyhook::create_mid(sites.GRAPH_DRAW.address, submit_graph);
        }
        if (extra[2] && sites.COMBO_SPACING.matches() && sites.JUDGE_POSITION.matches() &&
            sites.COMBO_POSITION.matches()) {
            digit_position = safetyhook::create_mid(
                sites.COMBO_POSITION.address, +[](SafetyHookContext& c) {
                    if (!art_enabled || c.rbx > 2 || !c.rax || c.rax > 5) {
                        return;
                    }
                    const std::lock_guard guard(mutex);
                    if (requested.images[9]) {
                        c.rdi -= digit_shift(c.rbx == 2 ? 204 : 250, std::int32_t(c.rax));
                        c.r15 += 100;
                    }
                });
            if (digit_position) {
                word_position = safetyhook::create_mid(
                    sites.JUDGE_POSITION.address, +[](SafetyHookContext& c) {
                        if (!art_enabled || c.r13 > 2) {
                            return;
                        }
                        const std::lock_guard guard(mutex);
                        if (!requested.images[9]) {
                            return;
                        }
                        auto count = *reinterpret_cast<std::int32_t*>(c.r12 + 0x28);
                        if (count <= 0 || count > 99999) {
                            return;
                        }
                        std::int32_t digits = 1;
                        while ((count /= 10) > 0) {
                            ++digits;
                        }
                        c.rdi += word_shift(digits);
                    });
                if (!word_position) {
                    digit_position.reset();
                }
            }
        }
    }

    bool effects_available() {
        return extra[5] && extra[7];
    }

    void render() {
        if (!ImGui::CollapsingHeader("Gameplay artwork")) {
            return;
        }
        if (!hook) {
            ImGui::TextWrapped("Gameplay artwork is unavailable for this renderer.");
            return;
        }
        static std::int32_t group = 0;
        constexpr std::array groups{"Covers", "Judgments", "Notes", "Effects"};
        constexpr std::int32_t edges[] = {0, 4, 10, 14, 19};
        constexpr std::int32_t order[] = {0,  1,  2,  3,  4,  5,  6,  7,  8, 9,
                                          11, 12, 13, 14, 10, 15, 16, 17, 18};
        ImGui::TextUnformatted("Category");
        ImGui::SameLine(285);
        ImGui::SetNextItemWidth(240);
        ImGui::Combo("##ArtworkGroup", &group, groups.data(), std::int32_t(groups.size()));
        for (std::int32_t j = edges[group]; j < edges[group + 1]; ++j) {
            std::int32_t i = order[j];
            auto label = std::string(names[i]) + "  " + std::to_string(sizes[i].w) + "x" +
                         std::to_string(sizes[i].h);
            if (note_slot(i)) {
                label += "-" + std::to_string(max_note_height);
            }
            combo(label.c_str(), selections[i]);
        }
        if (!group && !graph_load) {
            ImGui::TextDisabled("Graph background unavailable; using stock.");
        }
        ImGui::TextUnformatted("Scroll (next SP song)");
        ImGui::SameLine(285);
        ImGui::SetNextItemWidth(240);
        ImGui::BeginDisabled(!reverse_scroll::ready);
        std::int32_t selection = reverse_scroll::mode == 2 ? 1 : 0;
        if (ImGui::Combo("##scroll", &selection, "Normal\0Rising\0")) {
            reverse_scroll::mode = selection ? 2 : 0;
        }
        ImGui::EndDisabled();
        if (!reverse_scroll::ready) {
            ImGui::TextDisabled("Reverse scroll unavailable; using native layout.");
        }
        if (ImGui::Button("Rescan and reload images")) {
            std::error_code ec;
            files = scan(root, ec);
            reload();
        }
        if (files.empty()) {
            ImGui::TextDisabled("No PNG or GIF files in 2dxtra_custom/gameplay.");
        }
        const std::lock_guard guard(mutex);
        if (!requested.message.empty()) {
            ImGui::TextWrapped("%s", requested.message.c_str());
        }
        if (!error.empty()) {
            ImGui::TextWrapped("%s", error.c_str());
        }
    }

    void end_play() {
        reverse_scroll::end_play();
        const std::lock_guard guard(mutex);
        graph = {};
        clocks = {};
        notes = {};
        auto release = [](texture& item) {
            if (item.id >= 0) {
                reinterpret_cast<void (*)(std::int32_t)>(bm2dx::addr->TEXTURE_UNREGISTER_FN)(
                    item.id);
            }
            item = {};
        };
        for (auto& item : textures) {
            release(item);
        }
        for (auto& item : explosions) {
            release(item);
        }
    }

    bool note_batch(std::int32_t player, std::int32_t count, note_art* out) {
        if (!art_enabled || !extra[3] || std::uint32_t(player) > 1 || std::uint32_t(count) > 512) {
            return false;
        }
        const std::lock_guard guard(mutex);
        bool any = false;
        for (std::int32_t i = 0; i < count; ++i) {
            out[i] = notes[player][i];
            if (out[i].texture) {
                static_cast<IDirect3DTexture9*>(out[i].texture)->AddRef();
                any = true;
            }
        }
        return any;
    }

    void tick() {
        if (!hook) {
            return;
        }
        const std::lock_guard guard(mutex);
        auto now = GetTickCount64();
        for (std::int32_t i = 0; i < 4; i++) {
            auto& t = textures[i];
            if (!t.playing || t.playing->ends.empty()) {
                continue;
            }
            std::int32_t frame = t.playing->at(now - t.start, true);
            auto& next = t.playing->frames[frame];
            if (next != t.uploaded) {
                t.upload(device9(), next);
            }
        }
    }

    bool shutdown() {
        if (hook && live_timing::in_play()) {
            return false;
        }
        reverse_scroll::shutdown();
        enabled = false;
        art_enabled = false;
        graph_submit.reset();
        word_position.reset();
        digit_position.reset();
        for (auto& h : extra) {
            h.reset();
        }
        graph_load.reset();
        graph_name.reset();
        graph_draw.reset();
        hook.reset();
        end_play();
        return true;
    }
}
