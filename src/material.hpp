#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#ifdef NVR_SPRITE_BRIDGE
#include <windows.h>
#include <wincrypt.h>
#else
#include <openssl/sha.h>
#endif
#include <string_view>

namespace nvr {
enum class Stream : unsigned { rigid, instanced, skinned, other };
inline constexpr std::array<const char*, 3> names{"rigid","instanced","skinned"};
inline constexpr std::array<std::string_view, 3> vertexIds{
    "43d28523f93c8e60550560a12aec7ceb004b79f31162a13446a77441733fe7a4",
    "019e546431489c76a1cb475afb8fb67f75d4f587bb108f0f43f8a8686de63394",
    "c1efd90e42c0d428fc97c590efecf58b1db2e7d6a0558e8f0cda2be99b678634",
};
inline constexpr std::string_view fragmentId =
    "4e3982d0c3fbefbcb674ac4921bd99aad036132983b66e8f5682c8696c6daebc";
inline auto digest(const void* ptr, size_t size) noexcept {
    unsigned char hash[32]{};
    std::array<char, 65> result{};
#ifdef NVR_SPRITE_BRIDGE
    // The Windows bridge has no native OpenSSL dependency. Match the very
    // same Vulkan modules in both builds, or decline the optional variant.
    HCRYPTPROV provider{};
    HCRYPTHASH object{};
    DWORD length=sizeof(hash);
    if(size>UINT32_MAX || !CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT))
        return result;
    bool ok=CryptCreateHash(provider,CALG_SHA_256,0,0,&object) &&
        CryptHashData(object,static_cast<const BYTE*>(ptr),DWORD(size),0) &&
        CryptGetHashParam(object,HP_HASHVAL,hash,&length,0) && length==sizeof(hash);
    if(object)CryptDestroyHash(object);
    CryptReleaseContext(provider,0);
    if(ok) {
#else
    if (SHA256(static_cast<const unsigned char*>(ptr), size, hash)) {
#endif
        const char* digits="0123456789abcdef";
        for (size_t i=0; i<sizeof(hash); ++i) {
            result[2*i] = digits[hash[i] >> 4];
            result[2*i+1] = digits[hash[i] & 15];
        }
    }
    return result;
}
inline Stream stream(std::string_view vertex, std::string_view fragment) noexcept {
    if (fragment == fragmentId)
        for (size_t i=0;i<vertexIds.size();++i)
            if (vertex == vertexIds[i]) return Stream(i);
    return Stream::other;
}
}
