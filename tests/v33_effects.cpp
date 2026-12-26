// Device-free replay. Optional fixtures are the linked, SHA-named modules.
#include "post_common.hpp"
#include "motion.hpp"
#include "nier_surface.h"
using namespace nvr;

struct Pipeline {
    VkGraphicsPipelineCreateInfo p{};
    VkPipelineRenderingCreateInfo rendering{};
    VkFormat color=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    VkPipelineInputAssemblyStateCreateInfo ia{};
    VkPipelineDepthStencilStateCreateInfo z{};
    VkPipelineColorBlendAttachmentState blend{};
    VkPipelineColorBlendStateCreateInfo b{};
    VkPipelineMultisampleStateCreateInfo ms{};
    VkPipelineRasterizationStateCreateInfo rs{};
    VkShaderModuleCreateInfo m[2]{};
    VkPipelineShaderStageCreateInfo stages[2]{};
    Code data[2];
    fs::path root;
    explicit Pipeline(fs::path dir):root(dir) {
        rendering.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        rendering.colorAttachmentCount=1;rendering.pColorAttachmentFormats=&color;
        rendering.depthAttachmentFormat=rendering.stencilAttachmentFormat=VK_FORMAT_D24_UNORM_S8_UINT;
        blend.blendEnable=true;blend.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
        blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        b.attachmentCount=1;b.pAttachments=&blend;
        ms.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;
        p.pNext=&rendering;p.layout=handle<VkPipelineLayout>(1);p.stageCount=2;p.pStages=stages;
        p.pDepthStencilState=&z;p.pColorBlendState=&b;p.pInputAssemblyState=&ia;
        p.pMultisampleState=&ms;p.pRasterizationState=&rs;
        for(unsigned j=0;j<2;++j){
            m[j].sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            stages[j].pNext=&m[j];stages[j].pName="main";
            stages[j].stage=j?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
        }
    }
    void assign(unsigned j,Code code) {
        data[j]=std::move(code);
        m[j].pCode=data[j].data();m[j].codeSize=data[j].size()*4;
    }
    void pair(std::string_view vs,std::string_view fsId,VkPrimitiveTopology topology) {
        ia.topology=topology;
        assign(0,load(root/(std::string(vs)+".spv")));
        assign(1,load(root/(std::string(fsId)+".spv")));
    }
    bool passes(){Particles sprite;return sprite.prepare(p);}
    void verify4x() {
        ms.rasterizationSamples=VK_SAMPLE_COUNT_4_BIT;
        unsetenv("NIER_MSAA");assert(!passes());
        for(auto opt:{"","0","04","2","8","40"}){setenv("NIER_MSAA",opt,1);assert(!passes());}
        setenv("NIER_MSAA","4",1);assert(passes());
        setenv("NIER_FSR","quality",1);assert(!passes());unsetenv("NIER_FSR");
        ms.sampleShadingEnable=true;assert(!passes());ms.sampleShadingEnable=false;
        ms.alphaToCoverageEnable=true;assert(!passes());ms.alphaToCoverageEnable=false;
        ms.rasterizationSamples=VK_SAMPLE_COUNT_2_BIT;assert(!passes());
        ms.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;assert(passes());
        unsetenv("NIER_MSAA");
    }
};
static void projectors(Pipeline& a) {
    constexpr auto vs="3612f84b29c77e4205c034eae9eba31060f0f551074773d29747ad7fc26fd7c6";
    constexpr auto ms="40b17179e6dffc32fe0c438ecc2b08c017c4424dc35cf7353438a338e2731501";
    constexpr auto single="80db319b9ae3a9978692ccf9636a48b0ad2794a9826a68883b184954507057e8";
    constexpr auto cascadeId="2952dda34e38a08c46269f2937ec3d349f8797cbb1cfca473c83d13f7ea82757";
    a.color=VK_FORMAT_R8G8B8A8_UNORM;
    auto check=[&](VkSampleCountFlagBits n,ScreenPass pass){
        a.ms.rasterizationSamples=n;
        assert(screenPass(a.p)==pass);
    };
    using enum ScreenPass;
    a.pair(vs,ms,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
    unsetenv("NIER_MSAA");check(VK_SAMPLE_COUNT_4_BIT,none);
    for(auto opt:{"","0","04","2","8","40"}){setenv("NIER_MSAA",opt,1);check(VK_SAMPLE_COUNT_4_BIT,none);}
    setenv("NIER_MSAA","4",1);
    check(VK_SAMPLE_COUNT_4_BIT,ScreenPass::projectors);
    VkAttachmentSampleCountInfoNV mixed{};
    mixed.sType=VK_STRUCTURE_TYPE_ATTACHMENT_SAMPLE_COUNT_INFO_NV;
    a.rendering.pNext=&mixed;check(VK_SAMPLE_COUNT_4_BIT,none);a.rendering.pNext=nullptr;
    a.ms.pNext=&mixed;check(VK_SAMPLE_COUNT_4_BIT,none);a.ms.pNext=nullptr;
    a.ms.sampleShadingEnable=true;check(VK_SAMPLE_COUNT_4_BIT,none);a.ms.sampleShadingEnable=false;
    check(VK_SAMPLE_COUNT_8_BIT,ScreenPass::projectors);check(VK_SAMPLE_COUNT_2_BIT,none);
    check(VK_SAMPLE_COUNT_1_BIT,none);
    a.pair(vs,single,a.ia.topology);check(VK_SAMPLE_COUNT_1_BIT,ScreenPass::projectors);check(VK_SAMPLE_COUNT_4_BIT,none);
    a.pair(vs,cascadeId,a.ia.topology);check(VK_SAMPLE_COUNT_1_BIT,ScreenPass::cascade);check(VK_SAMPLE_COUNT_4_BIT,none);
    unsetenv("NIER_MSAA");
}
int main(int argc,char** argv){
    unsetenv("NIER_PARTICLES_EXT");unsetenv("NIER_MSAA");unsetenv("NIER_FSR");
    assert(!requested4x() && Particles::extension()==2);
    for(auto option:{"0","01","3",""}){
        setenv("NIER_PARTICLES_EXT",option,1);
        assert(!Particles::extension());
    }
    setenv("NIER_PARTICLES_EXT","1",1);assert(Particles::extension()==1);
    setenv("NIER_PARTICLES_EXT","2",1);assert(Particles::extension()==2);
    puts("PASS particle extension default, opt-outs and invalid options");
    if(argc!=3 || !*argv[1])return 0;
    fs::path out=argv[2];
    Pipeline a(argv[1]);
    for(unsigned j=0;j<3;++j) {
        auto& e=Particles::extended[j];
        a.pair(e.vs,j==2?Particles::effects[1].fs:Particles::extended[0].fs,e.topology);
        if(j) {
            auto words=a.data[1];
            assert(dxvk::nier::surface::simplify(words,0,true)==0x10000u);
            a.assign(1,std::move(words));
            assert(digest(a.m[1].pCode,a.m[1].codeSize).data()==e.fs);
            save(out/("alias"+std::to_string(j)+".spv"),a.data[1]);
        }
        unsetenv("NIER_PARTICLES_EXT");assert(a.passes());
        for(auto opt:{"0","1","02","3",""}){setenv("NIER_PARTICLES_EXT",opt,1);assert(!a.passes());}
        setenv("NIER_PARTICLES_EXT","2",1);
        Particles s;assert(s.prepare(a.p) && s.model.pStages[1].pNext==&a.m[1]);
        assert(digest(s.code.data(),s.code.size()*4).data()==std::string_view(
            "c1485054136acc6c8874764cfe15e7fb5652a581eb6f4133b0bd36d6e42f3649"));
        save(out/"clip-list.spv",s.code);
        a.verify4x();
        a.z.depthWriteEnable=true;assert(!a.passes());a.z.depthWriteEnable=false;
        a.z.stencilTestEnable=true;assert(!a.passes());a.z.stencilTestEnable=false;
        a.data[1][2]^=1;assert(!a.passes());a.data[1][2]^=1;
        a.data[0][2]^=1;assert(!a.passes());a.data[0][2]^=1;
        a.ia.topology=j==2?VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST:VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        assert(!a.passes());
    }
    puts("PASS exact Flooded pair and both aliases, late fog reads unchanged, 4x admission and rejection");
    projectors(a);
    puts("PASS original projector hashes, opted and disabled 4x, 1x/2x/8x controls");
}
