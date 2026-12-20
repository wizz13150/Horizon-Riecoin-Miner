#pragma once
#include "SparseMemberProposal.cuh"

// Private successor; not integrated in PE1C60, not GPU-qualified.
// Preserve the original sparse member producer. Move only its B/P modular
// preparation across the pool boundary. All consumers must use one stream,
// immutable B/P and a live phase-owner binding. Proper N40 verification stays
// downstream; a proposal is never promoted to an accepted certificate here.
namespace riecoin_r168_shared_members {
using namespace riecoin_r168_members;
struct PreparedMemberPhase {u64 divisor, root, inverse;};

#ifdef __CUDACC__
__host__ __device__
#endif
inline bool compatible_shape(const Binding& owner,const Binding& pool) {
 if(!valid(owner)||!valid(pool)||owner.domain.job!=pool.domain.job||
    owner.domain.epoch!=pool.domain.epoch||owner.minimum!=pool.minimum)return false;
 for(unsigned m=0;m<7;++m)if(owner.offsets[m]!=pool.offsets[m])return false;
 return true;
}

__global__ void prepare_member_phases(const u64* primes,const unsigned* prime_count,
 unsigned capacity,const std::uint32_t* B,unsigned bw,const std::uint32_t* P,
 unsigned pw,Binding owner,const Binding* current,PreparedMemberPhase* phases,
 unsigned* error,unsigned long long* prepared_pages) {
 if(!current||!same(owner,*current)){atomicOr(error,1u);return;}
 const unsigned count=*prime_count;
 if(count>capacity){atomicOr(error,2u);return;}
 if(!blockIdx.x&&!threadIdx.x){prepared_pages[0]+=count;++prepared_pages[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<count;
     i+=u64(gridDim.x)*blockDim.x){
  phases[i]={0,0,0};
  const auto p=primes[i];
  if(p<=1000000000ull||p>128000000000ull||!(p&1u)){atomicOr(error,4u);continue;}
  const auto mu=~u64(0)/p;
  const auto pm=riecoin_r168::words_mod37(P,pw,p,mu);
  const auto bm=riecoin_r168::words_mod37(B,bw,p,mu);
  const auto inverse=riecoin_r168::inverse_mod(pm,p);
  if(inverse)phases[i]={p,riecoin_r168::product37(bm?p-bm:0,inverse,p,mu),inverse};
 }
}

__global__ void strike_member_phases(const PreparedMemberPhase* phases,
 const unsigned* prime_count,unsigned capacity,const unsigned* phase_error,
 Binding phase_owner,const Binding* live_phase_owner,const u64* factors,u64 rows,
 const unsigned* bloom,u64 block_mask,u64 seed,Binding expected,
 const Binding* current,u64* q0_witness,unsigned* optional_seen,
 u64* optional_packed,unsigned optional_capacity,unsigned* optional_count,
 unsigned long long* optional_unknown,unsigned* error,unsigned long long* visits_pages) {
 if(atomicOr(error,0u))return;
 if(!phase_error||*phase_error||!live_phase_owner||!same(phase_owner,*live_phase_owner)||
    !current||!same(expected,*current)||!compatible_shape(phase_owner,expected)||
    rows>(u64(1)<<25)){atomicOr(error,1u);return;}
 const unsigned count=*prime_count;
 if(count>capacity){atomicOr(error,2u);return;}
 if(!blockIdx.x&&!threadIdx.x){visits_pages[0]+=count;++visits_pages[1];}
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<count;
     i+=u64(gridDim.x)*blockDim.x){
  const auto prepared=phases[i];
  if(!prepared.divisor)continue;
  const auto p=prepared.divisor;
  if(p<=1000000000ull||p>128000000000ull||!(p&1u)||prepared.root>=p||
     !prepared.inverse||prepared.inverse>=p){atomicOr(error,4u);continue;}
  for(unsigned member=(p<=8000000000ull?2u:0u);member<7;++member){
   riecoin_r168::Phase phase{};
   if(!member_phase(p,prepared.root,prepared.inverse,expected.offsets[member],phase)){
    atomicOr(error,8u);continue;
   }
   u64 hit;
   if(!riecoin_r168::first_hit(phase,expected.domain.begin,expected.domain.end,hit))continue;
   do{
    if(!riecoin_r168::possible_member(bloom,riecoin_r168::membership_key(hit,seed,block_mask)))continue;
    const auto row=riecoin_r168::lower_bound(factors,rows,hit);
    if(row==rows||factors[row]!=hit)continue;
    if(member==0){
     atomicCAS(reinterpret_cast<unsigned long long*>(q0_witness+row),0ull,
               static_cast<unsigned long long>(p));
    }else{
     const unsigned bit=1u<<member;
     if(atomicOr(optional_seen+row,bit)&bit)continue;
     unsigned out=0;
     if(!reserve_optional(optional_count,optional_capacity,out)){
      atomicAdd(optional_unknown,1ull);continue;
     }
     u64 packed=0;
     if(!pack_witness(unsigned(row),member,p,packed)){atomicOr(error,16u);continue;}
     optional_packed[out]=packed;
    }
   }while(riecoin_r168::next_hit(phase,expected.domain.end,hit));
  }
 }
}
}
