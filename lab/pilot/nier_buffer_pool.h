#pragma once
#include <array>
#include <memory>
#include <mutex>
#include <vector>
#include <cstdint>
#include <cstring>

namespace dxvk::nier {
// A device owns this cache. Hold no COM references. Each logical resource
// keeps its own private data, bounds, mapping state and lifetime. Only the
// immutable bytes and the read-only Vulkan allocation may be shared.
using StaticBytes = std::shared_ptr<const std::vector<uint8_t>>;
inline StaticBytes snapshot(const void* src, uint32_t size) {
    auto p = static_cast<const uint8_t*>(src);
    return std::make_shared<const std::vector<uint8_t>>(p,p+size);
}

template<typename Handle, size_t limit = 160ull<<20, size_t slots = 48>
class BufferPool {
public:
    using Key = std::array<uint32_t,3>; // width, binding, structure stride
    struct Value { StaticBytes bytes; Handle buffer{}; };
    static_assert(limit>0 && slots>0);
    // This GPU also exposes a small mapped BAR as a local heap. An
    // immutable unmapped vertex/index buffer uses ordinary local VRAM.
    // Require headroom on every eligible unmapped local heap.
    template<typename Memory, typename Properties>
    static bool hasSpace(const Memory& info, const Properties& props,
                         uint32_t localFlag, uint32_t device, uint32_t host) {
        bool local=false;
        for(uint32_t i=0;i<props.memoryTypeCount;i++) {
            const auto& type=props.memoryTypes[i];
            if((type.propertyFlags & (device|host))!=device) continue;
            if(type.heapIndex>=info.heapCount)return false;
            const auto& h=info.heaps[type.heapIndex];
            if(!(h.heapFlags&localFlag))return false;
            local=true;
            const auto safety=768ull<<20;
            if(h.memoryBudget<safety+limit || h.memoryAllocated>h.memoryBudget-safety)return false;
        }
        return local;
    }

    // The animation stream can follow a position stream of the same
    // vertex count. Length is admission evidence only. Reuse still requires
    // identical binding, descriptor guard and a full byte comparison.
    static constexpr uint32_t companionParent(uint32_t size) {
        return size>=(16u<<20) && size<=(32u<<20) && size%16==0 && size%28 &&
               size/16*28<=(32u<<20) ? size/16*28 : 0u;
    }

    bool hasParent(Key key) {
        if (!(key[0]=companionParent(key[0])))return false;
        std::lock_guard lock(mutex);
        for (auto& e:entries)
            if (e.key==key && e.data.bytes)return true;
        return false;
    }

    // Only keep one version for a size and layout. Two resources with
    // different contents but the same key simply evict one another.
    Value find(Key key, const void* src) {
        if(!src || !key[0])return {};
        Value v;
        {
            std::lock_guard lock(mutex);
            for(auto& e:entries)if(e.key==key && e.data.bytes) {
                v=e.data;
                break;
            }
        }
        // Keep the large read outside the mutex, even when two loaders
        // race to publish. The copied handles retain this exact version.
        if(!v.bytes || std::memcmp(v.bytes->data(),src,key[0])!=0)return {};
        {
            std::lock_guard lock(mutex);
            for(auto& e:entries)if(e.data.bytes==v.bytes){e.age=++age;break;}
        }
        return v;
    }

    void put(Key key,Value value,bool extra=false) {
        if(!value.buffer || !value.bytes || !key[0] || key[0]>limit ||
           value.bytes->size()!=key[0])return;
        // Release potentially final Vulkan references after unlocking.
        std::array<Value,slots> out{};
        size_t used=0;
        std::lock_guard lock(mutex);
        auto evict=[&](Entry& e) {
            total-=e.key[0];
            out[used++]=std::move(e.data);
            e=Entry{};
        };
        Entry* next=nullptr;
        for(auto& e:entries) {
            if(e.key==key && e.data.bytes){ evict(e);next=&e;break; }
            if(!next && !e.data.bytes)next=&e;
        }
        // A companion is opportunistic. Never let it displace a main
        // stream even when the table fills in a different order.
        if (extra && (!next || total>limit-key[0]))return;
        while(!next || total>limit-key[0]) {
            Entry* oldest=nullptr;
            for(auto& e:entries)if(e.data.bytes && (!oldest || e.extra>oldest->extra || (e.extra==oldest->extra && e.age<oldest->age)))oldest=&e;
            if(!oldest)return;
            evict(*oldest); next=oldest;
        }
        *next=Entry{key,std::move(value),++age,extra};
        total+=key[0];
    }
    void clear() {
        decltype(entries) release{};
        std::lock_guard lock(mutex);
        entries.swap(release);
        total=0;
    }
private:
    struct Entry { Key key{}; Value data{}; uint64_t age=0; bool extra=false; };
    std::mutex mutex;
    std::array<Entry,slots> entries{};
    size_t total=0;
    uint64_t age=0;
};
}
