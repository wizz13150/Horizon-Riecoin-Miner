#pragma once
#include "PrimeAxis.cuh"

// Split the original prepare_and_strike at its reusable, job-bound Phase.
// All target pools use the SAME stream, B/P, job and epoch. Their disjoint
// factor ranges and membership maps remain independent. No row is accepted
// composite here: original full-width proper-divisor acceptance still runs.
namespace riecoin_r168_shared_axis {
using namespace riecoin_r168;

__global__ void prepare_phases(const u64* primes, const unsigned* prime_count,
 unsigned capacity, const std::uint32_t* B, unsigned bw,
 const std::uint32_t* P, unsigned pw, Domain expected, const Domain* current,
 Phase* phases, unsigned* error, unsigned long long* prepared_pages) {
 if(!current || !same(expected,*current)){atomicOr(error,1u);return;}
 const unsigned n=*prime_count;
 if(n>capacity){atomicOr(error,2048u);return;}
 if(!blockIdx.x&&!threadIdx.x){prepared_pages[0]+=n;++prepared_pages[1];}
 const u64 stride=u64(gridDim.x)*blockDim.x;
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=stride){
  phases[i]={0,0};
  const auto p=primes[i];
  if(p<=8000000000ull||p>128000000000ull){atomicOr(error,256u);continue;}
  const auto mu=~u64(0)/p;
  const auto pm=words_mod37(P,pw,p,mu),bm=words_mod37(B,bw,p,mu);
  const auto iv=inverse_mod(pm,p);
  if(iv)phases[i]={p,product37(bm?p-bm:0,iv,p,mu)};
 }
}

__global__ void strike_phases(const Phase* phases, const unsigned* prime_count,
 unsigned capacity, const u64* factors, u64 count, const unsigned* bits,
 u64 block_mask, u64 seed, Domain phase_owner, Domain expected,
 const Domain* current, u64* proposed, unsigned* error,
 unsigned long long* visits_pages) {
 if(!current||!same(expected,*current)||phase_owner.job!=expected.job||
    phase_owner.epoch!=expected.epoch){atomicOr(error,1u);return;}
 const unsigned n=*prime_count;
 if(n>capacity){atomicOr(error,2048u);return;}
 if(!blockIdx.x&&!threadIdx.x){visits_pages[0]+=n;++visits_pages[1];}
 const u64 stride=u64(gridDim.x)*blockDim.x;
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=stride){
  const Phase phase=phases[i];u64 hit;
  if(!phase.divisor)continue; // Same no-inverse fallback as original kernel.
  if(phase.divisor<=8000000000ull||phase.divisor>128000000000ull||
     phase.root>=phase.divisor){atomicOr(error,256u);continue;}
  if(!first_hit(phase,expected.begin,expected.end,hit))continue;
  do{
   if(!possible_member(bits,membership_key(hit,seed,block_mask)))continue;
   const auto row=lower_bound(factors,count,hit);
   if(row<count&&factors[row]==hit)
    atomicCAS(reinterpret_cast<unsigned long long*>(proposed+row),0ull,
              static_cast<unsigned long long>(phase.divisor));
  }while(next_hit(phase,expected.end,hit));
 }
}
}
