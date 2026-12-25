#pragma once
#include "cascade_strip.hpp"
#include "bilateral.hpp"
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vulkan/vulkan.h>

namespace nvr {
inline bool fsrOptions(){
    const char* s=std::getenv("NIER_FSR_OPTS");
    return !s || !std::strcmp(s,"1");
}
inline bool sceneGrid(unsigned w,unsigned h,bool extended){
    return (w==2560 && h==1440) || (extended && dxvk::nvr_fsr::listed(w,h,true,{}));
}
// The 1x game pipeline can retain D24S8. Keep the entire depth/stencil
// pipeline and dynamic state unchanged. Neither replacement writes depth,
// changes coverage or discards. Only the sampled R32 image supplies Z.
inline bool screenDepth(const VkPipelineRenderingCreateInfo& r,bool extended){
    return (!r.depthAttachmentFormat && !r.stencilAttachmentFormat) ||
        (extended && r.depthAttachmentFormat==VK_FORMAT_D24_UNORM_S8_UINT &&
         r.stencilAttachmentFormat==r.depthAttachmentFormat);
}
inline bool screenAttachments(const VkRenderingInfo& r,bool extended){
    auto d=r.pDepthAttachment,s=r.pStencilAttachment;
    if(!d && !s)return true;
    return extended && d && s && d->imageView && d->imageView==s->imageView &&
        !d->pNext && !s->pNext && !d->resolveMode && !s->resolveMode &&
        !d->resolveImageView && !s->resolveImageView;
}
enum class CascadeMode { base, fast, safe9, c4 };
inline CascadeMode cascadeMode(){
    const char* s=std::getenv("NIER_CASCADE_FAST");
    if(s && !std::strcmp(s,"0"))return CascadeMode::base;
    if(s && !std::strcmp(s,"2"))return CascadeMode::safe9;
    if(!s || !std::strcmp(s,"3"))return CascadeMode::c4;
    return CascadeMode::fast;
}

// The original vertex program transforms position.xy by 2*p+1 and passes
// through a separate UV stream. The pinned bridge checks the immutable data
// (presentQuad / displayStrip) before redirecting the High 8x pass. Also
// require its Vulkan input contract, including the actual dynamic strides.
inline bool cascadeLayout(const VkGraphicsPipelineCreateInfo& p){
    const auto* v=p.pVertexInputState;
    const auto* d=p.pDynamicState;
    const auto* r=static_cast<const VkPipelineRenderingCreateInfo*>(p.pNext);
    if(!v || v->pNext || v->flags || v->vertexBindingDescriptionCount!=2 ||
       v->vertexAttributeDescriptionCount!=2 || !v->pVertexBindingDescriptions ||
       !v->pVertexAttributeDescriptions || !d || !d->pDynamicStates || !r ||
       r->pNext || !screenDepth(*r,fsrOptions()) ||
       !p.pMultisampleState || p.pMultisampleState->pNext ||
       p.pMultisampleState->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT)return false;
    for(unsigned i=0;i<2;++i){
        auto& b=v->pVertexBindingDescriptions[i];
        auto& a=v->pVertexAttributeDescriptions[i];
        if(b.binding!=i || b.inputRate!=VK_VERTEX_INPUT_RATE_VERTEX || b.stride ||
           a.location!=i || a.binding!=i || a.offset ||
           a.format!=(i?VK_FORMAT_R32G32_SFLOAT:VK_FORMAT_R32G32B32_SFLOAT))return false;
    }
    bool viewport=false,strides=false;
    for(unsigned i=0;i<d->dynamicStateCount;++i)switch(d->pDynamicStates[i]){
        case VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT:viewport=true;break;
        case VK_DYNAMIC_STATE_VIEWPORT:
            viewport=p.pViewportState && p.pViewportState->viewportCount==1;break;
        case VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE:strides=true;break;
        case VK_DYNAMIC_STATE_VERTEX_INPUT_EXT:
        case VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT:
        case VK_DYNAMIC_STATE_SAMPLE_LOCATIONS_EXT:return false;
        default:break;
    }
    return viewport && strides;
}

enum class CascadeMiss { none, draw, test, pipeline, target, viewport, streams, vertices, point, descriptors, atlas, depth, count };
inline constexpr const char* cascadeReasons[]={
    "none","draw","test","pipeline","target","viewport","streams","vertices","point","descriptors","atlas","depth"
};
static_assert(std::size(cascadeReasons)==unsigned(CascadeMiss::count));

// All non-atomic state is owned by Motion and accessed under its mutex.
// Image and view creation may precede the first matching pipeline by many
// frames. The much hotter descriptor and vertex hooks only need to run in
// an eligible rendering scope. DXVK writes and binds set 1 inside that scope.
class CascadeInputs {
    static constexpr auto atlas=VK_FORMAT_D32_SFLOAT;
    static constexpr auto depth=VK_FORMAT_R32_SFLOAT;
    static constexpr auto color=VK_FORMAT_R8G8B8A8_UNORM;
    const bool extended=fsrOptions();
    BilateralInputs& inputs;
    using Ref=ScreenInputs::Ref;
    struct Scope {
        Ref target{};
        VkExtent2D grid{};
        bool viewport=false;
        CascadeStrip::Streams vertices{};
    };
    std::unordered_map<VkCommandBuffer,Scope> scopes;
    bool supported(VkExtent2D e)const{return sceneGrid(e.width,e.height,extended);}
    static VkImageUsageFlags use(VkFormat f){
        return f==color ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_SAMPLED_BIT;
    }
    bool eligible(const VkImageCreateInfo& p)const{
        if(p.imageType!=VK_IMAGE_TYPE_2D || p.extent.depth!=1 ||
           p.samples!=VK_SAMPLE_COUNT_1_BIT || p.mipLevels!=1 || p.arrayLayers!=1 ||
           !(p.usage & use(p.format)) || p.tiling!=VK_IMAGE_TILING_OPTIMAL)return false;
        if(p.format==atlas)return !p.flags && p.extent.width==2048 && p.extent.height==2048;
        return (p.format==depth || p.format==color) &&
               !(p.flags & ~(p.format==color?VkImageCreateFlags(VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT):0u)) &&
               supported({p.extent.width,p.extent.height});
    }
public:
    explicit CascadeInputs(BilateralInputs& shared):inputs(shared){}
    CascadeStrip strip;
    std::atomic<unsigned> rendering{};
    void image(VkImage h,const VkImageCreateInfo& p){inputs.image(h,p,eligible(p));}
    void view(VkImageView h,const VkImageViewCreateInfo& p){inputs.view(h,p);}
    void freeView(VkImageView h){inputs.freeView(h);}
    void freeImage(VkImage h){inputs.freeImage(h);}
    void end(VkCommandBuffer cmd){
        if(scopes.erase(cmd))--rendering;
    }
    void begin(VkCommandBuffer cmd,const VkRenderingInfo& r){
        if(r.flags || r.pNext || r.viewMask || r.layerCount!=1 || r.colorAttachmentCount!=1 ||
           !r.pColorAttachments || r.renderArea.offset.x || r.renderArea.offset.y ||
           !supported(r.renderArea.extent) || !screenAttachments(r,extended))return;
        auto& a=*r.pColorAttachments;
        auto target=inputs.ref(a.imageView);
        if(a.pNext || a.resolveMode || a.resolveImageView || !inputs.cascadeView(target,color,r.renderArea.extent))return;
        scopes[cmd]={target,r.renderArea.extent};
        ++rendering;
    }
    void viewport(VkCommandBuffer cmd,uint32_t n,const VkViewport* v){
        auto it=scopes.find(cmd);
        if(it==scopes.end())return;
        auto grid=it->second.grid;
        it->second.viewport=n==1 && v && v->x==0 && v->y==float(grid.height) &&
            v->width==float(grid.width) && v->height==-float(grid.height) &&
            v->minDepth==0 && v->maxDepth==1;
    }
    void vertices(VkCommandBuffer cmd,CascadeStrip::Streams verified){
        auto it=scopes.find(cmd);
        if(it!=scopes.end())it->second.vertices=verified;
    }
    CascadeMiss check(VkCommandBuffer cmd,VkDescriptorSet set,bool point) const {
        auto it=scopes.find(cmd);
        if(it==scopes.end() || !inputs.cascadeView(it->second.target,color))return CascadeMiss::target;
        if(!it->second.viewport)return CascadeMiss::viewport;
        if(!it->second.vertices[0].buffer || !it->second.vertices[1].buffer)return CascadeMiss::streams;
        if(!strip.verified(it->second.vertices))return CascadeMiss::vertices;
        if(!point)return CascadeMiss::point;
        Ref d{},a{};
        if(!inputs.cascadeSources(set,d,a))return CascadeMiss::descriptors;
        if(!inputs.cascadeView(a,atlas))return CascadeMiss::atlas;
        if(!inputs.cascadeView(d,depth,it->second.grid))return CascadeMiss::depth;
        return CascadeMiss::none;
    }
};
}
