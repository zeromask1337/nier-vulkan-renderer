// Check positive and negative descriptor sequences without a Vulkan driver.
#include "../src/bilateral.hpp"
#include <cassert>
#include <cstdint>
int main(){
    using namespace nvr;
    BilateralInputs inputs;
    auto c=reinterpret_cast<VkImage>(uintptr_t(17)), z=reinterpret_cast<VkImage>(uintptr_t(18));
    auto cv=reinterpret_cast<VkImageView>(uintptr_t(19)), zv=reinterpret_cast<VkImageView>(uintptr_t(20));
    auto set=reinterpret_cast<VkDescriptorSet>(uintptr_t(21)), other=reinterpret_cast<VkDescriptorSet>(uintptr_t(22));
    VkImageCreateInfo ci{};
    ci.imageType=VK_IMAGE_TYPE_2D; ci.extent={2560,1440,1};
    ci.mipLevels=ci.arrayLayers=1;ci.samples=VK_SAMPLE_COUNT_1_BIT;
    ci.usage=VK_IMAGE_USAGE_SAMPLED_BIT;ci.format=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    VkImageViewCreateInfo v{};
    v.image=c;v.viewType=VK_IMAGE_VIEW_TYPE_2D;v.format=ci.format;
    v.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    VkImageCreateInfo depth=ci;
    depth.format=VK_FORMAT_R32_SFLOAT;
    VkImageViewCreateInfo dv=v;
    dv.format=depth.format;dv.image=z;
    VkDescriptorImageInfo image[2]{};
    image[0].imageView=cv;image[1].imageView=zv;
    VkWriteDescriptorSet w[3]{};
    for(unsigned i=0;i<2;i++){
        w[i].dstSet=set;w[i].dstBinding=i;w[i].descriptorCount=1;
        w[i].descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;w[i].pImageInfo=&image[i];
    }
    auto pair=[&](){inputs.write(2,w,0);return inputs.take(set);};
    assert(!pair());
    inputs.image(z,depth);inputs.view(zv,dv);
    assert(!pair());
    auto invalid=[&](auto bad){inputs.image(c,bad); inputs.view(cv,v); assert(!pair());};
    auto bad=ci;bad.extent.width=1920;invalid(bad);
    bad=ci;bad.mipLevels=2;invalid(bad);
    bad=ci;bad.samples=VK_SAMPLE_COUNT_2_BIT;invalid(bad);
    bad=ci;bad.usage=VK_IMAGE_USAGE_STORAGE_BIT;invalid(bad);
    bad=ci;bad.arrayLayers=2;invalid(bad);
    inputs.image(c,ci);
    auto wrong=v;wrong.subresourceRange.baseMipLevel=1;inputs.view(cv,wrong);assert(!pair());
    wrong=v;wrong.viewType=VK_IMAGE_VIEW_TYPE_2D_ARRAY;inputs.view(cv,wrong);assert(!pair());
    inputs.view(cv,v);
    assert(pair() && !inputs.take(set));
    inputs.write(1,w,0);assert(!inputs.take(set,true));
    inputs.contour=true;
    inputs.write(1,w,0);assert(inputs.take(set,true) && !inputs.take(set,true));
    inputs.write(1,w,0);assert(!inputs.take(set));
    inputs.write(1,w,1);assert(!inputs.take(set,true));
    w[2]=w[0];inputs.write(3,w,0);assert(!inputs.take(set,true));w[2]={};
    image[0].imageView=zv;inputs.write(1,w,0);assert(!inputs.take(set,true));
    image[0].imageView=cv;
    inputs.write(1,w,0);inputs.freeView(cv);assert(!inputs.take(set,true));
    inputs.view(cv,v);
    inputs.contour=false;
    inputs.write(2,w,0);assert(!inputs.take(other) && !inputs.take(set));
    inputs.write(2,w,1);assert(!inputs.take(set));
    inputs.write(2,w,0);inputs.write(0,nullptr,0);assert(!inputs.take(set));
    w[2]=w[1];inputs.write(3,w,0);assert(!inputs.take(set));
    w[2].dstBinding=2;inputs.write(3,w,0);assert(inputs.take(set));
    w[1].dstSet=other;assert(!pair());
    w[1].dstSet=set;w[1].dstBinding=0;assert(!pair());
    w[1].dstBinding=1;w[1].descriptorCount=2;assert(!pair());
    w[1].descriptorCount=1;image[0].imageView=zv;assert(!pair());
    image[0].imageView=cv;assert(pair());
    inputs.write(2,w,0);inputs.freeView(cv);assert(!inputs.take(set) && !pair());
    inputs.freeImage(c);inputs.view(cv,v);assert(!pair());
    inputs.image(c,ci);inputs.view(cv,v);assert(pair());
    // Streaming another image between update and bind must leave this pair
    // intact. Destroying a selected source must poison the pending write.
    auto otherView=reinterpret_cast<VkImageView>(uintptr_t(23));
    auto otherImage=reinterpret_cast<VkImage>(uintptr_t(24));
    auto extra=v;extra.image=otherImage;
    inputs.image(otherImage,ci);inputs.view(otherView,extra);
    inputs.write(2,w,0);
    inputs.freeView(otherView);inputs.freeImage(otherImage);
    assert(inputs.take(set));
    inputs.write(2,w,0);inputs.freeView(zv);inputs.view(zv,dv);
    assert(!inputs.take(set) && pair());
    inputs.write(2,w,0);inputs.freeImage(c);inputs.image(c,ci);
    assert(!inputs.take(set) && !pair());
    inputs.view(cv,v);assert(pair());
    // HUD and scene grids coexist in temporal mode. A mixed pair can
    // otherwise satisfy the format tests but address the wrong depth.
    constexpr unsigned grids[][2]={{1712,960},{1504,848},{1280,720},{848,480}};
    // A user can return to native, change presets or cancel a preview.
    // Two individually supported grids are never sufficient for a pair.
    for(auto& a:dxvk::nvr_fsr::presets)for(auto& b:dxvk::nvr_fsr::presets) {
        inputs=BilateralInputs{};
        inputs.menu=true;
        auto rgb=ci,zimage=depth;
        rgb.extent={a.size.w,a.size.h,1};
        zimage.extent={b.size.w,b.size.h,1};
        inputs.image(c,rgb);inputs.view(cv,v);
        inputs.image(z,zimage);inputs.view(zv,dv);
        inputs.write(2,w,0);
        VkExtent2D chosen{2560,1440};
        assert(inputs.take(set,false,&chosen)==(&a==&b));
        if(&a==&b)assert(chosen.width==a.size.w && chosen.height==a.size.h);
        else assert(!chosen.width && !chosen.height);
        assert(!inputs.take(set,false,&chosen) && !chosen.width && !chosen.height);
        inputs.freeImage(c);
        inputs.freeImage(z);
        inputs.image(c,ci);inputs.view(cv,v);
        inputs.image(z,depth);inputs.view(zv,dv);
        assert(pair());
    }
    for (auto& grid:grids) {
        for(unsigned size=0;size<4;++size) {
            inputs=BilateralInputs{};
            inputs.renderWidth=grid[0];inputs.renderHeight=grid[1];
            inputs.contour=true;
            auto a=ci,b=depth;
            if(size&1)a.extent={grid[0],grid[1],1};
            if(size&2)b.extent={grid[0],grid[1],1};
            inputs.image(c,a);inputs.view(cv,v);
            inputs.image(z,b);inputs.view(zv,dv);
            assert(pair()==(size==3));
            inputs.write(1,w,0);
            assert(inputs.take(set,true)==!(size&1));
            inputs.freeView(cv);
            assert(!pair());
        }
    }
}
