#pragma once
#include "SharedConstellationStrike.cuh"
#include "BloomCoveragePublication.cuh"
namespace riecoin_r213 {
__global__ void strike_phases_high32_exact_bloom_first(const PreparedPhase* phases,const unsigned* count,unsigned capacity,
 const unsigned* phase_error,Binding owner,const Binding* live_owner,
 const u64* factors,u64 rows,const unsigned* bloom,u64 block_mask,u64 seed,
 Binding expected,const Binding* current,u64* q0_witness,unsigned* optional_seen,
 WideWitness* optional,unsigned optional_capacity,unsigned* optional_count,
 unsigned long long* unknown,unsigned* error,unsigned long long* visits,
 riecoin_exact_tile::View<12> exact,const u64* exact_generation,unsigned long long* exact_pages,riecoin_r254_bloom::Coverage* coverage,bool enable_shared_shifts){
 if(atomicOr(error,0u))return;
 if(!phase_error||*phase_error||!live_owner||!riecoin_r168_members::same(owner,*live_owner)||
    !current||!riecoin_r168_members::same(expected,*current)||rows>(u64(1)<<25)){
  atomicOr(error,1u);return;
 }
 if(owner.domain.job!=expected.domain.job||owner.domain.epoch!=expected.domain.epoch||owner.minimum!=expected.minimum){atomicOr(error,2u);return;}
 for(unsigned m=0;m<7;++m)if(owner.offsets[m]!=expected.offsets[m]){atomicOr(error,2u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,4u);return;}
 const bool shared_pattern=enable_shared_shifts&&riecoin_r240_shift::supported(expected.offsets);
 const auto membership=riecoin_r254_bloom::Bound::bind(coverage,exact_generation,factors,rows,
   bloom,block_mask,seed,expected.domain,expected.generation);
 if(!blockIdx.x&&!threadIdx.x&&coverage){
  if(membership.licensed())atomicAdd(&coverage->consumer_pages,1ull);
  else atomicAdd(&coverage->fallback_pages,1ull);
 }
 if(!blockIdx.x&&!threadIdx.x){visits[0]+=n;++visits[1];atomicAdd(exact_pages,1ull);}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  const auto prepared=phases[i];if(!prepared.divisor)continue;const auto p=prepared.divisor;
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)||prepared.root>=p||!prepared.inverse||prepared.inverse>=p){atomicOr(error,8u);continue;}
  const unsigned first=p<=8000000000ull?2u:0u;
  riecoin_r240_shift::Cursor shifts;
  const bool shared=shared_pattern&&riecoin_r240_shift::Cursor::make(p,prepared.inverse,first,shifts);
  for(unsigned member=first;member<7;++member){
   const auto modulus=riecoin_r223_high32_axis::modulus(p);
   const auto shift=shared?shifts.shift:riecoin_r223_high32_axis::offset_product(expected.offsets[member],prepared.inverse,modulus);
   // Advance BEFORE first_hit/row continues, not only after successful hits.
   if(shared)shifts.advance();
   riecoin_r168::Phase phase{p,prepared.root>=shift?prepared.root-shift:p-(shift-prepared.root)};
   u64 hit;if(!riecoin_r168::first_hit(phase,expected.domain.begin,expected.domain.end,hit))continue;
   do{
    const auto row=membership.lookup(exact,exact_generation,factors,rows,bloom,block_mask,seed,expected.domain,hit);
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
