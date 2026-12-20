#pragma once
// SOURCE ONLY. Real F3F Header/Ticket/Affine ABI, never a stand-in bank type.
#include "DeviceBankBridge.cuh"
#include "AffineCaptureGuard.cuh"
#include <cuda_runtime.h>
#include <cstdint>
#include <cstddef>

namespace m157_bank_q1 {
namespace bank=riecoin_owned_bank;
enum Phase:std::uint32_t { Pending=0, Scattering=1, Ready=2, Failed=3 };
enum Error:std::uint32_t { Binding=1, Geometry=2, Identity=4, Factor=8,
  Verdict=16, Overflow=32, Affine=64, Upstream=128 };
constexpr std::uint32_t Threads=256,MaxInput=1048576;
struct SourceBounds {bank::SourceTag source;std::uint64_t end;};
struct Expected {
  std::uint64_t job,generation,lease;
  SourceBounds source[4];
};
struct Input {
  const bank::Header* header;
  const bank::Ticket* tickets;
  const std::uint64_t* factors;
  const std::uint8_t* verdicts;
  const bank::Identity* identities;
  const std::uint32_t* slots;
  const std::uint64_t* job_stamp;
  const m129_affine_capture_v1::Receipt* affine;
  const std::uint32_t* guard3; // twelve actual captured source guards
  std::uint32_t* run_error; // REAL sticky run/controller error, never reset here
  std::uint64_t* global_selected_total; // independent Q0pass total, setup reset ONCE
};
struct Receipt {
  std::uint64_t job,generation,lease;
  std::uint32_t input_count,selected,count,error,phase,accounted;
};
static_assert(sizeof(Receipt)==48 && offsetof(Receipt,count)==32 &&
  offsetof(Receipt,error)==36,"Direct selection count/error ABI");
struct Storage {
  Receipt* receipt;
  std::uint32_t* chunks;
  std::uint32_t* offsets;
  std::uint64_t* compact_factors;
  std::uint32_t* dense_rows; // optional diagnostic identity, never a new nonce
  std::uint32_t input_capacity,output_capacity;
};
inline std::uint32_t blocks(std::uint32_t n){return (n+Threads-1u)/Threads;}
template<class N40> inline Input from_bank(const bank::Header* h,const bank::Ticket* t,
    bank::BankView<N40> v,const std::uint64_t* stamp,
    const m129_affine_capture_v1::Receipt* affine,const std::uint32_t* guard3,
    std::uint32_t* sticky_error,std::uint64_t* global_selected_total){
  return {h,t,v.factors,v.verdicts,v.identities,v.slots,stamp,affine,guard3,
    sticky_error,global_selected_total};
}
__device__ inline std::uint32_t error_load(std::uint32_t* p){return atomicAdd(p,0u);}
__device__ inline void fail(Input in,Receipt* r,std::uint32_t error){
  atomicOr(&r->error,error);atomicOr(in.run_error,error);
}
__device__ inline bool bank_binding(Input in,const Expected& e,std::uint32_t capacity){
  const auto& h=*in.header;
  return e.job && e.generation && e.lease && *in.job_stamp==e.job &&
    h.state==bank::State::sealed && h.generation==e.generation && h.lease==e.lease &&
    h.capacity==capacity && h.published<=capacity && h.reserved==h.published &&
    !h.pending && h.sources==4;
}
__global__ void begin(Input in,Expected e,Storage s){
  if(blockIdx.x || threadIdx.x)return;
  auto* r=s.receipt;*r={e.job,e.generation,e.lease,0,0,0,0,Pending,0};
  if(error_load(in.run_error)){fail(in,r,Upstream);r->phase=Failed;return;}
  if(!bank_binding(in,e,s.input_capacity)){fail(in,r,Binding);r->phase=Failed;return;}
  std::uint32_t cursor=0;
  for(unsigned k=0;k<4;++k){
    const auto& t=in.tickets[k];const auto& x=e.source[k];const auto& a=in.affine[k];
    const bool bounds=x.source.origin<x.end && (k==0 || e.source[k-1].end==x.source.origin);
    const bool identity=t.committed==1 && bank::ticket_in_bank(*in.header,t) &&
      bank::same_source(t.source,x.source) && t.offset==cursor &&
      t.offset<=in.header->published && t.count<=in.header->published-t.offset;
    const bool proof=a.state==m129_affine_capture_v1::FullChecked && !a.error &&
      a.mode==static_cast<std::uint32_t>(m129_affine_capture_v1::Mode::FullDestinationQualification) &&
      a.job_epoch==e.job && a.bank_generation==e.generation && a.lease==e.lease &&
      a.sequence==x.source.sequence && a.source_generation==x.source.generation &&
      a.source_slot==x.source.slot && a.origin==x.source.origin && a.end==x.end &&
      a.count==t.count && a.rows==t.count && a.words==std::uint64_t(t.count)*40 &&
      a.destination_rows==t.count;
    if(!bounds || !identity || !proof || in.guard3[3*k] || in.guard3[3*k+1] || in.guard3[3*k+2]){
      fail(in,r,Identity|Affine);r->phase=Failed;return;
    }
    cursor+=t.count; // each ticket has already been bounded by published<=1M
  }
  if(cursor!=in.header->published){fail(in,r,Binding);r->phase=Failed;return;}
  r->input_count=cursor;
}
__device__ inline bool row_binding(Input in,const Expected& e,std::uint32_t row){
  for(unsigned k=0;k<4;++k){
    const auto& t=in.tickets[k];
    if(row>=t.offset && row-t.offset<t.count){
      const auto id=in.identities[row];
      return bank::same_source(id.source,t.source) && id.physical<t.source.capacity &&
        in.slots[row]==row && in.factors[row]>=e.source[k].source.origin &&
        in.factors[row]<e.source[k].end;
    }
  }
  return false;
}
__global__ void count_chunks(Input in,Expected e,Storage s){
  __shared__ std::uint32_t sums[Threads];
  const auto row=blockIdx.x*Threads+threadIdx.x;auto* r=s.receipt;
  std::uint32_t pass=0;
  // phase is immutable during this kernel; error is written atomically only.
  if(r->phase==Pending && row<r->input_count){
    if(!row_binding(in,e,row))fail(in,r,Identity|Factor);
    const auto v=in.verdicts[row];
    if(v>1)fail(in,r,Verdict);else pass=v;
  }
  sums[threadIdx.x]=pass;__syncthreads();
  for(unsigned shift=128;shift;shift>>=1){
    if(threadIdx.x<shift)sums[threadIdx.x]+=sums[threadIdx.x+shift];
    __syncthreads();
  }
  if(!threadIdx.x)s.chunks[blockIdx.x]=sums[0]; // also writes0 on empty/poison
}
__global__ void prefix_chunks(Input in,Storage s,std::uint32_t nblocks){
  __shared__ std::uint32_t scan[Threads];
  const auto t=threadIdx.x;const auto per=(nblocks+Threads-1u)/Threads;
  const auto first=t*per;const auto stop=(first+per<nblocks)?first+per:nblocks;
  std::uint32_t local=0;for(auto i=first;i<stop;++i)local+=s.chunks[i];
  scan[t]=local;__syncthreads();
  for(unsigned step=1;step<Threads;step<<=1){
    const auto add=t>=step?scan[t-step]:0u;__syncthreads();
    scan[t]+=add;__syncthreads();
  }
  auto offset=scan[t]-local;
  for(auto i=first;i<stop;++i){s.offsets[i]=offset;offset+=s.chunks[i];}
  if(!t){auto* r=s.receipt;const auto total=scan[Threads-1];
    if(error_load(in.run_error) || error_load(&r->error) || r->phase!=Pending){
      fail(in,r,Upstream);r->count=0;r->phase=Failed;
    }else if(total>r->input_count || total>s.output_capacity){
      fail(in,r,Overflow);r->count=0;r->phase=Failed;
    }else{r->selected=total;r->phase=Scattering;}
  }
}
__global__ void scatter_stable(Input in,Storage s){
  __shared__ std::uint32_t warp_counts[8];
  const auto row=blockIdx.x*Threads+threadIdx.x;const auto lane=threadIdx.x&31u;
  const auto warp=threadIdx.x>>5;auto* r=s.receipt;
  bool take=false;
  if(r->phase==Scattering && row<r->input_count){
    const auto v=in.verdicts[row];
    if(v>1)fail(in,r,Verdict);else take=v==1;
  }
  const auto mask=__ballot_sync(0xffffffffu,take);
  if(!lane)warp_counts[warp]=__popc(mask);__syncthreads();
  std::uint32_t before=0;for(unsigned w=0;w<warp;++w)before+=warp_counts[w];
  const auto lower=lane?((1u<<lane)-1u):0u;
  const auto dest=s.offsets[blockIdx.x]+before+__popc(mask&lower);
  if(take){
    if(dest>=s.output_capacity || dest>=r->selected)fail(in,r,Overflow);
    else{s.compact_factors[dest]=in.factors[row];if(s.dense_rows)s.dense_rows[dest]=row;}
  }
}
__global__ void publish(Input in,Expected e,Storage s){
  if(blockIdx.x || threadIdx.x)return;auto* r=s.receipt;
  if(error_load(in.run_error) || error_load(&r->error) || r->phase!=Scattering ||
      r->accounted || !bank_binding(in,e,s.input_capacity) || in.header->published!=r->input_count){
    fail(in,r,Upstream|Binding);r->count=0;r->phase=Failed;return;
  }
  // Independent from the tail ledger: exactly one successful selector commit
  // contributes its real Q0pass cardinality. Even selected0 is accounted once.
  const auto old=atomicAdd(reinterpret_cast<unsigned long long*>(in.global_selected_total),
    static_cast<unsigned long long>(r->selected));
  if(old>UINT64_MAX-r->selected){
    fail(in,r,Overflow);r->count=0;r->phase=Failed;return; // poisoned run, no acceptance
  }
  r->accounted=1;r->count=r->selected;r->phase=Ready;
}
inline cudaError_t enqueue(Input in,Expected e,Storage s,cudaStream_t stream){
  if(!stream || stream==cudaStreamLegacy || stream==cudaStreamPerThread ||
      !in.header || !in.tickets || !in.factors || !in.verdicts || !in.identities ||
      !in.slots || !in.job_stamp || !in.affine || !in.guard3 || !in.run_error ||
      !in.global_selected_total ||
      !s.receipt || !s.chunks || !s.offsets || !s.compact_factors ||
      in.run_error==&s.receipt->error || !s.input_capacity || s.input_capacity>MaxInput ||
      !s.output_capacity || s.output_capacity>s.input_capacity)return cudaErrorInvalidValue;
  const auto n=blocks(s.input_capacity);
  begin<<<1,1,0,stream>>>(in,e,s);auto err=cudaGetLastError();if(err!=cudaSuccess)return err;
  count_chunks<<<n,Threads,0,stream>>>(in,e,s);err=cudaGetLastError();if(err!=cudaSuccess)return err;
  prefix_chunks<<<1,Threads,0,stream>>>(in,s,n);err=cudaGetLastError();if(err!=cudaSuccess)return err;
  scatter_stable<<<n,Threads,0,stream>>>(in,s);err=cudaGetLastError();if(err!=cudaSuccess)return err;
  publish<<<1,1,0,stream>>>(in,e,s);return cudaGetLastError();
}
} // namespace m157_bank_q1
