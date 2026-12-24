#pragma once
#include <array>
#include <atomic>
#include <deque>
#include <cstdint>

namespace nvr {
// One writer under the owning table lock. Immutable links and stable nodes
// allow unrelated keys to be read during insertions. Vulkan synchronizes
// replacement of a particular handle with its use. Reset at device teardown.
template<class Key,class Value,unsigned Bits=12> class Published {
    struct Node {Key key;Node* next;Value value{};};
    std::array<std::atomic<Node*>,1u<<Bits> heads{};
    std::deque<Node> nodes;
    static size_t index(Key key){return uint64_t(uintptr_t(key))*11400714819323198485ull>>(64-Bits);}
public:
    Value* find(Key key) const {
        auto p=heads[index(key)].load(std::memory_order_acquire);
        for(;p;p=p->next)if(p->key==key)return &p->value;
        return nullptr;
    }
    Value& operator[](Key key){
        if(auto p=find(key))return *p;
        auto& head=heads[index(key)];
        auto& n=nodes.emplace_back();
        n.key=key;n.next=head.load(std::memory_order_relaxed);
        head.store(&n,std::memory_order_release);
        return n.value;
    }
    void clear(){for(auto& head:heads)head=nullptr;nodes.clear();}
};
}
