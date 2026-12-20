// Isolate the tiled probe search on local RenderDoc inputs. No game data ships.
// Pass a path prefix (including the dispatch ID), repetitions and one or more
// compact SPIR-V files. The first run verifies all four consumed FP32 lanes.
// @tiny expects 8-byte packed records with optional 16-byte full-width pairs.
// @compare accepts synthetic input, a local full-width reference shader first,
// then packed candidates. It runs once and skips the performance measurements.
#include "vk_compute.hpp"
using namespace fixture;
struct Engine: GpuFixture {
    void bind(VkImageView view,std::array<Buffer,5> buffers,Buffer output={}){
        VkBufferView texels{};
        if(output.length){
            VkBufferViewCreateInfo vc{VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO};
            vc.buffer=output.id;vc.format=VK_FORMAT_R32_UINT;vc.range=output.length;
            test(vkCreateBufferView(device,&vc,nullptr,&texels));
            release.push_back([this,texels]{vkDestroyBufferView(device,texels,nullptr);});
        }
        const unsigned total=output.length?7:6;
        VkDescriptorSetLayoutBinding bindings[7]{};
        VkWriteDescriptorSet writes[7]{};
        VkDescriptorBufferInfo bi[7]{};
        VkDescriptorImageInfo ii{VK_NULL_HANDLE,view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        for(unsigned i=0;i<total;++i) {
            unsigned j=output.length?i-2:i-1;
            VkDescriptorType type=i==0?VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
                i==1 && output.length ? VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
                j<(output.length?4u:3u)?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            bindings[i]={i,type,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
            auto& w=writes[i];w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstBinding=i;w.descriptorType=type;w.descriptorCount=1;
            if(!i)w.pImageInfo=&ii;
            else if(type==VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER)w.pTexelBufferView=&texels;
            else{
                bi[i]={buffers[j].id,0,buffers[j].length};w.pBufferInfo=&bi[i];
            }
        }
        VkDescriptorSetLayoutCreateInfo sc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        sc.bindingCount=total;sc.pBindings=bindings;
        VkDescriptorSetLayout sl;test(vkCreateDescriptorSetLayout(device,&sc,nullptr,&sl));
        release.push_back([this,sl]{vkDestroyDescriptorSetLayout(device,sl,nullptr);});
        VkPipelineLayoutCreateInfo lc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        lc.setLayoutCount=1;lc.pSetLayouts=&sl;
        test(vkCreatePipelineLayout(device,&lc,nullptr,&layout));
        release.push_back([this]{vkDestroyPipelineLayout(device,layout,nullptr);});
        VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1},{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,4},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2},{VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,1}};
        VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pc.poolSizeCount=4;pc.pPoolSizes=sizes;pc.maxSets=1;
        VkDescriptorPool pool;test(vkCreateDescriptorPool(device,&pc,nullptr,&pool));
        release.push_back([this,pool]{vkDestroyDescriptorPool(device,pool,nullptr);});
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool=pool;ai.descriptorSetCount=1;ai.pSetLayouts=&sl;
        test(vkAllocateDescriptorSets(device,&ai,&set));
        for(unsigned i=0;i<total;++i)writes[i].dstSet=set;
        vkUpdateDescriptorSets(device,total,writes,0,nullptr);
    }
    int execute(const string& prefix,uint32_t repeat,std::vector<string> names) {
        const bool points=prefix.ends_with("@points");
        const bool compare=prefix.ends_with("@compare");
        const bool tiny=prefix.ends_with("@tiny") || compare;
        if(compare)check(names.size()>=2,"supply the reference and at least one candidate");
        const string input=prefix.substr(0,prefix.find('@'));
        auto file=[&](string key){return read(input+"-"+key+".dat");};
        auto args=file(points?"5-1-2":"5-1-1");
        check(args.size()==16,"dispatch constants");
        uint32_t dims[3]; std::memcpy(dims,args.data(),12);
        if(points){
            float screen[4];std::memcpy(screen,args.data(),16);
            check(screen[2]==2560 && screen[3]==1440,"wrong point resolution");
            dims[0]=2560;dims[1]=1440;dims[2]=2560*1440;
        }
        const auto [w,h,n]=dims;
        check(n<=8192*8192 && w && h && uint64_t(w)*h==n && !(w%32) && !(h%(points?30:18)),"invalid dimensions");
        auto oracle=compare ? Bytes(size_t(n)*32) : file(points?"5-8-0":"5-9-1");
        if(!points)check(oracle.size()==size_t(n)*32,"expected full-width oracle");
        constexpr auto U=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,S=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        const size_t size=points?oracle.size():size_t(tiny?32:16)*n;
        auto out=buffer(size,(points?VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT:S)|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        auto dst=buffer(size,VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
        uint32_t listSize=0;
        begin();
        auto view=depth(file(points?"t0":"res7"),w,h);
        if(points) {
            auto lights=file("5-9-1");
            check(lights.size()%48==0 && lights.size()<=500*48,"expected 48-byte point records");
            listSize=lights.size()/48+2;
            check(size>=4ull*listSize*(w/32)*(h/30),"short point output buffer");
            bind(view,{upload(file("5-1-0"),U),upload(file("5-1-1"),U),upload(args,U),
                       upload(file("5-1-3"),U),upload(lights,S)},out);
        } else {
            auto inputBoxes=file("5-9-0");
            check(!inputBoxes.empty() && inputBoxes.size()%96==0,"expected 96-byte probe records");
            bind(view,{upload(file("5-1-0"),U),upload(args,U),upload(file("5-1-2"),U),upload(inputBoxes,S),out});
        }
        barrier(VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        end();
        std::vector<VkPipeline> shaders;
        for(auto& path:names)shaders.push_back(load(path));
        int status=0;
        std::cout<<"shader,pass,repetitions,us_per_dispatch,mismatches\n";
        std::vector<uint64_t> mismatches(names.size());
        for(uint32_t pass=0;pass<=(compare?0u:6u);++pass) for(size_t j=0;j<names.size();++j) {
            const size_t i=(compare||pass%2)?j:names.size()-j-1;
            const auto loops=pass?repeat:1;
            begin();
            vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,shaders[i]);
            vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
            if(!pass){
                vkCmdFillBuffer(cmd,out.id,0,out.length,0xdeadbeef);
                barrier(VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
            }
            vkCmdResetQueryPool(cmd,queries,0,2);
            vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,queries,0);
            for(unsigned k=0;k<loops;k++) {
                if(k) barrier(VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
                vkCmdDispatch(cmd,w/32,h/(points?30u:18u),1);
            }
            vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,queries,1);
            if(!pass){
                barrier(VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
                VkBufferCopy c{0,0,size};
                vkCmdCopyBuffer(cmd,out.id,dst.id,1,&c);
                barrier(VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT);
            }
            end();
            uint64_t t[2]={};
            test(vkGetQueryPoolResults(device,queries,0,2,sizeof(t),t,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
            const double us=double((t[1]-t[0])&mask)*ns/1000/loops;
            if(!pass) {
                auto p=(const uint8_t*)map(dst);
                if(compare && i==0) {
                    std::memcpy(oracle.data(),p,size);
                } else if(points) {
                    const auto* ref=(const uint32_t*)oracle.data();
                    const auto* val=(const uint32_t*)p;
                    for(uint32_t k=0;k<(w/32)*(h/30);++k) {
                        auto expected=ref+k*listSize,actual=val+k*listSize;
                        auto sentinel=std::find(expected,expected+listSize,65534u);
                        check(sentinel<expected+listSize && std::find(expected,sentinel,65535u)<sentinel,"invalid reference lists");
                        if(std::memcmp(expected,actual,4*(sentinel+1-expected))){
                            if(!mismatches[i])std::cerr<<names[i]<<" first mismatch in cell "<<k<<'\n';
                            ++mismatches[i];status=3;
                        }
                    }
                } else for(size_t k=0;k<n;++k){
                    auto expected=oracle.data()+32*k;
                    const uint8_t* actual=p+(tiny?8:16)*k;
                    float values[4]{};
                    if(tiny) {
                        uint32_t bits[2];memcpy(bits,actual,8);
                        values[0]=float(bits[0]>>25);values[1]=float(bits[1]>>25);
                        values[2]=std::bit_cast<float>((bits[0]&0x1ffffffu)|0x3e000000u);
                        values[3]=1.f-std::bit_cast<float>((bits[1]&0x1ffffffu)|0x3e000000u);
                        if(bits[0]==0x3dffffffu){
                            check(bits[1]==2*(n+k),"invalid wide probe address");
                            std::memcpy(values,p+8ull*bits[1],16);
                        }
                        actual=(const uint8_t*)values;
                    }
                    if(std::memcmp(expected,actual,8)||std::memcmp(expected+16,actual+8,8)){
                        if(!mismatches[i])std::cerr<<names[i]<<" first mismatch at "<<k<<'\n';
                        ++mismatches[i];status=3;
                    }
                }
                vkUnmapMemory(device,dst.memory);
            }
            std::cout<<names[i]<<','<<pass<<','<<loops<<','<<us<<','<<mismatches[i]<<std::endl;
        }
        return status;
    }
};

int main(int argc,char** argv){
    try{
        check(argc>=4,"usage: compute <local-slots-prefix>[@points|@tiny] <repetitions> <compact.spv> ...");
        auto repeats=std::stoul(argv[2]);check(repeats>=1 && repeats<=500,"repetitions must be in [1,500]");
        Engine e;e.initialize();
        return e.execute(argv[1],uint32_t(repeats),std::vector<string>(argv+3,argv+argc));
    } catch(const std::exception& e){ std::cerr<<e.what()<<'\n';return 2; }
}
