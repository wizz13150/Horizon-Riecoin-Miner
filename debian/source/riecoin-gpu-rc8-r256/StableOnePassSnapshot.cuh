#pragma once
#include "StableFactorSnapshot.cuh"
namespace m129_factor_snapshot {
// Independent one-CTA alternative; stable by dense row, no grid lookback or
// inter-CTA publication spin. Work is bounded by count<=262144, but concurrency
// is only ONE 256-thread CTA/source. It is not presumed faster.
__global__ void stable_one_pass(Input in,Receipt* receipt,std::uint64_t* factors,
                                std::uint32_t capacity) {
  __shared__ std::uint32_t n,base,error,warp_counts[8],warp_offsets[8];
  const auto tid=threadIdx.x,lane=tid&31u,warp=tid>>5;
  if(!tid) {
    base=0;error=0;n=0;
    *receipt={in.generation,in.lease,in.job_epoch,0,0,0,0,0,Pending,0};
    if(blockDim.x!=256u || blockIdx.x || !capacity || capacity>262144u ||
        !binding(in) || in.ticket->count>capacity)error=Binding;
    else {
      n=in.ticket->count;receipt->source_sequence=in.ticket->source.sequence;
      receipt->source_generation=in.ticket->source.generation;
      receipt->source_origin=in.ticket->source.origin;
      receipt->source_slot=in.ticket->source.slot;
    }
  }
  __syncthreads();
  // The launcher enforces exactly one CTA of256; invalid geometry is not a
  // supported direct entry. This early exit avoids indexing warps[8] on misuse.
  if(blockDim.x!=256u || gridDim.x!=1u)return;
  for(std::uint32_t first=0;first<n;first+=256u) {
    const auto local=first+tid;
    std::uint32_t pass=0;
    if(local<n) {
      const auto row=in.ticket->offset+local;
      const auto identity=in.identities[row];
      if(!r105::same_source(identity.source,in.ticket->source) ||
          identity.physical>=in.ticket->source.capacity)atomicOr(&error,static_cast<std::uint32_t>(Identity));
      const auto v=in.verdicts[row];
      if(in.factors[row]<in.expected_origin || in.factors[row]>=in.expected_end)
        atomicOr(&error,static_cast<std::uint32_t>(Domain));
      if(v>1u)atomicOr(&error,static_cast<std::uint32_t>(Verdict));
      else pass=v;
    }
    const auto mask=__ballot_sync(0xffffffffu,pass==1u);
    if(!lane)warp_counts[warp]=__popc(mask);
    __syncthreads();
    if(!tid) {
      std::uint32_t total=0;
      for(unsigned w=0;w<8;++w){warp_offsets[w]=total;total+=warp_counts[w];}
      if(total>capacity-base)error|=Capacity;
    }
    __syncthreads();
    if(pass && !error) {
      const auto lower=lane ? ((std::uint32_t{1}<<lane)-1u) : 0u;
      const auto output=base+warp_offsets[warp]+__popc(mask&lower);
      factors[output]=in.factors[in.ticket->offset+local];
    }
    __syncthreads();
    if(!tid)base+=warp_offsets[7]+warp_counts[7];
    __syncthreads();
  }
  // All threads completed their factor writes before publication. External
  // consumer MUST still wait kernel-end/recorded ready, not poll state alone.
  if(!tid) {receipt->count=base;receipt->error=error;receipt->state=error?Failed:Complete;}
}
inline cudaError_t launch_one_pass(Input in,Receipt* receipt,std::uint64_t* factors,
                                  std::uint32_t capacity,cudaStream_t stream) {
  if(!receipt || !factors || !capacity || capacity>262144u ||
      !stream || stream==cudaStreamLegacy || stream==cudaStreamPerThread)return cudaErrorInvalidValue;
  stable_one_pass<<<1,256,0,stream>>>(in,receipt,factors,capacity);return cudaGetLastError();
}
} // namespace m129_factor_snapshot
