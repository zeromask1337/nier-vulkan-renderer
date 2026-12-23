#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <unordered_map>
#include <vector>
#include <vulkan/vulkan.h>

namespace nvr {
// The two attributes are independent. Matching their strides alone cannot
// distinguish a crop. Mirror the pinned D3D11 displayStrip test at DXVK's
// upload boundary. Only inspect the exact 48/32-byte CPU staging slices,
// never map memory, read a device-local destination, or wait for the GPU.
// DXVK copies initial data to coherent staging before recording and retains
// that slice until completion. Its immutable IA allocations cannot be UAVs.
class CascadeStrip {
    static constexpr float position[]={-1,0,0, 0,0,0, -1,-1,0, 0,-1,0};
    static constexpr float uv[]={0,0, 1,0, 0,1, 1,1};
    struct Memory { VkDeviceMemory mem; VkDeviceSize offset; };
    struct Map { const char* data; VkDeviceSize offset,size; };
    struct Upload {
        VkBuffer buffer;
        VkDeviceSize offset,size;
        VkCommandBuffer pending;
        // Pending transfers depend on this source slice until submit succeeds.
        VkBuffer source;
        VkDeviceSize sourceOffset;
        bool propagated;
    };
    std::unordered_map<VkBuffer,Memory> memory;
    std::unordered_map<VkDeviceMemory,Map> mapped;
    std::unordered_map<VkImage,VkFormat> transferFormats;
    std::vector<Upload> uploads;
    std::atomic<bool> pending{};
    void refresh(){
        pending.store(std::any_of(uploads.begin(),uploads.end(),[](auto& u){return bool(u.pending);}),
                      std::memory_order_relaxed);
    }
    static bool overlaps(VkDeviceSize a,VkDeviceSize n,VkDeviceSize b,VkDeviceSize m){
        return n && m && (a<=b ? b-a<n : a-b<m);
    }
    // Saturation keeps a large/unknown write conservative without wrapping
    // its end back into an earlier suballocation.
    static VkDeviceSize add(VkDeviceSize a,VkDeviceSize b){
        return b>VK_WHOLE_SIZE-a ? VK_WHOLE_SIZE : a+b;
    }
    static VkDeviceSize mul(VkDeviceSize a,VkDeviceSize b){
        return a && b>VK_WHOLE_SIZE/a ? VK_WHOLE_SIZE : a*b;
    }
    bool host(const Memory& bound,VkDeviceSize offset,VkDeviceSize size) const {
        auto it=mapped.find(bound.mem);
        return it!=mapped.end() &&
            overlaps(it->second.offset,it->second.size,add(bound.offset,offset),size);
    }
    bool matches(const Upload& u) const {
        auto src=memory.find(u.source);
        if(src==memory.end())return false;
        auto it=mapped.find(src->second.mem);
        if(it==mapped.end())return false;
        auto& map=it->second;
        auto start=add(src->second.offset,u.sourceOffset);
        // DXVK supplies an explicit allocation size. Never dereference a
        // mapping for which we cannot establish both bounds.
        if(!map.data || map.size==VK_WHOLE_SIZE || start<map.offset)return false;
        auto delta=start-map.offset;
        const auto* expected=u.size==sizeof(position)?position:uv;
        return delta<=map.size && u.size<=map.size-delta && !std::memcmp(map.data+delta,expected,u.size);
    }
public:
    bool waiting() const {return pending.load(std::memory_order_relaxed);}
    struct Binding { VkBuffer buffer{}; VkDeviceSize offset{}; };
    using Streams=std::array<Binding,2>;
    enum class Wipe { copy,fill,update,img2buf,query,map,destroy,count };
    std::atomic<uint64_t> uploadsOk{},propagated{};
    std::array<std::atomic<uint64_t>,unsigned(Wipe::count)> wiped{};
    void discard(VkBuffer b,VkDeviceSize offset,VkDeviceSize size,Wipe reason=Wipe::copy){
        auto removed=std::erase_if(uploads,[&](auto& u){
            return (u.buffer==b && overlaps(u.offset,u.size,offset,size)) ||
                   (u.pending && u.source==b && overlaps(u.sourceOffset,u.size,offset,size));
        });
        if(removed){
            wiped[unsigned(reason)].fetch_add(removed,std::memory_order_relaxed);
            refresh();
        }
    }
    void destroy(VkBuffer b){
        discard(b,0,VK_WHOLE_SIZE,Wipe::destroy);
        memory.erase(b);
    }
    void bind(VkBuffer b,VkDeviceMemory m,VkDeviceSize offset){
        destroy(b);
        if(b && m)memory[b]={m,offset};
    }
    void map(VkDeviceMemory m,VkDeviceSize offset,VkDeviceSize size,const void* ptr){
        mapped[m]={static_cast<const char*>(ptr),offset,size};
        // Convert the mapped memory interval to each buffer's coordinates.
        for(auto& [b,bound]:memory)if(bound.mem==m){
            if(offset>=bound.offset)discard(b,offset-bound.offset,size,Wipe::map);
            else if(bound.offset-offset<size)discard(b,0,size-(bound.offset-offset),Wipe::map);
        }
    }
    void unmap(VkDeviceMemory m){mapped.erase(m);}
    void free(VkDeviceMemory m){
        unmap(m);
        std::erase_if(memory,[&](auto& pair){
            if(pair.second.mem!=m)return false;
            discard(pair.first,0,VK_WHOLE_SIZE,Wipe::destroy);
            return true;
        });
    }
    void query(VkBuffer dst,VkDeviceSize offset,uint32_t count,VkDeviceSize stride,VkQueryResultFlags flags){
        if(!count)return;
        // The pinned DXVK query-copy path writes scalar timestamps.
        VkDeviceSize elem=(flags&VK_QUERY_RESULT_64_BIT)?8:4;
        if(flags&(VK_QUERY_RESULT_WITH_AVAILABILITY_BIT|VK_QUERY_RESULT_WITH_STATUS_BIT_KHR))elem*=2;
        discard(dst,offset,add(mul(stride,count-1),elem),Wipe::query);
    }
    void image(VkImage src,const VkImageCreateInfo& info){
        if(info.usage&VK_IMAGE_USAGE_TRANSFER_SRC_BIT)transferFormats[src]=info.format;
    }
    void freeImage(VkImage src){transferFormats.erase(src);}
private:
    // Core formats are consecutive by component count and width. A copy
    // addresses only one aspect of a combined depth/stencil format.
    struct Block { VkDeviceSize side,bytes; };
    static Block block(VkFormat f,VkImageAspectFlags aspect){
        if(aspect==VK_IMAGE_ASPECT_STENCIL_BIT)return {1,1};
        if(f==VK_FORMAT_UNDEFINED)return {1,32};
        if(f==VK_FORMAT_R4G4_UNORM_PACK8)return {1,1};
        if(f<=VK_FORMAT_A1R5G5B5_UNORM_PACK16)return {1,2};
        if(f<=VK_FORMAT_R8_SRGB)return {1,1};
        if(f<=VK_FORMAT_R8G8_SRGB)return {1,2};
        if(f<=VK_FORMAT_B8G8R8_SRGB)return {1,3};
        if(f<=VK_FORMAT_A2B10G10R10_SINT_PACK32)return {1,4};
        if(f<=VK_FORMAT_R16G16B16A16_SFLOAT)return {1,2u*(1u+(f-VK_FORMAT_R16_UNORM)/7)};
        if(f<=VK_FORMAT_R32G32B32A32_SFLOAT)return {1,4u*(1u+(f-VK_FORMAT_R32_UINT)/3)};
        if(f<=VK_FORMAT_R64G64B64A64_SFLOAT)return {1,8u*(1u+(f-VK_FORMAT_R64_UINT)/3)};
        if(f==VK_FORMAT_D16_UNORM || f==VK_FORMAT_D16_UNORM_S8_UINT)return {1,2};
        if(f<=VK_FORMAT_D32_SFLOAT_S8_UINT)return {1,4};
        if(f<=VK_FORMAT_BC7_SRGB_BLOCK){
            bool small=f<=VK_FORMAT_BC1_RGBA_SRGB_BLOCK || f==VK_FORMAT_BC4_UNORM_BLOCK || f==VK_FORMAT_BC4_SNORM_BLOCK;
            return {4,small?8u:16u};
        }
        // Untracked or other formats: bound each texel by an entire block,
        // up to RGBA64. Never discard bytes before the region's offset.
        return {1,32};
    }
public:
    template<class Region> void imageCopy(VkImage src,VkBuffer dst,uint32_t count,const Region* regions){
        if(uploads.empty())return;
        auto it=transferFormats.find(src);
        auto format=it==transferFormats.end()?VK_FORMAT_UNDEFINED:it->second;
        for(uint32_t i=0;i<count;++i){
            auto& r=regions[i];
            auto e=r.imageExtent;
            auto layout=block(format,r.imageSubresource.aspectMask);
            auto blocks=[&](VkDeviceSize n){return (n+layout.side-1)/layout.side;};
            auto row=blocks(r.bufferRowLength?r.bufferRowLength:e.width);
            auto height=blocks(r.bufferImageHeight?r.bufferImageHeight:e.height);
            auto slices=mul(e.depth,r.imageSubresource.layerCount);
            if(!e.width || !e.height || !slices)continue;
            // Pitches include padding between rows and slices, but not after
            // the final texel block. Bound the entire strided region.
            auto lastRow=add(mul(slices-1,height),blocks(e.height)-1);
            auto span=mul(add(mul(lastRow,row),blocks(e.width)),layout.bytes);
            discard(dst,r.bufferOffset,span,Wipe::img2buf);
        }
    }
private:
    template<class Region> void copyRegion(VkCommandBuffer cmd,VkBuffer src,VkBuffer dst,
                                           const Region& r,bool known){
        discard(dst,r.dstOffset,r.size);
        if(!known || !cmd || !r.size || r.size>VK_WHOLE_SIZE-r.srcOffset ||
           r.size>VK_WHOLE_SIZE-r.dstOffset)return;
        auto from=memory.find(src),to=memory.find(dst);
        if(from==memory.end() || to==memory.end() || host(to->second,r.dstOffset,r.size))return;
        if(host(from->second,r.srcOffset,r.size)){
            if(r.size!=sizeof(position) && r.size!=sizeof(uv))return;
            uploads.push_back({dst,r.dstOffset,r.size,cmd,src,r.srcOffset,false});
            pending.store(true,std::memory_order_relaxed);
            return;
        }
        // DXVK can move one resource or a larger range between global
        // buffers. Append by value, since push_back can relocate the vector.
        const auto before=uploads.size();
        for(size_t i=0;i<before;++i){
            const auto u=uploads[i];
            if(u.pending || u.buffer!=src || u.offset<r.srcOffset || u.size>r.size)continue;
            auto delta=u.offset-r.srcOffset;
            if(delta>r.size-u.size)continue;
            uploads.push_back({dst,r.dstOffset+delta,u.size,cmd,src,u.offset,true});
        }
        if(uploads.size()!=before)pending.store(true,std::memory_order_relaxed);
    }
public:
    void copy(VkCommandBuffer cmd,VkBuffer src,VkBuffer dst,uint32_t count,const VkBufferCopy* regions){
        for(uint32_t i=0;i<count;++i)copyRegion(cmd,src,dst,regions[i],true);
    }
    void copy(VkCommandBuffer cmd,const VkCopyBufferInfo2& c){
        for(uint32_t i=0;i<c.regionCount;++i)
            copyRegion(cmd,c.srcBuffer,c.dstBuffer,c.pRegions[i],!c.pNext && !c.pRegions[i].pNext);
    }
    // Do not admit a recorded but abandoned transfer. The bridge submits
    // one-time SDMA commands before graphics, with its normal dependencies.
    void reset(VkCommandBuffer cmd){
        std::erase_if(uploads,[&](auto& u){return u.pending==cmd;});
        refresh();
    }
    // Check staging bytes just before submission. Relocations depend only
    // on published slices and discard() cancels either endpoint on a write.
    // Publish only after success, with no Motion lock held over the driver.
    void submit(uint32_t count,const VkSubmitInfo2* data,bool completed){
        for(auto& u:uploads)if(u.pending){
            bool included=false;
            for(uint32_t i=0;i<count && !included;++i)
                for(uint32_t j=0;j<data[i].commandBufferInfoCount;++j)
                    if(data[i].pCommandBufferInfos[j].commandBuffer==u.pending){included=true;break;}
            if(!included)continue;
            if(completed){
                u.pending={};
                u.source={};
                (u.propagated?propagated:uploadsOk).fetch_add(1,std::memory_order_relaxed);
            }else if(!u.propagated && !matches(u))u.buffer={};
        }
        std::erase_if(uploads,[](auto& u){return !u.buffer;});
        refresh();
    }
    static Streams streams(uint32_t first,uint32_t count,const VkBuffer* b,
                           const VkDeviceSize* offset,const VkDeviceSize* size,const VkDeviceSize* stride){
        if(first || count!=2 || !b || !offset || !size || !stride ||
           size[0]!=sizeof(position) || size[1]!=sizeof(uv) || stride[0]!=12 || stride[1]!=8)return {};
        return {{{b[0],offset[0]},{b[1],offset[1]}}};
    }
    bool verified(const Streams& s) const {
        for(unsigned i=0;i<2;++i){
            if(!s[i].buffer || std::none_of(uploads.begin(),uploads.end(),[&](auto& u){
                return !u.pending && u.buffer==s[i].buffer && u.offset==s[i].offset &&
                       u.size==(i?sizeof(uv):sizeof(position));
            }))return false;
        }
        return true;
    }
};
}
