// Exercise the bridge decision before DXVK chooses a first-use pipeline.
#include <array>
#include <cassert>
#include <cstdlib>
#include <optional>
#include <string>
#include <vulkan/vulkan.h>

namespace env {
    std::string getEnvVar(const char* key) { return std::getenv(key); }
}
constexpr unsigned MaxNumRenderTargets=8;
#include "desert_ms.inc"
#include "desert_rt.inc"
struct DxvkGraphicsPipelineStateInfo { DxvkMsInfo ms; DxvkRtInfo rt; };
struct Shader {
    std::string name;
    virtual std::string debugName() { return name; }
};
struct LightShader : Shader {
    Shader* source;
    unsigned skipped;
    std::optional<unsigned> profile;
#include "light_name.inc"
};
struct DxvkGraphicsPipelineShaders { Shader *vs,*fs,*gs,*tcs,*tes; };
#include "desert.inc"

static bool nierVertexEnabled(bool device){return device;}
static bool canLink(bool m_device,const DxvkGraphicsPipelineShaders& m_shaders,
                    const DxvkGraphicsPipelineStateInfo& state){
#include "desert_gate.inc"
    return true;
}

int main(){
    const bool full=env::getEnvVar("NIER_SHADING")=="full";
    const auto ext=env::getEnvVar("NIER_SHADING_EXT");
    const VkFormat colors[]={VK_FORMAT_B10G11R11_UFLOAT_PACK32,VK_FORMAT_R8_UNORM};
    constexpr auto depth=VK_FORMAT_D24_UNORM_S8_UINT;
    DxvkGraphicsPipelineStateInfo state{{8,0xff,false},{1,colors,depth,0}};
    Shader vs,fs;
    DxvkGraphicsPipelineShaders shaders{&vs,&fs};
    auto match=[&]{
        assert(canLink(false,shaders,state));
        return !canLink(true,shaders,state);
    };
    auto reject=[&](auto& field,auto value){
        auto old=field;field=value;assert(!match());field=old;
    };
    vs.name="vs.a3aaef42195159a3036d33c4ec066466";
    fs.name="fs.d8a74d9c470e5813046fee0160f330fc";
    assert(match()==(full && (ext.empty() || ext=="2" || ext=="3")));
    vs.name="vs.d18e52491dcb9356c228c4f3261933a6";
    assert(!match());
    fs.name="fs.3acb5c35a4372c35ca03998c1db8d519";
    assert(!match());
    LightShader light;
    light.source=&fs;shaders.fs=&light;
    for(auto mask:{0u,1u,2u,3u}){
        light.skipped=mask;
        light.profile.reset();assert(!match());
        light.profile=1;assert(!match());
        light.profile=0;assert(match()==(full && mask>=2));
    }
    reject(vs.name,"vs.a3aaef42195159a3036d33c4ec066466");
    reject(shaders.gs,&vs);reject(shaders.tcs,&vs);reject(shaders.tes,&vs);
    for(auto n:{0u,1u,2u,4u})reject(state.ms,DxvkMsInfo(n,0xff,false));
    reject(state.ms,DxvkMsInfo(8,0xff,true));
    reject(state.rt,DxvkRtInfo(2,colors,depth,0));
    reject(state.rt,DxvkRtInfo(1,colors+1,depth,0));
    reject(state.rt,DxvkRtInfo(1,colors,VK_FORMAT_D32_SFLOAT,0));
}
