#pragma once
// New SOURCE-only M193 lab boundary, derived from the pinned8C19E89B guard.
// Explicit CUDA RT allocations are tracked. Imported/driver/context/pool memory
// is NOT claimed tracked; actual total telemetry remains a separate gate.
#ifndef RIECOIN_M193_TRACKED_MEMORY_LAB
#error M193DeviceBudget requires the explicit tracked-memory lab compile option
#endif
#include <cuda_runtime.h>
#include <array>
#include <mutex>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
namespace m193_device_budget {
constexpr std::size_t entries=4096;
constexpr std::uint64_t reserve_bytes=2ull*1024*1024*1024;
struct Allocation {void* pointer{};std::size_t bytes{};};
struct Snapshot {std::uint64_t cap{},used{},peak{},calls{},denied{},physical_floor{};int device{-1};};
struct State {
 std::mutex mutex;
 std::array<Allocation,entries> allocations{};
 Snapshot counters{};
 bool configured{};
};
inline State state;
inline cudaError_t deny(cudaError_t e=cudaErrorMemoryAllocation) noexcept {
 ++state.counters.denied;return e;
}
inline cudaError_t configure_locked() noexcept {
 if(state.counters.denied)return cudaErrorMemoryAllocation;
 if(state.configured)return cudaSuccess;
 const char* text=std::getenv("ASTRA_M193_DEVICE_BUDGET_MIB");
 if(!text||!*text)return deny(cudaErrorInvalidValue);
 std::uint64_t mib=0;
 for(const char* p=text;*p;++p){
  if(*p<'0'||*p>'9'||mib>1048576)return deny(cudaErrorInvalidValue);
  mib=mib*10+unsigned(*p-'0');
 }
 if(mib<1024||mib>1048576)return deny(cudaErrorInvalidValue);
 int device=-1;auto e=::cudaGetDevice(&device);if(e!=cudaSuccess)return deny(e);
 std::size_t available=0,total=0;e=::cudaMemGetInfo(&available,&total);if(e!=cudaSuccess)return deny(e);
 const auto cap=mib*1024*1024;
 if(total<reserve_bytes||cap>total-reserve_bytes||available<reserve_bytes)return deny();
 state.counters.cap=cap;state.counters.device=device;state.counters.physical_floor=available;
 state.configured=true;return cudaSuccess;
}
inline cudaError_t capacity_locked(std::size_t bytes) noexcept {
 auto e=configure_locked();if(e!=cudaSuccess)return e;
 int device=-1;e=::cudaGetDevice(&device);
 if(e!=cudaSuccess)return deny(e);
 if(device!=state.counters.device)return deny(cudaErrorInvalidDevice);
 if(state.counters.used>state.counters.cap||bytes>state.counters.cap-state.counters.used)return deny();
 std::size_t available=0,total=0;e=::cudaMemGetInfo(&available,&total);if(e!=cudaSuccess)return deny(e);
 if(available<state.counters.physical_floor)state.counters.physical_floor=available;
 if(available<reserve_bytes||bytes>available-reserve_bytes)return deny();
 return cudaSuccess;
}
inline cudaError_t require_capacity(std::size_t bytes) {
 std::lock_guard<std::mutex> lock(state.mutex);return capacity_locked(bytes);
}
inline cudaError_t allocate(void** pointer,std::size_t bytes,bool managed,unsigned flags) {
 if(!pointer||!bytes)return cudaErrorInvalidValue;
 std::lock_guard<std::mutex> lock(state.mutex);
 auto e=capacity_locked(bytes);if(e!=cudaSuccess)return e;
 Allocation* slot=nullptr;
 for(auto& a:state.allocations)if(!a.pointer){slot=&a;break;}
 if(!slot)return deny();
 void* owned=nullptr;
 e=managed ? ::cudaMallocManaged(&owned,bytes,flags) : ::cudaMalloc(&owned,bytes);
 if(e!=cudaSuccess)return deny(e);
 slot->pointer=owned;slot->bytes=bytes;*pointer=owned;
 state.counters.used+=bytes;++state.counters.calls;
 if(state.counters.used>state.counters.peak)state.counters.peak=state.counters.used;
 return cudaSuccess;
}
inline cudaError_t release(void* pointer) {
 if(!pointer)return ::cudaFree(pointer);
 std::lock_guard<std::mutex> lock(state.mutex);
 const auto e=::cudaFree(pointer);if(e!=cudaSuccess)return deny(e);
 for(auto& a:state.allocations)if(a.pointer==pointer){state.counters.used-=a.bytes;a={};break;}
 return cudaSuccess;
}
inline Snapshot snapshot(){std::lock_guard<std::mutex> lock(state.mutex);return state.counters;}
inline void report()noexcept {
 try{const auto s=snapshot();std::fprintf(stderr,
  "phase=m193_device_budget cap=%llu tracked_used=%llu tracked_peak=%llu allocations=%llu denied=%llu physical_floor_before_allocation=%llu reserve_bytes=2147483648 imported_driver_context_pools_not_claimed_tracked=1\n",
  static_cast<unsigned long long>(s.cap),static_cast<unsigned long long>(s.used),
  static_cast<unsigned long long>(s.peak),static_cast<unsigned long long>(s.calls),
  static_cast<unsigned long long>(s.denied),static_cast<unsigned long long>(s.physical_floor));}catch(...){}
}
struct ScopeReport {~ScopeReport()noexcept{report();}};
}
// Real SDK APIs are parsed/captured ABOVE these macros. The explicit CMake lab
// preincludes this file for every target CUDA/CXX translation unit, not merely
// after allocation-containing primary headers have already been compiled.
template<class T>inline cudaError_t m193_budget_malloc(T** p,std::size_t n){
 return m193_device_budget::allocate(reinterpret_cast<void**>(p),n,false,0);
}
template<class T>inline cudaError_t m193_budget_managed(T** p,std::size_t n,unsigned flags=cudaMemAttachGlobal){
 return m193_device_budget::allocate(reinterpret_cast<void**>(p),n,true,flags);
}
inline cudaError_t m193_budget_free(void* p){return m193_device_budget::release(p);}
#define cudaMalloc m193_budget_malloc
#define cudaMallocManaged m193_budget_managed
#define cudaFree m193_budget_free
