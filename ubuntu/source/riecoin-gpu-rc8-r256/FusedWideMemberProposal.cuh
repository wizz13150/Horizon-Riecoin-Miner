#pragma once
#include "WideMemberProposal.cuh"
namespace riecoin_r213 {
// Single-pool producer+consumer fusion. No PreparedPhase array is materialized.
// The original split kernels remain the OFF path and independent qualification
// reference. Invalid input rejects the entire pool before original N40 admission.
__global__ void prepare_and_strike_quotient_scaled_exact(
 const u64* divisors,const unsigned* count,unsigned capacity,
 const std::uint32_t* B,unsigned bw,const std::uint32_t* P,unsigned pw,
 const riecoin_r223_quotient::Coordinates* coordinates,
 Binding owner,const Binding* live_owner,
 const u64* factors,u64 rows,const unsigned* bloom,u64 block_mask,u64 seed,
 Binding expected,const Binding* current,u64* q0_witness,unsigned* optional_seen,
 WideWitness* optional,unsigned optional_capacity,unsigned* optional_count,
 unsigned long long* unknown,unsigned* error,unsigned long long* counters,
 riecoin_exact_tile::View<12> exact,const u64* exact_generation){
 if(atomicOr(error,0u))return;
 if(!live_owner||!riecoin_r168_members::same(owner,*live_owner)||
    !current||!riecoin_r168_members::same(expected,*current)||rows>(u64(1)<<25)){
  atomicOr(error,1u);return;
 }
 if(owner.domain.job!=expected.domain.job||owner.domain.epoch!=expected.domain.epoch||owner.minimum!=expected.minimum){atomicOr(error,2u);return;}
 for(unsigned m=0;m<7;++m)if(owner.offsets[m]!=expected.offsets[m]){atomicOr(error,2u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,4u);return;}
 if(!blockIdx.x&&!threadIdx.x){
  counters[0]+=n;++counters[1];counters[2]+=n;++counters[3];
  ++counters[5];++counters[6];++counters[7];
 }
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  PreparedPhase prepared{};
  {
  const u64 p=divisors[i];
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)){atomicOr(error,4u);continue;}
  const auto modulus=riecoin_r223_high32_axis::modulus(p);
  const auto inverse=riecoin_r227_scaled::canonical_inverse(P,pw,p);
  if(inverse){
   if(coordinates&&coordinates->usable&&coordinates->words<=40){
    const auto qm=riecoin_r223_high32_axis::words_mod(coordinates->quotient,coordinates->words,modulus);
    const auto cm=riecoin_r223_high32_axis::reduce(coordinates->remainder,modulus);
    u64 sum=qm+multiply(cm,inverse,p);if(sum>=p)sum-=p;
    prepared={p,sum?p-sum:0,inverse};
   }else{
    const auto bm=riecoin_r223_high32_axis::words_mod(B,bw,modulus);
    prepared={p,multiply(bm?p-bm:0,inverse,p),inverse};
   }
  }
 
  }

  if(!prepared.divisor)continue;const auto p=prepared.divisor;
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)||prepared.root>=p||!prepared.inverse||prepared.inverse>=p){atomicOr(error,8u);continue;}
  for(unsigned member=p<=8000000000ull?2u:0u;member<7;++member){
   const auto modulus=riecoin_r223_high32_axis::modulus(p);
   const auto shift=riecoin_r223_high32_axis::offset_product(expected.offsets[member],prepared.inverse,modulus);
   riecoin_r168::Phase phase{p,prepared.root>=shift?prepared.root-shift:p-(shift-prepared.root)};
   u64 hit;if(!riecoin_r168::first_hit(phase,expected.domain.begin,expected.domain.end,hit))continue;
   do{
    const auto row=riecoin_exact_tile::lookup_row(exact,exact_generation,factors,rows,bloom,block_mask,seed,expected.domain,hit);
    if(row==rows)continue;
    if(!member)atomicCAS(reinterpret_cast<unsigned long long*>(q0_witness+row),0ull,static_cast<unsigned long long>(p));
    else{
     if(atomicOr(optional_seen+row,1u<<member)&(1u<<member))continue;
     unsigned out=0;if(!riecoin_r168_members::reserve_optional(optional_count,optional_capacity,out)){atomicAdd(unknown,1ull);continue;}
     const WideWitness proof{p,std::uint32_t(row),member};
     if(!valid(proof,rows)){atomicOr(error,16u);continue;}optional[out]=proof;
    }
   }while(riecoin_r168::next_hit(phase,expected.domain.end,hit));
  }
 
 }
}
}
