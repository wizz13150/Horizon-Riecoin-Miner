#pragma once
#include "DeferredMemberProofPlan.hpp"
#include "WideMemberAcceptance.cuh"
// Private research kernels; NOT wired into the miner. Original source envelopes,
// candidate slots and job/epoch/generation remain mandatory. The qualification
// oracle examines EVERY proposal, including one the productive plan will skip.
namespace riecoin_r225 {
__global__ void stage_and_audit(const std::uint32_t* actual,const unsigned* slots,
 const unsigned* input_count,unsigned capacity,const riecoin_r213::WideWitness* witnesses,
 u64 witness_count,riecoin_r168_members::Binding expected,
 const riecoin_r168_members::Binding* current,unsigned* proposed,u64* divisors7,
 unsigned* oracle_masks,riecoin_r168_members::Counts* counts,unsigned* error,
 bool qualification_reference){
 if(atomicOr(error,0u))return;
 const unsigned rows=*input_count;
 if(rows>capacity||witness_count>u64(7)*rows){atomicOr(error,16u);return;}
 const u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;if(i>=witness_count)return;
 if(!current||!riecoin_r168_members::same(expected,*current)){atomicOr(error,32u);return;}
 const auto w=witnesses[i];
 if(!riecoin_r213::valid(w,rows)){atomicOr(error,128u);return;}
 const auto slot=slots[w.row];if(slot>=capacity){atomicOr(error,64u);return;}
 const unsigned bit=1u<<w.member;
 if(atomicOr(proposed+w.row,bit)&bit){atomicOr(error,524288u);return;}
 divisors7[u64(w.row)*7+w.member]=w.divisor;
 if(qualification_reference){
  if(!oracle_masks){atomicOr(error,32u);return;}
  atomicAdd(reinterpret_cast<unsigned long long*>(&counts->qualification_reference_divisions[w.member]),1ull);
  const bool proper=riecoin_r168_members::proper_member_divisor(
   actual+u64(slot)*40,40,expected.offsets[w.member],w.divisor);
  if(!proper){atomicOr(error,256u);return;}
  atomicOr(oracle_masks+w.row,bit);
 }
}
struct ActualN40Verifier {
 const std::uint32_t* candidate;
 const unsigned* offsets;
 riecoin_r168_members::Counts* counts;
 unsigned* error;unsigned oracle_mask;bool qualification_reference;
 __device__ bool operator()(unsigned member,u64 divisor){
  atomicAdd(reinterpret_cast<unsigned long long*>(&counts->divisions[member]),1ull);
  const bool proper=riecoin_r222::proper_member_divisor(candidate,40,offsets[member],divisor);
  if(qualification_reference&&proper!=bool(oracle_mask&(1u<<member))){atomicOr(error,1048576u);return false;}
  if(!proper){atomicOr(error,256u);return false;}
  atomicAdd(reinterpret_cast<unsigned long long*>(&counts->certified[member]),1ull);
  return true;
 }
};
__global__ void verify_decisive_rows(const std::uint32_t* actual,const unsigned* slots,
 const unsigned* input_count,unsigned capacity,const unsigned* proposed,const u64* divisors7,
 riecoin_r168_members::Binding expected,const riecoin_r168_members::Binding* current,
 unsigned* certified,PendingPair* pending,const unsigned* oracle_masks,
 riecoin_r168_members::Counts* counts,unsigned* error,bool qualification_reference){
 if(atomicOr(error,0u))return;
 const unsigned rows=*input_count;
 if(rows>capacity){atomicOr(error,16u);return;}
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;if(row>=rows)return;
 if(!current||!riecoin_r168_members::same(expected,*current)||
    expected.minimum<5||expected.minimum>7){atomicOr(error,32u);return;}
 const unsigned slot=slots[row];if(slot>=capacity){atomicOr(error,64u);return;}
 if(qualification_reference&&!oracle_masks){atomicOr(error,32u);return;}
 const unsigned reference=qualification_reference?oracle_masks[row]:0;
 ActualN40Verifier verify{actual+u64(slot)*40,expected.offsets,counts,error,reference,qualification_reference};
 const auto plan=early(proposed[row],divisors7+u64(row)*7,expected.minimum,verify);
 if(plan.error!=Error::none){atomicOr(error,plan.error==Error::metadata?128u:256u);return;}
 if(qualification_reference){
  // Audit is only a comparator. It NEVER supplies a productive certificate.
  if(reference!=proposed[row]||plan.reject!=impossible(reference,expected.minimum)||
     (plan.verified&~reference)){atomicOr(error,33554432u);return;}
  if(!plan.reject){
   unsigned deferred=0;
   for(unsigned at=0;at<2;++at)if(plan.pending.word[at]){
    unsigned member=0;u64 divisor=0;
    if(!unpack_optional(plan.pending.word[at],member,divisor)||
       divisor!=divisors7[u64(row)*7+member]){atomicOr(error,33554432u);return;}
    deferred|=1u<<member;
   }
   if((deferred|plan.verified)!=reference){atomicOr(error,33554432u);return;}
  }
 }
 certified[row]=plan.verified;pending[row]=plan.pending;
}
}
