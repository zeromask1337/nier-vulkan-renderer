#pragma once
// Private diagnostic DLLs. The recorder owns, preallocates and reads the shared
// event table. Counts stop at capacity, never overwrite a prior observation.
#include <cstdint>
#include <cstdlib>
#include <x86intrin.h>
#include <windows.h>
namespace n195 {
using u32=std::uint32_t;
using u64=std::uint64_t;
struct Event { u64 t, end; u32 tid,kind; u64 arg; };
struct Memory {u32 active,bits,next,overflow,capacity,sig,spare[10]; Event data[1];};
static_assert(sizeof(Event)==32 && offsetof(Memory,data)==64);
enum Kind : u32 { Game=1, Image, Latency, Acquire, Present, Queue, Child, Submit,
    Idle, Dispatch, Run, Stream, Shadow, Depth, Map, Resource, Sync, Flush,
    Buffer, Texture, Mesh, Wind, Position, Shader, Draw, Capture, Attach, Execute,
    Guard, Light, Seed, Weld, Effects, Scene, Region, Upload, VS, Compute, MapImage, InitLock, Produce, StageWait, StageFlush, StageSignal, Load, Create, Init, CopyCPU, LockHold, AllocMem, FreeMem, KeepMem, Find, Hit, EnqueueWait,
    EnqueueInsert, EnqueueSignal, EnqueueUnlock, WorkerWake, DestroyBuffer, DestroyTexture,
    Refill, MemRoute, Attempt, MapLock, MapCopy, DriverAlloc, DriverFree, BufferSlow, Discard, Throttle, Unmap, Mirror, BudgetRefusal, VkAllocate, SlowChunk, Access, Clock };
inline Memory* open(){
    auto name=std::getenv("NVR_TRACE_FILE");
    if(!name||!*name)return nullptr;
    auto h=CreateFileA(name,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                          nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return nullptr;
    LARGE_INTEGER size;auto good=GetFileSizeEx(h,&size)&&size.QuadPart>=96;
    auto map=good?CreateFileMappingA(h,nullptr,PAGE_READWRITE,0,0,nullptr):nullptr;
    CloseHandle(h);
    if(!map)return nullptr;
    auto m=static_cast<Memory*>(MapViewOfFile(map,FILE_MAP_READ|FILE_MAP_WRITE,0,0,0));
    CloseHandle(map);
    if(m && m->sig==0x195acceb && m->capacity<=(size.QuadPart-64)/32)return m;
    if(m)UnmapViewOfFile(m);
    return nullptr;
}
inline Memory* mem(){static Memory* p=open();return p;}
inline u32 bits(){auto m=mem();return m?__atomic_load_n(&m->bits,__ATOMIC_ACQUIRE):0u;}
inline bool active(){auto m=mem();return m && __atomic_load_n(&m->active,__ATOMIC_RELAXED);}
// Diagnostic-only x86-64 build. Require invariant, synchronized RDTSCP.
// Keep raw ticks until alignment. Sample Wine QPC once per present,
// with a hardware timestamp on each side so delayed samples are rejected.
inline u64 now(){unsigned cpu;return __rdtscp(&cpu);}
inline void push(Kind op,u64 t,u64 end,u64 arg=0) {
    auto m=mem(); if(!m || !active())return;
    auto i=__atomic_fetch_add(&m->next,1,__ATOMIC_RELAXED);
    if(i>=m->capacity){__atomic_fetch_add(&m->overflow,1,__ATOMIC_RELAXED);return;}
    auto& e=m->data[i];e.t=t;e.end=end;e.tid=GetCurrentThreadId();e.arg=arg;
    __atomic_store_n(&e.kind,u32(op),__ATOMIC_RELEASE);
}
inline void calibrate() {
    if(!active())return;
    LARGE_INTEGER qpc;
    const auto t=now();
    QueryPerformanceCounter(&qpc);
    const auto b=now();
    push(Clock,t,b,uint64_t(qpc.QuadPart));
}
struct Span {
    u64 t,arg;
    Kind op;
    u32 min;
    explicit Span(Kind k,u64 a=0,u32 threshold=0,bool enable=true):t(enable && active()?now():0),arg(a),op(k),min(threshold){}
    void finish(u64 a){arg=a;stop();}
    void stop(){if(t){auto e=now();if(e-t>=u64(min)*260)push(op,t,e,arg);t=0;}}
    ~Span(){stop();}
};
inline void point(Kind op,u64 a){if(active()){auto t=now();push(op,t,t,a);}}
}
