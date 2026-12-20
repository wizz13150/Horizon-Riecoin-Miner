#pragma once
#include "MemberCertificate.hpp"
#include "WideDivisorEnvelope.hpp"
#include "AdaptiveDivisorCertificate.hpp"
#include <cuda_runtime.h>
namespace riecoin_r213 {
__global__ void accept_members(const std::uint32_t* actual,const unsigned* slots,
 const unsigned* input_count,unsigned capacity,const WideWitness* witnesses,u64 witness_count,
 riecoin_r168_members::Binding expected,const riecoin_r168_members::Binding* current,
 unsigned* certified,riecoin_r168_members::Counts* counts,unsigned* error,
 bool qualification_reference=false){
 const unsigned rows=*input_count;if(atomicOr(error,0u))return;
 if(rows>capacity||witness_count>u64(7)*rows){atomicOr(error,16u);return;}
 const u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;if(i>=witness_count)return;
 if(!current||!riecoin_r168_members::same(expected,*current)){atomicOr(error,32u);return;}
 const auto w=witnesses[i];if(!valid(w,rows)){atomicOr(error,128u);return;}
 const auto slot=slots[w.row];if(slot>=capacity){atomicOr(error,64u);return;}
 atomicAdd(reinterpret_cast<unsigned long long*>(&counts->divisions[w.member]),1ull);
 const auto* candidate=actual+u64(slot)*40;
 const bool accepted=proper_member_divisor19(candidate,40,expected.offsets[w.member],w.divisor);
 if(qualification_reference){
  atomicAdd(reinterpret_cast<unsigned long long*>(&counts->qualification_reference_divisions[w.member]),1ull);
  const bool reference=riecoin_r168_members::proper_member_divisor(candidate,40,expected.offsets[w.member],w.divisor);
  if(accepted!=reference){atomicOr(error,1048576u);return;}
 }
 if(!accepted){atomicOr(error,256u);return;}
 if(atomicOr(certified+w.row,1u<<w.member)&(1u<<w.member)){atomicOr(error,524288u);return;}
 atomicAdd(reinterpret_cast<unsigned long long*>(&counts->certified[w.member]),1ull);
}
__global__ void accept_members_adaptive(const std::uint32_t* actual,const unsigned* slots,
 const unsigned* input_count,unsigned capacity,const WideWitness* witnesses,u64 witness_count,
 riecoin_r168_members::Binding expected,const riecoin_r168_members::Binding* current,
 unsigned* certified,riecoin_r168_members::Counts* counts,unsigned* error,
 bool qualification_reference=false){
 const unsigned rows=*input_count;if(atomicOr(error,0u))return;
 if(rows>capacity||witness_count>u64(7)*rows){atomicOr(error,16u);return;}
 const u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;if(i>=witness_count)return;
 if(!current||!riecoin_r168_members::same(expected,*current)){atomicOr(error,32u);return;}
 const auto w=witnesses[i];if(!valid(w,rows)){atomicOr(error,128u);return;}
 const auto slot=slots[w.row];if(slot>=capacity){atomicOr(error,64u);return;}
 atomicAdd(reinterpret_cast<unsigned long long*>(&counts->divisions[w.member]),1ull);
 const auto* candidate=actual+u64(slot)*40;
 const bool accepted=riecoin_r222::proper_member_divisor(candidate,40,expected.offsets[w.member],w.divisor);
 if(qualification_reference){
  atomicAdd(reinterpret_cast<unsigned long long*>(&counts->qualification_reference_divisions[w.member]),1ull);
  const bool reference=riecoin_r168_members::proper_member_divisor(candidate,40,expected.offsets[w.member],w.divisor);
  if(accepted!=reference){atomicOr(error,1048576u);return;}
 }
 if(!accepted){atomicOr(error,256u);return;}
 if(atomicOr(certified+w.row,1u<<w.member)&(1u<<w.member)){atomicOr(error,524288u);return;}
 atomicAdd(reinterpret_cast<unsigned long long*>(&counts->certified[w.member]),1ull);
}
}

// Both inclusion orders are safe under pragma-once. Keep these device bodies
// in the original GLOBAL preload scope, never inside the stage's anonymous scope.
#include "DeferredMemberBankKernels.cuh"
