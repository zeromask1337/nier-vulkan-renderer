// Private RenderDoc replay fixture. Cache alternate fragment pipelines once
// on a single replay device. Every group must bind every requested program
// during that replay. Never load this fixture into the game.
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include "material.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <map>
#include <vector>
#include <fstream>
#include <sstream>
#include <mutex>
#include <string>
#include <utility>
namespace {
PFN_vkGetInstanceProcAddr next_i;
PFN_vkGetDeviceProcAddr next_d;
VkInstance inst;
#define HOOKS(X) X(CreateShaderModule) X(DestroyShaderModule) X(CreateGraphicsPipelines) X(DestroyPipeline) X(CmdBindPipeline) X(DestroyDevice)
#define DECLARE(name) PFN_vk##name real##name;
HOOKS(DECLARE)
#undef DECLARE

struct Program {
    uint32_t group;
    uint64_t bit;
    std::vector<uint32_t> code;
};
struct Alternate { VkPipeline pipeline; uint64_t bit; };
std::mutex guard;
std::map<std::string,std::vector<Program>> programs;
std::map<VkShaderModule,std::string> modules;
std::map<VkPipeline,std::map<unsigned,Alternate>> variants;
std::map<unsigned,uint64_t> required;
uint32_t group=0,errors=0;
uint64_t used=0;
bool loaded=false;
void error(const char* detail) {
    ++errors;
    std::fprintf(stderr,"Replay test error %s\n",detail);
}
// The manifest uses one row per substitution with a group, a complete
// digest of the target fragment module and a path to the replacement.
void load() {
    if(loaded)return;
    loaded=true;
    const auto path=std::getenv("NVR_REPLAY_RULES");
    if(!path){error("manifest missing");return;}
    std::ifstream input(path);
    std::string line;
    while(std::getline(input,line)){
        if(line.empty() || line[0]=='#')continue;
        std::istringstream row(line);
        std::string key,file;
        uint32_t n=0;
        row>>n>>key;
        std::getline(row>>std::ws,file);
        if(!n || key.size()!=64 || file.empty()){error("invalid manifest");return;}
        std::ifstream spv(file,std::ios::binary|std::ios::ate);
        auto size=spv.tellg();
        if(size<20 || size%4 || size>=1024*1024){error("replacement file size");return;}
        auto& mask=required[n];
        uint64_t bit=mask+1;
        if(!bit){error("too many programs for one group");return;}
        mask|=bit;
        Program p{n,bit,{}};
        p.code.resize(size_t(size)/4);
        spv.seekg(0);
        if(!spv.read(reinterpret_cast<char*>(p.code.data()),size) || p.code[0]!=0x07230203){
            error("invalid SPIR-V file");return;
        }
        programs[key].push_back(std::move(p));
    }
    if(!programs.size())error("empty manifest");
}
std::string hash(const VkShaderModuleCreateInfo& info) {
    return nvr::digest(info.pCode,info.codeSize).data();
}
VkResult VKAPI_CALL CreateShaderModule(VkDevice d,const VkShaderModuleCreateInfo* info,const VkAllocationCallbacks* a,VkShaderModule* out) {
    auto result=realCreateShaderModule(d,info,a,out);
    if(!result) {
        auto key=hash(*info);
        std::lock_guard lock(guard);
        load();
        if(programs.count(key))modules[*out]=key;
    }
    return result;
}
void VKAPI_CALL DestroyShaderModule(VkDevice d,VkShaderModule m,const VkAllocationCallbacks* a) {
    {std::lock_guard lock(guard);modules.erase(m);}
    realDestroyShaderModule(d,m,a);
}
std::string shaderKey(const VkPipelineShaderStageCreateInfo& stage) {
    if(stage.module) {
        auto i=modules.find(stage.module);
        return i==modules.end()?std::string():i->second;
    }
    auto node=static_cast<const VkBaseInStructure*>(stage.pNext);
    if(!node || node->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || node->pNext)return {};
    return hash(*reinterpret_cast<const VkShaderModuleCreateInfo*>(node));
}
VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice d,VkPipelineCache cache,uint32_t count,
       const VkGraphicsPipelineCreateInfo* info,const VkAllocationCallbacks* a,VkPipeline* out) {
    auto r=realCreateGraphicsPipelines(d,cache,count,info,a,out);
    if(r!=VK_SUCCESS)return r;
    std::lock_guard lock(guard);
    load();
    for(unsigned i=0;i<count;i++){
        auto p=info[i];
        if(!p.pStages || !out[i])continue;
        for(unsigned j=0;j<p.stageCount;j++){
            auto s=p.pStages[j];
            if(s.stage!=VK_SHADER_STAGE_FRAGMENT_BIT)continue;
            auto key=shaderKey(s);
            auto it=programs.find(key);
            if(it==programs.end())continue;
            if((s.module && s.pNext) || s.flags || !s.pName || std::strcmp(s.pName,"main") ||
               (s.pSpecializationInfo && s.pSpecializationInfo->mapEntryCount) ||
               (p.flags & (VK_PIPELINE_CREATE_DERIVATIVE_BIT | VK_PIPELINE_CREATE_LIBRARY_BIT_KHR))){
                error("unsupported pipeline flags");continue;
            }
            std::vector<VkPipelineShaderStageCreateInfo> stages(p.pStages,p.pStages+p.stageCount);
            p.pStages=stages.data();
            s.pSpecializationInfo=nullptr;s.pNext=nullptr;
            p.flags&=~VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
            for(auto& q:it->second){
                VkShaderModuleCreateInfo ci{};
                ci.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
                ci.codeSize=q.code.size()*sizeof(uint32_t);ci.pCode=q.code.data();
                s.module=VK_NULL_HANDLE;
                if(realCreateShaderModule(d,&ci,nullptr,&s.module)!=VK_SUCCESS){
                    error("shader creation");continue;
                }
                stages[j]=s;
                VkPipeline alt{};
                auto result=realCreateGraphicsPipelines(d,VK_NULL_HANDLE,1,&p,nullptr,&alt);
                realDestroyShaderModule(d,s.module,nullptr);
                if(result!=VK_SUCCESS){error("pipeline creation");continue;}
                if(!variants[out[i]].emplace(q.group,Alternate{alt,q.bit}).second) {
                    realDestroyPipeline(d,alt,nullptr);
                    error("duplicate group");continue;
                }
            }
        }
    }
    return r;
}
void VKAPI_CALL DestroyPipeline(VkDevice d,VkPipeline p,const VkAllocationCallbacks* a) {
    {
        std::lock_guard lock(guard);
        auto it=variants.find(p);
        if(it!=variants.end()){
            for(auto& q:it->second)realDestroyPipeline(d,q.second.pipeline,nullptr);
            variants.erase(it);
        }
    }
    realDestroyPipeline(d,p,a);
}
void VKAPI_CALL DestroyDevice(VkDevice d,const VkAllocationCallbacks* a) {
    {
        std::lock_guard lock(guard);
        for(auto& entry:variants)for(auto& q:entry.second)realDestroyPipeline(d,q.second.pipeline,nullptr);
        variants.clear();
        modules.clear();
    }
    realDestroyDevice(d,a);
}
void VKAPI_CALL CmdBindPipeline(VkCommandBuffer cmd,VkPipelineBindPoint bp,VkPipeline p) {
    if(bp==VK_PIPELINE_BIND_POINT_GRAPHICS) {
        std::lock_guard lock(guard);
        auto it=variants.find(p);
        if(it!=variants.end()){
            const auto v=it->second.find(group);
            if(v!=it->second.end()){
                p=v->second.pipeline;
                used|=v->second.bit;
            }
        }
    }
    realCmdBindPipeline(cmd,bp,p);
}
extern "C" int nvrReplayGroup(uint32_t next) {
    std::lock_guard lock(guard);
    if(group && (required.find(group)==required.end() || used!=required[group])) {
        std::fprintf(stderr,"Incomplete group %u used %llx required %llx\n",group,
                     (unsigned long long)used,(unsigned long long)required[group]);
        error("missing replacement");
    }
    group=next;used=0;
    if(next && !required.count(next))error("unknown group");
    if(next==1)std::fprintf(stderr,"Loaded %zu programs for %zu groups and %zu pipelines\n",
                           programs.size(),required.size(),variants.size());
    return errors?-1:int(required.size());
}
#include "replay_layer.hpp"
