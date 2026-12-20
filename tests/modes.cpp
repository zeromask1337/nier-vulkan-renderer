#include "../temporal/modes.hpp"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

int main() {
    using namespace dxvk::nvr_fsr;
    Screen state{};
    assert(!outputSize(nullptr));
    assert(!sceneSize(nullptr,1280,720));
    assert(!outputSize(&state));
    state.signature=0x3352564e;
    state.input={1280,720};
    state.output={2560,1440};
    assert(!sceneSize(&state,1280,720));
    assert(outputSize(&state).matches(2560,1440));
    state.choice=4;
    assert(sceneSize(&state,1280,720).matches(2560,1440));
    assert(!sceneSize(&state,2560,1440));
    // Same scene size, new output. Never reuse 1440p history at 1080p.
    state.output={1920,1080};
    state.choice=2;
    assert(sceneSize(&state,1280,720).matches(1920,1080));
    state.choice=1;
    state.input=state.output;
    assert(sceneSize(&state,1920,1080).matches(1920,1080));
    state.choice=6;
    assert(!sceneSize(&state,1920,1080));
    state.choice=2;
    state.output={960,540};
    assert(!sceneSize(&state,1920,1080));
    state.output={16384,9216};
    assert(!outputSize(&state));
    auto put=[](const char* k,const char* s){ assert(::setenv(k,s,1)==0); };
    put("NIER_FSR","balanced");
    put("SteamAppId","0");
    put("NIER_SCENE","1");
    assert(!select());
    put("SteamAppId","524220");
    put("NIER_SCENE","0");
    assert(!select());
    put("NIER_SCENE","1");
    for(auto invalid:{"","YES","Quality","0","off","AA","custom","balanced "}) {
        put("NIER_FSR",invalid);
        assert(!select() && !select().matches(0,0));
    }
    put("NIER_FSR","balanced");
    assert(select().matches(1504,848) && !select().matches(1504,850));
    put("NIER_FSR","quality");
    assert(select().matches(1712,960) && !select().matches(1706,960));
    put("NIER_FSR","performance");
    assert(select().matches(1280,720) && !select().matches(1920,1080));
    put("NIER_FSR","ultra-performance");
    assert(select().matches(848,480) && !select().matches(854,480));
    put("NVR_SCREEN_MENU","1");
    assert(menuEnabled());
    put("SteamAppId","0");
    assert(!menuEnabled());
    put("SteamAppId","524220");
    put("NVR_SCREEN_MENU","0");
    assert(!menuEnabled());
    for(const auto& item:presets) {
        put("NIER_FSR",item.name);
        auto m=select();
        assert(m.matches(item.size.w,item.size.h));
        for(auto& other:presets) {
            assert(listed(other.size.w,other.size.h,true,{}));
            assert(listed(other.size.w,other.size.h,false,m)==(&item==&other));
        }
    }
    assert(!listed(2560,1440,true,select()) && !listed(1504,850,true,select()));
    struct Image { struct { unsigned width,height; } extent; unsigned sampleCount; };
    for (Mode m : {Mode{1712,960}, Mode{1504,848}, Mode{1280,720}, Mode{848,480}}) {
        assert(m.scene(Image{{2560,1440},8},false));
        assert(m.scene(Image{{2560,1440},1},true));
        assert(m.scene(Image{{m.w,m.h},1},true));
        assert(!m.scene(Image{{m.w,m.h},1},false));
        assert(!m.scene(Image{{m.w,m.h},2},true));
        assert(!m.scene(Image{{m.w,m.h+1},1},true));
        assert(!m.scene(Image{{2048,2048},1},true));
        assert(!Mode{}.scene(Image{{m.w,m.h},1},true));
        for (Mode other : {Mode{1712,960}, Mode{1504,848}, Mode{1280,720}, Mode{848,480}})
            assert(m.scene(Image{{other.w,other.h},1},true)==m.matches(other.w,other.h));
    }
    put("NIER_FSR_LIGHTING","1");
    put("NIER_FSR_DEPTH","0");
    assert(enabled("NIER_FSR_LIGHTING") && !enabled("NIER_FSR_DEPTH"));
    put("NIER_FSR_DEPTH","unknown");
    assert(!enabled("NIER_FSR_DEPTH"));
    assert(::unsetenv("NIER_FSR_BATCH")==0);
    assert(select() && !batching(select()));
    for (auto value : {"0","1","", "true","1 "}) {
        put("NIER_FSR_BATCH",value);
        assert(batching(select())==(!std::strcmp(value,"1")));
        assert(!batching(Mode{}));
    }
    enum class Hint { Explicit, Sync, Strong, ImplicitWeakHint, None };
    for (auto minimum : {18u,40u}) {
        for (auto req : {Hint::Explicit,Hint::Sync,Hint::Strong,Hint::ImplicitWeakHint})
            for (auto pending : {Hint::Explicit,Hint::Sync,Hint::Strong,Hint::ImplicitWeakHint,Hint::None})
                for (auto cost : {0u,1499u,1500u,1501u})
                    for (auto camera : {~0u,0u,10u,11u,12u,13u})
                        for (auto chunks : {0u,minimum-1,minimum,minimum+1}) {
                            bool ok=req==Hint::ImplicitWeakHint && (pending==req || pending==Hint::None) &&
                                cost<1500 && (camera==11 || camera==12) && chunks<minimum;
                            assert(defer(req,pending,cost,1500,12,camera,chunks,minimum)==ok);
                        }
        assert(!defer(Hint::ImplicitWeakHint,Hint::None,0,1500,0,~0u,2,minimum));
    }
}
