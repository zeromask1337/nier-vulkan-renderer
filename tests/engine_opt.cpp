#include "../bridge/opt/host.hpp"
#include "../bridge/opt/depth.hpp"
#include "../bridge/opt/trampoline.hpp"

#include <cassert>
#include <cstdlib>
#include <fstream>
#include <openssl/sha.h>
#include <string>
#include <vector>

using namespace nvr::opt;

namespace {
// Read the reference file once. Simulate changes to mapped instructions
// separately from the file digest, as an in-process profiler would.
struct Image {
    Digest digest{};
    std::vector<uint8_t> text;
    static constexpr uint32_t textRva = 0x1000;

    explicit Image(const char* exe) {
        if (!exe) {
            // Standalone source checkouts can still exercise the guards.
            for (size_t i = 0; i < digest.size(); ++i)
                assert(std::sscanf(steamSha256 + 2*i, "%2hhx", &digest[i]) == 1);
            text.resize(0x260000);
            for (const auto& site : sites)
                std::memcpy(text.data() + site.rva - textRva, site.expected.data(), site.expected.size());
            return;
        }
        std::ifstream file(exe, std::ios::binary | std::ios::ate);
        assert(file && file.tellg() > 0);
        std::vector<uint8_t> raw(static_cast<size_t>(file.tellg()));
        file.seekg(0);
        assert(file.read(reinterpret_cast<char*>(raw.data()), raw.size()));
        assert(SHA256(raw.data(), raw.size(), digest.data()));
        auto u32 = [&](size_t offset) {
            uint32_t value;
            assert(offset + sizeof(value) <= raw.size());
            std::memcpy(&value, raw.data() + offset, sizeof(value));
            return value;
        };
        const size_t pe = u32(0x3c);
        assert(u32(pe) == 0x4550 && (u32(pe + 4) & 0xffff) == 0x8664);
        assert((u32(pe + 24) & 0xffff) == 0x20b && u32(pe + 24 + 56) == imageSize);
        const size_t section = pe + 24 + (u32(pe + 20) & 0xffff);
        assert(section + 40 <= raw.size() && !std::memcmp(raw.data() + section, ".text\0", 6));
        const size_t start = u32(section + 20), size = u32(section + 16);
        assert(u32(section + 12) == textRva && start == 0x400 && start + size <= raw.size());
        text.assign(raw.begin() + start, raw.begin() + start + size);
        const size_t rdata = section + 40;
        assert(rdata + 40 <= raw.size() && !std::memcmp(raw.data() + rdata, ".rdata", 7));
        const auto rva = u32(rdata + 12);
        assert(depthSlot >= rva && depthSlot + 8 <= rva + u32(rdata + 16));
        const size_t offset = u32(rdata + 20) + depthSlot - rva;
        assert(u32(offset) == 0x40000000 + depthEntry && u32(offset + 4) == 1);
        assert(depthEnd - textRva <= text.size());
        for (auto call : {0x25628bu, 0x25629du})
            assert(!std::memcmp(text.data() + call - textRva, "\xff\x50\x38", 3));
        assert(!std::memcmp(text.data() + 0x2562cd - textRva, "\x41\xff\x92\x70\x01\0\0", 7));
    }

    bool operator()(uint32_t rva, uint8_t* out, size_t count) const {
        if (rva < textRva || rva - textRva + count > text.size()) return false;
        std::memcpy(out, text.data() + (rva - textRva), count);
        return true;
    }
};

void checkHost() {
    Image image(std::getenv("NVR_TEST_EXE"));
    auto read = [&](auto... args) { return image(args...); };
    auto forbidden = [](uint32_t, uint8_t*, size_t) -> bool { std::abort(); };
    Report report;
    report.options.read(L"NIER_FPS=unlimited");
    report.verify(image.digest, imageSize, read);
    assert(std::string_view(report.status) == "verified");
    assert(report.options.requests[0] == Request::absent);
    assert(std::string_view(report.sha256) == steamSha256);
    for (auto check : report.checks) assert(std::string_view(check) == "match");
    int32_t displacement;
    std::memcpy(&displacement, flushCall + 1, sizeof(displacement));
    assert(sites[1].rva + sizeof(flushCall) + displacement == sites[0].rva);

    auto print = [&]() {
        char line[1024];
        assert(!report.format(line, 16, 42));
        assert(report.format(line, sizeof(line), 42));
        std::puts(line);
    };
    print();
    Options off;
    off.read(L"NVR_OPT_STATE_FLUSH=0");
    assert(off.valid() && off.requests[0] == Request::off);
    off.read(L"NVR_OPT_STATE_FLUSH=1");
    assert(!off.valid());
    for (auto value : {L"", L"01", L"true", L"1 ", L"-1", L"1=0", L"2"}) {
        Options bad;
        bad.read(std::wstring(L"NVR_OPT_STATE_FLUSH=") + value);
        assert(!bad.valid() && bad.requests[0] == Request::invalid);
    }
    report.options.read(L"NVR_OPT_UNKNOWN=1");
    report.verify(image.digest, imageSize, read);
    assert(std::string_view(report.status) == "invalid_option");
    print();
    report.options = {};
    report.options.read(L"NVR_OPT_STATE_FLUSH=\"bad\"");
    report.verify(image.digest, imageSize, read);
    print();
    report.options = {};
    report.options.read(L"NVR_OPT_STATE_FLUSH=1");
    report.verify(image.digest, imageSize, read);
    assert(std::string_view(report.status) == "verified" && report.options.requests[0] == Request::on);
    print();

    report.options.read(L"NVR_OPT_DEPTH_COPY=1");
    assert(report.options.valid() && report.options.requests[depthFeature] == Request::on);
    report.depthEnabled = true;
    report.depthCheck = "match";
    print();
    report.depthEnabled = false;
    report.depthCheck = "unchecked";
    report.options.requests[depthFeature] = Request::absent;

    auto different = image.digest;
    different.back() ^= 1;
    report.verify(different, imageSize, forbidden);
    assert(std::string_view(report.status) == "hash_mismatch");
    print();
    report.verify(image.digest, imageSize - 1, forbidden);
    assert(std::string_view(report.status) == "image_mismatch");
    report.verify(image.digest, imageSize, [](auto...) { return false; });
    assert(std::string_view(report.status) == "site_mismatch");
    for (auto check : report.checks) assert(std::string_view(check) == "unreadable");
    for (size_t i = 0; i < sites.size(); ++i) {
        auto& byte = image.text.at(sites[i].rva - image.textRva + sites[i].expected.size() - 1);
        byte ^= 1;
        report.verify(image.digest, imageSize, read);
        assert(std::string_view(report.status) == "site_mismatch");
        assert(std::string_view(report.checks[i]) == "mismatch");
        print();
        byte ^= 1;
    }
}

void checkDepth() {
    struct Resource {
        unsigned refs = 1;
        unsigned Release() { assert(refs); return --refs; }
    } a, b;
    struct View {
        Resource* resource;
        void GetResource(Resource** out) {
            assert(!*out);
            *out = resource;
            if (resource) ++resource->refs;
        }
    } src{&a}, dst{&b};
    struct Context {
        View& src;
        View& dst;
        unsigned copies = 0;
        void CopySubresourceRegion(Resource* d, unsigned sub, unsigned x, unsigned y, unsigned z,
                                   Resource* s, unsigned sourceSub, const void* box) {
            assert(d == dst.resource && s == src.resource);
            assert(s->refs == (s == d ? 3u : 2u) && d->refs == s->refs);
            assert(!sub && !x && !y && !z && !sourceSub && !box);
            ++copies;
        }
    } ctx{src, dst};
    std::array<void*, 17> self{}, target{}, surface{};
    target[9] = surface.data();
    surface[1] = &dst;
    unsigned observations = 0;
    auto copy = [&]() {
        return copyDepth<Context, View, Resource>(self.data(), target.data(),
            [&](bool ok, unsigned s, unsigned d) {
                ++observations;
                assert(ok == (src.resource && dst.resource));
                assert(s == (!src.resource ? 0u : src.resource == dst.resource ? 2u : 1u));
                assert(d == (dst.resource ? 1u : 0u));
            });
    };
    assert(!copy());
    self[16] = &src;
    assert(!copy());
    self[1] = &ctx;
    assert((!copyDepth<Context, View, Resource>(self.data(), nullptr,
        [](bool, unsigned, unsigned) { assert(false); })));
    static_assert(sampleDepth(1) && !sampleDepth(2) && !sampleDepth(255));
    static_assert(sampleDepth(256) && !sampleDepth(257) && sampleDepth(512));
    surface[1] = nullptr;
    assert(!copy());
    surface[1] = &dst;
    target[9] = nullptr;
    assert(!copy());
    target[9] = surface.data();
    for (unsigned i = 0; i < 150000; ++i) assert(copy());
    dst.resource = &a;
    assert(copy());
    dst.resource = nullptr;
    assert(!copy());
    dst.resource = &b;
    src.resource = nullptr;
    assert(!copy());
    assert(observations == 150003 && ctx.copies == 150001);
    // The persistent owners release exactly once during reset / destruction.
    assert(a.Release() == 0 && b.Release() == 0);

    struct Slot {
        bool allow = true, conflict = false, published = false;
        int failures = 0, protects = 0, restores = 0;
        bool writable() { ++protects; return allow; }
        bool restore() { return ++restores > failures; }
        bool exchange(bool undo) {
            if (conflict) return false;
            assert(published == undo);
            published = !undo;
            return true;
        }
    } slot;
    auto install = [&](int matches) {
        return std::string_view(installDepth(slot, [&] { return matches-- > 0; }));
    };
    assert(install(0) == "site_mismatch" && !slot.protects);
    assert(install(1) == "site_mismatch" && !slot.published && slot.restores == 1);
    slot = {};
    slot.allow = false;
    assert(install(2) == "protection_failed" && !slot.published && !slot.restores);
    slot = {};
    slot.conflict = true;
    assert(install(2) == "slot_mismatch" && !slot.published && slot.restores == 1);
    slot = {};
    slot.failures = 1;
    assert(install(2) == "protection_failed" && !slot.published && slot.restores == 2);
    slot = {};
    assert(install(2) == "verified" && slot.published && slot.restores == 1);
}

void checkAllocator() {
    using namespace nvr::opt::detail;
    constexpr uintptr_t origin = 0x140255f52;
    static_assert(inRange(origin, origin - reach) && !inRange(origin, origin - reach - 1));
    static_assert(inRange(origin, origin + reach - 1) && !inRange(origin, origin + reach));
    static_assert(!inRange(1, UINTPTR_MAX) && !inRange(UINTPTR_MAX, 1));

    // A fake address space records the exact transition order without ever
    // asking the test process for executable memory or running these bytes.
    struct Mock {
        alignas(4096) uint8_t bytes[4096]{};
        std::string events;
        bool protectOK = true, flushOK = true;
        void* reserve(uintptr_t address, size_t size) {
            assert(size == sizeof(bytes) && address % 4096 == 0);
            events += 'R';
            return address == uintptr_t(bytes) ? bytes : nullptr;
        }
        bool seal(void* page, size_t size) {
            assert(page == bytes && size == sizeof(bytes) && bytes[0] == 42 && bytes[1] == 7);
            events += 'X';
            return protectOK;
        }
        bool flush(void* page, size_t size) {
            assert(page == bytes && size == 2);
            events += 'F';
            return flushOK;
        }
        void release(void* page) {
            assert(page == bytes);
            events += 'D';
        }
    } memory;
    const auto address = uintptr_t(memory.bytes);
    const AddressSpace space{address - 4096, address + 8191, 4096, 4096};
    constexpr uint8_t bytes[] = {42, 7};
    assert(!emit(memory, space, address, {}));
    assert(!emit(memory, space, space.maximum + 1, bytes));
    assert(memory.events.empty());
    assert(emit(memory, space, address + 4100, bytes) == memory.bytes);
    assert(memory.events == "RRXF");
    memory.events.clear();
    memory.protectOK = false;
    assert(!emit(memory, space, address - 1, bytes) && memory.events == "RRXD");
    memory.events.clear();
    memory.protectOK = true;
    memory.flushOK = false;
    assert(!emit(memory, space, address, bytes) && memory.events == "RXFD");
}
} // namespace

int main() {
    checkHost();
    checkDepth();
    checkAllocator();
}
