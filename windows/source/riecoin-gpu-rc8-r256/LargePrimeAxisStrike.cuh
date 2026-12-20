#pragma once
#ifndef __CUDACC_RTC__
#include <cstdint>
#endif
#include <cuda_runtime.h>
// Additional presieve ONLY: no accepted candidate, divisor, or Euler verdict.
// Run after the existing <=360k presieve and before its original pack node.
namespace riecoin_r216_axis {
#ifdef __CUDACC_RTC__
using u64=unsigned long long;
#else
using u64=std::uint64_t;
#endif
constexpr unsigned coarse_limit=360000,maximum_prime=4000000,maximum_odds=1u<<22;
constexpr u64 maximum_divisor=16000000000000ull;
__global__ void strike_large(const unsigned* primes,unsigned count,u64 first_odd,
                            unsigned odd_count,unsigned* composite,unsigned* error){
 const unsigned i=blockIdx.x*blockDim.x+threadIdx.x;
 if(!odd_count||odd_count>maximum_odds||!(first_odd&1)||first_odd<=1000000000ull||
    first_odd>maximum_divisor||2ull*(odd_count-1)>maximum_divisor-first_odd){
  if(!i)atomicOr(error,16384u);return;
 }
 if(i>=count)return;
 const unsigned p=primes[i];
 if(p<=coarse_limit||p>maximum_prime||!(p&1)){atomicOr(error,32768u);return;}
 const u64 last=first_odd+2ull*(odd_count-1),square=u64(p)*p;
 if(square>last)return;
 // First odd multiple >= max(first_odd,p^2). The square keeps a prime itself
 // alive if this primitive is reused on a lower interval in a later design.
 const u64 residue=first_odd%p;
 u64 hit=first_odd+(residue?p-residue:0);
 if(!(hit&1))hit+=p;
 if(hit<square)hit=square;
 for(;hit<=last;hit+=2ull*p){
  const unsigned offset=unsigned((hit-first_odd)/2);
  atomicOr(composite+(offset>>5),1u<<(offset&31));
 }
}
} // namespace riecoin_r216_axis
