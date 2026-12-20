#pragma once
#include "MemberCertificate.hpp"
#include "ChunkedMemberCertificate.hpp"
#include <cuda_runtime.h>
namespace riecoin_r168_members {
// The compact 64-bit container is checked again against the actual restored
// bank. Each thread checks one divisor; per-member OR detects duplicate claims.
__global__ void accept_packed_members(const std::uint32_t* actual,
 const unsigned* slots,const unsigned* input_count,unsigned capacity,
 const u64* packed,u64 packed_count,Binding expected,const Binding* current,
 unsigned* certified,Counts* counts,unsigned* error,bool qualification_reference=false) {
 const unsigned rows=*input_count;
 if(atomicOr(error,0u))return;
 if(rows>capacity||packed_count>u64(7)*rows){atomicOr(error,16u);return;}
 const u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;if(i>=packed_count)return;
 if(!current||!same(expected,*current)){atomicOr(error,32u);return;}
 DecodedWitness w{};
 if(!unpack_witness(packed[i],rows,w)){atomicOr(error,128u);return;}
 const auto slot=slots[w.row];if(slot>=capacity){atomicOr(error,64u);return;}
 atomicAdd(reinterpret_cast<unsigned long long*>(&counts->divisions[w.member]),1ull);
 const auto* candidate=actual+u64(slot)*40;
 const bool accepted=::riecoin_r168_members_chunked::proper_member_divisor(
   candidate,40,expected.offsets[w.member],w.divisor);
 if(qualification_reference) {
  atomicAdd(reinterpret_cast<unsigned long long*>(&counts->qualification_reference_divisions[w.member]),1ull);
  const bool reference=proper_member_divisor(candidate,40,expected.offsets[w.member],w.divisor);
  if(accepted!=reference){atomicOr(error,1048576u);return;}
 }
 if(!accepted) {
  atomicOr(error,256u);return;
 }
 if(atomicOr(certified+w.row,1u<<w.member)&(1u<<w.member)){atomicOr(error,524288u);return;}
 atomicAdd(reinterpret_cast<unsigned long long*>(&counts->certified[w.member]),1ull);
}
} // namespace riecoin_r168_members
