#pragma once
#include "WideSparseDivisor.hpp"
#include <cuda_runtime.h>
namespace riecoin_r168 {
// General 64-bit page preparation from immutable REAL job B/P limbs.
// No extra prime/root tables survive the bounded page. The explicit anchor is
// essential: N(F)=B+P*(F-anchor), not silently B+P*F.
__global__ void prepare_page(const u64* divisors,u64 count,
 const std::uint32_t* base,unsigned base_words,
 const std::uint32_t* primorial,unsigned primorial_words,u64 anchor,
 Domain expected,const Domain* current,Phase* phases,unsigned* error){
 const u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;if(i>=count)return;
 phases[i]={0,0};
 if(!current||!same(expected,*current)||expected.begin<anchor){atomicOr(error,128u);return;}
 const u64 p=divisors[i];if(p<=8000000000ull||p>128000000000ull){atomicOr(error,256u);return;}
 const u64 mu=~u64(0)/p;
 const u64 pm=words_mod37(primorial,primorial_words,p,mu),bm=words_mod37(base,base_words,p,mu);
 const u64 inverse=inverse_mod(pm,p);
 // A noninvertible P produces NO rejection; the original Euler path survives.
 if(!inverse)return;
 const u64 relative=product37(bm?p-bm:0,inverse,p,mu);
 phases[i]={p,addmod(relative,anchor%p,p)};
}
// One finite uploaded divisor page; no persistent table, timer-wheel ceiling,
// allocations, host callbacks, or Euler work. The original Q0 factor array is
// borrowed READ ONLY. Accepted witnesses must be consumed before its lease ends.
// The host must first validate sorted unique factors, domain/binding and every
// Phase licence. A missing/invalid page leaves every original candidate intact.
__global__ void strike_page(const Phase* phases,u64 phase_count,
 const u64* factors,const unsigned* count_device,unsigned capacity,
 Domain expected,const Domain* current,
 u64* proper_divisor,unsigned* error){
 if(!current||!same(expected,*current)){atomicOr(error,1u);return;}
 const u64 count=*count_device;
 if(count>capacity){atomicOr(error,64u);return;}
 const u64 index=u64(blockIdx.x)*blockDim.x+threadIdx.x;
 if(index>=phase_count)return;
 const auto phase=phases[index];u64 hit=0;
 if(!first_hit(phase,expected.begin,expected.end,hit))return;
 do{
  const auto row=lower_bound(factors,count,hit);
  if(row<count&&factors[row]==hit){
   // All racing writers supply valid proper divisors of this exact N(F).
   // CAS retains one checkable witness; repeated factors do not double count.
   atomicCAS(reinterpret_cast<unsigned long long*>(proper_divisor+row),0ull,
             static_cast<unsigned long long>(phase.divisor));
  }
 }while(next_hit(phase,expected.end,hit));
}
// Independent fail-closed acceptance on actual already-built candidate limbs.
// Only these flags may remove rows from the Q0 worklist. A bad affine root,
// wrong factor mapping or corrupt divisor CANNOT remove a prime candidate.
__global__ void accept_witnesses(const std::uint32_t* actual_candidates,
 unsigned words_per_candidate,const unsigned* original_slots,
 const u64* proposed,const unsigned* count_device,unsigned capacity,
 Domain expected,const Domain* current,std::uint8_t* composite,
 unsigned long long* physical_divisions,unsigned long long* certified,
 unsigned* error){
 const u64 count=*count_device;
 if(count>capacity){atomicOr(error,64u);return;}
 const u64 row=u64(blockIdx.x)*blockDim.x+threadIdx.x;if(row>=count)return;
 composite[row]=0;
 if(!current||!same(expected,*current)){atomicOr(error,2u);return;}
 const auto p=proposed[row];if(!p)return;
 const auto slot=original_slots[row];
 if(slot>=capacity){atomicOr(error,16u);return;}
 atomicAdd(physical_divisions,1ull);
 if(!proper_divisor(actual_candidates+u64(slot)*words_per_candidate,words_per_candidate,p)){
  atomicOr(error,4u);return;
 }
 composite[row]=1;atomicAdd(certified,1ull);
}
// The original prefix/worklist builder must consume these flags before Euler.
// Its physical PRP count is the compacted count; divisions have THEIR OWN
// counter above, charged in native wall time. No counter is relabelled.
__global__ void accept_pooled_witnesses(const std::uint32_t* Bglobal,unsigned bw,
 const std::uint32_t* P,unsigned pw,const u64* factors,const u64* proposed,
 u64 count,Domain expected,const Domain* current,std::uint8_t* composite,
 unsigned long long* physical_divisions,unsigned long long* certified,unsigned* error){
 const u64 row=u64(blockIdx.x)*blockDim.x+threadIdx.x;if(row>=count)return;
 composite[row]=0;
 if(!current||!same(expected,*current)){atomicOr(error,2u);return;}
 const auto p=proposed[row];if(!p)return;
 const auto factor=factors[row];
 if(factor<expected.begin||factor>=expected.end){atomicOr(error,512u);return;}
 atomicAdd(physical_divisions,1ull);
 if(!affine_divisor(Bglobal,bw,P,pw,factor,p)){atomicOr(error,4u);return;}
 composite[row]=1;atomicAdd(certified,1ull);
}
__global__ void select_native_rows(const unsigned* original_slots,
 const unsigned* original_count,unsigned capacity,const std::uint8_t* composite,
 unsigned* selected_slots,unsigned* selected_count,std::uint8_t* verdicts,
 unsigned* error){
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;
 const unsigned n=*original_count;
 if(n>capacity){atomicOr(error,8u);return;}
 if(row>=n)return;
 const auto slot=original_slots[row];
 if(slot>=capacity){atomicOr(error,16u);return;}
 if(composite[row]){
  // Exactly the native FALSE verdict at its ORIGINAL row, not a fake pass.
  // The full input count and immutable bank/header identities stay untouched.
  verdicts[slot]=0;
 }else{
  const auto out=atomicAdd(selected_count,1u);
  if(out>=capacity){atomicOr(error,32u);return;}
  selected_slots[out]=slot;
 }
}
// Reset selected_count once before selection, then pass selected_slots/count
// to the unchanged native5-argument kernel. Publish both physical Euler count
// and certified count; retained rows + certified rows MUST equal original n.
// Reuse/cancel/drain, full-bank oracle and exact result verification are still
// mandatory native integration gates; these SOURCE kernels are not integrated.
} // namespace riecoin_r168
