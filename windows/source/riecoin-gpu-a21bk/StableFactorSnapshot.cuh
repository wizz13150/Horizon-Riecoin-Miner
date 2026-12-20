#pragma once
// NEW SOURCE ONLY. Not compiled or executed. Does not implement an original
// Euler verifier; it moves a validated bank verdict into F64-only ownership.
// Root's frozen portable bridge supplies Header/Ticket/Identity and predicates.
#include "DeviceBankBridge.hpp"
#include <cuda_runtime.h>
#include <cstdint>
#include <cstddef>

namespace m129_factor_snapshot {
namespace r105=riecoin_owned_bank;
// Namespace checked by source read against frozen 0C81C100. No root file edited.
enum : std::uint32_t { Pending=0, Complete=1, Failed=2 };
enum Error : std::uint32_t { Binding=1, Domain=2, Verdict=4, Capacity=8, Identity=16 };
struct Receipt {
  std::uint64_t bank_generation,lease,job_epoch,source_sequence,source_generation;
  std::uint64_t source_origin;
  std::uint32_t source_slot,count,state,error;
};
static_assert(sizeof(Receipt)==64 && offsetof(Receipt,count)==52 && offsetof(Receipt,state)==56,
  "M129 v2 source-origin receipt ABI; do not use the v1 56-byte layout");
struct Input {
  const r105::Header* bank;
  const r105::Ticket* ticket;
  const std::uint8_t* verdicts;
  const std::uint64_t* factors;
  const r105::Identity* identities;
  const std::uint64_t* bank_job_epoch; // distinct immutable stamp per bank generation
  std::uint64_t generation,lease,job_epoch;
  std::uint64_t expected_origin,expected_end;
};
__device__ inline bool binding(const Input& in) {
  return in.bank && in.ticket && in.verdicts && in.factors && in.identities &&
    in.bank_job_epoch && in.job_epoch && *in.bank_job_epoch==in.job_epoch &&
    in.expected_origin<in.expected_end && in.ticket->source.origin==in.expected_origin &&
    in.bank->state==r105::State::sealed &&
    in.bank->generation==in.generation && in.bank->lease==in.lease &&
    in.ticket->committed && r105::ticket_in_bank(*in.bank,*in.ticket) &&
    in.ticket->offset<=in.bank->published &&
    in.ticket->count<=in.bank->published-in.ticket->offset;
}
__global__ void begin(Input in,Receipt* out,std::uint32_t capacity) {
  if(threadIdx.x || blockIdx.x)return;
  *out={in.generation,in.lease,in.job_epoch,0,0,0,0,0,Pending,0};
  if(!binding(in) || in.ticket->count>capacity) {
    out->state=Failed;out->error=Binding;return;
  }
  out->source_sequence=in.ticket->source.sequence;
  out->source_generation=in.ticket->source.generation;
  out->source_origin=in.ticket->source.origin;
  out->source_slot=in.ticket->source.slot;
}
// One explicit source segment, at most source_capacity rows. launch grid must
// be exactly ceil(source_capacity/256); never ceil(bank_capacity/256).
// Each row is examined once. A hole or pending verdict in a SEALED active bank
// is a failure, never composite and never a positive inferred from prefill.
__global__ void count(Input in,Receipt* receipt,std::uint32_t* chunks,
                      std::uint32_t capacity) {
  __shared__ std::uint32_t sums[256];
  const auto local=blockIdx.x*256u+threadIdx.x;
  std::uint32_t pass=0;
  if(receipt->state==Pending && local<capacity && local<in.ticket->count) {
    const auto row=in.ticket->offset+local;
    const auto identity=in.identities[row];
    if(identity.source.generation!=in.ticket->source.generation ||
       identity.source.sequence!=in.ticket->source.sequence ||
       identity.source.slot!=in.ticket->source.slot ||
       identity.source.origin!=in.ticket->source.origin ||
       identity.source.capacity!=in.ticket->source.capacity ||
       identity.physical>=in.ticket->source.capacity)
      atomicOr(&receipt->error,static_cast<std::uint32_t>(Identity));
    const auto verdict=in.verdicts[row];
    if(in.factors[row]<in.expected_origin || in.factors[row]>=in.expected_end)
      atomicOr(&receipt->error,static_cast<std::uint32_t>(Domain));
    if(verdict>1u)atomicOr(&receipt->error,static_cast<std::uint32_t>(Verdict));
    else pass=verdict;
  }
  sums[threadIdx.x]=pass;__syncthreads();
  for(unsigned step=128;step;step>>=1) {
    if(threadIdx.x<step)sums[threadIdx.x]+=sums[threadIdx.x+step];
    __syncthreads();
  }
  if(!threadIdx.x)chunks[blockIdx.x]=sums[0];
}
// A single bounded prefix over <=1024 blocks for C<=262144, no atomically
// reordered append and no count D2H needed to dispatch the following scatter.
__global__ void prefix(Receipt* receipt,const std::uint32_t* chunks,
                       std::uint32_t* offsets,std::uint32_t blocks,
                       std::uint32_t capacity) {
  if(threadIdx.x || blockIdx.x)return;
  if(blocks>1024u || capacity>262144u) {receipt->error|=Capacity;return;}
  std::uint32_t sum=0;
  for(std::uint32_t i=0;i<blocks;++i) {
    offsets[i]=sum;
    if(chunks[i]>256u || chunks[i]>capacity-sum) {receipt->error|=Capacity;return;}
    sum+=chunks[i];
  }
  receipt->count=sum;
}
__global__ void scatter(Input in,Receipt* receipt,const std::uint32_t* offsets,
                        std::uint64_t* factors,std::uint32_t capacity) {
  __shared__ std::uint32_t scan[256];
  const auto local=blockIdx.x*256u+threadIdx.x;
  const bool active=receipt->state==Pending && !receipt->error &&
    local<capacity && local<in.ticket->count;
  const std::uint32_t pass=active ? in.verdicts[in.ticket->offset+local] : 0u;
  scan[threadIdx.x]=pass;__syncthreads();
  for(unsigned step=1;step<256;step<<=1) {
    const auto add=threadIdx.x>=step ? scan[threadIdx.x-step] : 0u;
    __syncthreads();scan[threadIdx.x]+=add;__syncthreads();
  }
  if(pass==1u) {
    const auto slot=offsets[blockIdx.x]+scan[threadIdx.x]-1u;
    if(slot>=receipt->count || slot>=capacity)atomicOr(&receipt->error,static_cast<std::uint32_t>(Capacity));
    else factors[slot]=in.factors[in.ticket->offset+local];
  }
}
// Separate kernel is essential: a counter reaching its final value is NOT a
// publication fence for all CTAs. Caller records export_done AFTER this kernel.
__global__ void commit(Receipt* receipt) {
  if(threadIdx.x || blockIdx.x)return;
  receipt->state=receipt->error ? Failed : Complete;
}
// Map exact snapshot failure into the existing Rail's two-word fatal guard.
// A pending/failed snapshot is NEVER disguised as an empty successful frame.
__global__ void rail_guard(const Receipt* receipt,const std::uint32_t* captured3,
                           std::uint32_t* owned2) {
  if(threadIdx.x || blockIdx.x)return;
  owned2[0]=captured3[0] | captured3[2] | receipt->error |
      static_cast<std::uint32_t>(receipt->state!=Complete);
  owned2[1]=captured3[1];
}
// Enqueues only. Caller supplies disjoint scratch/output, explicit nondefault
// stream, immutable bank and sufficient capacity; no allocation or sync here.
inline cudaError_t launch(Input in,Receipt* receipt,std::uint32_t* chunks,
    std::uint32_t* offsets,std::uint64_t* factors,std::uint32_t capacity,
    cudaStream_t stream) {
  if(!receipt || !chunks || !offsets || !factors || !capacity || capacity>262144u ||
      !stream || stream==cudaStreamLegacy || stream==cudaStreamPerThread)
    return cudaErrorInvalidValue;
  const auto blocks=(capacity+255u)/256u;
  begin<<<1,1,0,stream>>>(in,receipt,capacity);
  auto error=cudaGetLastError();if(error!=cudaSuccess)return error;
  count<<<blocks,256,0,stream>>>(in,receipt,chunks,capacity);
  error=cudaGetLastError();if(error!=cudaSuccess)return error;
  prefix<<<1,1,0,stream>>>(receipt,chunks,offsets,blocks,capacity);
  error=cudaGetLastError();if(error!=cudaSuccess)return error;
  scatter<<<blocks,256,0,stream>>>(in,receipt,offsets,factors,capacity);
  error=cudaGetLastError();if(error!=cudaSuccess)return error;
  commit<<<1,1,0,stream>>>(receipt);
  return cudaGetLastError(); // launch error != completed error, checked at receipt
}
} // namespace m129_factor_snapshot
