#pragma once
#include "EarlyQuorumBound.hpp"
#include "MemberCertificate.hpp"
#include <cuda_runtime.h>
namespace riecoin_r220 {
// Called ONLY after current actual-N40 member acceptance, publication, fatal
// guard and stream completion. Masks and reject_reason are LOGICAL-row arrays;
// original native slots are left entirely to the unchanged selection kernel.
// reason0=Euler-needed,1=proper Q0 divisor,2=exact target infeasibility.
// reason2 is explicitly NOT a Q0 compositeness/primality verdict.
__global__ void mark_early_infeasible(const unsigned* input_count,unsigned capacity,
 const unsigned* verified_masks,riecoin_r168_members::Binding expected,
 const riecoin_r168_members::Binding* current,std::uint8_t* reject_reason,
 unsigned mode,unsigned long long* early_rejected,unsigned* fatal){
 if(atomicOr(fatal,0u))return;
 if(!current||!riecoin_r168_members::same(expected,*current)||(mode!=1&&mode!=2)){
  atomicOr(fatal,32u);return;
 }
 const unsigned rows=*input_count;if(rows>capacity){atomicOr(fatal,16u);return;}
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;if(row>=rows)return;
 const unsigned mask=verified_masks[row];const auto direct=reject_reason[row];
 if((mask&~127u)||direct>1||bool(mask&1)!=bool(direct)){atomicOr(fatal,64u);return;}
 if(direct)return; // Already skipped and charged as a genuine Q0 divisor.
 const bool reject=mode==1?decide(mask,expected.minimum)==Decision::unreachable_constellation:
  riecoin_r168_members::plan(mask,expected.minimum,true).reject;
 if(reject){reject_reason[row]=2;atomicAdd(early_rejected,1ull);}
}
// Qualification still executes the unchanged Q0 oracle on EVERY original row.
// A reason2 skip is compared against its tuple proof, not against Q0==composite.
__global__ void compare_early_admission(const unsigned* input_count,unsigned capacity,
 const unsigned* original_slots,const std::uint8_t* flags,const std::uint8_t* oracle,
 const std::uint8_t* reason,const std::uint64_t* divisor,const unsigned* verified_masks,
 riecoin_r168_members::Binding expected,const riecoin_r168_members::Binding* current,
 unsigned mode,unsigned* mismatches,unsigned long long* compared,
 unsigned long long* skipped_raw_q0_positive){
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;
 const unsigned rows=*input_count;
 if(rows>capacity){atomicAdd(mismatches,1u);return;}
 if(row>=rows)return;
 const unsigned slot=original_slots[row];
 if(slot>=capacity||!current||!riecoin_r168_members::same(expected,*current)||
    (mode!=1&&mode!=2)){atomicAdd(mismatches,1u);return;}
 const unsigned r=reason[row],mask=verified_masks[row];
 bool ok=!(mask&~127u)&&r<=2&&flags[slot]<=1&&oracle[slot]<=1;
 if(r==0)ok=ok&&!(mask&1u)&&!divisor[row]&&flags[slot]==oracle[slot];
 else if(r==1)ok=ok&&(mask&1u)&&divisor[row]&&flags[slot]==0;
 else if(r==2){
  const bool unreachable=mode==1?decide(mask,expected.minimum)==Decision::unreachable_constellation:
   riecoin_r168_members::plan(mask,expected.minimum,true).reject;
  ok=ok&&!(mask&1u)&&!divisor[row]&&unreachable&&flags[slot]==0;
  if(ok&&oracle[slot])atomicAdd(skipped_raw_q0_positive,1ull);
 }
 if(!ok)atomicAdd(mismatches,1u);
 atomicAdd(compared,1ull);
}
// Keep the existing GMP Q0-reject sample truthful: an infeasible tuple may
// contain a prime Q0, so it must NEVER enter the Q0-composite audit sample.
__global__ void sample_actual_q0_rejects(const unsigned* input_count,unsigned capacity,
 const unsigned* original_slots,const std::uint8_t* flags,const std::uint8_t* reason,
 const std::uint64_t* factors,unsigned sample_limit,std::uint64_t* samples,
 unsigned long long* rejected,unsigned* fatal){
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;
 const unsigned rows=*input_count;
 if(rows>capacity){atomicOr(fatal,128u);return;}
 if(row>=rows)return;
 const unsigned slot=original_slots[row];
 if(slot>=capacity||reason[row]>2||flags[slot]>1){atomicOr(fatal,256u);return;}
 if(reason[row]==2||flags[slot])return;
 const auto output=atomicAdd(rejected,1ull);
 if(output<sample_limit)samples[output]=factors[row];
}
}
