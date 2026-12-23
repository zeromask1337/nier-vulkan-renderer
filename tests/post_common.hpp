#pragma once
#include <cassert>
#include <filesystem>
#include <fstream>
#include <span>
#include <vector>
#include <cstdint>
#include <cstdio>
namespace fs=std::filesystem;
using Code=std::vector<uint32_t>;
template<class T> T handle(uintptr_t v) { return reinterpret_cast<T>(v); }
inline Code load(const fs::path& path) {
    auto size=fs::file_size(path);
    assert(size>=20 && !(size%4));
    Code data(size/4);
    std::ifstream f(path,std::ios::binary);
    f.read(reinterpret_cast<char*>(data.data()),size);
    assert(f && data[0]==0x07230203);
    return data;
}
inline void save(const fs::path& path,std::span<const uint32_t> data) {
    std::ofstream f(path,std::ios::binary);
    f.write(reinterpret_cast<const char*>(data.data()),data.size_bytes());
    assert(f);
}
