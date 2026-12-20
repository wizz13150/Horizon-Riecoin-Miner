#pragma once
#include "AffineCaptureGuard.cuh"
namespace riecoin_r168_restore {
// NEW restored-storage verifier; no read of a source generation that has since
// been reused. The durable snapshot owns the OLD exact logical source tickets.
// Numerical reconstruction calls the ORIGINAL full-carry affine_word operator.
template<class N40>
__global__ void verify(const m129_affine_capture_v1::JobAffine* job,
 const riecoin_owned_bank::Header* header,const riecoin_owned_bank::Ticket* tickets,
 const m129_affine_capture_v1::Receipt* captured,const N40* candidates,
 const std::uint64_t* factors,const std::uint32_t* slots,
 const riecoin_owned_bank::Identity* identities,std::uint64_t expected_generation,
 std::uint64_t expected_lease,std::uint64_t expected_job,unsigned capacity,
 unsigned* error,unsigned long long* rows,unsigned long long* words){
 namespace original=m129_affine_capture_v1;namespace bank=riecoin_owned_bank;
 const auto j=*job;const auto h=*header;
 if(!original::licensed_job(j)||j.job_epoch!=expected_job||j.lease!=expected_lease||
    h.state!=bank::State::sealed||h.generation!=expected_generation||h.lease!=expected_lease||
    h.sources!=4||h.pending||h.capacity!=capacity||h.published>capacity||h.reserved!=h.published){
  if(!threadIdx.x)atomicOr(error,1u);return;
 }
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;if(row>=h.published)return;
 unsigned selected=4;
 for(unsigned i=0;i<4;++i){const auto t=tickets[i];
  if(t.offset<=row&&row-t.offset<t.count){selected=i;break;}}
 if(selected==4){atomicOr(error,2u);return;}
 const auto t=tickets[selected];const auto r=captured[selected];const auto id=identities[row];
 std::uint64_t origin=0;
 const bool source_bound=original::expected_origin(j,
   {expected_generation,t.source.sequence,t.source.generation,t.source.slot},origin);
 unsigned failures=0;
 if(t.bank_generation!=expected_generation||t.lease!=expected_lease||t.committed!=1||
    t.source.capacity!=j.source_capacity||!bank::same_source(t.source,id.source)||
    id.physical>=j.source_capacity||slots[row]!=row||
    r.state!=original::FullChecked||r.mode!=unsigned(original::Mode::FullDestinationQualification)||
    r.error||r.bank_generation!=expected_generation||r.lease!=expected_lease||
    r.job_epoch!=expected_job||r.sequence!=t.source.sequence||
    r.source_generation!=t.source.generation||r.source_slot!=t.source.slot||
    r.count!=t.count||r.rows!=t.count||r.destination_rows!=t.count||
    r.words!=std::uint64_t(t.count)*40||r.origin!=t.source.origin||!source_bound||
    t.source.origin!=origin||r.end!=origin+j.span)failures|=4u;
 const auto physical=id.physical,macro=physical/4096u,rank=physical%4096u;
 if(macro>=64){atomicOr(error,8u);return;}
 if(r.prefix[macro+1]<r.prefix[macro]||rank>=r.prefix[macro+1]-r.prefix[macro]||
    r.prefix[macro]+rank!=row-t.offset)failures|=8u;
 const auto factor=factors[row],macro_begin=t.source.origin+std::uint64_t(macro)*j.positions;
 if(factor<macro_begin||factor>=macro_begin+j.positions||
    (row&&factors[row-1]>=factor))failures|=16u;
 std::uint64_t carry=0;
 const bool live=j.version==original::LiveVersion;bool nontrivial=false;
 for(unsigned w=0;w<40;++w){const auto expected=original::affine_word(j,factor,w,carry);
  const auto actual=candidates[row]._limbs[w];
  if(actual!=expected)failures|=32u;
  if((w==0&&!(actual&1u))||(!live&&w==36&&actual!=1u)||(w>=37&&actual))failures|=64u;
  nontrivial=nontrivial||(w?actual!=0u:actual>=5u);
 }
 if(carry||(live&&!nontrivial))failures|=64u;
 if(failures)atomicOr(error,failures);
 atomicAdd(rows,1ull);atomicAdd(words,40ull);
}
// Call only on the explicit restored-copy stream, before any new filtering or
// PRP admission. Require error0, rows==actualpublished and words==40*rows.
// These are real verification counters, NOT old capture or Euler counters.
} // namespace riecoin_r168_restore
