#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string_view>

namespace nvr::opt {

// Steam build 26534214. Addresses are RVAs in the loaded main image.
inline constexpr char steamSha256[] =
    "09854c2d45d9a72e66357e72f50cee379bb2eafe35b3d64e5e88f4eddc8613fa";
inline constexpr uint32_t imageSize = 0x18be000;
inline constexpr uint8_t flushEntry[] = {
    0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c,
    0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57,
};
inline constexpr uint8_t flushCall[] = {0xe8, 0x9e, 0xf5, 0xff, 0xff};

struct Site {
    const char* name;
    uint32_t rva;
    std::span<const uint8_t> expected;
};

inline constexpr std::array sites = {
    Site{"state_flush", 0x2554f0, flushEntry},
    Site{"state_flush_call", 0x255f4d, flushCall},
};

inline constexpr std::array features = {"NVR_OPT_STATE_FLUSH", "NVR_OPT_DEPTH_COPY"};
inline constexpr size_t depthFeature = 1;
enum class Request { absent, off, on, invalid };

struct Options {
    std::array<Request, features.size()> requests{};
    bool unknown = false;
    bool unavailable = false;

    void read(std::wstring_view entry) {
        if (!entry.starts_with(L"NVR_OPT_"))
            return;
        const auto sep = entry.find(L'=');
        const auto name = entry.substr(0, sep);
        for (size_t i = 0; i < features.size(); ++i) {
            std::string_view key = features[i];
            if (name.size() != key.size() || !std::equal(name.begin(), name.end(), key.begin()))
                continue;
            auto& flag = requests[i];
            if (flag != Request::absent || sep == entry.npos) {
                flag = Request::invalid;
                return;
            }
            const auto value = entry.substr(sep + 1);
            flag = value == L"0" ? Request::off : value == L"1" ? Request::on : Request::invalid;
            return;
        }
        unknown = true;
    }

    bool valid() const {
        for (auto flag : requests)
            if (flag == Request::invalid)
                return false;
        return !unknown && !unavailable;
    }
};

using Digest = std::array<uint8_t, 32>;

struct Report {
    Options options;
    bool depthEnabled = false;
    const char* depthCheck = "unchecked";
    char sha256[65]{};
    const char* status = "image_unavailable";
    std::array<const char*, sites.size()> checks{};

    // Hash the file that actually backs the running process, then check the
    // live instructions separately. A profiler can change only the latter.
    template<typename Read>
    void verify(const Digest& digest, uint32_t mappedSize, Read read) {
        constexpr char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < digest.size(); ++i) {
            sha256[2*i] = hex[digest[i] >> 4];
            sha256[2*i+1] = hex[digest[i] & 15];
        }
        checks.fill("unchecked");
        if (std::strcmp(sha256, steamSha256) != 0) {
            status = "hash_mismatch";
            return;
        }
        if (mappedSize != imageSize) {
            status = "image_mismatch";
            return;
        }
        status = options.valid() ? "verified" : "invalid_option";
        for (size_t i = 0; i < sites.size(); ++i) {
            const auto& site = sites[i];
            uint8_t actual[32];
            const auto size = site.expected.size();
            if (!size || size > sizeof(actual) || site.rva >= mappedSize || size > mappedSize - site.rva ||
                !read(site.rva, actual, size)) {
                checks[i] = "unreadable";
                status = "site_mismatch";
            } else if (std::memcmp(actual, site.expected.data(), size)) {
                checks[i] = "mismatch";
                status = "site_mismatch";
            } else {
                checks[i] = "match";
            }
        }
    }

    // Only fixed identifiers and hex digits enter the log. Never echo user
    // input, paths or instructions. Discard a truncated record as a whole.
    bool format(char* out, size_t capacity, uint32_t pid) const {
        auto append = [&](const char* fmt, auto... args) {
            if (!capacity) return;
            const int n = std::snprintf(out, capacity, fmt, args...);
            if (n < 0 || size_t(n) >= capacity) {
                capacity = 0;
                return;
            }
            out += n;
            capacity -= n;
        };
        append(R"({"schema":1,"initialized":true,"pid":%u,"status":"%s","sha256":"%s",)",
               unsigned(pid), status, sha256);
        append(R"("active_patches":%u,"options_valid":%s,"features":{)", unsigned(depthEnabled), options.valid() ? "true" : "false");
        for (size_t i = 0; i < features.size(); ++i) {
            auto flag = options.requests[i];
            append(R"(%s"%s":{"requested":%s,"enabled":%u})", i ? "," : "", features[i],
                   flag == Request::invalid ? "null" : flag == Request::on ? "1" : "0", unsigned(i == depthFeature && depthEnabled));
        }
        append(R"(},"sites":{)");
        for (size_t i = 0; i < sites.size(); ++i) {
            append(R"(%s"%s":{"rva":"0x%x","status":"%s"})", i ? "," : "", sites[i].name,
                   unsigned(sites[i].rva), checks[i] ? checks[i] : "unchecked");
        }
        append(R"(,"depth_copy":{"rva":"0x256250","status":"%s"}}})", depthCheck);
        return capacity != 0;
    }
};

} // namespace nvr::opt
