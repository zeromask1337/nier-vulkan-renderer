#include "nier_effects.h"
#include <cassert>
#include <vector>

struct Image {
    VkImageCreateInfo ci{};
    bool shared=false,transient=false;
    unsigned stamp=1;
    Image(VkSampleCountFlagBits samples){
        ci.imageType=VK_IMAGE_TYPE_2D;
        ci.format=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        ci.extent={2560,1440,1};
        ci.samples=samples;
        ci.mipLevels=ci.arrayLayers=1;
        ci.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }
    unsigned nierVersion() const{return stamp;}
    struct Info {
        VkImageType type;
        VkFormat format;
        VkExtent3D extent;
        uint32_t mipLevels,numLayers;
        VkImageTiling tiling;
        bool shared,transient;
        VkImageCreateFlags flags;
        VkSampleCountFlagBits sampleCount;
        VkImageUsageFlags usage;
    };
    Info info() const {
        return {ci.imageType,ci.format,ci.extent,ci.mipLevels,ci.arrayLayers,ci.tiling,shared,transient,
                ci.flags,ci.samples,ci.usage};
    }
};
struct Entry {Image *src,*dst; unsigned srcVersion,dstVersion; VkFormat format;};

int main(){
    Image scene(VK_SAMPLE_COUNT_8_BIT),scratch(VK_SAMPLE_COUNT_1_BIT),resolved(scratch);
    const Entry correct{&scene,&resolved,1,1,scene.ci.format};
    std::vector<Entry> history;
    auto seed=[&](Image* expected,Image* temp,Image* source){
        return dxvk::nier_effects::current(&scene,expected,temp,source,1,1,1,history);
    };
    auto valid=[&]{return seed(&scene,&scratch,&resolved);};
    assert(!valid());
    history.push_back(correct);
    assert(valid());
    assert(!seed(&resolved,&scratch,&resolved));
    assert(!seed(&scene,&resolved,&resolved));
    assert(!seed(&scene,nullptr,&resolved));
    assert(!seed(&scene,&scratch,nullptr));
    auto reject=[&](auto& field,auto value){
        auto old=field;field=value;assert(!valid());field=old;assert(valid());
    };
    reject(scene.stamp,2);reject(scratch.stamp,2);reject(resolved.stamp,2);
    reject(scene.ci.samples,VK_SAMPLE_COUNT_4_BIT);
    reject(scratch.ci.samples,VK_SAMPLE_COUNT_8_BIT);
    reject(scratch.ci.usage,VK_IMAGE_USAGE_SAMPLED_BIT);
    reject(resolved.ci.samples,VK_SAMPLE_COUNT_8_BIT);
    reject(scene.ci.usage,0);reject(resolved.ci.usage,VK_IMAGE_USAGE_SAMPLED_BIT);
    reject(history[0].format,VK_FORMAT_R32_SFLOAT);
    for(Image* image:{&scene,&scratch,&resolved}){
        reject(image->shared,true);reject(image->transient,true);
        reject(image->ci.flags,VK_IMAGE_CREATE_ALIAS_BIT);
        reject(image->ci.format,VK_FORMAT_R32_SFLOAT);
        reject(image->ci.extent.width,1920);reject(image->ci.extent.height,1080);
        reject(image->ci.arrayLayers,2);reject(image->ci.mipLevels,2);
    }
    history.push_back({&scene,&scratch,1,1,scene.ci.format});
    history.push_back({&scene,&resolved,0,1,scene.ci.format});
    assert(valid());
    Image decoy(scratch);
    history.push_back({&scene,&decoy,1,1,scene.ci.format});
    ++resolved.stamp;
    assert(!valid());
    --resolved.stamp;
    history.erase(history.begin());
    assert(!valid());
    using namespace dxvk::nier_effects;
    Workload workload;
    auto frame=[&](unsigned n) {
        while(n--)workload.observe();
        workload.finish();
        return workload.eligible();
    };
    assert(!workload.eligible());
    assert(!frame(11) && !frame(12) && !frame(11));
    assert(!frame(12) && frame(12) && frame(8) && !frame(7));
    assert(!frame(24) && frame(24));
    workload.reject();
    assert(!workload.eligible() && !frame(24));
    assert(!frame(24) && frame(24) && !frame(0) && !frame(1));
    VkImageResolve region{};
    region.srcSubresource=region.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    region.extent={2560,1440,1};
    auto full=[&]{return fullResolve(region,hdr,VK_RESOLVE_MODE_AVERAGE_BIT,VK_RESOLVE_MODE_NONE);};
    assert(full());
    region.extent.width=1280;assert(!full());region.extent.width=2560;
    region.srcOffset.y=1;assert(!full());region.srcOffset.y=0;
    region.dstSubresource.layerCount=2;assert(!full());region.dstSubresource.layerCount=1;
    assert(!fullResolve(region,hdr,VK_RESOLVE_MODE_SAMPLE_ZERO_BIT,VK_RESOLVE_MODE_NONE));
    assert(!copyBack(true,true,true) && !copyBack(true,false,false));
    assert(copyBack(true,true,false) && copyBack(false,true,true));
}
