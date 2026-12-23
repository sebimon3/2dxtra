#pragma once
#include <array>
#include <algorithm>
#include <string_view>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <offsets.h>

namespace iidxtra::covers {
    constexpr std::int32_t width = 432, height = 724, stride = width * 4;
    constexpr std::array names{"SUDDEN+",    "HIDDEN+",      "LIFT",         "Graph background",
                               "PGREAT",     "GREAT",        "GOOD",         "BAD",
                               "POOR",       "Combo",        "Turntable",    "White note",
                               "Black note", "Scratch",      "Auto scratch", "White beam",
                               "Black beam", "Scratch beam", "Note bomb"};
    struct size {
        std::int32_t w, h;
    };
    constexpr size sizes[] = {{432, 724}, {432, 724}, {432, 724}, {432, 724}, {750, 100},
                              {250, 100}, {204, 100}, {160, 100}, {204, 100}, {740, 400},
                              {47, 47},   {52, 15},   {40, 15},   {90, 15},   {90, 15},
                              {52, 723},  {40, 723},  {90, 723},  {170, 154}};
    constexpr std::int32_t bomb = 18;
    constexpr bool note_slot(std::size_t i) {
        return i >= 11 && i <= 14;
    }
    constexpr std::int32_t max_note_height = 128;
    constexpr std::size_t graph_index = 3;
    using pixels = std::vector<std::uint8_t>;
    using image = std::shared_ptr<const pixels>;
    struct file_info {
        std::filesystem::path path;
        std::int32_t w = 0, h = 0;
        bool gif = false;
        bool fits(std::size_t index) const {
            if (note_slot(index)) {
                return !gif && w == sizes[index].w && h >= 15 && h <= max_note_height;
            }
            return w == sizes[index].w && h == sizes[index].h &&
                   (!gif || index < 4 || index == bomb);
        }
    };
    using catalog = std::map<std::string, file_info>;

    inline auto scan(const std::filesystem::path& root, std::error_code& ec) -> catalog {
        catalog result;
        std::filesystem::recursive_directory_iterator it(
            root, std::filesystem::directory_options::skip_permission_denied, ec),
            end;
        for (; !ec && it != end; it.increment(ec)) {
            const auto& path = it->path();
            if (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) {
                it.disable_recursion_pending();
                continue;
            }
            if (_wcsicmp(path.extension().c_str(), L".png") &&
                _wcsicmp(path.extension().c_str(), L".gif")) {
                continue;
            }
            if (!it->is_regular_file(ec)) {
                if (ec) {
                    break;
                }
                continue;
            }
            const auto name = path.lexically_relative(root).generic_u8string();
            // Read only the canvas header when scanning. WIC validates each selected file.
            file_info f{path};
            f.gif = !_wcsicmp(path.extension().c_str(), L".gif");
            std::uint8_t b[24]{};
            std::ifstream input(path, std::ios::binary);
            if (input.read(reinterpret_cast<char*>(b), f.gif ? 10 : 24)) {
                if (f.gif && !std::memcmp(b, "GIF8", 4)) {
                    f.w = b[6] + 256 * b[7];
                    f.h = b[8] + 256 * b[9];
                } else if (!f.gif && !std::memcmp(b, "\x89PNG\r\n\x1a\n", 8) && !b[16] && !b[17] &&
                           !b[20] && !b[21]) {
                    f.w = b[18] * 256 + b[19];
                    f.h = b[22] * 256 + b[23];
                }
            }
            result.emplace(std::string(name.begin(), name.end()), std::move(f));
        }
        return result;
    }

    struct animation {
        size canvas_size{};
        std::vector<image> frames;
        std::vector<std::uint32_t> ends;
        std::int32_t at(std::uint64_t ms, bool loop) const {
            if (ends.empty()) {
                return 0;
            }
            if (loop) {
                ms %= ends.back();
            }
            if (ms >= ends.back()) {
                return -1;
            }
            return std::int32_t(std::upper_bound(ends.begin(), ends.end(), ms) - ends.begin());
        }
    };
    using clip = std::shared_ptr<const animation>;
    inline std::uint32_t meta(IWICMetadataQueryReader* r, const wchar_t* key,
                              std::uint32_t fallback = 0) {
        PROPVARIANT value{};
        if (r && SUCCEEDED(r->GetMetadataByName(key, &value))) {
            if (value.vt == VT_UI2) {
                fallback = value.uiVal;
            }
            if (value.vt == VT_UI1) {
                fallback = value.bVal;
            }
        }
        PropVariantClear(&value);
        return fallback;
    }

    inline auto decode(const std::filesystem::path& path, size dim, std::size_t& budget) -> clip {
        std::error_code ec;
        if (std::filesystem::file_size(path, ec) > 32 * 1024 * 1024 || ec) {
            return {};
        }
        const UINT width = dim.w, height = dim.h, stride = width * 4;
        using Microsoft::WRL::ComPtr;
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        GUID format{};
        UINT frames = 0, w = 0, h = 0;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(factory.GetAddressOf()))) ||
            FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                      WICDecodeMetadataCacheOnDemand, &decoder)) ||
            FAILED(decoder->GetContainerFormat(&format)) ||
            FAILED(decoder->GetFrameCount(&frames)) || !frames || frames > 500 ||
            frames > budget / (stride * height)) {
            return {};
        }
        const bool gif = !_wcsicmp(path.extension().c_str(), L".gif");
        ComPtr<IWICMetadataQueryReader> info;
        if (gif) {
            if (format != GUID_ContainerFormatGif ||
                FAILED(decoder->GetMetadataQueryReader(&info)) ||
                meta(info.Get(), L"/logscrdesc/Width") != width ||
                meta(info.Get(), L"/logscrdesc/Height") != height) {
                return {};
            }
        } else if (format != GUID_ContainerFormatPng || frames != 1) {
            return {};
        }
        auto result = std::make_shared<animation>();
        result->canvas_size = dim;
        pixels canvas(stride * height);
        std::uint32_t elapsed = 0;
        for (UINT i = 0; i < frames; ++i) {
            if (FAILED(decoder->GetFrame(i, &frame)) || FAILED(frame->GetSize(&w, &h)) || !w ||
                !h || w > width || h > height ||
                FAILED(factory->CreateFormatConverter(&converter)) ||
                FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA,
                                             WICBitmapDitherTypeNone, nullptr, 0,
                                             WICBitmapPaletteTypeCustom))) {
                return {};
            }
            pixels raw(w * h * 4);
            if (FAILED(converter->CopyPixels(nullptr, w * 4, w * h * 4, raw.data()))) {
                return {};
            }
            if (!gif) {
                if (w != width || h != height) {
                    return {};
                }
                result->frames.push_back(std::make_shared<pixels>(std::move(raw)));
                break;
            }
            if (FAILED(frame->GetMetadataQueryReader(&info))) {
                return {};
            }
            std::uint32_t x = meta(info.Get(), L"/imgdesc/Left"),
                          y = meta(info.Get(), L"/imgdesc/Top"),
                          disposal = meta(info.Get(), L"/grctlext/Disposal");
            if (x + w > width || y + h > height || disposal > 3) {
                return {};
            }
            auto composed = std::make_shared<pixels>(canvas);
            for (UINT row = 0; row < h; ++row) {
                for (UINT col = 0; col < w; ++col) {
                    auto* src = raw.data() + 4 * (row * w + col);
                    if (src[3]) {
                        std::memcpy(composed->data() + stride * (y + row) + 4 * (x + col), src, 4);
                    }
                }
            }
            if (disposal != 3) {
                canvas = *composed;
            }
            if (disposal == 2) {
                for (UINT row = 0; row < h; ++row) {
                    std::memset(canvas.data() + stride * (y + row) + 4 * x, 0, 4 * w);
                }
            }
            std::uint32_t delay = meta(info.Get(), L"/grctlext/Delay");
            elapsed += delay ? delay * 10 : 100;
            result->ends.push_back(elapsed);
            result->frames.push_back(composed);
        }
        budget -= std::size_t(frames) * stride * height;
        return result;
    }

    struct assets {
        std::array<image, names.size()> images{};
        std::string message;
        std::array<clip, names.size()> clips{};
    };

    inline auto load(const catalog& files, const std::array<std::string, names.size()>& selected)
        -> assets {
        if (selected == std::array<std::string, names.size()>{}) {
            return {};
        }
        const auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
            return {{}, "Cannot initialize PNG decoder."};
        }
        struct scope {
            bool owned;
            ~scope() {
                if (owned) {
                    CoUninitialize();
                }
            }
        } com{SUCCEEDED(hr)};
        assets result;
        std::map<std::tuple<std::string, std::int32_t, std::int32_t>, clip> decoded;
        std::size_t budget = 256 * 1024 * 1024;
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (selected[i].empty()) {
                continue;
            }
            const auto found = files.find(selected[i]);
            if (found != files.end()) {
                const size dim{found->second.w, found->second.h};
                auto [it, fresh] =
                    decoded.try_emplace(std::make_tuple(selected[i], sizes[i].w, sizes[i].h));
                if (fresh && found->second.fits(i)) {
                    it->second = decode(found->second.path, dim, budget);
                }
                result.clips[i] = it->second;
                if (it->second) {
                    result.images[i] = it->second->frames.front();
                }
            }
            if (!result.images[i]) {
                result.message +=
                    std::string(names[i]) + (found == files.end()
                                                 ? ": missing; using stock. "
                                                 : ": invalid image or over budget; using stock. ");
            }
        }
        return result;
    }

    inline std::int32_t lane_slot(std::uintptr_t caller, const artwork_offsets& art) {
        if (caller == art.SUDDEN_CALL.after_call()) {
            return 0;
        }
        if (caller == art.HIDDEN_CALL.after_call()) {
            return 1;
        }
        if (caller == art.LIFT_CALL.after_call()) {
            return 2;
        }
        return -1;
    }

    // At sprite binding, the three native frames reserve 88h, 38h, 58h
    // including pushes. Only inspect the next caller after matching its callee.
    inline auto slot(const void* stack, const artwork_offsets& art) -> std::int32_t {
        auto caller = [&](std::size_t offset) {
            std::uintptr_t address;
            std::memcpy(&address, static_cast<const std::byte*>(stack) + offset, sizeof(address));
            return address;
        };
        if (caller(0x88) != art.SPRITE_CALL.after_call() ||
            caller(0xc8) != art.LANE_CALL.after_call()) {
            return -1;
        }
        return lane_slot(caller(0x128), art);
    }

    struct descriptor {
        std::int32_t id, w, h;
        float uv[4];
        std::uint32_t reserved;
        const char* name;
    };
    static_assert(sizeof(descriptor) == 40 && offsetof(descriptor, name) == 32);

    struct cell {
        std::int32_t index;
        std::int32_t x = 0, y = 0, columns = 1, rows = 1;
    };
    inline cell route(std::string_view name) {
        constexpr std::array words{
            "judge_p_great_white", "judge_p_great_pink", "judge_p_great_blue", "judge_great_yellow",
            "judge_good",          "judge_bad",          "judge_poor"};
        for (std::int32_t i = 0; i < 7; ++i) {
            if (name == words[i]) {
                return i < 3 ? cell{4, i, 0, 3} : cell{i + 2};
            }
        }
        if (name.size() == 14 && name.starts_with("judge_combo_") && name[12] >= '0' &&
            name[12] <= '9') {
            auto row = std::string_view("rgby").find(name[13]);
            if (row < 4) {
                return {9, name[12] - '0', std::int32_t(row), 10, 4};
            }
        }
        constexpr std::array notes{"notes_white", "notes_black", "notes_turn", "notes_auto_turn"};
        for (std::int32_t i = 0; i < 4; ++i) {
            if (name == notes[i]) {
                return {11 + i};
            }
        }
        return {-1};
    }
    inline descriptor artwork(cell c, std::int32_t id, const char* name) {
        auto dim = sizes[c.index];
        return {id,
                dim.w,
                dim.h,
                {float(c.x) / c.columns, float(c.x + 1) / c.columns, float(c.y) / c.rows,
                 float(c.y + 1) / c.rows},
                0,
                name};
    }
    struct hit_clock {
        std::uint64_t start = 0;
        bool active = false;
        std::int32_t frame(const animation& a, std::uint64_t now, bool native) {
            if (a.ends.empty()) {
                return native ? 0 : -1;
            }
            if (!active) {
                return -1;
            }
            std::int32_t f = a.at(now - start, false);
            if (f < 0) {
                active = false;
            }
            return f;
        }
    };

    // Native row: 55 px advance, 16 px overlap with the word, 74 px cells.
    constexpr std::int32_t word_shift(std::int32_t digits) {
        return (55 * digits + 16) / 2;
    }
    constexpr std::int32_t digit_shift(std::int32_t word_width, std::int32_t digits) {
        return word_width / 2 + 37 - 16 + (digits - 1) * 55 / 2;
    }

    // The graph uses a pooled sprite. Its clip is re-assigned every draw.
    struct graph_binding {
        std::uintptr_t owner = 0;
        descriptor art{-1, width, height, {0, 1, 0, 1}, 0, "2dxtra_graph"};

        bool active(std::uintptr_t instance) const {
            return instance && instance == owner && art.id >= 0;
        }

        template <class Setter>
        bool bind(std::uintptr_t instance, std::int32_t clip, Setter set_texture,
                  bool supplied = false) {
            if (!active(instance) || clip < 0) {
                return false;
            }
            if (!supplied && set_texture(clip, &art, false) < 0) {
                return false;
            }
            return true;
        }
    };

    inline bool compatible(const descriptor& sprite) {
        if (sprite.id < 0) {
            return false;
        }
        if (sprite.w == width && sprite.h == height) {
            return true;
        }
        // The default lane's 432x724 crop lives on a 512x1024 atlas. Only
        // accept that backing size for the verified resource and caller path.
        if (sprite.w != 512 || sprite.h != 1024 || !sprite.name) {
            return false;
        }
        constexpr char expected[] = "lane000";
        char name[sizeof(expected)]{};
        return ReadProcessMemory(GetCurrentProcess(), sprite.name, name, sizeof(name), nullptr) &&
               std::memcmp(name, expected, sizeof(name)) == 0;
    }

    inline auto replace(descriptor& sprite, std::int32_t id) -> bool {
        if (id < 0 || !compatible(sprite)) {
            return false;
        }
        sprite.id = id;
        // The replacement is a standalone texture, so both dimensions and UVs change.
        sprite.w = width;
        sprite.h = height;
        sprite.uv[0] = sprite.uv[2] = 0;
        sprite.uv[1] = sprite.uv[3] = 1;
        return true;
    }
}
