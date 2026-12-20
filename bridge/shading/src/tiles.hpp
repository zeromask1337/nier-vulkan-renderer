// Conservative deployment scope. Keep the prior short-loop transform on other drivers.
#include "tile_words.inc"
bool tiles=false;
constexpr const char* tileHash="a33d09e8c29e104d8a374199e856aa56e4666e9de448575353bf247ec65d707b";
bool supportsTiles(VkPhysicalDevice gpu) {
    auto mode=getenv("NIER_TILES");
    if(!mode || strcmp(mode,"1"))return false;
    auto get=(PFN_vkGetPhysicalDeviceProperties2)next_i(inst,"vkGetPhysicalDeviceProperties2");
    if(!get)return false;
    VkPhysicalDeviceSubgroupProperties sub{};
    sub.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    VkPhysicalDeviceFloatControlsProperties fp{};
    fp.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES;
    fp.pNext=&sub;
    VkPhysicalDeviceProperties2 props{};
    props.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    props.pNext=&fp;
    get(gpu,&props);
    auto &p=props.properties;
    constexpr uint32_t ops=VK_SUBGROUP_FEATURE_ARITHMETIC_BIT|VK_SUBGROUP_FEATURE_BASIC_BIT;
    bool ok=p.vendorID==0x10de && p.deviceID==0x17c8 &&
        p.driverVersion==((580u<<22)|(196u<<14)|(11u<<6)) &&
        p.apiVersion>=VK_API_VERSION_1_2 && fp.shaderSignedZeroInfNanPreserveFloat32 &&
        (sub.supportedStages&VK_SHADER_STAGE_COMPUTE_BIT) && (sub.supportedOperations&ops)==ops &&
        sub.subgroupSize==32 && p.limits.maxComputeWorkGroupInvocations>=576 &&
        scan::hash(tileWords,sizeof(tileWords)/4)==tileHash;
    if(!ok)std::fprintf(stderr,"NieR tiles unavailable on device %04x driver %08x, keeping short loop.\n",p.deviceID,p.driverVersion);
    return ok;
}
