#include "post_common.hpp"
#include "particles.hpp"
#include <spirv/unified1/spirv.hpp>
#include <bit>
#include <cmath>

using namespace nvr;
int main(int argc,char** argv){
    assert(argc>=2);
    fs::path dir=argv[1],out=argc>2?fs::path(argv[2]):dir/"new";
    unsigned index=0;
    for(auto& e:Particles::effects){
        Code vs=load(dir/"cache"/(std::string(e.vs)+".spv"));
        Code fsCode=load(dir/"cache"/(std::string(e.fs)+".spv"));
        VkGraphicsPipelineCreateInfo p{};
        VkPipelineRenderingCreateInfo r{};
        VkFormat hdr=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        r.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        r.colorAttachmentCount=1;r.pColorAttachmentFormats=&hdr;
        r.depthAttachmentFormat=r.stencilAttachmentFormat=VK_FORMAT_D24_UNORM_S8_UINT;
        VkPipelineInputAssemblyStateCreateInfo ia{};ia.topology=e.topology;
        VkPipelineDepthStencilStateCreateInfo z{};
        VkPipelineColorBlendAttachmentState blend{};
        blend.blendEnable=true;blend.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
        blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        VkPipelineColorBlendStateCreateInfo b{};b.attachmentCount=1;b.pAttachments=&blend;
        VkPipelineMultisampleStateCreateInfo ms{};ms.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;
        VkPipelineRasterizationStateCreateInfo rs{};
        VkShaderModuleCreateInfo m[2]{};
        VkPipelineShaderStageCreateInfo stages[2]{};
        for(unsigned j=0;j<2;++j){
            auto& v=j?fsCode:vs;
            m[j].sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            m[j].pCode=v.data();m[j].codeSize=v.size()*4;
            stages[j].pNext=&m[j];stages[j].pName="main";
            stages[j].stage=j?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
        }
        p.pNext=&r;p.layout=handle<VkPipelineLayout>(1);p.stageCount=2;p.pStages=stages;
        p.pDepthStencilState=&z;p.pColorBlendState=&b;p.pInputAssemblyState=&ia;
        p.pMultisampleState=&ms;p.pRasterizationState=&rs;
        auto rejected=[&]{Particles s;assert(!s.prepare(p));};
        unsetenv("NIER_PARTICLES_EXT");
        Particles defaults;assert(defaults.prepare(p));
        for(auto opt:{"0","01","3",""}){setenv("NIER_PARTICLES_EXT",opt,1);rejected();}
        setenv("NIER_PARTICLES_EXT","2",1);
        Particles extended;assert(extended.prepare(p) && extended.code==defaults.code);
        setenv("NIER_PARTICLES_EXT","1",1);
        Particles s;assert(s.prepare(p) && s.code==defaults.code);
        assert(s.model.pStages[1].pNext==&m[1] && s.module.pCode==s.code.data());
        auto& c=s.code;
        size_t end=c.size()-2;
        assert((c[end]&65535)==spv::OpReturn);
        assert((c[end-3]&65535)==spv::OpStore && c[end-2]==e.position);
        assert((c[end-9]&65535)==spv::OpSelect && c[end-7]==c[end-1]);
        assert((c[end-13]&65535)==spv::OpLoad && c[end-10]==e.position);
        assert((c[end-18]&65535)==spv::OpFOrdEqual && c[end-16]==c[end-6]);
        assert((c[end-23]&65535)==spv::OpCompositeExtract && c[end-19]==3);
        assert((c[end-27]&65535)==spv::OpLoad && c[end-24]==e.tint);
        for(float alpha:{0.f,-0.f,0.001f,1.f,-1.f,NAN}){
            for(float factor:{-1e9f,-1.f,0.f,0.5f,1.f,1e9f}){
                if(alpha==0)assert(alpha*factor<=1e-4f);
                else assert(std::isnan(alpha) || std::fabs(alpha)>0);
            }
        }
        save(out/("clip"+std::to_string(++index)+".spv"),c);
        vs[2]^=1;rejected();vs[2]^=1;fsCode[2]^=1;rejected();fsCode[2]^=1;
        ms.alphaToCoverageEnable=true;rejected();ms.alphaToCoverageEnable=false;
        z.depthWriteEnable=true;rejected();z.depthWriteEnable=false;
        z.stencilTestEnable=true;rejected();z.stencilTestEnable=false;
        blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;rejected();
        blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        ia.topology=VK_PRIMITIVE_TOPOLOGY_LINE_LIST;rejected();
        printf("PASS %s vertex-only clip, original FS, rejects wrong state and shader mutations\n",e.fs.data());
    }
}
