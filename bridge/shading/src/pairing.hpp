#pragma once
#include <mutex>
#include <unordered_map>
#include <vulkan/vulkan.h>

namespace probes {

// The shipping DXVK build records the game on one immediate-context stream.
// Shader compilation may be concurrent. Pipeline creation alone must never
// change the buffer layout: a matched dispatch must run before any fast reader.
// Always expose the ordinary pipeline handle, including to other Vulkan layers.
class Pairing {
public:
    enum class State { waiting, compact, standard };
    struct Pair { VkPipeline fast; VkPipelineBindPoint point; };
private:
    mutable std::mutex guard;
    std::unordered_map<VkPipeline,Pair> entries;
    State state = State::waiting;
    size_t readers = 0;
    uint64_t writes = 0;
    uint64_t reads = 0;
public:
    bool remember(VkPipeline key,VkPipeline fast,VkPipelineBindPoint point) noexcept {
        if (!key || !fast || key==fast) return false;
        try {
            std::lock_guard lock(guard);
            if (state==State::standard || !entries.emplace(key,Pair{fast,point}).second)
                return false;
            if (point==VK_PIPELINE_BIND_POINT_GRAPHICS) ++readers;
            return true;
        } catch (...) { return false; }
    }

    // Before the first dispatch, failure of either half disables both halves.
    // Once a packed buffer is in flight a legacy reader is never a fallback.
    bool keepStandard() {
        std::lock_guard lock(guard);
        if (state==State::compact) return false;
        state=State::standard;
        return true;
    }

    VkPipeline select(VkPipeline key,VkPipelineBindPoint point) {
        std::lock_guard lock(guard);
        if (state==State::standard) return key;
        auto it=entries.find(key);
        if (it==entries.end() || it->second.point!=point) return key;
        if (point==VK_PIPELINE_BIND_POINT_COMPUTE) {
            // A writer compiled before the graphics variants may be used for
            // an unrelated loading screen. Commit only when both sides exist.
            if (!readers && state==State::waiting) return key;
            state=State::compact;
            ++writes;
        } else {
            if (state!=State::compact) return key;
            ++reads;
        }
        return it->second.fast;
    }

    VkPipeline remove(VkPipeline key) {
        std::lock_guard lock(guard);
        auto it=entries.find(key);
        if (it==entries.end()) return VK_NULL_HANDLE;
        auto entry=it->second;
        if (entry.point==VK_PIPELINE_BIND_POINT_GRAPHICS) --readers;
        entries.erase(it);
        return entry.fast;
    }

    struct Stats { State state; size_t readers; uint64_t writes,reads; };
    Stats stats() const {
        std::lock_guard lock(guard);
        return {state,readers,writes,reads};
    }
    template<class Destroy> void reset(Destroy destroy) {
        decltype(entries) pending;
        {
            std::lock_guard lock(guard);
            entries.swap(pending);
            state=State::waiting;
            readers=writes=reads=0;
        }
        for (auto& it:pending) destroy(it.second.fast);
    }
};
}
