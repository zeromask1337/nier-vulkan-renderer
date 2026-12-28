// This C++20 translation unit shares the exact post-link shader editors
// with the native renderer. DXVK owns and retires the alternate pipeline.
#define NVR_SPRITE_BRIDGE
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "particles.hpp"
#include "sprite_shader.hpp"
#include "../d3d11/nier_sprite_batch.h"

namespace dxvk::nier_sprite {
VkPipeline compile(VkDevice device, PFN_vkCreateGraphicsPipelines create,
                   PFN_vkDestroyPipeline destroy, const VkGraphicsPipelineCreateInfo& original) noexcept try {
  nvr::Particles paired;
  if(!paired.prepare(original,false))return VK_NULL_HANDLE;
  const auto* ia=original.pInputAssemblyState;
  const auto* in=original.pVertexInputState;
  const auto* dy=original.pDynamicState;
  if(!in || in->pNext || !ia->primitiveRestartEnable || ia->topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP ||
     !dy || !dy->pDynamicStates || !in->pVertexAttributeDescriptions || !in->pVertexBindingDescriptions ||
     !in->vertexAttributeDescriptionCount || in->vertexAttributeDescriptionCount>=16 ||
     !in->vertexBindingDescriptionCount || in->vertexBindingDescriptionCount>Quad::maxStreams)
    return VK_NULL_HANDLE;
  bool strides=false;
  for(uint32_t i=0;i<dy->dynamicStateCount;++i) {
    auto state=dy->pDynamicStates[i];
    if(state==VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE)strides=true;
    if(state==VK_DYNAMIC_STATE_VERTEX_INPUT_EXT || state==VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY ||
       state==VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE)return VK_NULL_HANDLE;
  }
  if(!strides)return VK_NULL_HANDLE;
  VkPipelineVertexInputStateCreateInfo inputs=*in;
  std::array<VkVertexInputAttributeDescription,16> attrs{};
  std::array<VkVertexInputBindingDescription,Quad::maxStreams+1> bindings{};
  for(uint32_t i=0;i<in->vertexBindingDescriptionCount;++i){
    const auto& b=in->pVertexBindingDescriptions[i];
    if(b.binding>=Quad::maxStreams || b.inputRate!=VK_VERTEX_INPUT_RATE_VERTEX)return VK_NULL_HANDLE;
    bindings[i]=b;
  }
  for(uint32_t i=0;i<in->vertexAttributeDescriptionCount;++i){
    if(in->pVertexAttributeDescriptions[i].location==nvr::sprite_shader::location)return VK_NULL_HANDLE;
    attrs[i]=in->pVertexAttributeDescriptions[i];
  }
  attrs[inputs.vertexAttributeDescriptionCount++]={nvr::sprite_shader::location,Quad::maxStreams,VK_FORMAT_R32_UINT,0};
  bindings[inputs.vertexBindingDescriptionCount++]={Quad::maxStreams,4,VK_VERTEX_INPUT_RATE_VERTEX};
  inputs.pVertexAttributeDescriptions=attrs.data();
  inputs.pVertexBindingDescriptions=bindings.data();
  auto pixel=*static_cast<const VkShaderModuleCreateInfo*>(paired.model.pStages[1].pNext);
  std::vector<uint32_t> vs,fs;
  if(!nvr::sprite_shader::rewrite(paired.code,{pixel.pCode,pixel.codeSize/4},vs,fs))
    return VK_NULL_HANDLE;
  paired.module.pCode=vs.data();paired.module.codeSize=4*vs.size();
  pixel.pCode=fs.data();pixel.codeSize=4*fs.size();
  paired.stages[1].pNext=&pixel;
  paired.model.pVertexInputState=&inputs;
  VkPipeline result{};
  if(create(device,VK_NULL_HANDLE,1,&paired.model,nullptr,&result)==VK_SUCCESS)return result;
  if(result)destroy(device,result,nullptr);
  return VK_NULL_HANDLE;
} catch(...) {return VK_NULL_HANDLE;}
}
