"""Run device-free sanitizer mocks against the staged, patched DXVK source."""
import os,subprocess as sp,sys,tempfile
from pathlib import Path
from hashlib import sha1, sha256
from validate_spv import validate_pair
src=Path(sys.argv[1]).resolve()/'src/dxvk'
tests=Path(__file__).parent.resolve()

def fog_replay(exe, tmp):
    dump, linked = (os.environ.get('NVR_TEST_FOG_'+key) for key in ('DUMP','LINKED'))
    if not dump and not linked:
        return
    assert dump and linked
    shader = (src/'../d3d11/d3d11_shader.cpp').read_text()
    for name, dxbc, raw, original, expected in (
        ('fs.55b0f1a631e8076299edbcd0c0e65dde', '824049aa2438358ac40313f17b4b43a183d06ebd',
         '84bc86e1d2bfc99b1e8834b495382acccd445aed48ea28ee5129572024860b4a',
         'abd16ed83a5072879883d3c0ecc67833f567236202c5015f1a75c18b8de99ff7',
         'f45ef52a6e697af7e7995679d9e68213d573dbdd154d401f8b27cea62b94f18f'),
        ('fs.1915f65b50d6e74a2995c31dc4cbbf60', 'b8ee7808482be74debba6b082e50dec2a7161925',
         '8491cd3b313ea6358d5c9370cca0303683c08d8cb8ba040872e6b879aee33358',
         'cbadcbe07e739cec27fcce2db705ccf206374a9c18d764a508e7aba04ca65832',
         '8edb58cd5892472b6a626f5e66b6ac13a1577a6b03277525ced24137435daa3d')):
        assert name in shader and dxbc in shader
        blob = (Path(dump)/(name+'.dxbc')).read_bytes()
        assert blob[:4] == b'DXBC' and blob[4:20].hex() == name[3:] and sha1(blob).hexdigest() == dxbc
        assert b'g_FogLUTSampler\0' in blob
        for path, digest in ((Path(dump)/(name+'.spv'), raw), (Path(linked)/(original+'.spv'), original)):
            assert sha256(path.read_bytes()).hexdigest() == digest
            dst = tmp / 'alias.spv'
            sp.run([exe,'--fog',path,dst], check=True)
            result = sha256(dst.read_bytes()).hexdigest()
            if digest == original:
                assert result == expected
            for module in (path, dst):
                validate_pair(module, tmp / "effect12.spv")
            print('PASS fog', name, digest, '->', result, '0x10000 Vulkan 1.2/1.3')
    sp.run([exe,'--fog',Path(dump)/'fs.75668fce923df1e3de39163831d7b588.spv'], check=True)
    print('PASS non-aliased d23ca03f unchanged')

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
    extract('dxvk_context.cpp','  void DxvkContext::draw(\n','  void DxvkContext::learnDistance4()', 'dispatch')
    extract('dxvk_context.cpp','  bool DxvkContext::drawNierFilter(', '  void DxvkContext::drawIndirect(', 'filter_draw')
    extract('dxvk_context.cpp','              m_shadowSeamless = ', '              // An unset', 'seamless')
    extract('dxvk_context.cpp','      m_nierFrame++;', '#ifdef NIER_RESOLVE_LAB', 'count_frame')
    extract('dxvk_context.cpp','    if (m_shadowSeamless) logShadowSeamless();', '    if (m_slice.frames)', 'destroy')
    extract('dxvk_cmdlist.cpp','    m_nvrJoin = ', '    const auto& graphicsQueue', 'join_options')
    extract('../d3d11/d3d11_context.cpp','    const bool volume=m_atlasPair', '    if (!m_plan && !volume', 'volume')
    extract('../d3d11/d3d11_context.cpp','        auto ext=nvr30::sliceExtension(', '        m_lighting=7;', 'atlas_options')
    extract('dxvk_context.cpp','              m_slice.ext=nvr30::sliceExtension(', '              m_foldClears =', 'slice_options')
    extract('dxvk_context.h','    template<typename Cmd>\n    void drawEffectFog(', '    void drawLit(', 'fog_draw')
    extract('../d3d11/d3d11_shader.cpp','    static bool rewrite(std::vector<uint32_t>& words)', '    SpirvCodeBuffer getCode(', 'fog_rewrite')
    extract('../d3d11/d3d11_context.cpp','        m_effectFog = ', '\n', 'fog_enabled')
    # Shader creation and immediate submission must agree on the opt-out.
    option = (tmp/'fog_enabled.inc').read_text().split(' = ')[1].rstrip(';')
    assert option == 'env::getEnvVar("NIER_EFFECT_FOG_ALIAS") != "0"'
    assert option in (src/'../d3d11/d3d11_shader.cpp').read_text()
    extract('../d3d11/d3d11_context.cpp','::tryEffectFog(', '  template<typename ContextType>', 'fog_gate')
    fog_gate=tmp/'fog_gate.inc'
    fog_gate.write_text('bool '+fog_gate.read_text()[2:])
    extract('dxvk_context.cpp','  nvr30::Identity DxvkContext::seedIdentity(', '  void DxvkContext::seedDraw(', 'seed_identity')
    extract('dxvk_context.h','    struct NierFootprint {', '    NierFootprint m_crop', 'footprint')
    extract('dxvk_context.h','    struct DistancePass {', '    bool prepareDistance4();', 'camera_state')
    extract('dxvk_context.h','    void planDistance4(', '    void windDraw(', 'camera_plan')
    extract('dxvk_context.cpp','  void DxvkContext::learnDistance4()', '  // Optional lower-resolution volumetric integration.', 'camera_begin')
    extract('dxvk_context.cpp','    // Only the immediate thread can publish a plan,','    // Check whether the given resolve modes', 'camera_resolve')
    extract('dxvk_context.cpp','    const bool distance = !format && dstFormat', '    // Specialization ID 2', 'camera_encoder')
    extract('dxvk_device.cpp','  bool DxvkDevice::nierMsaa4()', '  DxvkDevice::~DxvkDevice()', 'msaa_device')
    extract('dxvk_graphics_state.h','  class DxvkMsInfo {','  class DxvkOmInfo {','desert_ms')
    extract('dxvk_graphics_state.h','  class DxvkRtInfo {','  class DxvkOmAttachmentBlend {','desert_rt')
    extract('dxvk_graphics.cpp','  static bool nierDesertPipeline(', '  bool DxvkGraphicsPipeline::canCreateBasePipeline(', 'desert')
    extract('dxvk_graphics.cpp','        if (nierVertexEnabled(m_device) && nierDesertPipeline(', '        bool canUseDynamicMultisampleState =', 'desert_gate')
    extract('../d3d11/d3d11_shader.cpp','    std::string debugName() override {return source->debugName()', '\n  };', 'light_name')
    device=tmp/'msaa_device.inc'
    device.write_text(device.read_text().replace('DxvkDevice::',''))
    extract('../d3d11/d3d11_context.h','    struct Distance4Ticket {', '    void recordDistance4();', 'camera_ticket')
    extract('../d3d11/d3d11_util.h','  struct D3D11BindingMask {','  template<typename T>', 'camera_mask')
    extract('../d3d11/d3d11_context.cpp','::ApplyDirtyShaderResources(', '  template<typename ContextType>', 'camera_dirty')
    dirty=tmp/'camera_dirty.inc'
    dirty.write_text("void "+dirty.read_text()[2:])
    extract('../d3d11/d3d11_context.cpp','::recordDistance4() {', '  template<typename ContextType>', 'camera_record')
    record=tmp/'camera_record.inc'
    record.write_text("void "+record.read_text()[2:].replace("nierTrackQueue", "DxvkContext::nierTrackQueue"))
    extract('../d3d11/d3d11_context.cpp','          auto plan = std::move(m_r07);', '\n        }', 'camera_publish')
    for test in ('bridge33_distance','bridge33_desert','shadow_seamless','bridge30','bridge30_mock','bridge30_wind','bridge30_seed','bridge32_shadow'):
        sp.run([os.environ.get('CXX','g++'),'-std=c++20','-O1','-g','-fno-omit-frame-pointer',
            '-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-I'+str(tmp),'-I'+str(src),'-I'+str(src/'../../include/vulkan/include'),
            '-I'+str(src/'../../include/spirv/include'),tests/(test+'.cpp'),'-o',tmp/test],check=True)
        args=sys.argv[2:3] if test=='bridge30_wind' else sys.argv[3:4] if test=='bridge30_mock' else []
        if test=='bridge33_desert':
            for mode, ext in (('full',''),('full','0'),('full','1'),('full','2'),('full','3'),('solid','2'),('off','2')):
                sp.run([tmp/test],env=dict(os.environ, NIER_SHADING=mode, NIER_SHADING_EXT=ext),check=True)
            print('PASS Desert complete pipeline selection and GPL controls')
            continue
        sp.run([tmp/test,*args],check=True)
        if test=='bridge30_mock':
            fog_replay(tmp/test, tmp)
    sp.run(['glslangValidator','-V','--target-env','vulkan1.2','-o',tmp/'wind.spv',tests/'../bridge/src/wind.comp'],check=True)
    for version in ('vulkan1.2','vulkan1.3'):
        sp.run(['spirv-val','--target-env',version,tmp/'wind.spv'],check=True)
        print('PASS wind SPIR-V',version)
