#pragma once
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cstddef>
#ifdef _WIN32
#include <string>
#include <windows.h>
#endif

namespace dxvk::nvr_fsr {
struct Mode {
    uint32_t w,h;
    explicit operator bool() const { return w!=0 && h!=0; }
    bool matches(uint32_t x,uint32_t y) const { return w==x && h==y && w!=0; }
    // The title also creates 1440p UI images and a 2048-square atlas.
    // The earlier renderer handled native images, including MSAA. Only add
    // the selected single-sample scene grid. All other draw checks still apply.
    template<typename Info>
    bool scene(const Info& i,bool extend) const {
        return (i.extent.width==2560 && i.extent.height==1440) ||
               (extend && i.sampleCount==1 && matches(i.extent.width,i.extent.height));
    }
};
inline bool enabled(const char* key) {
    const char* value=std::getenv(key);
    return !value || !std::strcmp(value,"1");
}
// Choose by the actual game target, never by the last menu highlight.
// The compatibility path still exposes just the explicitly requested mode.
struct Preset {
    const char* name;
    Mode size;
};
inline constexpr Preset presets[]={
    {"quality",{1712,960}},
    {"balanced",{1504,848}},
    {"performance",{1280,720}},
    {"ultra-performance",{848,480}},
};
inline bool authorized() {
    const char* app=std::getenv("SteamAppId");
    const char* scene=std::getenv("NIER_SCENE");
    return scene && !std::strcmp(scene,"1") && app && !std::strcmp(app,"524220");
}
inline Mode select() {
    const char* value=std::getenv("NIER_FSR");
    if(authorized() && value)
        for(const auto& p:presets)if(!std::strcmp(value,p.name))return p.size;
    return {};
}
inline const Mode mode=select();
inline bool menuEnabled() {
    const char* value=std::getenv("NVR_SCREEN_MENU");
    return authorized() && value && !std::strcmp(value,"1");
}
inline const bool menu=menuEnabled();
inline const bool available=menu || bool(mode);
inline bool listed(uint32_t x,uint32_t y,bool all,Mode fallback) {
    if(!all)return fallback.matches(x,y);
    for(const auto& p:presets)if(p.size.matches(x,y))return true;
    return false;
}
// Launch-private screen state. All fields are native aligned. Only a
// verified Steam image built by menu.py can have the matching ninth section.
struct alignas(8) Screen {
    uint32_t choice,savedAA,prior,commit;
    Mode output,input;
    uint32_t signature;
};
static_assert(sizeof(Mode)==8 && offsetof(Screen,signature)==32);
inline Screen* shared(){
#ifdef _WIN32
    static Screen* p=[]()->Screen* {
        if(!menu)return nullptr;
        auto base=reinterpret_cast<unsigned char*>(::GetModuleHandleW(nullptr));
        if(!base)return nullptr;
        auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if(dos->e_magic!=IMAGE_DOS_SIGNATURE || dos->e_lfanew!=0x170)return nullptr;
        auto hdr=reinterpret_cast<const IMAGE_NT_HEADERS64*>(base+dos->e_lfanew);
        if(hdr->Signature!=IMAGE_NT_SIGNATURE || hdr->FileHeader.NumberOfSections!=9 ||
           hdr->OptionalHeader.SizeOfImage!=0x18bf000 ||
           std::memcmp(base+0x3b8,".nvrscr",8) ||
           std::memcmp(base+0x18be000,"NVR3",4))return nullptr;
        return reinterpret_cast<Screen*>(base+0x17aec38);
    }();
    return p;
#else
    return nullptr;
#endif
}
// The swap chain asks about the previous buffer several times during a
// fullscreen transition. Scanout always follows the requested output,
// including when disabling FSR. Only dispatch on a matching scene image.
inline Mode outputSize(Screen* p) {
    if(!p || __atomic_load_n(&p->signature,__ATOMIC_ACQUIRE)!=0x3352564e)return {};
    Mode out;
    __atomic_load(&p->output,&out,__ATOMIC_RELAXED);
    if(out.w<64 || out.h<64 || out.w>8192 || out.h>8192)return {};
    return out;
}
inline Mode sceneSize(Screen* p,uint32_t x,uint32_t y) {
    Mode out=outputSize(p);
    if(!out)return {};
    const uint32_t choice=__atomic_load_n(&p->choice,__ATOMIC_RELAXED);
    if(!choice || choice>5)return {};
    Mode in;
    __atomic_load(&p->input,&in,__ATOMIC_RELAXED);
    if(!in.matches(x,y) || x<64 || y<64 || out.w<x || out.h<y)return {};
    return out;
}
inline Mode outputFor(uint32_t x,uint32_t y) {
    if(!menu)return mode.matches(x,y)?Mode{2560,1440}:Mode{};
    return sceneSize(shared(),x,y);
}
inline Mode scanout(uint32_t x,uint32_t y) {
    return menu?outputSize(shared()):outputFor(x,y);
}
inline bool matches(uint32_t x,uint32_t y) { return bool(outputFor(x,y)); }
inline bool saveChoice(){
#ifdef _WIN32
    Screen* p=shared();
    if(!p || !__atomic_load_n(&p->commit,__ATOMIC_RELAXED))return true;
    static constexpr const char* names[]={
        "off","native-aa","quality","balanced","performance","ultra-performance"};
    const uint32_t index=__atomic_exchange_n(&p->commit,0,__ATOMIC_ACQUIRE)-1;
    if(index>=6)return false;
    const char* path=std::getenv("NVR_MENU_FILE");
    if(!path || !path[0])return false;
    // Replace the single preference atomically. No custom data is added
    // to the SystemData save, even on an interrupted process.
    std::string tmp=std::string(path)+".tmp";
    HANDLE f=::CreateFileA(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE)return false;
    DWORD size=DWORD(std::strlen(names[index])),wrote=0;
    bool ok=::WriteFile(f,names[index],size,&wrote,nullptr) && wrote==size;
    ok=::CloseHandle(f) && ok;
    ok=ok && ::MoveFileExA(tmp.c_str(),path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
    if(!ok)::DeleteFileA(tmp.c_str());
    return ok;
#else
    return true;
#endif
}
template<typename Info> inline bool scene(const Info& i,bool extend) {
    return (i.extent.width==2560 && i.extent.height==1440) ||
        (extend && i.sampleCount==1 && matches(i.extent.width,i.extent.height));
}
inline const bool useFsr3=[] {
    const char* value=std::getenv("NIER_TEMPORAL");
    return value && !std::strcmp(value,"fsr3");
}();
inline const bool sampleInputs=enabled("NIER_FSR_DIRECT");
inline const bool lights=enabled("NIER_FSR_LIGHTING");
inline const bool seed=enabled("NIER_FSR_DEPTH");
// Fewer submissions can also increase readback stalls on this GPU.
// Keep this independent experiment explicit, including in the FSR profiles.
inline bool batching(const Mode& selected) {
    const char* value=std::getenv("NIER_FSR_BATCH");
    return selected && value && !std::strcmp(value,"1");
}
inline const bool batch=batching(mode);

// Use the caller's DXVK enum and limit so a future renumbering cannot
// silently turn submission hints into synchronization requests.
template<typename Hint>
constexpr bool defer(Hint request, Hint pending, uint64_t cost, uint64_t maxCost,
                     uint32_t frame, uint32_t cameraFrame,
                     uint64_t chunks, uint32_t minimum) {
    return request==Hint::ImplicitWeakHint &&
           (pending==Hint::None || pending==Hint::ImplicitWeakHint) &&
           cost<maxCost && cameraFrame!=~0u &&
           frame-cameraFrame<=1u && chunks<minimum;
}
}
