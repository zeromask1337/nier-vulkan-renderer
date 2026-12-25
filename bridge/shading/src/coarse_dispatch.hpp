// Device-local under the layer's existing single-device contract. Command
// recording is externally synchronized per buffer. Retain stable slots until
// device teardown and clear the flag on reuse. A missed slot costs only D0.
#include "tiles_a_words.inc"
#include "tiles_ctwo_words.inc"
#include "tiles_cfull_words.inc"

unsigned coarseMode{};
bool trimDispatch{};
std::atomic<uint64_t> coarseDispatches{};
std::atomic<unsigned> coarseReaders{},coarseFallbacks{};
nvr::Published<VkCommandBuffer,bool> bound;
std::mutex registerBuffer;

void configureCoarse(){
    const char* m=getenv("NIER_C2_COARSE");
    const char* d=getenv("NIER_C2_DISPATCH");
    const char* t=getenv("NIER_TILES");
    // Only an absent override selects A by default. Reject malformed modes.
    if(!m)m="1";
    coarseMode=active && shortLoop && t && !strcmp(t,"1") && *m>='1' && *m<='3' && !m[1]?unsigned(*m-'0'):0;
    trimDispatch=coarseMode && (!d || !strcmp(d,"1"));
}
void coarseReport(){
    extensionReport();
    std::fprintf(stderr,"NVR c2CoarseMode=%u c2CoarseDispatch=%u c2CoarseReaders=%u c2CoarseDispatches=%llu c2CoarseFallbacks=%u\n",
        coarseMode,unsigned(trimDispatch),coarseReaders.load(),
        (unsigned long long)coarseDispatches.load(),coarseFallbacks.load());
}
void bindCoarse(VkCommandBuffer cmd,bool selected) noexcept {
    if(auto slot=bound.find(cmd))*slot=selected;
    else if(selected){
        try {
            std::lock_guard lock(registerBuffer);
            bound[cmd]=true;
        }catch(...){++coarseFallbacks;}
    }
}
VkResult VKAPI_CALL BeginCommandBuffer(VkCommandBuffer cmd,const VkCommandBufferBeginInfo* info){
    bindCoarse(cmd,false);
    return realBeginCommandBuffer(cmd,info);
}
VkResult VKAPI_CALL ResetCommandBuffer(VkCommandBuffer cmd,VkCommandBufferResetFlags flags){
    bindCoarse(cmd,false);
    return realResetCommandBuffer(cmd,flags);
}
void VKAPI_CALL FreeCommandBuffers(VkDevice d,VkCommandPool pool,uint32_t count,const VkCommandBuffer* cmds){
    for(uint32_t i=0;i<count;++i)bindCoarse(cmds[i],false);
    realFreeCommandBuffers(d,pool,count,cmds);
}
void VKAPI_CALL CmdDispatch(VkCommandBuffer cmd,uint32_t x,uint32_t y,uint32_t z){
    auto slot=bound.find(cmd);
    if(slot && *slot && z==1 && x && y){
        x=x/2+(x&1);
        y=y/2+(y&1);
        auto n=coarseDispatches.fetch_add(1,std::memory_order_relaxed)+1;
        if(n==1 || n%600==0)coarseReport();
    }
    realCmdDispatch(cmd,x,y,z);
}
