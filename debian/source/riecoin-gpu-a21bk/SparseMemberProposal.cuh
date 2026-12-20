#pragma once
#include "MemberCertificate.hpp"
#include <cuda_runtime.h>
namespace riecoin_r168_members {
__device__ inline bool reserve_optional(unsigned* count,unsigned capacity,unsigned& out) {
 unsigned n=atomicAdd(count,0u);
 while(n<capacity) {
  const unsigned observed=atomicCAS(count,n,n+1u);
  if(observed==n){out=n;return true;}n=observed;
 }
 return false;
}
__global__ void strike_sparse_members(const u64* primes,const unsigned* prime_count,
 unsigned prime_capacity,const std::uint32_t* B,unsigned bw,
 const std::uint32_t* P,unsigned pw,const u64* factors,u64 rows,
 const unsigned* bloom,u64 block_mask,u64 seed,Binding expected,
 const Binding* current,u64* q0_witness,unsigned* optional_seen,
 u64* optional_packed,unsigned optional_capacity,unsigned* optional_count,
 unsigned long long* optional_unknown,unsigned* error,unsigned long long* prepared) {
 if(atomicOr(error,0u))return;
 if(!current||!same(expected,*current)||rows>(u64(1)<<25)){atomicOr(error,1u);return;}
 const unsigned count=*prime_count;
 if(count>prime_capacity){atomicOr(error,2u);return;}
 if(!blockIdx.x&&!threadIdx.x)atomicAdd(prepared,static_cast<unsigned long long>(count));
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<count;
     i+=u64(gridDim.x)*blockDim.x) {
  const auto p=primes[i];
  if(p<=1000000000ull||p>128000000000ull||!(p&1u)){atomicOr(error,4u);continue;}
  const auto mu=~u64(0)/p;
  const auto pm=riecoin_r168::words_mod37(P,pw,p,mu);
  const auto bm=riecoin_r168::words_mod37(B,bw,p,mu);
  const auto inverse=riecoin_r168::inverse_mod(pm,p);if(!inverse)continue;
  const auto phase0=riecoin_r168::product37(bm?p-bm:0,inverse,p,mu);
  for(unsigned member=(p<=8000000000ull?2u:0u);member<7;++member) {
   riecoin_r168::Phase phase{};
   if(!member_phase(p,phase0,inverse,expected.offsets[member],phase)){atomicOr(error,8u);continue;}
   u64 hit;if(!riecoin_r168::first_hit(phase,expected.domain.begin,expected.domain.end,hit))continue;
   do {
    if(!riecoin_r168::possible_member(bloom,riecoin_r168::membership_key(hit,seed,block_mask)))continue;
    const auto row=riecoin_r168::lower_bound(factors,rows,hit);
    if(row==rows||factors[row]!=hit)continue;
    if(member==0) {
     // Q0 has independent reserved storage: optional saturation CANNOT erase
     // a Q0 witness or consume its capacity. Preserve the measured operator.
     atomicCAS(reinterpret_cast<unsigned long long*>(q0_witness+row),0ull,static_cast<unsigned long long>(p));
    }else {
     const unsigned bit=1u<<member;
     if(atomicOr(optional_seen+row,bit)&bit)continue;
     unsigned out=0;
     if(!reserve_optional(optional_count,optional_capacity,out)){atomicAdd(optional_unknown,1ull);continue;}
     u64 packed=0;
     if(!pack_witness(unsigned(row),member,p,packed)){atomicOr(error,16u);continue;}
     optional_packed[out]=packed;
    }
   }while(riecoin_r168::next_hit(phase,expected.domain.end,hit));
  }
 }
}
} // namespace riecoin_r168_members
