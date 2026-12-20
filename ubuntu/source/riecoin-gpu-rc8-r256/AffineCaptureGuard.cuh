#pragma once
// SOURCE ONLY. No compiler/test/PRP/device execution performed. Private proposed
// replacement of gather+commit; NOT included in RNS source until root review.
#include "DeviceBankBridge.hpp"
#include <cuda_runtime.h>
#include <cstdint>
#include <cstddef>

namespace m129_affine_capture_v1 {
namespace bank=riecoin_owned_bank;
constexpr std::uint32_t Version=0xA1290001u;
constexpr std::uint32_t LiveVersion=0xA1290002u;
enum class Mode:std::uint32_t { FullDestinationQualification=1,FusedSourceTimingOnly=2 };
enum Error:std::uint32_t { Job=1,Ticket=2,SlotMap=4,Factor=8,Order=16,Arithmetic=32,Copy=64,Coverage=128,Domain=256 };
enum State:std::uint32_t { Pending=0,FullChecked=1,SourceOnlyTiming=2,Failed=3 };
// Prepared ONCE from actual host T/P/O, not from a moving producer_base_.
struct alignas(16) JobAffine {
  std::uint64_t job_epoch,lease,first,end,span;
  std::uint32_t version,positions,macros,macro_capacity,source_capacity,p_words;
  std::uint32_t Bglobal[40],P[40];
};
struct ExpectedSource {std::uint64_t bank_generation,sequence,source_generation;std::uint32_t source_slot;};
struct alignas(16) Receipt {
  std::uint64_t rows,words,destination_rows;
  std::uint64_t job_epoch,bank_generation,sequence,source_generation,origin,end,lease;
  std::uint32_t source_slot,count,error,state,mode;
  std::uint32_t prefix[65];
};
// Exact sizes are intentionally exposed; no claimed memory saving from packed
// metadata. Current field layout: Job384B, Receipt368B with16B alignment.
static_assert(sizeof(JobAffine)==384,"JobAffine layout");
static_assert(sizeof(Receipt)==368,"capture receipt layout");
__host__ __device__ inline bool licensed_job(const JobAffine& j){
  const bool live=j.version==LiveVersion;
  if((j.version!=Version&&!live)||!j.job_epoch||!j.lease||j.first>=j.end||!j.span||j.span>UINT32_MAX||
     j.macros!=64||j.macro_capacity!=4096||j.source_capacity!=262144||j.p_words!=27||
     std::uint64_t(j.positions)*j.macros!=j.span||(j.end-j.first)%j.span||
     !(j.Bglobal[0]&1u)||(j.P[0]&1u))return false;
  for(unsigned w=27;w<40;++w)if(j.P[w])return false;
  if(!live){
    if(j.Bglobal[36]!=1||j.Bglobal[37]||j.Bglobal[38]||j.Bglobal[39]||
       j.P[26]<(1u<<17)||j.P[26]>=(1u<<18))return false;
  }else{
    // LiveVersion is created ONLY after exact T/P/O, both endpoints and the
    // complete consensus-core reservation are host-sealed in the live branch.
    // The unchanged affine_word supports any zero-padded <=27-limb even P.
    std::uint32_t p_nonzero=0;for(unsigned w=0;w<27;++w)p_nonzero|=j.P[w];
    if(!p_nonzero)return false;
  }
  return true;
}
__host__ __device__ inline bool expected_origin(const JobAffine& j,ExpectedSource e,std::uint64_t& origin){
  if(!licensed_job(j)||!e.sequence||e.sequence>(j.end-j.first)/j.span||
     e.source_generation!=e.sequence||e.bank_generation!=(e.sequence-1)/4+1||
     e.source_slot!=(e.sequence-1)%8)return false;
  origin=j.first+(e.sequence-1)*j.span;return origin<=j.end-j.span;
}
__host__ __device__ inline void add64(std::uint64_t& low,std::uint32_t& high,std::uint64_t x){
  const auto old=low;low+=x;high+=low<old;
}
__host__ __device__ inline std::uint32_t affine_word(const JobAffine& j,std::uint64_t f,
    unsigned w,std::uint64_t& carry){
  // A 65-bit sum is possible. A single uint64_t expression would LOSE a carry.
  // Accumulate low64 + explicit overflow, then retain the full33-bit carry.
  const std::uint64_t a=w<27?std::uint64_t(j.P[w])*std::uint32_t(f):0;
  const std::uint64_t b=w&&w<=27?std::uint64_t(j.P[w-1])*std::uint32_t(f>>32):0;
  std::uint64_t low=a;std::uint32_t high=0;
  add64(low,high,b);add64(low,high,j.Bglobal[w]);add64(low,high,carry);
  carry=(low>>32)+(std::uint64_t(high)<<32);return std::uint32_t(low);
}
__device__ inline bool bound(const JobAffine& j,ExpectedSource e,const bank::Header& h,
    const bank::Ticket& t,const std::uint64_t* observed_source,const std::uint64_t* observed_job,
    std::uint64_t& origin){
  return expected_origin(j,e,origin)&&observed_source&&observed_job&&*observed_source==e.source_generation&&
    *observed_job==j.job_epoch&&h.state==bank::State::filling&&h.pending==1&&
    h.generation==e.bank_generation&&h.lease==j.lease&&h.capacity==j.source_capacity*4&&
    h.sources==(e.sequence-1)%4&&bank::ticket_in_bank(h,t)&&
    !t.committed&&t.offset==h.published&&h.reserved==t.offset+t.count&&
    t.source.generation==e.source_generation&&t.source.sequence==e.sequence&&
    t.source.slot==e.source_slot&&t.source.capacity==j.source_capacity&&
    t.source.origin==origin&&t.count<=j.source_capacity;
}
__global__ void begin(const JobAffine* job,ExpectedSource e,const bank::Header* h,const bank::Ticket* t,
    const std::uint64_t* source_stamp,const std::uint64_t* job_stamp,
    const std::uint32_t* macro_counts,Receipt* r,Mode mode){
  if(threadIdx.x||blockIdx.x)return;*r={};r->state=Pending;r->mode=static_cast<std::uint32_t>(mode);
  std::uint64_t origin=0;
  if(!job||!h||!t||!macro_counts||!bound(*job,e,*h,*t,source_stamp,job_stamp,origin)||
     (mode!=Mode::FullDestinationQualification&&mode!=Mode::FusedSourceTimingOnly)){
    r->error=Job|Ticket;r->state=Failed;return;
  }
  r->job_epoch=job->job_epoch;r->bank_generation=e.bank_generation;r->sequence=e.sequence;
  r->source_generation=e.source_generation;r->origin=origin;r->end=origin+job->span;
  r->lease=job->lease;r->source_slot=e.source_slot;r->count=t->count;
  std::uint32_t total=0;r->prefix[0]=0;
  for(unsigned m=0;m<64;++m){
    if(macro_counts[m]>4096||total>job->source_capacity-macro_counts[m]){
      r->error|=SlotMap;r->state=Failed;return;
    }
    total+=macro_counts[m];r->prefix[m+1]=total;
  }
  if(total!=t->count){r->error|=Coverage;r->state=Failed;}
}
template<class N40>
__device__ inline std::uint32_t row_binding(const JobAffine& j,const bank::Ticket& t,
    const bank::SourceView<N40>& source,const Receipt& r,std::uint32_t row,std::uint32_t& physical,
    std::uint64_t& factor){
  physical=source.slots[row];if(physical>=j.source_capacity)return SlotMap;
  const auto m=physical/4096u,rank=physical%4096u;
  if(rank>=r.prefix[m+1]-r.prefix[m]||r.prefix[m]+rank!=row)return SlotMap;
  factor=source.factors[physical];
  const auto macro_begin=r.origin+std::uint64_t(m)*j.positions;
  if(factor<macro_begin||factor>=macro_begin+j.positions)return Factor;
  if(row){const auto previous=source.slots[row-1];
    if(previous>=j.source_capacity)return SlotMap;
    if(factor<=source.factors[previous])return Order;
  }
  (void)t;return 0; // Exact map equation proves uniqueness, without a bitset.
}
template<class N40>
__global__ void gather_bound_rows(const JobAffine* job,const bank::Ticket* t,
    bank::SourceView<N40> source,bank::BankView<N40> destination,Receipt* r){
  static_assert(sizeof(N40)==160,"full N40, including both padding words");
  // State is immutable during this parallel kernel. error is atomic-write-only
  // until commit; no non-atomic read concurrent with another CTA's atomicOr.
  if(r->state!=Pending)return;
  const auto stride=gridDim.x*blockDim.x;
  for(std::uint32_t row=blockIdx.x*blockDim.x+threadIdx.x;row<t->count;row+=stride){
    std::uint32_t physical=0;std::uint64_t f=0;
    auto errors=row_binding(*job,*t,source,*r,row,physical,f);
    if(errors){atomicOr(&r->error,errors);continue;}
    const auto to=t->offset+row;std::uint64_t carry=0;
    const bool live=job->version==LiveVersion;bool nontrivial=false;
    for(unsigned w=0;w<40;++w){
      const auto expected=affine_word(*job,f,w,carry);
      const auto actual=source.candidates[physical]._limbs[w];
      if(actual!=expected)errors|=Arithmetic;
      if((w==0&&!(actual&1u))||(!live&&w==36&&actual!=1u)||(w>=37&&actual))errors|=Domain;
      nontrivial=nontrivial||(w?actual!=0u:actual>=5u);
      destination.candidates[to]._limbs[w]=actual; // actual immutable input, no silent repair
    }
    if(carry)errors|=Arithmetic;
    if(live&&!nontrivial)errors|=Domain;
    destination.factors[to]=f;destination.identities[to]={t->source,physical};
    destination.slots[to]=to;destination.verdicts[to]=0;
    if(errors)atomicOr(&r->error,errors);
    atomicAdd(reinterpret_cast<unsigned long long*>(&r->rows),1ULL);
    atomicAdd(reinterpret_cast<unsigned long long*>(&r->words),40ULL);
  }
}
template<class N40>
__global__ void verify_owned_destination(const JobAffine* job,const bank::Ticket* t,
    bank::SourceView<N40> source,bank::BankView<N40> destination,Receipt* r){
  if(r->state!=Pending)return;
  const auto stride=gridDim.x*blockDim.x;
  for(std::uint32_t row=blockIdx.x*blockDim.x+threadIdx.x;row<t->count;row+=stride){
    std::uint32_t physical=0;std::uint64_t f=0;
    auto errors=row_binding(*job,*t,source,*r,row,physical,f);
    if(errors){atomicOr(&r->error,errors);continue;}
    const auto to=t->offset+row;const auto id=destination.identities[to];
    if(!bank::same_source(id.source,t->source)||id.physical!=physical||
       destination.slots[to]!=to||destination.factors[to]!=f)errors|=Copy;
    std::uint64_t carry=0;
    const bool live=job->version==LiveVersion;bool nontrivial=false;
    for(unsigned w=0;w<40;++w){
      const auto actual=destination.candidates[to]._limbs[w];
      if(actual!=affine_word(*job,f,w,carry))errors|=Copy;
      if((w==0&&!(actual&1u))||(!live&&w==36&&actual!=1u)||(w>=37&&actual))errors|=Domain;
      nontrivial=nontrivial||(w?actual!=0u:actual>=5u);
    }
    if(carry)errors|=Arithmetic;
    if(live&&!nontrivial)errors|=Domain;
    if(errors)atomicOr(&r->error,errors);
    atomicAdd(reinterpret_cast<unsigned long long*>(&r->destination_rows),1ULL);
  }
}
__global__ void commit_checked(const JobAffine* job,ExpectedSource e,bank::Header* h,bank::Ticket* t,
    const std::uint64_t* source_stamp,const std::uint64_t* job_stamp,Receipt* r){
  if(threadIdx.x||blockIdx.x)return;std::uint64_t origin=0;
  const bool full=r->mode==static_cast<std::uint32_t>(Mode::FullDestinationQualification);
  if(r->state!=Pending||r->error||!bound(*job,e,*h,*t,source_stamp,job_stamp,origin)||
     r->rows!=t->count||r->words!=std::uint64_t(t->count)*40||
     (full?r->destination_rows!=t->count:r->destination_rows!=0)){
    r->state=Failed;asm volatile("trap;");return; // NEVER a Composite verdict/empty source.
  }
  r->state=full?FullChecked:SourceOnlyTiming;
  if(!bank::commit_after_all_gather_readers(*h,*t))asm volatile("trap;");
}
template<class N40>
inline cudaError_t enqueue(const JobAffine* job,ExpectedSource expected,bank::Header* header,bank::Ticket* ticket,
    bank::SourceView<N40> source,bank::BankView<N40> destination,const std::uint32_t* source_macro_counts,
    const std::uint64_t* job_stamp,Receipt* receipt,Mode mode,cudaStream_t capture_stream){
  if(!job||!header||!ticket||!source.candidates||!source.factors||!source.slots||!source.device_generation||
     !destination.candidates||!destination.factors||!destination.identities||!destination.slots||!destination.verdicts||
     !source_macro_counts||!job_stamp||!receipt||!capture_stream||capture_stream==cudaStreamPerThread||capture_stream==cudaStreamLegacy||
     (mode!=Mode::FullDestinationQualification&&mode!=Mode::FusedSourceTimingOnly))return cudaErrorInvalidValue;
  begin<<<1,1,0,capture_stream>>>(job,expected,header,ticket,source.device_generation,job_stamp,source_macro_counts,receipt,mode);
  auto err=cudaGetLastError();if(err!=cudaSuccess)return err;
  gather_bound_rows<<<1024,256,0,capture_stream>>>(job,ticket,source,destination,receipt);
  err=cudaGetLastError();if(err!=cudaSuccess)return err;
  if(mode==Mode::FullDestinationQualification){
    verify_owned_destination<<<1024,256,0,capture_stream>>>(job,ticket,source,destination,receipt);
    err=cudaGetLastError();if(err!=cudaSuccess)return err;
  }
  commit_checked<<<1,1,0,capture_stream>>>(job,expected,header,ticket,source.device_generation,job_stamp,receipt);
  return cudaGetLastError(); // read_done MUST be recorded after this chain, and waited before reuse.
}
} // namespace m129_affine_capture_v1
