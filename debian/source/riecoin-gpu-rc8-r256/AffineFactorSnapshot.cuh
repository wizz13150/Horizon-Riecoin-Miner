#pragma once
#include "AffineCaptureGuard.cuh"
#include <cuda_runtime.h>
#include <array>
#include <type_traits>
#include <vector>
#include <stdexcept>
namespace riecoin_r168_factor_snapshot {
// Full original capture receipt proves actualN40==affine_word(Job,F), all40
// words and padding included. Retain F+metadata instead of160B/row. The new
// capture proof MUST re-upload retained F and compare against LIVE actualN40
// before any storage credit. No PRP completion or phase4 is implied.
template<class N40>
__global__ void compare_retained_factors(const m129_affine_capture_v1::JobAffine* job,
 const riecoin_owned_bank::Header* header,std::uint64_t generation,std::uint64_t lease,std::uint64_t epoch,
 const N40* actual,const std::uint64_t* original_factors,const std::uint64_t* retained,
 const unsigned* slots,unsigned count,unsigned* error,unsigned long long* checked){
 const auto h=*header;
 if(!m129_affine_capture_v1::licensed_job(*job)||job->job_epoch!=epoch||job->lease!=lease||
    h.state!=riecoin_owned_bank::State::sealed||h.generation!=generation||h.lease!=lease||
    h.sources!=4||h.pending||h.published!=count||h.reserved!=count||count>h.capacity){
  if(!threadIdx.x)atomicOr(error,8u);return;
 }
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;if(row>=count)return;
 const auto slot=slots[row];
 if(slot!=row||retained[row]!=original_factors[row]){atomicOr(error,1u);return;}
 std::uint64_t carry=0;unsigned errors=0;
 for(unsigned w=0;w<40;++w){const auto value=m129_affine_capture_v1::affine_word(*job,retained[row],w,carry);
  if(actual[slot]._limbs[w]!=value)errors|=2u;}
 if(carry)errors|=4u;if(errors)atomicOr(error,errors);atomicAdd(checked,1ull);
}
template<class N40>
__global__ void regenerate(const m129_affine_capture_v1::JobAffine* job,
 const riecoin_owned_bank::Header* header,const riecoin_owned_bank::Ticket* tickets,
 const m129_affine_capture_v1::Receipt* captured,const std::uint64_t* factors,
 N40* candidates,unsigned* slots,riecoin_owned_bank::Identity* identities,std::uint8_t* flags,
 unsigned* error){
 const auto h=*header;const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;if(row>=h.published)return;
 unsigned source=4;
 for(unsigned i=0;i<4;++i)if(tickets[i].offset<=row&&row-tickets[i].offset<tickets[i].count){source=i;break;}
 if(source==4){atomicOr(error,8u);return;}
 const auto t=tickets[source];const auto r=captured[source];const auto local=row-t.offset;
 unsigned macro=64;
 for(unsigned i=0;i<64;++i)if(r.prefix[i]<=local&&local<r.prefix[i+1]){macro=i;break;}
 if(macro==64){atomicOr(error,16u);return;}
 const auto physical=macro*4096+(local-r.prefix[macro]);
 std::uint64_t carry=0;
 for(unsigned w=0;w<40;++w)candidates[row]._limbs[w]=
  m129_affine_capture_v1::affine_word(*job,factors[row],w,carry);
 if(carry||physical>=t.source.capacity)atomicOr(error,32u);
 slots[row]=row;identities[row]={t.source,physical};flags[row]=0xa5;
}
template<class Bank> struct Retained {
 using H=typename std::remove_pointer<decltype(Bank{}.header)>::type;
 using T=typename std::remove_pointer<decltype(Bank{}.tickets)>::type;
 using A=typename std::remove_pointer<decltype(Bank{}.affine)>::type;
 using I=typename std::decay<decltype(Bank{}.identities)>::type;
 H header{};T tickets[4]{};A receipts[4]{};I identities{};
 std::array<unsigned,12> guard{};std::uint64_t job{},generation{};
 std::vector<std::uint64_t> factors;
 // Only a successful physical compare_retained_factors call can construct a
 // StorageProof. Its implementation is bound in the native controller below;
 // neither this retained descriptor nor a constant flag grants bank reuse.
};
} // namespace riecoin_r168_factor_snapshot
