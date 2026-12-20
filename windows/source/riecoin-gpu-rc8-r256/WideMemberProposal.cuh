#pragma once
#include "PresenceTileRowIndex.hpp"
#include "RankedTileRowIndex.hpp"
#include "ExactTileRowIndex.hpp"
#include "SparseMemberProposal.cuh"
#include "WideDivisorEnvelope.hpp"
#include "FastAxisResidue.hpp"
#include "BatchedBinaryInverse.hpp"
#include "High32AxisResidue.hpp"
#include "QuotientBaseCoordinates.hpp"
#include "ScaledReciprocalPhase.hpp"
namespace riecoin_r213 {
using riecoin_r168_members::Binding;
struct PreparedPhase {u64 divisor,root,inverse;};
// The axis supplies odd trial DIVISORS, not an implicit primality certificate.
// Composite trial divisors are harmless: acceptance checks actual N40 exactly.
__global__ void prepare_phases(const u64* divisors,const unsigned* count,unsigned capacity,
 const std::uint32_t* B,unsigned bw,const std::uint32_t* P,unsigned pw,
 Binding owner,const Binding* current,PreparedPhase* phases,unsigned* error,
 unsigned long long* preparations){
 if(!current||!riecoin_r168_members::same(owner,*current)){atomicOr(error,1u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,2u);return;}
 if(!blockIdx.x&&!threadIdx.x){preparations[0]+=n;++preparations[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  phases[i]={0,0,0};const u64 p=divisors[i];
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)){atomicOr(error,4u);continue;}
  const auto pm=words_mod(P,pw,p),bm=words_mod(B,bw,p),inverse=inverse_binary(pm,p);
  if(inverse)phases[i]={p,multiply(bm?p-bm:0,inverse,p),inverse};
 }
}
__global__ void strike_phases(const PreparedPhase* phases,const unsigned* count,unsigned capacity,
 const unsigned* phase_error,Binding owner,const Binding* live_owner,
 const u64* factors,u64 rows,const unsigned* bloom,u64 block_mask,u64 seed,
 Binding expected,const Binding* current,u64* q0_witness,unsigned* optional_seen,
 WideWitness* optional,unsigned optional_capacity,unsigned* optional_count,
 unsigned long long* unknown,unsigned* error,unsigned long long* visits){
 if(atomicOr(error,0u))return;
 if(!phase_error||*phase_error||!live_owner||!riecoin_r168_members::same(owner,*live_owner)||
    !current||!riecoin_r168_members::same(expected,*current)||rows>(u64(1)<<25)){
  atomicOr(error,1u);return;
 }
 if(owner.domain.job!=expected.domain.job||owner.domain.epoch!=expected.domain.epoch||owner.minimum!=expected.minimum){atomicOr(error,2u);return;}
 for(unsigned m=0;m<7;++m)if(owner.offsets[m]!=expected.offsets[m]){atomicOr(error,2u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,4u);return;}
 if(!blockIdx.x&&!threadIdx.x){visits[0]+=n;++visits[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  const auto prepared=phases[i];if(!prepared.divisor)continue;const auto p=prepared.divisor;
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)||prepared.root>=p||!prepared.inverse||prepared.inverse>=p){atomicOr(error,8u);continue;}
  for(unsigned member=p<=8000000000ull?2u:0u;member<7;++member){
   const auto shift=multiply(expected.offsets[member]%p,prepared.inverse,p);
   riecoin_r168::Phase phase{p,prepared.root>=shift?prepared.root-shift:p-(shift-prepared.root)};
   u64 hit;if(!riecoin_r168::first_hit(phase,expected.domain.begin,expected.domain.end,hit))continue;
   do{
    if(!riecoin_r168::possible_member(bloom,riecoin_r168::membership_key(hit,seed,block_mask)))continue;
    const auto row=riecoin_r168::lower_bound(factors,rows,hit);if(row==rows||factors[row]!=hit)continue;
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
__global__ void prepare_phases_fast(const u64* divisors,const unsigned* count,unsigned capacity,
 const std::uint32_t* B,unsigned bw,const std::uint32_t* P,unsigned pw,
 Binding owner,const Binding* current,PreparedPhase* phases,unsigned* error,
 unsigned long long* preparations){
 if(!current||!riecoin_r168_members::same(owner,*current)){atomicOr(error,1u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,2u);return;}
 if(!blockIdx.x&&!threadIdx.x){preparations[0]+=n;++preparations[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  phases[i]={0,0,0};const u64 p=divisors[i];
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)){atomicOr(error,4u);continue;}
  const auto modulus=riecoin_r223_fast_axis::modulus(p);
  const auto pm=riecoin_r223_fast_axis::words_mod(P,pw,modulus);
  const auto bm=riecoin_r223_fast_axis::words_mod(B,bw,modulus);
  const auto inverse=inverse_binary(pm,p);
  if(inverse)phases[i]={p,multiply(bm?p-bm:0,inverse,p),inverse};
 }
}
__global__ void strike_phases_fast(const PreparedPhase* phases,const unsigned* count,unsigned capacity,
 const unsigned* phase_error,Binding owner,const Binding* live_owner,
 const u64* factors,u64 rows,const unsigned* bloom,u64 block_mask,u64 seed,
 Binding expected,const Binding* current,u64* q0_witness,unsigned* optional_seen,
 WideWitness* optional,unsigned optional_capacity,unsigned* optional_count,
 unsigned long long* unknown,unsigned* error,unsigned long long* visits){
 if(atomicOr(error,0u))return;
 if(!phase_error||*phase_error||!live_owner||!riecoin_r168_members::same(owner,*live_owner)||
    !current||!riecoin_r168_members::same(expected,*current)||rows>(u64(1)<<25)){
  atomicOr(error,1u);return;
 }
 if(owner.domain.job!=expected.domain.job||owner.domain.epoch!=expected.domain.epoch||owner.minimum!=expected.minimum){atomicOr(error,2u);return;}
 for(unsigned m=0;m<7;++m)if(owner.offsets[m]!=expected.offsets[m]){atomicOr(error,2u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,4u);return;}
 if(!blockIdx.x&&!threadIdx.x){visits[0]+=n;++visits[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  const auto prepared=phases[i];if(!prepared.divisor)continue;const auto p=prepared.divisor;
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)||prepared.root>=p||!prepared.inverse||prepared.inverse>=p){atomicOr(error,8u);continue;}
  for(unsigned member=p<=8000000000ull?2u:0u;member<7;++member){
   const auto modulus=riecoin_r223_fast_axis::modulus(p);
   const auto shift=riecoin_r223_fast_axis::offset_product(expected.offsets[member],prepared.inverse,modulus);
   riecoin_r168::Phase phase{p,prepared.root>=shift?prepared.root-shift:p-(shift-prepared.root)};
   u64 hit;if(!riecoin_r168::first_hit(phase,expected.domain.begin,expected.domain.end,hit))continue;
   do{
    if(!riecoin_r168::possible_member(bloom,riecoin_r168::membership_key(hit,seed,block_mask)))continue;
    const auto row=riecoin_r168::lower_bound(factors,rows,hit);if(row==rows||factors[row]!=hit)continue;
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
__global__ void strike_phases_full7(const PreparedPhase* phases,const unsigned* count,unsigned capacity,
 const unsigned* phase_error,Binding owner,const Binding* live_owner,
 const u64* factors,u64 rows,const unsigned* bloom,u64 block_mask,u64 seed,
 Binding expected,const Binding* current,u64* q0_witness,unsigned* optional_seen,
 WideWitness* optional,unsigned optional_capacity,unsigned* optional_count,
 unsigned long long* unknown,unsigned* error,unsigned long long* visits){
 if(atomicOr(error,0u))return;
 if(!phase_error||*phase_error||!live_owner||!riecoin_r168_members::same(owner,*live_owner)||
    !current||!riecoin_r168_members::same(expected,*current)||rows>(u64(1)<<25)){
  atomicOr(error,1u);return;
 }
 if(owner.domain.job!=expected.domain.job||owner.domain.epoch!=expected.domain.epoch||owner.minimum!=expected.minimum){atomicOr(error,2u);return;}
 for(unsigned m=0;m<7;++m)if(owner.offsets[m]!=expected.offsets[m]){atomicOr(error,2u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,4u);return;}
 if(!blockIdx.x&&!threadIdx.x){visits[0]+=n;++visits[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  const auto prepared=phases[i];if(!prepared.divisor)continue;const auto p=prepared.divisor;
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)||prepared.root>=p||!prepared.inverse||prepared.inverse>=p){atomicOr(error,8u);continue;}
  for(unsigned member=0;member<7;++member){
   const auto modulus=riecoin_r223_fast_axis::modulus(p);
   const auto shift=riecoin_r223_fast_axis::offset_product(expected.offsets[member],prepared.inverse,modulus);
   riecoin_r168::Phase phase{p,prepared.root>=shift?prepared.root-shift:p-(shift-prepared.root)};
   u64 hit;if(!riecoin_r168::first_hit(phase,expected.domain.begin,expected.domain.end,hit))continue;
   do{
    if(!riecoin_r168::possible_member(bloom,riecoin_r168::membership_key(hit,seed,block_mask)))continue;
    const auto row=riecoin_r168::lower_bound(factors,rows,hit);if(row==rows||factors[row]!=hit)continue;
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
__global__ void prepare_phases_batched(const u64* divisors,const unsigned* count,unsigned capacity,
 const std::uint32_t* B,unsigned bw,const std::uint32_t* P,unsigned pw,
 Binding owner,const Binding* current,PreparedPhase* phases,unsigned* error,
 unsigned long long* preparations){
 if(!current||!riecoin_r168_members::same(owner,*current)){atomicOr(error,1u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,2u);return;}
 if(!blockIdx.x&&!threadIdx.x){preparations[0]+=n;++preparations[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  phases[i]={0,0,0};const u64 p=divisors[i];
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)){atomicOr(error,4u);continue;}
  const auto modulus=riecoin_r223_fast_axis::modulus(p);
  const auto pm=riecoin_r223_fast_axis::words_mod(P,pw,modulus);
  const auto bm=riecoin_r223_fast_axis::words_mod(B,bw,modulus);
  const auto inverse=riecoin_r223_batched_inverse::inverse<1>(pm,p);
  if(inverse)phases[i]={p,multiply(bm?p-bm:0,inverse,p),inverse};
 }
}
__global__ void prepare_phases_high32(const u64* divisors,const unsigned* count,unsigned capacity,
 const std::uint32_t* B,unsigned bw,const std::uint32_t* P,unsigned pw,
 Binding owner,const Binding* current,PreparedPhase* phases,unsigned* error,
 unsigned long long* preparations){
 if(!current||!riecoin_r168_members::same(owner,*current)){atomicOr(error,1u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,2u);return;}
 if(!blockIdx.x&&!threadIdx.x){preparations[0]+=n;++preparations[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  phases[i]={0,0,0};const u64 p=divisors[i];
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)){atomicOr(error,4u);continue;}
  const auto modulus=riecoin_r223_high32_axis::modulus(p);
  const auto pm=riecoin_r223_high32_axis::words_mod(P,pw,modulus);
  const auto bm=riecoin_r223_high32_axis::words_mod(B,bw,modulus);
  const auto inverse=riecoin_r223_batched_inverse::inverse<1>(pm,p);
  if(inverse)phases[i]={p,multiply(bm?p-bm:0,inverse,p),inverse};
 }
}
__global__ void strike_phases_high32(const PreparedPhase* phases,const unsigned* count,unsigned capacity,
 const unsigned* phase_error,Binding owner,const Binding* live_owner,
 const u64* factors,u64 rows,const unsigned* bloom,u64 block_mask,u64 seed,
 Binding expected,const Binding* current,u64* q0_witness,unsigned* optional_seen,
 WideWitness* optional,unsigned optional_capacity,unsigned* optional_count,
 unsigned long long* unknown,unsigned* error,unsigned long long* visits){
 if(atomicOr(error,0u))return;
 if(!phase_error||*phase_error||!live_owner||!riecoin_r168_members::same(owner,*live_owner)||
    !current||!riecoin_r168_members::same(expected,*current)||rows>(u64(1)<<25)){
  atomicOr(error,1u);return;
 }
 if(owner.domain.job!=expected.domain.job||owner.domain.epoch!=expected.domain.epoch||owner.minimum!=expected.minimum){atomicOr(error,2u);return;}
 for(unsigned m=0;m<7;++m)if(owner.offsets[m]!=expected.offsets[m]){atomicOr(error,2u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,4u);return;}
 if(!blockIdx.x&&!threadIdx.x){visits[0]+=n;++visits[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  const auto prepared=phases[i];if(!prepared.divisor)continue;const auto p=prepared.divisor;
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)||prepared.root>=p||!prepared.inverse||prepared.inverse>=p){atomicOr(error,8u);continue;}
  for(unsigned member=p<=8000000000ull?2u:0u;member<7;++member){
   const auto modulus=riecoin_r223_high32_axis::modulus(p);
   const auto shift=riecoin_r223_high32_axis::offset_product(expected.offsets[member],prepared.inverse,modulus);
   riecoin_r168::Phase phase{p,prepared.root>=shift?prepared.root-shift:p-(shift-prepared.root)};
   u64 hit;if(!riecoin_r168::first_hit(phase,expected.domain.begin,expected.domain.end,hit))continue;
   do{
    if(!riecoin_r168::possible_member(bloom,riecoin_r168::membership_key(hit,seed,block_mask)))continue;
    const auto row=riecoin_r168::lower_bound(factors,rows,hit);if(row==rows||factors[row]!=hit)continue;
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
__global__ void strike_phases_high32_exact(const PreparedPhase* phases,const unsigned* count,unsigned capacity,
 const unsigned* phase_error,Binding owner,const Binding* live_owner,
 const u64* factors,u64 rows,const unsigned* bloom,u64 block_mask,u64 seed,
 Binding expected,const Binding* current,u64* q0_witness,unsigned* optional_seen,
 WideWitness* optional,unsigned optional_capacity,unsigned* optional_count,
 unsigned long long* unknown,unsigned* error,unsigned long long* visits,
 riecoin_exact_tile::View<12> exact,const u64* exact_generation,unsigned long long* exact_pages){
 if(atomicOr(error,0u))return;
 if(!phase_error||*phase_error||!live_owner||!riecoin_r168_members::same(owner,*live_owner)||
    !current||!riecoin_r168_members::same(expected,*current)||rows>(u64(1)<<25)){
  atomicOr(error,1u);return;
 }
 if(owner.domain.job!=expected.domain.job||owner.domain.epoch!=expected.domain.epoch||owner.minimum!=expected.minimum){atomicOr(error,2u);return;}
 for(unsigned m=0;m<7;++m)if(owner.offsets[m]!=expected.offsets[m]){atomicOr(error,2u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,4u);return;}
 if(!blockIdx.x&&!threadIdx.x){visits[0]+=n;++visits[1];atomicAdd(exact_pages,1ull);}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  const auto prepared=phases[i];if(!prepared.divisor)continue;const auto p=prepared.divisor;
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
__global__ void strike_phases_high32_ranked(const PreparedPhase* phases,const unsigned* count,unsigned capacity,
 const unsigned* phase_error,Binding owner,const Binding* live_owner,
 const u64* factors,u64 rows,const unsigned* bloom,u64 block_mask,u64 seed,
 Binding expected,const Binding* current,u64* q0_witness,unsigned* optional_seen,
 WideWitness* optional,unsigned optional_capacity,unsigned* optional_count,
 unsigned long long* unknown,unsigned* error,unsigned long long* visits,
 riecoin_ranked_tile::View<12> ranked,const u64* exact_generation,unsigned long long* exact_pages,unsigned long long* ranked_pages){
 if(atomicOr(error,0u))return;
 if(!phase_error||*phase_error||!live_owner||!riecoin_r168_members::same(owner,*live_owner)||
    !current||!riecoin_r168_members::same(expected,*current)||rows>(u64(1)<<25)){
  atomicOr(error,1u);return;
 }
 if(owner.domain.job!=expected.domain.job||owner.domain.epoch!=expected.domain.epoch||owner.minimum!=expected.minimum){atomicOr(error,2u);return;}
 for(unsigned m=0;m<7;++m)if(owner.offsets[m]!=expected.offsets[m]){atomicOr(error,2u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,4u);return;}
 if(!blockIdx.x&&!threadIdx.x){visits[0]+=n;++visits[1];atomicAdd(exact_pages,1ull);atomicAdd(ranked_pages,1ull);}
 // The native owner keeps the generation/source immutable until this kernel drains.
 const u64 frozen_generation=exact_generation?*exact_generation:0;
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  const auto prepared=phases[i];if(!prepared.divisor)continue;const auto p=prepared.divisor;
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)||prepared.root>=p||!prepared.inverse||prepared.inverse>=p){atomicOr(error,8u);continue;}
  for(unsigned member=p<=8000000000ull?2u:0u;member<7;++member){
   const auto modulus=riecoin_r223_high32_axis::modulus(p);
   const auto shift=riecoin_r223_high32_axis::offset_product(expected.offsets[member],prepared.inverse,modulus);
   riecoin_r168::Phase phase{p,prepared.root>=shift?prepared.root-shift:p-(shift-prepared.root)};
   u64 hit;if(!riecoin_r168::first_hit(phase,expected.domain.begin,expected.domain.end,hit))continue;
   do{
    const auto row=riecoin_ranked_tile::lookup_row(ranked,frozen_generation,factors,rows,bloom,block_mask,seed,expected.domain,hit);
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
__global__ void strike_phases_high32_presence(const PreparedPhase* phases,const unsigned* count,unsigned capacity,
 const unsigned* phase_error,Binding owner,const Binding* live_owner,
 const u64* factors,u64 rows,const unsigned* bloom,u64 block_mask,u64 seed,
 Binding expected,const Binding* current,u64* q0_witness,unsigned* optional_seen,
 WideWitness* optional,unsigned optional_capacity,unsigned* optional_count,
 unsigned long long* unknown,unsigned* error,unsigned long long* visits,
 riecoin_ranked_tile::View<12> ranked,const u64* exact_generation,unsigned long long* exact_pages,unsigned long long* presence_pages){
 if(atomicOr(error,0u))return;
 if(!phase_error||*phase_error||!live_owner||!riecoin_r168_members::same(owner,*live_owner)||
    !current||!riecoin_r168_members::same(expected,*current)||rows>(u64(1)<<25)){
  atomicOr(error,1u);return;
 }
 if(owner.domain.job!=expected.domain.job||owner.domain.epoch!=expected.domain.epoch||owner.minimum!=expected.minimum){atomicOr(error,2u);return;}
 for(unsigned m=0;m<7;++m)if(owner.offsets[m]!=expected.offsets[m]){atomicOr(error,2u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,4u);return;}
 if(!blockIdx.x&&!threadIdx.x){visits[0]+=n;++visits[1];atomicAdd(exact_pages,1ull);atomicAdd(presence_pages,1ull);}
 // The native owner keeps the generation/source immutable until this kernel drains.
 const u64 frozen_generation=exact_generation?*exact_generation:0;
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  const auto prepared=phases[i];if(!prepared.divisor)continue;const auto p=prepared.divisor;
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)||prepared.root>=p||!prepared.inverse||prepared.inverse>=p){atomicOr(error,8u);continue;}
  for(unsigned member=p<=8000000000ull?2u:0u;member<7;++member){
   const auto modulus=riecoin_r223_high32_axis::modulus(p);
   const auto shift=riecoin_r223_high32_axis::offset_product(expected.offsets[member],prepared.inverse,modulus);
   riecoin_r168::Phase phase{p,prepared.root>=shift?prepared.root-shift:p-(shift-prepared.root)};
   u64 hit;if(!riecoin_r168::first_hit(phase,expected.domain.begin,expected.domain.end,hit))continue;
   do{
    const auto row=riecoin_presence_tile::lookup_row(ranked,frozen_generation,factors,rows,bloom,block_mask,seed,expected.domain,hit);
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
__global__ void prepare_phases_quotient(const u64* divisors,const unsigned* count,unsigned capacity,
 const std::uint32_t* B,unsigned bw,const std::uint32_t* P,unsigned pw,
 Binding owner,const Binding* current,PreparedPhase* phases,unsigned* error,
 unsigned long long* preparations,const riecoin_r223_quotient::Coordinates* coordinates){
 if(!current||!riecoin_r168_members::same(owner,*current)){atomicOr(error,1u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,2u);return;}
 if(!blockIdx.x&&!threadIdx.x){preparations[0]+=n;++preparations[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  phases[i]={0,0,0};const u64 p=divisors[i];
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)){atomicOr(error,4u);continue;}
  const auto modulus=riecoin_r223_fast_axis::modulus(p);
  const auto pm=riecoin_r223_fast_axis::words_mod(P,pw,modulus);
  const auto inverse=riecoin_r223_batched_inverse::inverse<1>(pm,p);
  if(inverse){
   if(coordinates&&coordinates->usable&&coordinates->words<=40){
    const auto qm=riecoin_r223_fast_axis::words_mod(coordinates->quotient,coordinates->words,modulus);
    const auto cm=riecoin_r223_fast_axis::reduce(coordinates->remainder,modulus);
    u64 sum=qm+multiply(cm,inverse,p);if(sum>=p)sum-=p;
    phases[i]={p,sum?p-sum:0,inverse};
   }else{
    const auto bm=riecoin_r223_fast_axis::words_mod(B,bw,modulus);
    phases[i]={p,multiply(bm?p-bm:0,inverse,p),inverse};
   }
  }
 }
}
__global__ void prepare_phases_quotient_high32(const u64* divisors,const unsigned* count,unsigned capacity,
 const std::uint32_t* B,unsigned bw,const std::uint32_t* P,unsigned pw,
 Binding owner,const Binding* current,PreparedPhase* phases,unsigned* error,
 unsigned long long* preparations,const riecoin_r223_quotient::Coordinates* coordinates){
 if(!current||!riecoin_r168_members::same(owner,*current)){atomicOr(error,1u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,2u);return;}
 if(!blockIdx.x&&!threadIdx.x){preparations[0]+=n;++preparations[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  phases[i]={0,0,0};const u64 p=divisors[i];
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)){atomicOr(error,4u);continue;}
  const auto modulus=riecoin_r223_high32_axis::modulus(p);
  const auto pm=riecoin_r223_high32_axis::words_mod(P,pw,modulus);
  const auto inverse=riecoin_r223_batched_inverse::inverse<1>(pm,p);
  if(inverse){
   if(coordinates&&coordinates->usable&&coordinates->words<=40){
    const auto qm=riecoin_r223_high32_axis::words_mod(coordinates->quotient,coordinates->words,modulus);
    const auto cm=riecoin_r223_high32_axis::reduce(coordinates->remainder,modulus);
    u64 sum=qm+multiply(cm,inverse,p);if(sum>=p)sum-=p;
    phases[i]={p,sum?p-sum:0,inverse};
   }else{
    const auto bm=riecoin_r223_high32_axis::words_mod(B,bw,modulus);
    phases[i]={p,multiply(bm?p-bm:0,inverse,p),inverse};
   }
  }
 }
}
__global__ void prepare_phases_quotient_scaled(const u64* divisors,const unsigned* count,unsigned capacity,
 const std::uint32_t* B,unsigned bw,const std::uint32_t* P,unsigned pw,
 Binding owner,const Binding* current,PreparedPhase* phases,unsigned* error,
 unsigned long long* preparations,const riecoin_r223_quotient::Coordinates* coordinates){
 if(!current||!riecoin_r168_members::same(owner,*current)){atomicOr(error,1u);return;}
 const auto n=*count;if(n>capacity){atomicOr(error,2u);return;}
 if(!blockIdx.x&&!threadIdx.x){preparations[0]+=n;++preparations[1];++preparations[5];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=u64(gridDim.x)*blockDim.x){
  phases[i]={0,0,0};const u64 p=divisors[i];
  if(p<=1000000000ull||p>maximum_divisor||!(p&1)){atomicOr(error,4u);continue;}
  const auto modulus=riecoin_r223_high32_axis::modulus(p);
  const auto inverse=riecoin_r227_scaled::canonical_inverse(P,pw,p);
  if(inverse){
   if(coordinates&&coordinates->usable&&coordinates->words<=40){
    const auto qm=riecoin_r223_high32_axis::words_mod(coordinates->quotient,coordinates->words,modulus);
    const auto cm=riecoin_r223_high32_axis::reduce(coordinates->remainder,modulus);
    u64 sum=qm+multiply(cm,inverse,p);if(sum>=p)sum-=p;
    phases[i]={p,sum?p-sum:0,inverse};
   }else{
    const auto bm=riecoin_r223_high32_axis::words_mod(B,bw,modulus);
    phases[i]={p,multiply(bm?p-bm:0,inverse,p),inverse};
   }
  }
 }
}

}
