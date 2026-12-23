#include "reverse_scroll.h"
#include "note_colors.h"
#include "../game.h"
#include <array>
#include <atomic>
#include <cstring>
#include <safetyhook.hpp>

namespace iidxtra::reverse_scroll
{
    namespace
    {
        using Context = SafetyHookContext;
        std::atomic_bool active{};
        std::array<uintptr_t,16> inverted_beams{};

        void note(Context& c)
        {
            if (!active) return;
            const int y = int(c.r9);
            // After both native visibility decisions. Switch bottom to top alignment.
            c.r9 = unsigned(edge(y));
            *reinterpret_cast<int*>(c.rsp+0x30) = 1;
        }

        void clip(Context& c)
        {
            if (!active || (c.rbx!=0 && c.rbx!=0x15050)) return;
            // 342650 has copied the renderer's clip into this player's batch.
            if (c.rax != reinterpret_cast<uintptr_t>(bm2dx::base) + 0xc28f720) return;
            auto* box = reinterpret_cast<int*>(c.rax+c.rbx+8);
            box[1] = rect(box[1],box[3]);
        }

        void hold_rects(Context& c)
        {
            if (!active) return;
            // Span, overlap correction and culling have finished. Three independent
            // stack-local clips are consumed by the cap, body and release sprites.
            for (auto offset : {0x60,0x70,0x80}) {
                auto* box = reinterpret_cast<int*>(c.rsp+offset);
                box[1] = rect(box[1],box[3]);
            }
        }

        void hold_position(Context& c)
        {
            if (!active) return;
            const auto caller = *reinterpret_cast<const uintptr_t*>(c.rsp+0x58)-reinterpret_cast<uintptr_t>(bm2dx::base);
            const int part = hold_part(caller);
            if (part) c.rax = unsigned(edge(int(c.rax)));
        }

        // Both layers brighten toward their bottom pivot. Keep that pivot on
        // the line and reflect the fade, preserving the native beat envelope.
        void bpm_base(Context& c) { if (rising()) invert_scale(c.rcx); }
        void bpm_pulse(Context& c) { if (rising()) c.xmm2.f32[0] *= -1.f; }
        void artwork(Context& c) { if (active) c.r8 = unsigned(rect(int(c.r8),field)); }

        // The number layers are separate movie clips. Retain their upright glyphs
        // and move the readout band to the other edge of its 723-unit container.
        constexpr int readout = 32;
        void upper_label(Context& c) { if (rising()) c.r8 = unsigned(edge(int(c.r8)+field)-field+readout); }
        void lower_label(Context& c) { if (rising()) c.r8 = unsigned(edge(int(c.r8))-readout); }

        struct site { uintptr_t rva; const char* bytes; void (*callback)(Context&); };
        constexpr site sites[] = {
            {0x82f9db,"4803c8c74424280100000048",note},
            {0x743232,"ba6d000000488d0c03e800f4",clip},
            {0x7431c3,"4c8d0455000000008bd54c03",[](Context& c){ if(active) c.r9=unsigned(rect(int(c.r9),2)); }},
            // Keep the native bottom pivot. The very next instruction after its
            // setter is independently patched by play_visuals::no_bpm_gradient.
            {0x81f421,"448bcb448bc7c74424206400",[](Context& c){ if(active) c.rbx=unsigned(edge(int(c.rbx))+7); }},
            {0x81f48a,"448bcb448bc7c74424203200",[](Context& c){ if(active) c.rbx=unsigned(edge(int(c.rbx))); }},
            {0x81f4af,"41ff5258e8d853b1ffc74424",bpm_base},
            {0x81f500,"488bcbff92d0000000ffc649",bpm_pulse},
            {0x8281dd,"e8ee150000488b4f18448bc5",artwork},
            {0x828265,"e866150000488b4f20448bc6",artwork},
            {0x8282a5,"e826150000488b4f20448bc6",artwork},
            {0x8281e9,"418bd6488b01ff5048e849ab",upper_label},
            {0x828271,"8bd5488b01ff5048e872c4f7",lower_label},
            {0x8282b1,"8bd5488b01ff5048488b6c24",lower_label},
            {0x82f4da,"41837f40000f8fd8000000e8",hold_rects},
            {0x335991,"f30f1174242889442420e890",hold_position},
            {0x82f887,"410f28d20f28cf488bc8488b",[](Context& c){ if(rising()) c.xmm10.f32[0]*=-1.f; }},
        };
        std::array<SafetyHookMid,std::size(sites)> hooks;
        constexpr site dependencies[] = {
            {0x82f9d3,"c7442430020000004803c8c7",nullptr},
            {0x342650,"0f10020f114108c3cccccccc",nullptr},
            {0x3426e0,"488d0539d0f40bc3cccccccc",nullptr},
            {0x335960,"40534883ec508b8424a00000",nullptr},
            {0x82f30c,"488d6c24f94881ecf0000000",nullptr},
            {0x81f432,"e80965b1ffba01000000488b",nullptr},
            {0x82f5a6,"e8b563b0ff4885c00f840101",nullptr},
            {0x82f53b,"e82064b0ff4885c0740f4c8b",nullptr},
            {0x82f625,"e83663b0ff4885c0740f4c8b",nullptr},
            {0x82f69c,"e8bf62b0ff4885c0740f488d",nullptr},
            {0x82f784,"e8d761b0ff4885c00f84affe",nullptr},
            {0x82f882,"e8d960b0ff410f28d20f28cf",nullptr},
            {0x81cda2,"bbd00200002bd833d2488b01",nullptr},
        };
    }

    bool rising() { return active; }

    static void set_vertical_scale(uintptr_t sprite,float factor)
    {
        // AFP's native scale setter, also used by the game's inverted covers.
        auto table = *reinterpret_cast<const uintptr_t* const*>(sprite);
        reinterpret_cast<void(*)(uintptr_t,float,float)>(table[0xd0/8])(sprite,1.f,factor);
    }
    void invert_scale(uintptr_t sprite) { set_vertical_scale(sprite,-1.f); }

    void hold_sprite(uintptr_t sprite, uintptr_t caller)
    {
        const int part = hold_part(caller);
        if (rising() && (part==1 || part==2)) invert_scale(sprite);
        // The body has its own length-dependent scale applied at 82F887.
    }

    int beam(uintptr_t sprite, int y, int column, unsigned player)
    {
        if (player>1 || unsigned(column)>=8) return y;
        // Restore a reused movie layer only on its next live update.
        auto& owned=inverted_beams[player*8+column];
        if (rising()) {
            invert_scale(sprite);
            owned=sprite;
        } else if (owned) {
            if (owned==sprite) set_vertical_scale(sprite,1.f);
            owned=0;
        }
        return rising() ? edge(y) : y;
    }

    int burst(int y) { return rising() ? edge(y) : y; }

    void end_play() { active = false; }

    void begin_play()
    {
        const bool supported = ready && bm2dx::state && bm2dx::state->game_type!=9 && bm2dx::state->play_style==0 &&
            !(bm2dx::state->p1_active && bm2dx::state->p2_active);
        active = supported && mode==2;
    }

    void shutdown()
    {
        end_play();
        ready=false;
        for(auto& h:hooks) h.reset();
    }

    void install_hook(bool effects_available)
    {
        if (!effects_available || !note_colors::available() || bm2dx::addr->GAME_VERSION!="2026091600-012") return;
        auto valid=[](const site& s) {
            const auto* bytes = reinterpret_cast<const unsigned char*>(bm2dx::base+s.rva);
            for (int i=0;i<12;++i) {
                constexpr char digits[]="0123456789abcdef";
                if (digits[bytes[i]>>4]!=s.bytes[2*i] || digits[bytes[i]&15]!=s.bytes[2*i+1]) {
                    return false;
                }
            }
            return true;
        };
        for (auto& s:dependencies) if (!valid(s)) return;
        for (auto& s:sites) if (!valid(s)) return;
        for (size_t i=0;i<hooks.size();++i) {
            hooks[i]=safetyhook::create_mid(bm2dx::base+sites[i].rva,sites[i].callback);
            if (!hooks[i]) {
                shutdown(); return;
            }
        }
        ready=true;
    }
}
