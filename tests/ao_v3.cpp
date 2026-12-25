#include "renderer.hpp"
#include "motion.hpp"
#include "../src/layer.cpp"
#include <cassert>
#include <filesystem>
#include <fstream>
using namespace nvr;
template<class T> T h(uintptr_t n){return reinterpret_cast<T>(n);}
static VkPipeline bound;
static VkDescriptorSet current[3];
static unsigned draws,updates;
static bool fail;
static void* table=h<void*>(123);
static auto cmd=reinterpret_cast<VkCommandBuffer>(&table);
static auto dev=reinterpret_cast<VkDevice>(&table);
static auto orig=h<VkPipeline>(3);
static auto layout=h<VkPipelineLayout>(4);
static auto heap=h<VkDescriptorSet>(5);
static auto images=h<VkDescriptorSet>(6);
static auto cb=h<VkDescriptorSet>(7);
static auto depth=h<VkImageView>(9);
static auto blurSrc=h<VkImageView>(11);
static auto dest=h<VkImageView>(12);
static auto full=h<VkImageView>(13);
static auto a=h<VkPipeline>(15);
static auto b=h<VkPipeline>(16);
static auto aGrid=h<VkPipeline>(25);
static auto bGrid=h<VkPipeline>(26);
static VkPipeline expectedA,expectedB;
static auto ordinary=h<VkPipeline>(17);
static auto memory=h<VkDeviceMemory>(18);
static auto buf=h<VkBuffer>(19);
static auto sampler=h<VkSampler>(21);
static auto linear=h<VkPipelineLayout>(23);
static VkDescriptorSet priv[2];
static bool wroteSampler;
static void exercise(unsigned mode,unsigned width=2560,unsigned height=1440){
    auto& device=devices[table]=std::make_unique<Device>();
    auto& v=*(device->ao=std::make_unique<AoV3>());
    v.bits=mode;
    auto& c=v.commands[cmd];
    c.pool=h<VkDescriptorPool>(1);
    v.DestroyDescriptorPool=[](VkDevice,VkDescriptorPool,const VkAllocationCallbacks*){};
    v.DestroyDescriptorSetLayout=[](VkDevice,VkDescriptorSetLayout,const VkAllocationCallbacks*){};
    v.DestroyPipelineLayout=[](VkDevice,VkPipelineLayout,const VkAllocationCallbacks*){};
    v.DestroySampler=[](VkDevice,VkSampler,const VkAllocationCallbacks*){};
    v.api.destroy=[](VkDevice,VkPipeline,const VkAllocationCallbacks*){};
    v.api.bind=[](VkCommandBuffer,VkPipelineBindPoint,VkPipeline p){bound=p;};
    v.AllocateDescriptorSets=[](VkDevice,const VkDescriptorSetAllocateInfo* i,VkDescriptorSet* out){
        if(fail)return VK_ERROR_OUT_OF_POOL_MEMORY;
        *out=h<VkDescriptorSet>(100+uintptr_t(*i->pSetLayouts));return VK_SUCCESS;
    };
    v.UpdateDescriptorSets=[](VkDevice,unsigned n,const VkWriteDescriptorSet* w,unsigned,const VkCopyDescriptorSet*){
        assert(n>0 && n<=3);++updates;
        for(unsigned j=0;j<n;++j,++w){
        assert(uintptr_t(w->dstSet)>100);
        if(w->descriptorType==VK_DESCRIPTOR_TYPE_SAMPLER){
            assert(w->dstBinding==1 && w->pImageInfo->sampler==sampler);wroteSampler=true;
        }
        }
    };
    v.CmdBindDescriptorSets=[](VkCommandBuffer,VkPipelineBindPoint,VkPipelineLayout l,unsigned first,unsigned n,
        const VkDescriptorSet* sets,unsigned m,const unsigned*){
        assert(!m && first+n<=3);
        if(l==linear && n==3){priv[0]=sets[0];priv[1]=sets[1];}
        std::copy_n(sets,n,current+first);
    };
    v.CmdDraw=[](VkCommandBuffer,unsigned n,unsigned i,unsigned first,unsigned base){
        assert(n==4 && i==1 && !first && !base);
        assert((bound==expectedA || bound==expectedB) && current[0]==priv[0] && current[1]==priv[1] && current[2]==cb);
        ++draws;
    };
    auto add=[&](VkImageView view,VkFormat format,unsigned w,unsigned height){
        auto im=h<VkImage>(uintptr_t(view)+100);
        v.images[im]=v.views[view]={im,format,w,height,VK_IMAGE_USAGE_SAMPLED_BIT|
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
    };
    add(depth,v.r32,width,height);add(blurSrc,v.r8,width/2,height/2);
    add(dest,v.r8,width/2,height/2);add(full,v.r8,width,height);
    v.layouts[layout]={linear};
    v.sampler=sampler;v.samplers=h<VkDescriptorSetLayout>(2);v.textures=h<VkDescriptorSetLayout>(3);
    std::array<unsigned,12> data={0,0,0x45200000,0x44b40000,0,0x3f800000,0x44f9ff5d,v.cutoff,
        0x3f800000,0x3f800000,0x3f800000,0x3f800000};
    v.maps[memory]={reinterpret_cast<const char*>(data.data()),0,sizeof(data)};
    v.buffers[buf]={memory,0};
    v.sizes[buf]=sizeof(data);
    v.allocationSizes[memory]=sizeof(data);v.maps[memory].size=VK_WHOLE_SIZE;
    VkDescriptorBufferInfo uniform{buf,16,VK_WHOLE_SIZE};
    VkDescriptorUpdateTemplateEntry entry{0,0,1,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,3,0};
    VkDescriptorUpdateTemplateCreateInfo t{};
    t.templateType=VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET;
    t.descriptorUpdateEntryCount=1;t.pDescriptorUpdateEntries=&entry;
    auto key=h<VkDescriptorUpdateTemplate>(12);
    v.save(key,t);
    unsigned char raw[3+sizeof(uniform)]{};
    memcpy(raw+3,&uniform,sizeof(uniform));
    assert(v.decode(cb,key,raw,[&](auto& w){v.write(1,&w,0,nullptr);}));
    v.forget(key);
    assert(!v.templates.has(key));
    current[0]=heap;current[1]=images;current[2]=cb;
    c.graphics.bind(layout,0,3,current,0);
    auto render=[&](VkImageView view){
        auto target=v.get(view);
        VkRenderingAttachmentInfo color{};color.imageView=view;color.imageLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo info{};info.layerCount=1;info.colorAttachmentCount=1;info.pColorAttachments=&color;
        info.renderArea.extent={target.w,target.h};
        VkRenderingAttachmentInfo ds{};
        ds.imageView=h<VkImageView>(199);
        if(view==full && v.extended)info.pDepthAttachment=info.pStencilAttachment=&ds;
        v.start(cmd,info);
        VkViewport vp{0,float(target.h),float(target.w),-float(target.h),0,1};
        v.viewport(cmd,1,&vp);v.scissor(cmd,1,&info.renderArea);
    };
    Batch batch{orig,ordinary};
    render(dest);
    assert(!v.draw(cmd,batch));
    v.sets[images][0]={v.sampled,{{},blurSrc,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    const bool nativeGrid=width==2560 && height==1440;
    expectedA=nativeGrid?a:aGrid;
    expectedB=nativeGrid?b:bGrid;
    if(mode&1){
        v.programs[orig]={14,layout,a,b,v.extended?aGrid:nullptr,v.extended?bGrid:nullptr};
        if(v.extended){
            auto& src=v.views.at(blurSrc);
            ++src.w;assert(!v.draw(cmd,batch) && v.inputRejectMask==1);--src.w;
            --v.allocationSizes[memory];assert(!v.draw(cmd,batch) && v.inputRejectMask==3);++v.allocationSizes[memory];
            data[7]++;assert(!v.draw(cmd,batch) && v.inputRejectMask==7 && v.rejectMask==32);data[7]--;
        }
        fail=true;assert(!v.draw(cmd,batch));fail=false;
        data[8]=0;assert(!v.draw(cmd,batch));data[8]=0x3f800000;
        wroteSampler=false;assert(v.draw(cmd,batch) && wroteSampler);
        std::swap(data[4],data[5]);assert(v.draw(cmd,batch));
        assert(v.linHits==2 && bound==orig && current[0]==heap && current[1]==images && current[2]==cb);
    }
    render(full);
    v.programs[orig]={16,layout,(mode&2)?a:nullptr,{},(mode&2)&&v.extended?aGrid:nullptr,{}};
    assert(!v.draw(cmd,batch));
    v.sets[images][1]={v.sampled,{{},depth,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    data[7]++;assert(!v.draw(cmd,batch));data[7]--;
    c.vw=1920;assert(!v.draw(cmd,batch));c.vw=width;
    assert(v.draw(cmd,batch)==bool(mode&2));
    ++v.epoch;wroteSampler=false;updates=0;
    assert(v.draw(cmd,batch)==bool(mode&2));
    assert(wroteSampler==bool(mode&2) && updates==bool(mode&2));
    if(mode&2)assert(v.draw(cmd,batch) && updates==1);
    assert(current[0]==heap && current[1]==images && current[2]==cb);
    assert(v.linHits==(mode&1?2u:0u) && v.fullHits==(mode&2?3u:0u));
    ++deviceEpoch;
    devices.erase(table);
}
static void stub(){}
static void hooks(unsigned mode,bool bloom){
    auto& d=devices[table]=std::make_unique<Device>();
    d->next=[](VkDevice,const char*)->PFN_vkVoidFunction{return stub;};
    d->backend=std::make_unique<Renderer>(dev,Dispatch{});
    if(mode){d->ao=std::make_unique<AoV3>();d->ao->bits=mode;}
    auto i=reinterpret_cast<VkInstance>(&table);
    instances[table]={i,[](VkInstance,const char*)->PFN_vkVoidFunction{return stub;},true};
    auto check=[&](const char* name,bool enabled){
        assert((GetDeviceProcAddr(dev,name)!=stub)==enabled);
        assert((GetInstanceProcAddr(i,name)!=stub)==enabled);
    };
#define BASE(n) check("vk" #n,true);
    // Bloom shares just the four layout entry points with AO.
    auto layoutHook=[](std::string_view name){
        return name=="CreateDescriptorSetLayout" || name=="DestroyDescriptorSetLayout" ||
               name=="CreatePipelineLayout" || name=="DestroyPipelineLayout";
    };
#define COMMON(n) check("vk" #n,mode || (bloom && layoutHook(#n)));
    INTERCEPT(BASE) AO_INTERCEPT(COMMON)
#define MEMORY(n) assert((GetDeviceProcAddr(dev,"vk" #n)!=stub)==bool(mode));
    MEMORY_INTERCEPT(MEMORY)
    for(auto name:{"vkCmdDispatch","vkCmdCopyImage","vkCmdBlitImage","vkCmdPipelineBarrier2",
                   "vkCreateComputePipelines","vkCreateShaderModule","vkDestroyShaderModule"})
        check(name,false);
    assert(GetDeviceProcAddr(dev,"vkCmdCopyImageToBuffer")==stub);
    assert(GetDeviceProcAddr(dev,"vkCmdCopyBuffer")==stub);
    ++deviceEpoch;devices.erase(table);instances.erase(table);
}
int main(int argc,char** argv){
    assert(argc==3);
    std::filesystem::path dir=argv[1],out=argv[2];
    post::Code base,legacy;
    if(!dir.empty()){
        auto f=dir/"R13_BASE.spv";
        base.resize(std::filesystem::file_size(f)/4);
        assert(std::ifstream(f,std::ios::binary).read((char*)base.data(),base.size()*4));
        assert(post::depth(base,legacy));
        assert(digest(legacy.data(),legacy.size()*4).data()==post::depthResult);
    }
    for(auto key:{"NIER_AO_V3","NIER_AO_TAPS"}){
        for(auto invalid:{"4","8","11","15","-1","1x",""}){
            setenv(key,invalid,1);assert(post::aoMode(key)==0);
        }
    }
    setenv("NIER_FSR_OPTS","0",1);
    assert(!AoV3{}.extended);
    for(int m=-1;m<=3;++m)for(int t=-1;t<=3;++t){
        auto apply=[](const char* key,int value){
            if(value<0)unsetenv(key);
            else setenv(key,std::to_string(value).c_str(),1);
            unsigned expected=value<0?3:value;
            assert(post::aoMode(key)==expected);
            return expected;
        };
        auto mode=apply("NIER_AO_V3",m),taps=apply("NIER_AO_TAPS",t);
        for(int b=-1;b<=1;++b){
            if(b<0)unsetenv("NIER_BLOOM_OPT");
            else setenv("NIER_BLOOM_OPT",b?"1":"0",1);
            hooks(mode,b!=0);
        }
        exercise(mode);
        if(base.empty())continue;
        post::Code result;assert(post::rewrite(base,post::depthBit,result));
        if(!taps){assert(result==legacy);continue;}
        constexpr const char* hashes[]={"0bffe7c31bb3c6228679db1d855047900d8b97007f25cd3a67f0661d8cd9be73",
            "8b7e1d5861fd21eca7c20260bf849264e4c27bbccdd386e797d2b21a323f370a",
            "84f7cc35ebba0423b827f15896b3a864db8be19cafb8c654e1bae442b05e9efe"};
        assert(result.at(1)==0x10500);
        auto file=out/("taps"+std::to_string(taps)+".spv");
        assert(std::ofstream(file,std::ios::binary).write((char*)result.data(),result.size()*4));
        // Compare with the sweep reference before lowering the SPIR-V version.
        result[1]=legacy[1];
        assert(!strcmp(digest(result.data(),result.size()*4).data(),hashes[taps-1]));
    }
    for(auto mode:{"","1"}){
        if(*mode)setenv("NIER_FSR_OPTS",mode,1);else unsetenv("NIER_FSR_OPTS");
        assert(AoV3{}.extended);
        for(auto grid:{VkExtent2D{2560,1440},{1712,960},{1504,848},{1280,720},{848,480}})
            exercise(3,grid.width,grid.height);
    }
    unsetenv("NIER_FSR_OPTS");
    puts("PASS FSR AO, five grids, D24S8, restoration, source, b0 and direction diagnostics");
    puts("PASS 25 AO mode/tap combinations including unset, dispatch table, descriptors and restoration");
}
