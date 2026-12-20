#pragma once
#include <cuda_runtime.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Per-process worker owns one bound CUDA device. This policy changes only the
// independent-thread launch geometry, not arithmetic or candidate admission.
namespace r348 {
struct Launch { int threads=128; int resident_blocks=0; bool adaptive=false; };
template<class Kernel> Launch choose(Kernel kernel,const char* label) {
  Launch result;
  const char* enabled=std::getenv("HORIZON_RIECOIN_R348_GRID");
  if(!enabled||std::strcmp(enabled,"1"))return result;
  int device=0;cudaDeviceProp prop{};cudaFuncAttributes attr{};
  if(cudaGetDevice(&device)!=cudaSuccess ||
     cudaGetDeviceProperties(&prop,device)!=cudaSuccess ||
     cudaFuncGetAttributes(&attr,kernel)!=cudaSuccess)return result;
  int best_threads=0,best_blocks=0;
  // Prefer the old 128-thread geometry on an occupancy tie. More theoretical
  // occupancy is only a test hypothesis, never a performance assertion.
  for(int block : {128,32,64,256}) {
    if(block>attr.maxThreadsPerBlock)continue;
    int resident=0;
    if(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&resident,kernel,block,0)!=cudaSuccess)continue;
    if(resident*block>best_threads) {
      best_threads=resident*block;best_blocks=resident;result.threads=block;
    }
  }
  if(best_blocks<=0)return Launch{};
  result.adaptive=true;
  result.resident_blocks=best_blocks*prop.multiProcessorCount;
  std::fprintf(stdout,"phase=r348_launch kernel=%s threads=%d registers=%d active_blocks_per_sm=%d sm_count=%d grid_cap=%d arithmetic_unchanged=1\n",
      label,result.threads,attr.numRegs,best_blocks,prop.multiProcessorCount,result.resident_blocks);
  return result;
}
inline unsigned dense_grid(unsigned capacity,const Launch& p) {
  const unsigned cover=(capacity+unsigned(p.threads)-1u)/unsigned(p.threads);
  return p.adaptive?std::min(cover,unsigned(p.resident_blocks)):cover;
}
}
