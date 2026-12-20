// Standalone lab-only observer, injected into the existing single-device bench.
// This is an upper-bound experiment. Vulkan command recording order need not be
// submission order. A warning cannot retroactively repair a skipped transfer.
// NEVER include in a player build. Default observation mode forwards every call.
namespace life {
std::mutex mutex;
std::unordered_map<VkImage,bool> depth;
std::unordered_map<VkImageView,VkImage> views;
VkImage source{}, destination{};
unsigned pairs,discards,reads,other,bypassed,unexpected,reassigned,retired,consecutive;
bool discarded=false,armed=false,pending=false;
FILE* logFile=nullptr;
void alert(const char* type) {
    if(unexpected++<4) fprintf(stderr,"NVR lifetime warning %s at frame %u\n",type,frame.load());
}
void image(VkImage im,const VkImageCreateInfo* p) {
    if(p->format!=VK_FORMAT_D24_UNORM_S8_UINT || p->samples!=VK_SAMPLE_COUNT_8_BIT ||
       p->mipLevels!=1 || p->arrayLayers!=1 || p->extent.width!=2560 || p->extent.height!=1440 ||
       p->extent.depth!=1 || p->usage!=35 || p->imageType!=VK_IMAGE_TYPE_2D) return;
    std::lock_guard lock(mutex);
    depth[im]=false;
}
void begin(const VkRenderingInfo* p) {
    if(!p->pDepthAttachment && !p->pStencilAttachment) return;
    std::lock_guard lock(mutex);
    for(auto* a:{p->pDepthAttachment,p->pStencilAttachment}) {
        if(!a) continue;
        for(auto view:{a->imageView,a->resolveImageView}) {
            if(!view || !destination) continue;
            auto i=views.find(view);
            if(i!=views.end() && i->second==destination) {
                if(pending) { ++reads;alert("attachment during copied lifetime"); }
                else { ++reassigned;consecutive=0;discarded=false;depth[destination]=false; }
                return;
            }
        }
    }
}
template<class T> void barrier(unsigned count,const T* b) {
    if(!count) return;
    std::lock_guard lock(mutex);
    for(unsigned i=0;i<count;++i) {
        auto& p=b[i];
        auto it=depth.find(p.image);
        if(it==depth.end()) continue;
        if(p.oldLayout==VK_IMAGE_LAYOUT_UNDEFINED && p.newLayout!=p.oldLayout) {
            auto& r=p.subresourceRange;
            it->second=r.aspectMask==6 && !r.baseMipLevel && !r.baseArrayLayer && r.levelCount && r.layerCount;
            if(p.image==destination && it->second) {
                discarded=true;
                ++discards;
                if(pending) { ++retired;pending=false; }
            }
        }
        if(p.image!=destination) continue;
        if(p.newLayout!=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
           p.newLayout!=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL &&
           p.newLayout!=VK_IMAGE_LAYOUT_GENERAL) { ++other; alert("layout"); }
    }
}
template<class T> bool omit(VkImage src,VkImage dst,uint32_t count,const T* regions) {
    std::lock_guard lock(mutex);
    if(destination && pending && src==destination) { ++reads;alert("copy source"); }
    auto i=depth.find(dst);
    if(i==depth.end()) return false;
    bool valid=depth.count(src) && count==1 && regions && src!=dst;
    if(valid) {
        auto& r=regions[0];
        auto full=[](const VkOffset3D& o,const VkImageSubresourceLayers& a) {
            return !o.x && !o.y && !o.z && !a.baseArrayLayer && !a.mipLevel && a.layerCount==1 && a.aspectMask==6;
        };
        valid=r.extent.width==2560 && r.extent.height==1440 && r.extent.depth==1 &&
            full(r.srcOffset,r.srcSubresource) && full(r.dstOffset,r.dstSubresource);
    }
    if(!valid) { if(dst==destination) alert("different copy");return false; }
    if(!destination) {
        destination=dst;source=src;discarded=i->second;
        discards+=unsigned(discarded);
        fprintf(stderr,"NVR lifetime first matching D24S8 transfer at %u\n",frame.load());
    }
    if(destination!=dst || source!=src) { ++other;alert("pair changed");return false; }
    ++pairs;
    if(!discarded || !i->second || pending) alert("no full discard");
    i->second=false;discarded=false;pending=true;++consecutive;
    if(armed && consecutive>300 && pairs==retired+1 && !unexpected) { ++bypassed;return true; }
    return false;
}
void present() {
    std::lock_guard lock(mutex);
    if(!logFile && frame.load()==0) {
        logFile=output("life");
        if(logFile) fprintf(logFile,"frame,ns,armed,matching,discards,reads,other,warnings,skipped,retired,reassigned,consecutive\n");
    }
    if(logFile) {
        fprintf(logFile,"%u,%lld,%d,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",frame.load(),now(),int(armed),
            pairs,discards,reads,other,unexpected,bypassed,retired,reassigned,consecutive);
        if(!(frame.load()%16)) fflush(logFile);
    }
    if(!(frame.load()%8) && logFile) {
        auto* path=getenv("NVR_COPY_CONTROL");
        if(path) {
            auto* f=fopen(path,"r");
            armed=f && fgetc(f)=='1';
            if(f) fclose(f);
        }
    }
}
}
void VKAPI_CALL DestroyImage(VkDevice d,VkImage im,const VkAllocationCallbacks* a) {
    {
        std::lock_guard lock(life::mutex);
        life::depth.erase(im);
        if(im && (im==life::destination || im==life::source)) {
            life::alert("destroyed");life::destination={};life::source={};
        }
    }
    realDestroyImage(d,im,a);
}
VkResult VKAPI_CALL CreateImageView(VkDevice d,const VkImageViewCreateInfo* p,const VkAllocationCallbacks* a,VkImageView* out) {
    auto result=realCreateImageView(d,p,a,out);
    if(!result) {
        std::lock_guard lock(life::mutex);
        if(life::depth.count(p->image)) life::views[*out]=p->image;
    }
    return result;
}
void VKAPI_CALL DestroyImageView(VkDevice d,VkImageView view,const VkAllocationCallbacks* a) {
    { std::lock_guard lock(life::mutex);life::views.erase(view); }
    realDestroyImageView(d,view,a);
}
void VKAPI_CALL CmdPipelineBarrier(VkCommandBuffer c,VkPipelineStageFlags src,VkPipelineStageFlags dst,VkDependencyFlags flags,
    uint32_t nm,const VkMemoryBarrier* m,uint32_t nb,const VkBufferMemoryBarrier* b,uint32_t ni,const VkImageMemoryBarrier* i) {
    life::barrier(ni,i);
    realCmdPipelineBarrier(c,src,dst,flags,nm,m,nb,b,ni,i);
}
void VKAPI_CALL CmdCopyImage(VkCommandBuffer c,VkImage s,VkImageLayout l,VkImage d,VkImageLayout k,
                             uint32_t n,const VkImageCopy* p) {
    if(!life::omit(s,d,n,p)) realCmdCopyImage(c,s,l,d,k,n,p);
}
#define TRANSFER(name) \
void VKAPI_CALL CmdCopyImage2##name(VkCommandBuffer c,const VkCopyImageInfo2* p) { \
    if(!life::omit(p->srcImage,p->dstImage,p->regionCount,p->pRegions)) realCmdCopyImage2##name(c,p); \
} \
void VKAPI_CALL CmdPipelineBarrier2##name(VkCommandBuffer c,const VkDependencyInfo* p) { \
    life::barrier(p->imageMemoryBarrierCount,p->pImageMemoryBarriers);realCmdPipelineBarrier2##name(c,p); \
}
TRANSFER()
TRANSFER(KHR)
#undef TRANSFER
