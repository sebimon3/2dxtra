#include "covers.h"
#include "cover_assets.h"
#include "live_timing.h"
#include "reverse_scroll.h"
#include <atomic>
#include <mutex>
#include <d3d9.h>
#include <safetyhook.hpp>
#include <imgui.h>

namespace iidxtra::covers
{
    namespace
    {
        using Microsoft::WRL::ComPtr;
        SafetyHookMid hook;
        std::uintptr_t base;
        std::filesystem::path root;
        catalog files;
        std::mutex mutex;
        std::atomic_bool enabled = false;
        assets requested;
        std::string error;


        // Keep borrowed registry IDs stable during play. Classic
        // managed textures survive Reset; Ex uses the reset-persistent default pool.
        struct texture
        {
            IDirect3DDevice9* owner = nullptr;
            ComPtr<IDirect3DTexture9> gpu;
            ComPtr<IDirect3DTexture9> staging;
            clip playing;
            uint64_t start=0;
            image uploaded;
            int id = -1;
            size allocation{};

            bool upload(IDirect3DDevice9* device, const image& data, size dim=sizes[0])
            {
                const int width=dim.w, height=dim.h, stride=width*4;
                if (!data || data->size()!=size_t(stride*height)) return false;
                if (!device || (owner && owner != device))
                {
                    return false;
                }
                if (uploaded == data) return true;
                ComPtr<IDirect3DDevice9Ex> ex;
                const auto query = device->QueryInterface(IID_PPV_ARGS(&ex));
                if (query != E_NOINTERFACE && FAILED(query)) return false;
                auto create = [&](D3DPOOL pool, ComPtr<IDirect3DTexture9>& out) {
                    return SUCCEEDED(device->CreateTexture(width, height, 1, 0, D3DFMT_A8R8G8B8,
                        pool, out.ReleaseAndGetAddressOf(), nullptr));
                };
                // A queued batch may still reference this allocation. Resize only after end_play.
                if (gpu && (allocation.w!=width || allocation.h!=height)) return false;
                if (!gpu && !create(ex ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED, gpu)) return false;
                allocation=dim;
                owner = device;
                if (ex && !staging && !create(D3DPOOL_SYSTEMMEM, staging)) return false;
                auto* target = ex ? staging.Get() : gpu.Get();
                D3DLOCKED_RECT lock {};
                if (FAILED(target->LockRect(0, &lock, nullptr, 0))) return false;
                for (int y = 0; y < height; ++y)
                    std::memcpy(static_cast<std::byte*>(lock.pBits) + y * lock.Pitch,
                        data->data() + y * stride, stride);
                if (FAILED(target->UnlockRect(0)) ||
                    (ex && FAILED(device->UpdateTexture(staging.Get(), gpu.Get())))) return false;
                if (id < 0)
                    id = reinterpret_cast<int(*)(IDirect3DTexture9*)>(bm2dx::addr->TEXTURE_REGISTER_FN)(gpu.Get());
                if (id < 0) return false;
                uploaded = data;
                return true;
            }
        };
        std::array<texture, names.size()> textures;
        SafetyHookMid graph_load, graph_name, graph_draw;
        SafetyHookMid graph_submit, word_position, digit_position;
        thread_local const descriptor* pending_graph=nullptr;
        thread_local bool submitted=false;
        graph_binding graph;
        thread_local std::uintptr_t drawing_graph = 0;
        int (*set_graph_texture)(int, const descriptor*, bool) = nullptr;
        int (*set_graph_property)(int, int, std::uintptr_t) = nullptr;
        constexpr unsigned static_lane = 1; // lane001.ifs: one 432x724 sprite, no animated layer

        std::array<SafetyHookMid,8> extra;
        std::array<std::array<note_art,512>,2> notes{};
        std::array<hit_clock,16> clocks{};
        std::array<texture,16> explosions;
        std::atomic_bool art_enabled=false;
        auto device9() { return *reinterpret_cast<IDirect3DDevice9**>(bm2dx::addr->D3D9_DEVICE); }

        bool prepare(int i)
        {
            auto& t=textures[i];
            auto& a=requested.clips[i];
            if (!a) return false;
            if (t.playing==a) return t.owner==device9();
            if (!t.upload(device9(),a->frames[0],a->canvas_size)) return false;
            t.playing=a;
            t.start=GetTickCount64();
            return true;
        }

        void assign(descriptor* dst)
        {
            if (pending_graph) {
                *dst=*pending_graph;
                pending_graph=nullptr;
                submitted=true;
                return;
            }
            if (!art_enabled || !dst->name || dst->id<=0) return;
            auto c=route(dst->name);
            if (c.index<0) return;
            const std::lock_guard guard(mutex);
            if (!prepare(c.index)) return;
            *dst=artwork(c,textures[c.index].id,dst->name);
        }

        void batch_note(SafetyHookContext& ctx)
        {
            if (!art_enabled) return;
            auto delta=ctx.rbx-(base+0xc28f720);
            if (delta && delta!=0x15050) return;
            unsigned n=*reinterpret_cast<unsigned*>(ctx.rbx);
            if (n>=512) return;
            const std::lock_guard guard(mutex);
            auto& item=notes[delta!=0][n];
            item={};
            auto raw=reinterpret_cast<const char*>(ctx.rsp+0x20);
            auto name=*reinterpret_cast<const char* const*>(raw+0x30);
            if (!name) return;
            int i=route(name).index;
            if (i<11 || i>14) return;
            if (!prepare(i)) return;
            std::memcpy(item.uv,raw+0x1c,sizeof(item.uv));
            if (item.uv[1]<=item.uv[0] || item.uv[3]<=item.uv[2]) return;
            item.texture=textures[i].gpu.Get();
            item.height=textures[i].allocation.h;
        }

        bool pooled(int i,texture& t,int x,int y,float alpha,int layer)
        {
            using draw_fn=uintptr_t(*)(void*,const char*,int,int,float,int,int);
            auto manager=reinterpret_cast<void*(*)()>(base+0x334890)();
            auto sprite=reinterpret_cast<draw_fn>(base+0x334ed0)(manager,"playm_line",x,y,alpha,layer,0);
            if (!sprite) return false;
            int id=*reinterpret_cast<int*>(sprite+0x210);
            auto art=artwork({i},t.id,"2dxtra_effect");
            if (id<0) return false;
            if (set_graph_texture(id,&art,false)<0) { set_graph_property(id,4103,0); return false; }
            if (i>=15 && i<=17 && reverse_scroll::rising()) reverse_scroll::invert_scale(sprite);
            return true;
        }

        void beam(SafetyHookContext& ctx)
        {
            if (ctx.rsi>=8 || !ctx.rcx) return;
            ctx.r8=unsigned(reverse_scroll::beam(ctx.rcx,int(ctx.r8),int(ctx.rsi),*reinterpret_cast<unsigned*>(ctx.r14)));
            if (!art_enabled) return;
            int i=ctx.rsi==7 ? 17 : 15+int(ctx.rsi%2);
            const std::lock_guard guard(mutex);
            if (!prepare(i)) return;
            int age=*reinterpret_cast<int*>(ctx.r15);
            float phase=ctx.xmm6.f32[0];
            bool custom=age==0 || pooled(i,textures[i],int(ctx.rdx),int(ctx.r8),std::clamp(1.f-phase,0.1f,1.f),159);
            using show_fn=void(*)(uintptr_t,bool);
            auto table=*reinterpret_cast<uintptr_t**>(ctx.rcx);
            reinterpret_cast<show_fn>(table[5])(ctx.rcx,!custom);
        }

        void hit(SafetyHookContext& ctx)
        {
            if (!art_enabled || ctx.rdi>=8) return;
            auto player=*reinterpret_cast<unsigned*>(ctx.rbx);
            if (player>1) return;
            const std::lock_guard guard(mutex);
            clocks[8*player+ctx.rdi]={GetTickCount64(),true};
        }

        void burst(SafetyHookContext& ctx)
        {
            if (ctx.r14>=8) return;
            ctx.rbx=unsigned(reverse_scroll::burst(int(ctx.rbx)));
            if (!art_enabled) return;
            auto player=*reinterpret_cast<unsigned*>(ctx.r12);
            if (player>1) return;
            const std::lock_guard guard(mutex);
            auto& a=requested.clips[bomb];
            if (!a) return;
            auto k=player*8+ctx.r14;
            bool native=*reinterpret_cast<int*>(ctx.rdi)>=0;
            int f=clocks[k].frame(*a,GetTickCount64(),native);
            auto& t=explosions[k];
            if (f>=0 && (!t.upload(device9(),a->frames[f],sizes[bomb]) ||
                !pooled(bomb,t,int(ctx.r15)-85,int(ctx.rbx)-77,*reinterpret_cast<float*>(ctx.r12+0x288),101))) return;
            // Layer was hidden at the top of the loop. Skip only its show call;
            // let the game advance its timer and process all other effects.
            if (native && t.uploaded) ctx.rip=base+0x81cdef;
        }

        void lane_branch(SafetyHookContext& ctx)
        {
            if (!enabled) return;
            auto ret=*reinterpret_cast<uintptr_t*>(ctx.rsp+0x58)-base;
            const int i=ret==0x828b6f?0:ret==0x828e17?1:ret==0x828d30?2:-1;
            if (i<0) return;
            const std::lock_guard guard(mutex);
            if (prepare(i)) ctx.rax=0;
        }

        void on_graph_load(SafetyHookContext& ctx)
        {
            const std::lock_guard guard(mutex);
            graph = {};
            const auto& data = requested.images[graph_index];
            if (!data || !ctx.rsi) return;
            auto& target = textures[graph_index];
            if (!prepare(graph_index))
            {
                error = "Graph background: upload failed; using stock.";
                return;
            }
            // Index zero skips the graph image entirely. Use a static native resource
            // for this instance only; never modify the profile or the lane cover IDs.
            graph.owner = ctx.rsi;
            graph.art.id = target.id;
            ctx.rax = static_lane;
        }

        void on_graph_name(SafetyHookContext& ctx)
        {
            submitted=false;
            const std::lock_guard guard(mutex);
            drawing_graph = graph.active(ctx.rdi) ? ctx.rdi : 0;
            if (drawing_graph) ctx.rbx = static_lane;
        }

        // Use the archive-aware pool overload. Both fresh and recycled slots
        // consume the custom descriptor before AFP sees the named lane sprite.
        void submit_graph(SafetyHookContext& ctx)
        {
            if (!drawing_graph || !extra[2]) return;
            const std::lock_guard guard(mutex);
            if (!graph.active(drawing_graph) || device9()!=textures[graph_index].owner) return;
            auto archive=*reinterpret_cast<void**>(drawing_graph);
            if (!archive) return;
            using draw_fn=uintptr_t(*)(uintptr_t,void*,uintptr_t,int,int,float,int,int);
            pending_graph=&graph.art;
            ctx.rax=reinterpret_cast<draw_fn>(base+0x335230)(ctx.rcx,archive,ctx.rdx,
                int(ctx.r8),int(ctx.r9),ctx.xmm6.f32[0],0x91,0);
            pending_graph=nullptr;
            ctx.rip=base+0x952fc9;
        }

        void on_graph_draw(SafetyHookContext& ctx)
        {
            const auto instance = drawing_graph;
            drawing_graph = 0;
            if (!instance) return;
            const std::lock_guard guard(mutex);
            if (!graph.active(instance)) return;
            // 334ED0 returns the pooled sprite. 33510A reads its movie clip at +210h.
            const int clip = ctx.rax ? *reinterpret_cast<const int*>(ctx.rax + 0x210) : -1;
            auto* device = *reinterpret_cast<IDirect3DDevice9**>(bm2dx::addr->D3D9_DEVICE);
            if (device != textures[graph_index].owner || !graph.bind(instance, clip, set_graph_texture, submitted))
            {
                // Hide only the temporary artwork if AFP rejects the binding.
                if (clip >= 0) set_graph_property(clip, 4103, 0);
                error = "Graph background: native texture binding failed.";
                return;
            }
        }

        void on_sprite(SafetyHookContext& ctx)
        {
            if (!enabled.load(std::memory_order_relaxed)) return;
            const int index = slot(reinterpret_cast<void*>(ctx.rsp), base);
            if (index < 0) { assign(reinterpret_cast<descriptor*>(ctx.rsp+0x20)); return; }
            const std::lock_guard guard(mutex);
            const auto& data = requested.images[index];
            if (!data) return;
            auto* destination = reinterpret_cast<void*>(ctx.rsp + 0x20);
            descriptor sprite;
            std::memcpy(&sprite, destination, sizeof(sprite));
            auto& target = textures[index];
            const bool valid = compatible(sprite) || (extra[0] && target.playing && target.playing==requested.clips[index]);
            if (!valid || !prepare(index))
            {
                error = std::string(names[index]) + (valid ? ": texture replacement failed; using stock." :
                    ": incompatible sprite; using stock.");
                return;
            }
            sprite=artwork({index},target.id,"2dxtra_lane");
            std::memcpy(destination, &sprite, sizeof(sprite));
        }

        void combo(const char* label, std::string& value)
        {
            ImGui::PushID(label);
            ImGui::TextUnformatted(label);
            ImGui::SameLine(285);
            ImGui::SetNextItemWidth(240);
            if (ImGui::BeginCombo("##Cover", value.empty() ? "Stock" : value.c_str()))
            {
                auto option = [&](const std::string& name) {
                    const bool selected = value == name;
                    const char* text = name.empty() ? "Stock" : name.c_str();
                    if (ImGui::Selectable(text, selected) && !selected)
                    {
                        value = name;
                        reload();
                    }
                    if (selected) ImGui::SetItemDefaultFocus();
                    if ((ImGui::IsItemFocused() || ImGui::IsItemHovered()) &&
                        ImGui::CalcTextSize(text).x > ImGui::GetContentRegionAvail().x)
                        ImGui::SetTooltip("%s", text);
                };
                option("");
                for (const auto& [name, file] : files)
                    if (file.fits(&value-selections.data())) option(name);
                ImGui::EndCombo();
            }
            ImGui::PopID();
        }
    }

    void reload()
    {
        if (!hook) return;
        auto next = load(files, selections);
        const std::lock_guard guard(mutex);
        requested = std::move(next);
        error.clear();
        art_enabled=std::any_of(requested.images.begin()+4,requested.images.end(),[](auto& p){return bool(p);});
        enabled = art_enabled || requested.images[0] || requested.images[1] || requested.images[2];
    }

    void install_hook()
    {
        const auto& a = *bm2dx::addr;
        if (a.GAME_VERSION != "2026091600-012" || !a.D3D9_DEVICE ||
            !a.TEXTURE_REGISTER_FN || !a.TEXTURE_UNREGISTER_FN) return;
        const auto module = GetModuleHandleW(L"bm2dx.dll");
        wchar_t path[32768] {};
        const auto n = GetModuleFileNameW(module, path, 32768);
        if (!module || !n || n >= 32768) return;
        if (reinterpret_cast<std::uint8_t*>(module) != bm2dx::base) return;
        base = reinterpret_cast<std::uintptr_t>(module);
        auto matches = [](std::uintptr_t rva, const auto& bytes) {
            const bool ok = std::memcmp(reinterpret_cast<void*>(base + rva), bytes, sizeof(bytes) - 1) == 0;
            return ok;
        };
        if (!matches(0x343050, "\x48\x8b\xc4\x48\x89\x68\x18\x56\x48\x81\xec\x80\x00\x00\x00") ||
            !matches(0x334d1f, "\x41\x56\x48\x83\xec\x30") || !matches(0x829143, "\x57\x48\x83\xec\x50") ||
            !matches(0x334d5f, "\xe8\xec\xe2\x00\x00") || !matches(0x829209, "\xe8\x02\xbb\xb0\xff") ||
            !matches(0x828b6a, "\xe8\xc1\x05\x00\x00") || !matches(0x828d2b, "\xe8\x00\x04\x00\x00") ||
            !matches(0x828e12, "\xe8\x19\x03\x00\x00") ||
            !matches(0x34309e, "\x48\x8d\x4c\x24\x20\xff\x15\x37\x4c\x85\x00\xff\x15\xc9\x4a\x85\x00")) return;
        root = std::filesystem::path(path).parent_path().parent_path() / L"2dxtra_custom/gameplay";
        std::error_code ec;
        files = scan(root, ec);
        hook = safetyhook::create_mid(reinterpret_cast<void*>(base + 0x3430a9), on_sprite);
        const auto afp = GetModuleHandleW(L"afp-core.dll");
        if (afp && hook &&
            matches(0x953c98, "\xe8\x63\xfa\xe3\xff\x48\x8b\xbc\x24\x50\x02\x00\x00\x8b\xd8\x8d\x48\xff") &&
            matches(0x952f7a, "\xe8\x81\x07\xe4\xff\x8b\xd8\xe8\x0a\x19\x9e\xff\x8b\xbf\x88\x00\x00\x00") &&
            matches(0x952fc4, "\xe8\x07\x1f\x9e\xff\x48\x8b\xd8\x48\x85\xc0\x74\x2f") &&
            matches(0x33510a, "\x8b\xb3\x10\x02\x00\x00\x85\xf6"))
        {
            set_graph_texture = reinterpret_cast<decltype(set_graph_texture)>(GetProcAddress(afp, "XCd229cc000088"));
            set_graph_property = reinterpret_cast<decltype(set_graph_property)>(GetProcAddress(afp, "XCd229cc000073"));
            // Enable the resource override last, after both draw hooks are installed.
            if (set_graph_texture && set_graph_property)
                graph_draw = safetyhook::create_mid(reinterpret_cast<void*>(base + 0x952fc9), on_graph_draw);
            if (graph_draw)
                graph_name = safetyhook::create_mid(reinterpret_cast<void*>(base + 0x952f86), on_graph_name);
            if (graph_name)
                graph_load = safetyhook::create_mid(reinterpret_cast<void*>(base + 0x953c9d), on_graph_load);
            if (!graph_load) { graph_name.reset(); graph_draw.reset(); }
        }
        auto mid=[](uintptr_t rva,auto fn){return safetyhook::create_mid(reinterpret_cast<void*>(base+rva),fn);};
        if (hook && matches(0x829197,"\x85\xc0\x7e\x55\xe8\x60\x47\xb0\xff")) extra[0]=mid(0x829197,lane_branch);
        if (matches(0x3431c6,"\x8b\x4b\x08\x48\x8d\x54\x24\x20\xff\x15\xec\x49\x85\x00"))
            extra[1]=mid(0x3431c6,+[](SafetyHookContext& c){assign(reinterpret_cast<descriptor*>(c.rsp+0x20));});
        if (matches(0x3352f4,"\x8b\x4b\x08\x48\x8d\x54\x24\x30\xff\x15\xbe\x28\x86\x00"))
            extra[2]=mid(0x3352f4,+[](SafetyHookContext& c){assign(reinterpret_cast<descriptor*>(c.rsp+0x30));});
        if (matches(0x342002,"\x83\x3b\x00\x75\x26\x0f\x10\x44\x24\x20")) extra[3]=mid(0x342002,batch_note);
        if (matches(0x82363a,"\x48\x89\x07\xba\x01\x00\x00\x80") && matches(0x3431e0,"\x48\x85\xd2\x74\x0a\x8b\x49\x08\x48\xff\x25\xd1\x49\x85\x00"))
            extra[4]=mid(0x82363a,+[](SafetyHookContext& c){
                if (!c.rax || !art_enabled) return;
                const std::lock_guard guard(mutex);
                if (!prepare(10)) return;
                auto art=artwork({10},textures[10].id,"2dxtra_disc");
                reinterpret_cast<void(*)(uintptr_t,const descriptor*)>(base+0x3431e0)(c.rax,&art);
            });
        if (graph_load && matches(0x334890,"\x48\x8d\x05\x99\xeb\x9d\x0b\xc3") && matches(0x334ed0,"\x48\x8b\xc4\x48\x89\x68\x20\x56\x57\x41\x56\x48\x83\xec\x50")) {
            if (matches(0x823a03,"\x48\x8b\x01\xff\x50\x48\xff\xc6\x49\xff")) extra[5]=mid(0x823a03,beam);
            if (matches(0x81c6b3,"\x89\x4c\xbb\x48\x89\x4c\xbb\x68") && matches(0x81cdda,"\x44\x39\x2f\x0f\x8c\xa1\x00\x00\x00") &&
                matches(0x81cdec,"\xff\x50\x28\x48\x8b\x4e\x80\x44\x8b\xc3")) {
                extra[6]=mid(0x81c6b3,hit);
                if (extra[6]) extra[7]=mid(0x81cdda,burst);
            }
        }
        if (graph_load && extra[2] && matches(0x335230,"\x48\x8b\xc4\x48\x89\x68\x20\x56\x57\x41\x56") &&
            matches(0x3352bc,"\xe8\x8f\xdd\x00\x00\xe9\x87\x00\x00\x00"))
            graph_submit=mid(0x952fc4,submit_graph);
        if (extra[2] && matches(0x826f96,"\x6b\xd8\x37\x43\x03\x9c\xae\x48\x05\xf4\x00") &&
            matches(0x826ffc,"\x44\x8b\xc5\x8b\xd7\x48\x8b\x01\xff\x50\x48") &&
            matches(0x826e36,"\x6b\xc8\x37\x48\x8d\x15\x08\x97\x71\x00")) {
            digit_position=mid(0x826e36,+[](SafetyHookContext& c){
                if (!art_enabled || c.rbx>2 || !c.rax || c.rax>5) return;
                const std::lock_guard guard(mutex);
                if (!requested.images[9]) return;
                c.rdi-=digit_shift(c.rbx==2?204:250,int(c.rax));
                c.r15+=100;
            });
            if (digit_position) word_position=mid(0x826ffc,+[](SafetyHookContext& c){
                if (!art_enabled || c.r13>2) return;
                const std::lock_guard guard(mutex);
                if (!requested.images[9]) return;
                int count=*reinterpret_cast<int*>(c.r12+0x28);
                if (count<=0 || count>99999) return;
                int digits=1;
                while ((count/=10)>0) ++digits;
                c.rdi+=word_shift(digits);
            });
            if (!word_position) digit_position.reset();
        }
    }

    bool effects_available() { return extra[5] && extra[7]; }

    void render()
    {
        if (!ImGui::CollapsingHeader("Gameplay artwork")) return;
        if (!hook)
        {
            ImGui::TextWrapped("Static covers require a matching September 012 renderer.");
            return;
        }
        static int group=0;
        constexpr std::array groups {"Covers", "Judgments", "Notes", "Effects"};
        constexpr int edges[]={0,4,10,14,19};
        constexpr int order[]={0,1,2,3,4,5,6,7,8,9,11,12,13,14,10,15,16,17,18};
        ImGui::TextUnformatted("Category");
        ImGui::SameLine(285);
        ImGui::SetNextItemWidth(240);
        ImGui::Combo("##ArtworkGroup",&group,groups.data(),int(groups.size()));
        for (int j=edges[group];j<edges[group+1];++j) {
            int i=order[j];
            auto label=std::string(names[i])+"  "+std::to_string(sizes[i].w)+"x"+std::to_string(sizes[i].h);
            if (note_slot(i)) label+="-"+std::to_string(max_note_height);
            combo(label.c_str(), selections[i]);
        }
        if (!group && !graph_load) ImGui::TextDisabled("Graph background unavailable; using stock.");
        ImGui::TextUnformatted("Scroll (next SP song)");
        ImGui::SameLine(285);
        ImGui::SetNextItemWidth(240);
        ImGui::BeginDisabled(!reverse_scroll::ready);
        int selection = reverse_scroll::mode == 2 ? 1 : 0;
        if (ImGui::Combo("##scroll", &selection, "Normal\0Rising\0"))
            reverse_scroll::mode = selection ? 2 : 0;
        ImGui::EndDisabled();
        if (!reverse_scroll::ready) ImGui::TextDisabled("Reverse scroll unavailable; using native layout.");
        if (ImGui::Button("Rescan and reload images"))
        {
            std::error_code ec;
            files = scan(root, ec);
            reload();
        }
        if (files.empty()) ImGui::TextDisabled("No PNG or GIF files in 2dxtra_custom/gameplay.");
        const std::lock_guard guard(mutex);
        if (!requested.message.empty()) ImGui::TextWrapped("%s", requested.message.c_str());
        if (!error.empty()) ImGui::TextWrapped("%s", error.c_str());
    }

    void end_play()
    {
        reverse_scroll::end_play();
        const std::lock_guard guard(mutex);
        graph = {};
        clocks={}; notes={};
        auto release=[](texture& item){
            if (item.id >= 0) reinterpret_cast<void(*)(int)>(bm2dx::addr->TEXTURE_UNREGISTER_FN)(item.id);
            item = {};
        };
        for (auto& item : textures) release(item);
        for (auto& item : explosions) release(item);
    }

    bool note_batch(int player,int count,note_art* out)
    {
        if (!art_enabled || !extra[3] || unsigned(player)>1 || unsigned(count)>512) return false;
        const std::lock_guard guard(mutex);
        bool any=false;
        for (int i=0;i<count;++i) {
            out[i]=notes[player][i];
            if (out[i].texture) {
                static_cast<IDirect3DTexture9*>(out[i].texture)->AddRef();
                any=true;
            }
        }
        return any;
    }

    void tick()
    {
        if (!hook) return;
        const std::lock_guard guard(mutex);
        auto now=GetTickCount64();
        for (int i=0;i<4;i++) {
            auto& t=textures[i];
            if (!t.playing || t.playing->ends.empty()) continue;
            int frame=t.playing->at(now-t.start,true);
            auto& next=t.playing->frames[frame];
            if (next!=t.uploaded) t.upload(device9(),next);
        }
    }

    bool shutdown()
    {
        if (hook && live_timing::in_play()) return false;
        reverse_scroll::shutdown();
        enabled = false;
        art_enabled=false;
        graph_submit.reset(); word_position.reset(); digit_position.reset();
        for (auto& h:extra) h.reset();
        graph_load.reset();
        graph_name.reset();
        graph_draw.reset();
        hook.reset();
        end_play();
        return true;
    }
}
