// Test-only Vulkan layer for replaying a dual-stream capture. Any mismatch
// between the captured draw sequence and the actual replay invalidates the run.
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>
namespace {
PFN_vkGetInstanceProcAddr next_i;
PFN_vkGetDeviceProcAddr next_d;
VkInstance inst;
#define HOOKS(X) X(CmdDrawIndexed)
#define DECLARE(name) PFN_vk##name real##name;
HOOKS(DECLARE)
#undef DECLARE
struct Entry {
    VkDrawIndexedIndirectCommand cmd;
    uint32_t mask;
};
std::mutex guard;
std::vector<Entry> table;
unsigned cursor, mode, changes, errors;

extern "C" int nvrSectors(unsigned next, const Entry* records, unsigned count,
                          unsigned* seen, unsigned* mismatch) {
    std::lock_guard lock(guard);
    if(records && count) table.assign(records,records+count);
    if(seen) *seen=cursor;
    if(mismatch) *mismatch=errors;
    int result=changes;
    cursor=changes=errors=0;
    mode=next;
    return result;
}

void VKAPI_CALL CmdDrawIndexed(VkCommandBuffer c, unsigned n, unsigned k, unsigned first, int base, unsigned start){
    VkDrawIndexedIndirectCommand draw={n,k,first,base,start};
    {
        std::lock_guard lock(guard);
        if(mode && cursor<table.size()) {
            auto& e=table[cursor++];
            if(std::memcmp(&e.cmd,&draw,sizeof(draw))) ++errors;
            if(!errors && (e.mask & mode)) { ++changes;return; }
        }
    }
    realCmdDrawIndexed(c,n,k,first,base,start);
}
#include "replay_layer.hpp"
