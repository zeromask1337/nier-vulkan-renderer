// Execute a local reference fragment SPIR-V and a candidate with identical,
// generated textures and constants. No captured frames are needed to run it.
#include "../tools/vk_compute.hpp"
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <set>

namespace {
using namespace fixture;
uint32_t width=2560, height=1440;
constexpr uint32_t atlasSize=2048;
constexpr auto packed=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
using Matrix=std::array<std::array<float,4>,24>;
struct Data {
    Matrix cb[5]{};
    uint16_t samplers[4]={0,1,2,0};
};
uint32_t mixBits(uint32_t x){
    x^=x>>16; x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;return x^(x>>16);
}
Bytes pattern(uint32_t w,uint32_t h,bool depth,bool hdr) {
    Bytes raw(w*h*4);
    for(uint32_t y=0;y<h;y++)for(uint32_t x=0;x<w;x++){
        auto p=y*w+x;
        uint32_t h0=mixBits(p);
        if(hdr) {
            // Finite unsigned float encodings including zeros, small values,
            // high contrast noise, and large regions of constant colour.
            uint32_t c=(h0%1231u)|((mixBits(h0)%1170u)<<11)|((mixBits(h0^45)%600u)<<22);
            if(y<h/4)c=x<w/2?0x781e03c0u:0;
            if(y>=3*h/4)c=0x380d8150u+((x/16u+y/32u)%257u);
            memcpy(raw.data()+4*p,&c,4);
        } else {
            float v;
            if(depth){
                unsigned pattern=((y/8u)*256u+(x/8u))&65535u;
                unsigned i=(x&7u)-2,j=(y&7u)-2;
                bool on=i<4 && j<4 && (pattern&(1u<<(4*j+i)));
                v=on?0.1881f:0.7953f;
                if((x&1023u)>675u)v=float(h0&0xffffu)/65535.0f;
                if((y&1023u)>817u)v=(x/28u+y/30u)&1u ? 1.f:0.f;
            }else{
                v=0.235f+float(h0&255u)*(1.0f/125000.f);
                if(x<w/3)v=0.5f;
                if(x>2*w/3)v=float(h0&65535u)/65535.0f;
                if(y>h/2)v=0.002f*(float(x%17u)+y%7u)+0.87f;
                if(y==0 || x==w-1 || y==h-1 || x==0)v=float((x+y)&1);
            }
            memcpy(raw.data()+4*p,&v,4);
        }
    }
    return raw;
}

// Include nonintegral sample counts, a disjoint cascade, non-unit screen
// offsets and a projection that leaves the atlas inside a cascade.
Data volumeConstants(unsigned scenario) {
    Data d;
    auto& camera=d.cb[0];
    camera[4][0]=1.21f;camera[5][1]=2.15f;
    camera[12]={1,0,0,19.5f};camera[13]={0,1,0,6.7f};camera[14]={0,0,1,-17.0f};
    auto& fog=d.cb[1];
    fog[0]={0.1f,15.0f,1.8625f,1};
    fog[1]={15,30,1.5f,1};fog[2]={30,90,4,1};fog[3]={90,150,4,1};
    fog[4]={0.048f,0.0456f,0.0432f,4};fog[5]={0.06f,0.057f,0.054f,4};
    fog[6]=fog[7]={0.09f,0.0855f,0.081f,4};
    fog[8]={0.52858f,-0.8451f,0.0725f,1.0f/150.f};
    fog[9]={0.1444f,1.3844f,1.24f,0.01333f};
    auto& sun=d.cb[2];
    for(unsigned i=0;i<4;i++){
        unsigned k=7+4*i;
        float t=1.0f/fog[i][1];
        sun[k]={0.849f*t,-0.31f*t,0.21f*t,-19.f*t};
        sun[k+1]={0.21f*t,0.78f*t,0.491f*t,12.41f*t};
        sun[k+2]={0.19f*t,-0.107f*t,-0.321f*t,0.141f};
    }
    d.cb[3][0]={0,0,float(width),float(height)};
    d.cb[4][0]={0.1f,9999.9f,0,0};
    if(scenario==1){fog[0][3]=0;fog[0][2]=4;fog[1][2]=4;}
    if(scenario==2){fog[4][3]=2;fog[1][0]=17.8f;fog[1][2]=6.4f;}
    if(scenario==3){fog[2][2]=8;fog[3][2]=11.123f;fog[1][2]=0.5f;}
    if(scenario==4){fog[8][0]=-0.86229f;fog[9][0]=0.581f;fog[0][2]=2.8f;camera[13][3]=-23.3f;}
    if(scenario==5){fog[0][2]=2.01f;fog[3][2]=4.02f;fog[0][3]=-0.81f;camera[14][3]=9.99f;}
    return d;
}

Bytes distances(){
    Bytes raw(width*height*4);
    for(unsigned i=0;i<width*height;++i){
        unsigned x=i%width,y=i/width;
        float d=float(y)*180.f/height;
        if(x<width/5)d=10.4f;
        else if(x>4*width/5)d=9999.9f;
        else if(x>width/2)d=0.1f+179.9f*float(mixBits(i)&65535u)/65535.0f;
        d=(d-0.1f)/9999.9f;
        memcpy(raw.data()+4*i,&d,4);
    }
    return raw;
}
Bytes halfPattern(bool atlas){
    // Generate finite half values directly, without depending on a host fp16 ABI.
    Bytes raw(atlas?1024*1024*2:1024*4);
    for(unsigned i=0;i<raw.size()/2;++i) {
        uint16_t value=atlas?0x3000u+(mixBits(i)%3073u):0x3800u-(i/2u);
        if(atlas && i%1024u<300)value=0x3800u;
        memcpy(raw.data()+2*i,&value,2);
    }
    return raw;
}

Data constants(bool shadow,unsigned scenario) {
    Data d;
    auto& a=d.cb[1];
    if(!shadow){
        d.cb[0][0]={499.99503f,1,0,0};
        a[0]={0,0,float(width),float(height)};
        if(scenario==1)d.cb[0][0]={0,1,0,0};
        if(scenario==2)d.cb[0][0]={121.5f,0.87f,0,0};
        if(scenario==3)d.cb[0][0]={6500.0f,2.5f,0,0};
        if(scenario==4)d.cb[0][0]={1.535f,0.41f,0,0};
        if(scenario==5)d.cb[0][0]={-2.0f,1.142f,0,0};
        return d;
    }
    auto& s=d.cb[2];
    a[12]={1,0,0,0}; a[13]={0,1,0,0}; a[14]={0,0,1,0};
    d.cb[3][0]={0.59f,0.7f,0,0};
    float step=scenario==1 ? 1.0f/2048.f:0.5f/2048.f;
    s[1]={0.0007f,0.0007f,0.0007f,0.0007f};
    s[2]={step,step,step,step};
    for(unsigned i=0;i<4;i++){
        unsigned k=7+4*i;
        float t=0.61f+0.21f*i;
        s[k]={t,0.04f,0.04f,0.068f*i};
        s[k+1]={-0.09f,t,0,-0.43f+0.19f*i};
        s[k+2]={0.18f,-0.31f,-0.18f,0.36f+0.013f*i};
        s[k+3]={0.12f,0,0,1.0f};
        if(scenario==2) {
            // Negative homogeneous divisor, with receivers on the opposite side.
            s[k+2]={-0.18f,0.06f,0.13f,-0.28f};
            s[k+3]={0.41f,-0.2f,0,-0.96f};
        }
        if(scenario==3)s[k+2]={-0.12f,0.4f,0.15f,0.81f};
        if(scenario==4) {
            s[k]={t,0,0,0.57f};
            s[k+1]={0,t,0,-0.57f};
        }
        if(scenario==5)s[k+3]={0.0f,0.0f,-1,0};
    }
    return d;
}

struct Target { VkImage image{}; VkImageView view{}; };
struct Runner: GpuFixture {
    VkFormat format{};
    VkSampleCountFlagBits samples{};
    VkDescriptorSet sets[3]{};
    Buffer cb[5]{}, result{};
    Target color{}, resolve{};
    bool shadow{};
    VkShaderModule vertex{};
    Target target(VkSampleCountFlagBits count) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType=VK_IMAGE_TYPE_2D;ci.extent={width,height,1};ci.format=format;
        ci.mipLevels=ci.arrayLayers=1;ci.samples=count;
        ci.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        Target t;
        test(vkCreateImage(device,&ci,nullptr,&t.image));
        VkMemoryRequirements req{};vkGetImageMemoryRequirements(device,t.image,&req);
        VkDeviceMemory m=allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        release.push_back([this,t]{vkDestroyImage(device,t.image,nullptr);});
        test(vkBindImageMemory(device,t.image,m,0));
        VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vc.viewType=VK_IMAGE_VIEW_TYPE_2D;vc.image=t.image;vc.format=format;
        vc.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        test(vkCreateImageView(device,&vc,nullptr,&t.view));
        release.push_back([this,t]{vkDestroyImageView(device,t.view,nullptr);});
        return t;
    }
    VkSampler sampler(bool compare,bool linear=false){
        VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sc.magFilter=sc.minFilter=(compare||linear)?VK_FILTER_LINEAR:VK_FILTER_NEAREST;
        sc.addressModeU=sc.addressModeV=sc.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sc.compareEnable=compare;sc.compareOp=VK_COMPARE_OP_GREATER;
        VkSampler s;test(vkCreateSampler(device,&sc,nullptr,&s));
        release.push_back([this,s]{vkDestroySampler(device,s,nullptr);});
        return s;
    }
    VkShaderModule module(const char* path) {
        auto spv=read(path);
        VkShaderModuleCreateInfo mc{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mc.codeSize=spv.size();mc.pCode=reinterpret_cast<const uint32_t*>(spv.data());
        VkShaderModule m;test(vkCreateShaderModule(device,&mc,nullptr,&m));
        release.push_back([this,m]{vkDestroyShaderModule(device,m,nullptr);});
        return m;
    }
    void setup(bool projected,bool multi,bool volume,const char* vert){
        initialize(true);
        shadow=projected;
        format=shadow?VK_FORMAT_R8G8B8A8_UNORM:packed;
        samples=multi?VK_SAMPLE_COUNT_8_BIT:VK_SAMPLE_COUNT_1_BIT;
        vertex=module(vert);
        color=target(samples);
        if(multi)resolve=target(VK_SAMPLE_COUNT_1_BIT);
        result=buffer(4*width*height,VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
        for(auto& b:cb)b=buffer(sizeof(Matrix),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,true);
        VkDescriptorSetLayout layouts[3]{};
        VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_SAMPLER,3},{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,3},
                                      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,5}};
        for(unsigned i=0;i<3;i++){
            VkDescriptorSetLayoutCreateInfo lc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            VkDescriptorSetLayoutBinding bs[5]{};
            lc.bindingCount=i==0?1u:sizes[i].descriptorCount;lc.pBindings=bs;
            for(unsigned k=0;k<lc.bindingCount;k++)
                bs[k]={k,sizes[i].type,i==0?3u:1u,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
            VkDescriptorSetLayout l;test(vkCreateDescriptorSetLayout(device,&lc,nullptr,&l));
            release.push_back([this,l]{vkDestroyDescriptorSetLayout(device,l,nullptr);});
            layouts[i]=l;
        }
        VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pc.poolSizeCount=3;pc.pPoolSizes=sizes;pc.maxSets=3;
        VkDescriptorPool pool;
        test(vkCreateDescriptorPool(device,&pc,nullptr,&pool));
        release.push_back([this,pool]{vkDestroyDescriptorPool(device,pool,nullptr);});
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool=pool;alloc.descriptorSetCount=3;alloc.pSetLayouts=layouts;
        test(vkAllocateDescriptorSets(device,&alloc,sets));
        VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT,0,8};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount=3;pl.pSetLayouts=layouts;pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&range;
        test(vkCreatePipelineLayout(device,&pl,nullptr,&layout));
        release.push_back([this]{vkDestroyPipelineLayout(device,layout,nullptr);});
        begin();
        constexpr auto fs=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        VkDescriptorImageInfo images[3]{}, filters[3]{};
        filters[0].sampler=sampler(false); filters[1].sampler=sampler(shadow);
        filters[2].sampler=sampler(false,true);
        if(volume){
            images[0].imageView=depth(distances(),width,height,false,VK_FORMAT_R32_SFLOAT,fs);
            images[1].imageView=depth(halfPattern(true),1024,1024,false,VK_FORMAT_R16_SFLOAT,fs);
            images[2].imageView=depth(halfPattern(false),1024,1,false,VK_FORMAT_R16G16_SFLOAT,fs);
        }else{
            images[0].imageView=depth(pattern(width,height,false,!shadow),width,height,false,
                shadow?VK_FORMAT_R32_SFLOAT:packed,fs);
            images[1].imageView=shadow?
                depth(pattern(atlasSize,atlasSize,true,false),atlasSize,atlasSize,true,VK_FORMAT_UNDEFINED,fs):
                depth(pattern(width,height,false,false),width,height,false,VK_FORMAT_R32_SFLOAT,fs);
            images[2].imageView=images[0].imageView;
        }
        end();
        VkDescriptorBufferInfo buffers[5]{};
        VkWriteDescriptorSet writes[9]{};
        for(unsigned k=0;k<9;k++){
            auto i=k==0?0u:k<=3?1u:2u;
            auto& w=writes[k];
            w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet=sets[i];w.descriptorType=sizes[i].type;w.descriptorCount=1;
            if(k==0){w.descriptorCount=3;w.pImageInfo=filters;}
            else if(k<=3){
                auto j=k-1;
                images[j].imageLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                w.dstBinding=j;w.pImageInfo=&images[j];
            }else{
                auto j=k-4;
                buffers[j]={cb[j].id,0,cb[j].length};
                w.dstBinding=j;w.pBufferInfo=&buffers[j];
            }
        }
        vkUpdateDescriptorSets(device,9,writes,0,nullptr);
    }
    VkPipeline create(const char* fragment) {
        VkPipelineShaderStageCreateInfo stages[2]{};
        for(auto& stage:stages){
            stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stage.pName="main";
        }
        stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[0].module=vertex;
        stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].module=module(fragment);
        VkPipelineVertexInputStateCreateInfo inputs{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        VkViewport vp{0,0,float(width),float(height),0,1};VkRect2D rect{{0,0},{width,height}};
        viewport.scissorCount=viewport.viewportCount=1;viewport.pViewports=&vp;viewport.pScissors=&rect;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.lineWidth=1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples=samples;
        VkPipelineColorBlendAttachmentState a{};a.colorWriteMask=15;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount=1;blend.pAttachments=&a;
        VkPipelineRenderingCreateInfo render{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        render.colorAttachmentCount=1;render.pColorAttachmentFormats=&format;
        VkGraphicsPipelineCreateInfo pc{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,&render};
        pc.stageCount=2;pc.pStages=stages;pc.pVertexInputState=&inputs;pc.pInputAssemblyState=&ia;
        pc.pViewportState=&viewport;pc.pRasterizationState=&rs;pc.pMultisampleState=&ms;
        pc.pColorBlendState=&blend;pc.layout=layout;
        VkPipeline p;
        test(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&pc,nullptr,&p));
        release.push_back([this,p]{vkDestroyPipeline(device,p,nullptr);});
        return p;
    }
    void transition(Target t,bool readback){
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.image=t.image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        b.oldLayout=readback?VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout=readback?VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.srcAccessMask=readback?VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT:0;
        b.dstAccessMask=readback?VK_ACCESS_TRANSFER_READ_BIT:VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        vkCmdPipelineBarrier(cmd,readback?VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT:VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            readback?VK_PIPELINE_STAGE_TRANSFER_BIT:VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            0,0,nullptr,0,nullptr,1,&b);
    }
    double render(VkPipeline p,const Data& d,Bytes* out,unsigned loops=1){
        check(loops && loops<=128,"invalid draw count");
        for(unsigned i=0;i<5;i++){
            memcpy(map(cb[i]),&d.cb[i],sizeof(Matrix));
            vkUnmapMemory(device,cb[i].memory);
        }
        begin();
        vkCmdResetQueryPool(cmd,queries,0,2);
        transition(color,false);
        if(resolve.image)transition(resolve,false);
        VkRenderingAttachmentInfo info{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        info.imageView=color.view;info.imageLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        info.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;info.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        if(resolve.image) {
            info.resolveMode=VK_RESOLVE_MODE_AVERAGE_BIT;
            info.resolveImageView=resolve.view;info.resolveImageLayout=info.imageLayout;
        }
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent={width,height};rendering.layerCount=1;
        rendering.colorAttachmentCount=1;rendering.pColorAttachments=&info;
        vkCmdBeginRendering(cmd,&rendering);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,3,sets,0,nullptr);
        vkCmdPushConstants(cmd,layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,8,d.samplers);
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,p);
        vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,queries,0);
        for(unsigned j=0;j<loops;j++)vkCmdDraw(cmd,3,1,0,0);
        vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,queries,1);
        vkCmdEndRendering(cmd);
        if(out) {
            Target from=resolve.image?resolve:color;
            transition(from,true);
            VkBufferImageCopy copy{};
            copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={width,height,1};
            vkCmdCopyImageToBuffer(cmd,from.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,result.id,1,&copy);
            barrier(VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT);
        }
        end();
        if(out) {
            out->resize(result.length);
            memcpy(out->data(),map(result),out->size());
            vkUnmapMemory(device,result.memory);
        }
        uint64_t ticks[2]{};
        test(vkGetQueryPoolResults(device,queries,0,2,sizeof(ticks),ticks,8,VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
        return ((ticks[1]-ticks[0])&mask)*ns/1000/loops;
    }
};

static unsigned changed(const Bytes& a,const Bytes& b){
    check(a.size()==b.size() && !a.empty(),"different buffer size");
    unsigned n=0;
    for(size_t i=0;i<a.size();i++)n+=a[i]!=b[i];
    return n;
}
int run(int argc,char** argv){
    check(argc>=5 && argc<=7,"fullscreen [shadow|shadow8|fog|volume] vertex.spv local-reference.spv replacement.spv [rounds [native|quality|balanced|performance]]");
    string which=argv[1];
    bool shadow=which=="shadow" || which=="shadow8";
    bool volume=which=="volume";
    check(shadow || volume || which=="fog","bad program");
    unsigned rounds=argc>=6?std::stoul(argv[5]):0;
    if(argc==7) {
        const string grid=argv[6];
        if(grid=="quality"){width=1712;height=960;}
        else if(grid=="balanced"){width=1504;height=848;}
        else if(grid=="performance"){width=1280;height=720;}
        else check(grid=="native","unknown scene size");
    }
    check(rounds<=500,"too many rounds");
    Runner g;
    g.setup(shadow,which=="shadow8",volume,argv[2]);
    VkPipeline ref=g.create(argv[3]), fast=g.create(argv[4]);
    std::cout<<"mode,scenario,bytes,changed,control,restored,distinct0,distinct1,distinct2,distinct3\n";
    Bytes a,b,c;
    bool ok=true;
    for(unsigned i=0;i<6;i++) {
        auto d=volume?volumeConstants(i):constants(shadow,i);
        g.render(ref,d,&a);
        g.render(fast,d,&b);
        auto diff=changed(a,b);
        if(diff) {
            unsigned shown=0;uint32_t maxdiff=0;
            for(size_t j=0;j<a.size();j++)if(a[j]!=b[j]) {
                maxdiff=std::max(maxdiff,unsigned(std::abs(int(a[j])-int(b[j]))));
                if(++shown<=2)std::cerr<<"case "<<i<<" x="<<j/4%width<<" y="<<j/4/width
                    <<" channel "<<j%4<<" ref="<<unsigned(a[j])<<" candidate="<<unsigned(b[j])<<'\n';
            }
            std::cerr<<"maximum byte difference "<<maxdiff<<'\n';
        }
        auto bad=d;
        if(shadow)for(unsigned j=0;j<4;j++)bad.cb[2][7+4*j]={0,0,0,100};
        else if(volume)bad.cb[1][4][3]=0.0f;
        else bad.cb[0][0][0]=(d.cb[0][0][0]<=0?9000.0f:0.0f);
        g.render(fast,bad,&c);
        auto sensitivity=changed(b,c);
        g.render(ref,d,&c);
        auto restored=changed(a,c);
        bool seen[4][256]{};
        for(size_t j=0;j<a.size();j++)seen[j%4][a[j]]=true;
        std::cout<<which<<','<<i<<','<<a.size()<<','<<diff<<','<<sensitivity<<','<<restored;
        for(auto& channel:seen) {
            auto n=std::count(channel,channel+256,true);
            std::cout<<','<<n;
            ok &= n>=(volume ? 4:16);
        }
        std::cout<<'\n'<<std::flush;
        ok &= !diff && !restored && sensitivity>10000;
    }
    if(rounds) {
        auto d=volume?volumeConstants(0):constants(shadow,0);
        std::cerr<<"round,reference_us,candidate_us\n";
        for(unsigned j=0;j<rounds;j++){
            double t[2]{};
            for(unsigned k=0;k<2;k++){
                unsigned f=(k+j)%2;
                t[f]=g.render(f?fast:ref,d,nullptr,12);
            }
            std::cerr<<j<<','<<std::fixed<<std::setprecision(3)<<t[0]<<','<<t[1]<<'\n';
        }
    }
    return ok?0:3;
}
}
int main(int argc,char** argv) {
    try{return run(argc,argv);}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
}
