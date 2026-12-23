#pragma once

#include <array>
#include <memory>
#include <offsets.h>

namespace fixture {
    // Exercise the production PE resolver without loading a game module.
    struct version {
        const char* name;
        DWORD code;
        DWORD entry;
        DWORD size;
    };
    constexpr version september[] = {
        {"2026091600-010", 0xc64200, 0xb02b3c, 0xc5ff000},
        {"2026091600-012", 0xb95400, 0xa35bdc, 0xc4ec000},
    };

    struct release {
        void operator()(std::uint8_t* p) const {
            VirtualFree(p, 0, MEM_RELEASE);
        }
    };

    using image = std::unique_ptr<std::uint8_t, release>;

    inline image make_image(const version& v) {
        image memory(
            static_cast<std::uint8_t*>(VirtualAlloc(nullptr, v.size, MEM_RESERVE, PAGE_NOACCESS)));
        if (!memory || !VirtualAlloc(memory.get(), v.code + 4096, MEM_COMMIT, PAGE_READWRITE)) {
            return {};
        }
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(memory.get());
        dos->e_lfanew = 128;
        auto& header = reinterpret_cast<IMAGE_NT_HEADERS*>(memory.get() + 128)->OptionalHeader;
        header.SizeOfCode = v.code;
        header.AddressOfEntryPoint = v.entry;
        header.SizeOfImage = v.size;
        return memory;
    }
}
