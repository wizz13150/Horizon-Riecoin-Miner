#pragma once
#include <cstdint>
#if defined(RIECOIN_R62_ALL7_DEEP) && !defined(RIECOIN_R61_NATIVE_ALL7_BASE)
#error Full-seven deep conditioning requires the full-seven base table
#endif
namespace r62_policy {
#ifdef RIECOIN_R62_ALL7_DEEP
constexpr unsigned members=7;
#else
constexpr unsigned members=2;
#endif
__host__ __device__ inline unsigned offset(unsigned m){
  return m==0?0:m==1?2:m==2?6:m==3?8:m==4?12:m==5?18:20;
}
__host__ __device__ inline std::uint64_t add(std::uint64_t a,std::uint64_t b,std::uint64_t p){const auto v=a+b;return v>=p?v-p:v;}
__host__ __device__ inline std::uint64_t next(std::uint64_t root,std::uint64_t iv,std::uint64_t p,unsigned m){
  auto step=add(iv,iv,p);
  if(m==2 || m==4)step=add(step,step,p);
  else if(m==5)step=add(step,add(step,step,p),p);
  return root>=step?root-step:root+p-step;
}
}
