#pragma once
#include <array>
#include <cstring>
#include <span>
#include <vulkan/vulkan.h>
#include "material.hpp"
#include "shaders.hpp"

namespace nvr {
// The two shadow casters retain their original texture coordinates, sampler,
// alpha threshold and helper invocations. There is no color attachment here.
// Each fingerprint also fixes the set, binding and push constant layout.
inline std::span<const uint32_t> shadowCoverage(const VkGraphicsPipelineCreateInfo& p) noexcept {
    const auto* ms=p.pMultisampleState;
    if(p.renderPass || p.subpass || !p.layout || p.flags || !p.pStages ||
       p.stageCount!=2 || !p.pNext || !p.pDepthStencilState || !p.pRasterizationState ||
       p.pRasterizationState->rasterizerDiscardEnable ||
       p.pStages[0].stage!=VK_SHADER_STAGE_VERTEX_BIT ||
       !ms || ms->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT ||
       ms->sampleShadingEnable || ms->alphaToCoverageEnable || ms->alphaToOneEnable ||
       (p.pColorBlendState && p.pColorBlendState->attachmentCount)) return {};
    auto* r=static_cast<const VkPipelineRenderingCreateInfo*>(p.pNext);
    if(r->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO || r->pNext ||
       r->viewMask || r->colorAttachmentCount || r->depthAttachmentFormat!=VK_FORMAT_D32_SFLOAT ||
       r->stencilAttachmentFormat!=VK_FORMAT_UNDEFINED) return {};
    const auto& fs=p.pStages[1];
    if(fs.stage!=VK_SHADER_STAGE_FRAGMENT_BIT || fs.module || !fs.pNext || fs.flags ||
       !fs.pName || std::strcmp(fs.pName,"main") ||
       (fs.pSpecializationInfo && fs.pSpecializationInfo->mapEntryCount)) return {};
    auto* m=static_cast<const VkShaderModuleCreateInfo*>(fs.pNext);
    if(m->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || m->pNext || m->flags ||
       !m->pCode || !m->codeSize || m->codeSize%4) return {};
    const auto id=digest(m->pCode,m->codeSize);
    const std::string_view key(id.data());
    if(key=="8315bb9ae1e13d7afc88157c063e1d90a784bcb5b3b9c5e6d0b0ea0e38ab2d53")
        return shaders::cutout;
    if(key=="da9a75f911df0312df4fd96b98193bcd981d7b4edffad5f6cb80085a7ea98077")
        return shaders::cutout_skin;
    return {};
}
} // namespace nvr
