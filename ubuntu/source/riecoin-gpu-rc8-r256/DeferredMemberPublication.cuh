#pragma once
#include "DeferredMemberBankKernels.cuh"
namespace riecoin_r225 {
// Same original bank/factor/stamp publication boundary as verified masks.
// Pending proposals NEVER grant certificate bits. Original N40 is retained only
// for the independently charged qualification comparison at late consumption.
template<class N40,class Header> __global__ void publish_deferred(
 const Header* h,const std::uint64_t* job_stamp,
 const std::uint64_t* bank_factors,const N40* candidates,const unsigned* slots,
 const unsigned* verified,const PendingPair* bank_pending,
 riecoin_r168_members::Binding expected,const riecoin_r168_members::Binding* current,
 const std::uint64_t* global_factors,PendingPair* global_pending,std::uint32_t* original_reference,
 unsigned* reference_indices,unsigned* reference_count,unsigned reference_capacity,unsigned reference_words,
 u64 global_offset,u64 global_rows,unsigned expected_rows,unsigned* fatal){
 if(atomicOr(fatal,0u))return;
 if(!h||!job_stamp||!current||!riecoin_r168_members::same(expected,*current)||
    h->state!=decltype(h->state)::sealed||h->generation!=expected.generation||
    h->lease!=expected.domain.epoch||*job_stamp!=expected.domain.job||
    h->published>h->capacity||h->published!=expected_rows||
    global_offset>global_rows||h->published>global_rows-global_offset||
    !bank_factors||!candidates||!slots||!verified||!bank_pending||!global_factors||!global_pending){
  atomicOr(fatal,1u);return;
 }
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;if(row>=h->published)return;
 const auto slot=slots[row];const auto mask=verified[row];const auto p=bank_pending[row];
 if(slot>=h->capacity||bank_factors[row]!=global_factors[global_offset+row]||
    (mask&~127u)||(!p.word[0]&&p.word[1])){atomicOr(fatal,2u);return;}
 unsigned previous=0;
 for(unsigned at=0;at<2;++at)if(p.word[at]){
  unsigned member=0;u64 divisor=0;
  if(!unpack_optional(p.word[at],member,divisor)||
     !riecoin_r213::valid_member_divisor(member,divisor)||
     (mask&(1u<<member))||(at&&member<=previous)){
   atomicOr(fatal,2u);return;
  }
  previous=member;
 }
 global_pending[global_offset+row]=p;
 if(reference_count){
  if(!reference_indices||!reference_words||reference_words>40||(reference_capacity&&!original_reference)){atomicOr(fatal,2u);return;}
  reference_indices[global_offset+row]=~0u;
  if(p.word[0]){
   const unsigned index=atomicAdd(reference_count,1u);
   if(index>=reference_capacity){atomicOr(fatal,2u);return;}
   for(unsigned w=reference_words;w<40;++w)if(candidates[slot]._limbs[w]){atomicOr(fatal,2u);return;}
   for(unsigned w=0;w<reference_words;++w)original_reference[u64(index)*reference_words+w]=candidates[slot]._limbs[w];
   reference_indices[global_offset+row]=index;
  }
 }
}
}
