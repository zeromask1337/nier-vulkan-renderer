"""Run device-free sanitizer mocks against the staged, patched DXVK source."""
import os,subprocess as sp,sys,tempfile
from pathlib import Path
src=Path(sys.argv[1]).resolve()/'src/dxvk'
tests=Path(__file__).parent.resolve()
with tempfile.TemporaryDirectory() as root:
    tmp=Path(root)
    def extract(file,start,end,out):
        s=(src/file).read_text()
        i=s.index(start)
        j=s.index(end,i)
        (tmp/(out+'.inc')).write_text(s[i:j].replace('DxvkContext::',''))
    extract('dxvk_context.h','    struct ShadowCache {','    uint64_t m_passEpoch','shadow')
    extract('dxvk_context.cpp','  void DxvkContext::atlasReject(','  void DxvkContext::atlasConsumer(','begin')
    extract('dxvk_context.cpp','  void DxvkContext::atlasConsumer(','  void DxvkContext::drawIndexed(','consumer')
    extract('nvr_wind.h','    void convert(','\n  };','convert')
    extract('dxvk_context.cpp','    imageView->image()->nierInvalidate();\n    auto& a=m_slice;', '    for (auto& entry : m_deferredClears)', 'witness')
    extract('dxvk_context.cpp','    const auto& zView=framebufferInfo.getDepthTarget().view;', '    ++m_passEpoch;', 'fold')
    extract('dxvk_context.cpp','    if (partial && m_slice.clear)', '    if (lateClearCount)', 'clear')
    extract('dxvk_context.cpp','        if (unlikely(m_slice.active!=15', '      }\n      if (count == 1u)', 'omit')
    extract('dxvk_context.cpp','  void DxvkContext::windDraw(', '  void DxvkContext::atlasLog(', 'wind')
    extract('../d3d11/d3d11_context.cpp','        if (unlikely(ctx->hasSeedFilter()))', '      });', 'weld')
    extract('../d3d11/d3d11_context.cpp','::tryWind(', '  template<typename ContextType>', 'gate')
    gate=tmp/'gate.inc'
    gate.write_text("bool "+gate.read_text()[2:])
    extract('../d3d11/d3d11_context.h','    struct DepthPrefix {','    std::shared_ptr<DepthPrefix> m_prefix;', 'prefix')
    extract('../d3d11/nier_geometry.h','  template<class Draw>\n  struct SecondarySeeds', '  // Preserve native MSAA', 'secondary')
    extract('dxvk_context.h','    void setSeedFilter(', '    bool seedDuplicate(', 'filter')
    extract('dxvk_cs.h','  constexpr static size_t DxvkCsChunkSize','  /**\n   * \\brief Chunk pool','chunk')
    extract('dxvk_cs.cpp','  DxvkCsChunk::DxvkCsChunk()', '  DxvkCsChunkPool::DxvkCsChunkPool()', 'chunk_impl')
    extract('../d3d11/d3d11_context.cpp','      [] (DxvkContext* ctx,VkDrawIndexedIndirectCommand* draws,size_t count)', ');\n\n    recordOriginal', 'indexed')
    extract('../d3d11/d3d11_context.cpp','        if (unlikely(bool(m_plan))) {', '        m_seedCandidate=false;', 'immediate')
    extract('../d3d11/d3d11_context.cpp','    auto displayStrip = [&] {', '    if (m_sceneCopy && displayStrip()', 'screen')
    extract('../d3d11/nier_geometry.h','  enum class Shape :','\n}', 'shapes')
    extract('../d3d11/d3d11_context.cpp','    if (m_csDataType == D3D11CmdType::DrawIndexed && m_litBatch==variant)', '\n  }', 'batch')
    extract('../d3d11/d3d11_context.h','    void recordOriginal(', '    bool m_seedCandidate=', 'original')
    extract('../d3d11/d3d11_context.h','    template<typename M, bool AllowFlush = true, typename Cmd>\n    void EmitCsCmd(', '    void FlushCsChunk(', 'emit')
    extract('../d3d11/d3d11_context.cpp','    if (m_plan && (aspectMask&VK_IMAGE_ASPECT_DEPTH_BIT)', '    if (m_depth.pending && dsv', 'depth_clear')
    extract('../d3d11/d3d11_context.cpp','        m_seedOnce=','        m_seedExt =','options')
    extract('dxvk_context.cpp','env::getEnvVar("NIER_WIND_QUERY")',' &&','wind_enabled')
    extract('dxvk_context.h','    struct NierFilter {','    bool drawNierFilter(', 'filter_state')
    extract('dxvk_context.cpp','  void DxvkContext::draw(\n','  // Keep the existing depth', 'dispatch')
    extract('dxvk_context.cpp','  bool DxvkContext::drawNierFilter(', '  void DxvkContext::drawIndirect(', 'filter_draw')
    extract('dxvk_context.cpp','              m_shadowSeamless = ', '              // An unset', 'seamless')
    extract('dxvk_context.cpp','      m_nierFrame++;', '#ifdef NIER_RESOLVE_LAB', 'count_frame')
    extract('dxvk_context.cpp','    if (m_shadowSeamless) logShadowSeamless();', '    if (m_slice.frames)', 'destroy')
    extract('dxvk_cmdlist.cpp','    m_nvrJoin = ', '    const auto& graphicsQueue', 'join_options')
    extract('../d3d11/d3d11_context.cpp','    const bool volume=m_atlasPair', '    if (!m_plan && !volume', 'volume')
    extract('../d3d11/d3d11_context.cpp','        auto ext=nvr30::sliceExtension(', '        m_lighting=7;', 'atlas_options')
    extract('dxvk_context.cpp','              m_slice.ext=nvr30::sliceExtension(', '              m_foldClears =', 'slice_options')
    for test in ('shadow_seamless','bridge30','bridge30_mock','bridge30_wind','bridge30_seed','bridge32_shadow'):
        sp.run([os.environ.get('CXX','g++'),'-std=c++20','-O1','-g','-fno-omit-frame-pointer',
            '-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-I'+str(tmp),'-I'+str(src),'-I'+str(src/'../../include/vulkan/include'),
            tests/(test+'.cpp'),'-o',tmp/test],check=True)
        args=sys.argv[2:3] if test=='bridge30_wind' else sys.argv[3:4] if test=='bridge30_mock' else []
        sp.run([tmp/test,*args],check=True)
    sp.run(['glslangValidator','-V','--target-env','vulkan1.2','-o',tmp/'wind.spv',tests/'../bridge/src/wind.comp'],check=True)
    for version in ('vulkan1.2','vulkan1.3'):
        sp.run(['spirv-val','--target-env',version,tmp/'wind.spv'],check=True)
        print('PASS wind SPIR-V',version)
