#pragma once
#include "AffineCaptureGuard.cuh"
#include "PackedMemberAcceptance.cuh"
namespace riecoin_r168_members {
__global__ void publish_verified_masks(const riecoin_owned_bank::Header* h,
 const std::uint64_t* job_stamp,const std::uint64_t* bank_factors,
 const unsigned* bank_masks,Binding expected,const Binding* current,
 const std::uint64_t* global_factors,unsigned* global_masks,
 u64 global_offset,u64 global_rows,unsigned* fatal,unsigned long long* histogram=nullptr){
 if(atomicOr(fatal,0u))return;
 if(!current||!same(expected,*current)||h->state!=riecoin_owned_bank::State::sealed||
    h->generation!=expected.generation||h->lease!=expected.domain.epoch||
    *job_stamp!=expected.domain.job||h->published>h->capacity||
    global_offset>global_rows||h->published>global_rows-global_offset){atomicOr(fatal,1u);return;}
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;if(row>=h->published)return;
 if(bank_factors[row]!=global_factors[global_offset+row]||(bank_masks[row]&~127u)){
  atomicOr(fatal,2u);return;
 }
 // Disjoint rows, written once. The ORIGINAL calculated event publishes this
 // write to M157 before it may admit/queue the corresponding factor.
 global_masks[global_offset+row]=bank_masks[row];
 if(histogram)atomicAdd(histogram+bank_masks[row],1ull);
}
} // namespace riecoin_r168_members
