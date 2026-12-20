// Optional local fixtures: distortion vertex.spv fragment.spv rewritten.spv
#include "distortion.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>

using Words=std::vector<uint32_t>;
static Words readShader(const char* path) {
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    auto n=input.tellg();
    if(!input || n<24 || n>1024*1024 || n%4)return {};
    Words words(n/4);
    input.seekg(0);
    if(!input.read(reinterpret_cast<char*>(words.data()),n))return {};
    return words;
}

int main(int argc,char** argv) {
    namespace ui=nvr::distortion;
    Words output{42},bad{spv::MagicNumber,spv::Version,0,1,0,0};
    assert(!ui::apply({},output) && !ui::apply(bad,output));
    bad.back()=UINT32_MAX;
    assert(!ui::apply(bad,output) && output==Words{42});
    if(argc==1)return 0;
    if(argc!=4)return 1;
    Words vs=readShader(argv[1]),fs=readShader(argv[2]);
    if(vs.empty() || fs.empty())return 2;
    VkShaderModuleCreateInfo modules[2]{};
    VkPipelineShaderStageCreateInfo stages[2]{};
    for(unsigned i=0;i<2;++i) {
        auto& code=i?fs:vs;
        modules[i].sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        modules[i].pCode=code.data();
        modules[i].codeSize=code.size()*4;
        stages[i].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].pNext=&modules[i];
        stages[i].pName="main";
        stages[i].stage=i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
    }
    VkFormat format=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount=1;
    rendering.pColorAttachmentFormats=&format;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkDynamicState state=VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT;
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.dynamicStateCount=1;
    dynamic.pDynamicStates=&state;
    VkPipelineRasterizationStateCreateInfo raster{};
    VkPipelineColorBlendAttachmentState color{};
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.attachmentCount=1;
    blend.pAttachments=&color;
    VkGraphicsPipelineCreateInfo p{};
    p.layout=reinterpret_cast<VkPipelineLayout>(1);
    p.pNext=&rendering;
    p.stageCount=2;
    p.pStages=stages;
    p.pMultisampleState=&ms;
    p.pInputAssemblyState=&ia;
    p.pDynamicState=&dynamic;
    p.pRasterizationState=&raster;
    p.pColorBlendState=&blend;
    if(!ui::prepare(p,output))return 3;
    const auto exact=output;
    assert(exact.size()==fs.size()+10 && exact[3]==fs[3]+2);
    assert(!ui::apply(exact,output) && !ui::apply(vs,output));
    auto reject=[&](auto& field,auto value) {
        auto original=field;
        field=value;
        assert(!ui::prepare(p,output) && output==exact);
        field=original;
    };
    reject(ia.topology,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
    reject(state,VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY);
    reject(state,VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT);
    reject(ms.rasterizationSamples,VK_SAMPLE_COUNT_2_BIT);
    reject(format,VK_FORMAT_R8G8B8A8_UNORM);
    reject(rendering.colorAttachmentCount,2u);
    reject(stages[1].stage,VK_SHADER_STAGE_VERTEX_BIT);
    reject(modules[1].codeSize,modules[1].codeSize-1);
    reject(modules[0].pCode,nullptr);
    unsigned mutations=0;
    for(size_t p=5;p<fs.size();p+=fs[p]>>16) {
        const auto op=spv::Op(fs[p]&spv::OpCodeMask);
        if(op!=spv::OpEntryPoint && op!=spv::OpDecorate && op!=spv::OpTypeVector &&
           op!=spv::OpVariable && op!=spv::OpAccessChain && op!=spv::OpLoad &&
           op!=spv::OpExtInst && op!=spv::OpFNegate && op!=spv::OpConstant)continue;
        for(unsigned j=0;j<(fs[p]>>16);++j) {
            auto saved=fs[p+j];
            fs[p+j]=UINT32_MAX;
            assert(!ui::apply(fs,output) && output==exact);
            fs[p+j]=saved;
            ++mutations;
        }
    }
    std::ofstream file(argv[3],std::ios::binary|std::ios::trunc);
    if(!file.write(reinterpret_cast<const char*>(output.data()),output.size()*4))return 4;
    std::printf("PASS distortion pipeline, unchanged fallback and %u SPIR-V mutations\n",mutations);
}
