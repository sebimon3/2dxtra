#include "../src/2dxtra/features/reverse_scroll.cc"
#include <iostream>
#include <stdexcept>

namespace bm2dx {
    std::uint8_t* base;
    std::optional<offsets> addr;
    state_t* state;
}
namespace iidxtra::note_colors { bool available() { return true; } }

namespace {
    unsigned checks;
    float scale_x,scale_y;
    void scale(uintptr_t,float x,float y) { scale_x=x; scale_y=y; }
    #define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); ++checks; } while (false)
}

int main() try {
    using namespace iidxtra::reverse_scroll;
    bm2dx::state_t state{};
    bm2dx::state=&state;
    bm2dx::addr.emplace();
    bm2dx::addr->GAME_VERSION="2026091600-012";
    // No game image is loaded or executed. Test real SafetyHook relocation and
    // rollback on isolated instruction prefixes surrounded by NOPs.
    constexpr size_t span=0x840000;
    bm2dx::base=static_cast<uint8_t*>(VirtualAlloc(nullptr,span,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    CHECK(bm2dx::base);
    std::memset(bm2dx::base,0x90,span);
    auto seed=[](site s) {
        CHECK(std::strlen(s.bytes)==24 && s.rva+12<span);
        for(int j=0;j<12;++j) bm2dx::base[s.rva+j]=uint8_t(std::stoi(std::string(s.bytes+2*j,2),nullptr,16));
    };
    for(auto s:sites) seed(s);
    for(auto s:dependencies) seed(s);
    auto original=std::vector<uint8_t>(bm2dx::base,bm2dx::base+span);
    auto mismatch=[](site s) {
        bm2dx::base[s.rva]^=1;
        install_hook(true);
        CHECK(!ready);
        bm2dx::base[s.rva]^=1;
    };
    for(auto s:sites) mismatch(s);
    for(auto s:dependencies) mismatch(s);
    DWORD previous;
    CHECK(VirtualProtect(bm2dx::base,span,PAGE_EXECUTE_READ,&previous));
    install_hook(false); CHECK(!ready);
    install_hook(true); CHECK(ready);
    for (auto s:sites) CHECK(bm2dx::base[s.rva]==0xe9);
    alignas(16) unsigned char stack[256]{};
    Context c{}; c.rsp=uintptr_t(stack);
    auto at=[&](int n)->int& {return *reinterpret_cast<int*>(stack+n);};
    auto fire=[&](uintptr_t address){for(auto& s:sites) if(s.rva==address){s.callback(c);return;} throw std::runtime_error("missing site");};
    uintptr_t table[28]{};table[26]=uintptr_t(&scale);
    auto* vt=table;
    auto sprite=uintptr_t(&vt);
    mode=2; state.play_style=1; begin_play(); CHECK(!rising());
    state.play_style=0; state.p1_active=state.p2_active=1; begin_play(); CHECK(!rising());
    state.p2_active=0; state.game_type=9; begin_play(); CHECK(!rising()); state.game_type=0;
    for (int m:{0,1,2}) {
        mode=m; begin_play(); mode=0;
        CHECK(rising()==(m==2));
        for(int y=0;y<=723;++y) {
            int leading=m==2?723-y:y;
            c.r9=y;at(0x30)=2;fire(0x82f9db);
            CHECK(int(c.r9)==leading && at(0x30)==(m==2?1:2));
            for(int h:{15,40,52,90,128}) {
                CHECK(tall(leading-.5f,0,h)==leading-.5f && tall(leading-.5f,1,h)==leading+h-.5f);
            }
            c.r9=unsigned(y-2); fire(0x7431c3); CHECK(int(c.r9)==(m==2?723-y:y-2));
            c.rbx=y;fire(0x81f421);CHECK(int(c.rbx)==leading+(m==2?7:0));
            c.rbx=y;fire(0x81f48a);CHECK(int(c.rbx)==leading);
            c.rcx=sprite;c.r8=2;scale_y=0;fire(0x81f4af);
            CHECK(c.r8==2 && scale_y==(m==2?-1.f:0.f));
            float phase=y/723.f;
            c.xmm2.f32[0]=phase;c.xmm6.f32[0]=phase;fire(0x81f500);
            CHECK(c.xmm2.f32[0]==(m==2?-phase:phase) && c.xmm6.f32[0]==phase);
            CHECK(burst(y-3)==(m==2?leading+3:y-3));
            CHECK(beam(sprite,y-723,y%8,0)==(m==2?1446-y:y-723));
            for(auto r:{0x8281dd,0x828265,0x8282a5}) {
                const int before=r==0x8281dd?y-723:y;
                c.r8=unsigned(before);fire(r);CHECK(int(c.r8)==(m==2?-before:before));
            }
        }
        CHECK(scale_y==(m==2?-1.f:0.f));
        for(auto offset:{0x60,0x70,0x80}) {at(offset+4)=93;at(offset+12)=211;}
        fire(0x82f4da);
        for(auto offset:{0x60,0x70,0x80}) CHECK(at(offset+4)==(m==2?419:93) && at(offset+12)==211);
        for (auto ret:{0x82f540,0x82f5ab,0x82f62a,0x82f6a1,0x82f789,0x82f887,0x80}) {
            *reinterpret_cast<uintptr_t*>(stack+0x58)=uintptr_t(bm2dx::base)+ret;
            c.rax=unsigned(-200);fire(0x335991);
            CHECK(int(c.rax)==(m==2 && ret!=0x80 ? 923 : -200));
            scale_y=0;hold_sprite(sprite,ret);CHECK(scale_y==(m==2 && ret!=0x80 && ret!=0x82f887?-1.f:0.f));
        }
        c.xmm10.f32[0]=3.25f;fire(0x82f887);CHECK(c.xmm10.f32[0]==(m==2?-3.25f:3.25f));
        auto saved=bm2dx::base;
        bm2dx::base=reinterpret_cast<uint8_t*>(uintptr_t(stack)-0xc28f720);
        c.rax=uintptr_t(stack);c.rbx=0;at(12)=0;at(20)=292;fire(0x743232);CHECK(at(12)==(m==2?431:0));
        bm2dx::base=saved;
        end_play(); CHECK(!rising());
        if (m==2) { CHECK(beam(sprite,0,0,0)==0); CHECK(scale_y==1.f); }
    }
    shutdown();CHECK(!ready && !std::memcmp(bm2dx::base,original.data(),span));
    VirtualFree(bm2dx::base,0,MEM_RELEASE);
    std::cout<<checks<<" scroll checks passed; "<<std::size(sites)<<" hooks installed and restored\n";
} catch (const std::exception& e) { std::cerr<<"Check failed: "<<e.what()<<'\n';return 1; }
