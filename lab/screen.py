"""Apply only to a private, disposable copy of the Linux Vulkan layers."""
from pathlib import Path
import sys
def edit(path,*pairs):
    p=Path(path)
    s=p.read_text()
    for before,after in pairs:
        assert s.count(before)==1, before
        s=s.replace(before,after)
    p.write_text(s)
edit("src/renderer.hpp",
     ("#include <vulkan/vulkan.h>",'#include <vulkan/vulkan.h>\n#include "screen.h"'),
     ("ms->rasterizationSamples!=VK_SAMPLE_COUNT_2_BIT)", "ms->rasterizationSamples!=VK_SAMPLE_COUNT_2_BIT && ms->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT)"),
     ("r.renderArea.extent.width==2560 && r.renderArea.extent.height==1440;", "((r.renderArea.extent.width==2560 && r.renderArea.extent.height==1440) || (r.renderArea.extent.width==1504 && r.renderArea.extent.height==848 && screen::test(4)));"),
     ("++stats.switches;", "++stats.switches;screen::count(7);"))
# Only use matched compact readers. Both variants of each reader address
# the identical paired buffer. Change the hot variant at bind time.
edit("bridge/shading/src/paired_pipelines.hpp",
     ('static const bool reachOne=dxvk::nvr_fsr::available &&','static const bool reachOne=false &&'),
     ("probes::Pairing paired;",'''#include "screen.h"
probes::Pairing paired;
std::unordered_map<VkPipeline,VkPipeline> attenuation;
std::mutex reachGuard;
VkPipeline removeReach(VkPipeline key){
    std::lock_guard lock(reachGuard);
    auto entry=attenuation.extract(key);
    return entry.empty()?VK_NULL_HANDLE:entry.mapped();
}'''),
     ("pipeline=candidate;",'''pipeline=candidate;
            if(point==graphics && screen::test(2)){
                std::lock_guard lock(reachGuard);
                auto it=attenuation.find(candidate);
                if(it!=attenuation.end()){ pipeline=it->second;screen::count(6); }
            }'''),
     ("if (auto fast=paired.remove(pipeline))\n            realDestroyPipeline(d,fast,nullptr);",'''if (auto fast=paired.remove(pipeline)) {
            if(auto shorter=removeReach(fast))realDestroyPipeline(d,shorter,nullptr);
            realDestroyPipeline(d,fast,nullptr);
        }'''),
     ("return realCreateGraphicsPipelines(d,c,1,&alt,nullptr,fast);",'''auto result=realCreateGraphicsPipelines(d,c,1,&alt,nullptr,fast);
                    auto ms=p->pMultisampleState;
                    if(result==VK_SUCCESS && *fast && !allowed && ms &&
                       ms->rasterizationSamples==VK_SAMPLE_COUNT_1_BIT &&
                       !ms->alphaToCoverageEnable && p->stageCount==2 && !ms->alphaToOneEnable &&
                       nier::reach::filter(v,2)) {
                        mod.codeSize=v.size()*sizeof(uint32_t);mod.pCode=v.data();
                        VkPipeline shorter{};
                        if(realCreateGraphicsPipelines(d,c,1,&alt,nullptr,&shorter)==VK_SUCCESS && shorter){
                            std::lock_guard lock(reachGuard);
                            attenuation.emplace(*fast,shorter);
                            if(++attenuations==1)std::fprintf(stderr,"NVR single-sample attenuation prepared.\\n");
                        }
                    }
                    return result;'''))
edit("bridge/shading/src/layer.cpp",
     ("paired.reset([&](VkPipeline p){realDestroyPipeline(d,p,nullptr);});",'''paired.reset([&](VkPipeline p){realDestroyPipeline(d,p,nullptr);});
            for(auto& it:attenuation)realDestroyPipeline(d,it.second,nullptr);
            attenuation.clear();'''))
