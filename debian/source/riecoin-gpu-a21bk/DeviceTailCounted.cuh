#pragma once
// Included INSIDE the existing stage namespace, after the original
// riecoin_rlow_q1_tail_queue.cuh. Global CountView/dispatch must be included
// earlier by r251. No independent copy of Binding, Frame, Queue or Counters.
#ifndef M157_DEVICE_COUNT_VIEW_GLOBAL
#error "Include DeviceCountView.cuh at global scope first"
#endif
namespace m157_counted_tail {
using ::m157_device_count::CountView;
using namespace rlow_q1_tail;
constexpr unsigned Threads=256u;

__device__ __forceinline__ void fail(CountView v,DeviceQueue q,unsigned bit) {
  atomicOr(q.error,bit);
  ::m157_device_count::poison(v,bit);
}
__device__ __forceinline__ bool row_count(CountView v,unsigned capacity,
    unsigned& count) {
  return ::m157_device_count::bounded_count(v,capacity,count);
}

__global__ void construct_q1_counted(const std::uint64_t* factors,CountView view,
    unsigned capacity,const cgbn_mem_t<1280u>* base,
    const cgbn_mem_t<1280u>* primorial,std::uint64_t anchor,unsigned offset,
    cgbn_mem_t<1280u>* workspace,std::uint8_t* flags) {
  const auto i=blockIdx.x*blockDim.x+threadIdx.x;
  unsigned count;
  if(!row_count(view,capacity,count) || i>=count)return;
  flags[i]=::m157_device_count::NoVerdict;
  if(!::m157_device_count::healthy(view))return;
  if(factors[i]<anchor || !pack_relative64(workspace[i]._limbs,
      base->_limbs,primorial->_limbs,factors[i]-anchor,offset))
    ::m157_device_count::poison(view,1u);
}

__global__ void scan_flags_counted(const std::uint8_t* flags,CountView view,
    unsigned capacity,unsigned* prefixes,unsigned* chunks) {
  using Scan=cub::BlockScan<unsigned,Threads>;
  __shared__ typename Scan::TempStorage temporary;
  const auto i=blockIdx.x*Threads+threadIdx.x;
  unsigned count;
  const bool bounded=row_count(view,capacity,count);
  // Every thread participates in the block scan, including count0 and tails.
  // Unknown is not a nonzero pass. Any malformed flag poisons the transaction.
  const bool active=bounded && i<count && ::m157_device_count::healthy(view);
  unsigned value=0;
  if(active) {
    const auto f=flags[i];
    if(f>1u)::m157_device_count::poison(view,::m157_device_count::UnknownVerdict);
    else value=f==1u?1u:0u;
  }
  unsigned prefix=0,total=0;
  Scan(temporary).ExclusiveSum(value,prefix,total);
  if(bounded && i<count)prefixes[i]=prefix;
  if(threadIdx.x==0)chunks[blockIdx.x]=total;
}

__global__ void scan_chunks_counted(const unsigned* chunks,CountView view,
    unsigned capacity,unsigned* offsets,unsigned* accepted) {
  using Scan=cub::BlockScan<unsigned,Threads>;
  __shared__ typename Scan::TempStorage temporary;
  __shared__ unsigned count,blocks,carry,ok;
  if(threadIdx.x==0) {
    ok=row_count(view,capacity,count) && ::m157_device_count::healthy(view);
    blocks=ok ? (count+Threads-1u)/Threads : 0u;
    carry=0;
  }
  __syncthreads();
  for(unsigned begin=0;begin<blocks;begin+=Threads) {
    const auto i=begin+threadIdx.x;
    const auto value=i<blocks?chunks[i]:0u;
    unsigned prefix=0,total=0;
    Scan(temporary).ExclusiveSum(value,prefix,total);
    __syncthreads();
    if(i<blocks)offsets[i]=carry+prefix;
    __syncthreads();
    if(threadIdx.x==0)carry+=total;
    __syncthreads();
  }
  if(threadIdx.x==0)*accepted=ok?carry:0u;
}

__global__ void append_q1_counted(const std::uint64_t* factors,
    const std::uint8_t* flags,CountView view,unsigned capacity,
    const unsigned* prefixes,const unsigned* offsets,const unsigned* accepted,
    const unsigned* device_before,Frame frame,DeviceQueue queue,DeviceCounters c) {
  const auto i=blockIdx.x*blockDim.x+threadIdx.x;
  unsigned count;
  if(!row_count(view,capacity,count) || i>=count ||
      !::m157_device_count::healthy(view))return;
  const auto before=*device_before;
  if(*queue.count!=before || before>queue.capacity ||
      *accepted>count || *accepted>queue.capacity-before ||
      factors[i]<frame.begin || factors[i]>=frame.end || flags[i]>1u) {
    fail(view,queue,2u);return;
  }
  atomicAdd(c.tested,1ull);
  if(flags[i]==0u) {
    const auto sample=atomicAdd(c.rejected+1u,1ull);
    if(sample<c.sample_limit)c.samples[c.sample_limit+sample]=factors[i];
    return;
  }
  const auto rank=offsets[i/Threads]+prefixes[i];
  if(rank>=*accepted) {fail(view,queue,4u);return;}
  queue.factors[before+rank]=factors[i];
  atomicAdd(c.observed_pass,1ull);atomicAdd(c.active,1ull);atomicAdd(c.strict,1ull);
}

__global__ void commit_append_counted(DeviceQueue queue,CountView view,
    unsigned capacity,const unsigned* device_before,const unsigned* accepted) {
  if(blockIdx.x || threadIdx.x)return;
  unsigned count;
  if(!row_count(view,capacity,count) || !::m157_device_count::healthy(view))return;
  const auto before=*device_before;
  if(*queue.count!=before || before>queue.capacity || *accepted>count ||
      *accepted>queue.capacity-before) {fail(view,queue,8u);return;}
  *queue.count=before+*accepted;  // published BEFORE root's commit_append ledger
}

__global__ void construct_tail_counted(DeviceQueue queue,CountView rows,CountView physical,
    const cgbn_mem_t<1280u>* base,const cgbn_mem_t<1280u>* primorial,
    std::uint64_t anchor,const unsigned* offsets6,cgbn_mem_t<1280u>* workspace,
    std::uint8_t* flags) {
  const auto output=blockIdx.x*blockDim.x+threadIdx.x;
  unsigned count,prps;
  if(!row_count(rows,queue.capacity,count) ||
      !row_count(physical,5u*queue.capacity,prps))return;
  if(count>UINT32_MAX/5u || prps!=5u*count) {
    if(output==0)fail(rows,queue,16u);return;
  }
  if(count==0u)return;  // no-op drain leaves any sub-threshold queue pending
  if(*queue.count!=count) {if(output==0)fail(rows,queue,16u);return;}
  if(output>=5u*count)return;
  flags[output]=::m157_device_count::NoVerdict;
  if(!::m157_device_count::healthy(rows))return;
  const auto f=queue.factors[output/5u];
  if(f<anchor || !pack_relative64(workspace[output]._limbs,base->_limbs,
      primorial->_limbs,f-anchor,offsets6[output%5u+1u]))fail(rows,queue,32u);
}

__global__ void reduce_tail_counted(const std::uint8_t* flags,CountView rows,
    DeviceQueue queue,DeviceCounters c) {
  const auto i=blockIdx.x*blockDim.x+threadIdx.x;
  unsigned count;
  if(!row_count(rows,queue.capacity,count) || i>=count ||
      !::m157_device_count::healthy(rows))return;
  if(*queue.count!=count) {fail(rows,queue,64u);return;}
  // Validate all physical flags before counting/classifying this row. This
  // preserves unknown rather than reinterpreting a sentinel as pass/composite.
  for(unsigned m=0;m<5u;++m)
    if(flags[5u*i+m]>1u) {fail(rows,queue,512u);return;}
  std::uint8_t mask=1u;  // Q1 really passed queue admission
  for(unsigned member=1;member<6u;++member) {
    atomicAdd(c.tested+member,1ull);
    if(flags[5u*i+member-1u]) {
      mask|=static_cast<std::uint8_t>(1u<<member);
      atomicAdd(c.observed_pass+member,1ull);
    }
  }
  const Classification result=classify(mask,63u);  // original policy unchanged
  for(unsigned member=1;member<6u;++member) {
    if(result.active&(1u<<member))atomicAdd(c.active+member,1ull);
    if(result.strict&(1u<<member))atomicAdd(c.strict+member,1ull);
  }
  if(!result.complete) {
    const auto stage=result.reject_stage;
    const auto sample=atomicAdd(c.rejected+stage,1ull);
    if(sample<c.sample_limit)c.samples[static_cast<std::size_t>(stage)*c.sample_limit+sample]=queue.factors[i];
  } else {
    const auto out=atomicAdd(c.complete_count,1ull);
    if(out>=c.complete_capacity)fail(rows,queue,128u);
    else c.complete[out]=queue.factors[i];
  }
}

__global__ void commit_drain_counted(DeviceQueue queue,CountView rows) {
  if(blockIdx.x || threadIdx.x)return;
  unsigned count;
  if(!row_count(rows,queue.capacity,count) || !::m157_device_count::healthy(rows))return;
  // A threshold-not-reached drain has count0 while the queue remains pending.
  // It is NOT permission to empty a nonzero queue.
  if(count==0u)return;
  if(*queue.count!=count) {fail(rows,queue,256u);return;}
  *queue.count=0u;  // root commits its ledger AFTER this publication
}

inline unsigned blocks(unsigned count) {
  return static_cast<unsigned>((static_cast<std::uint64_t>(count)+Threads-1u)/Threads);
}
struct AppendBuffers {
  const std::uint64_t* factors;
  cgbn_mem_t<1280u>* workspace;
  std::uint8_t* flags;
  unsigned* prefixes;
  unsigned* chunks;
  unsigned* offsets;
  unsigned* accepted;
};
inline bool append_buffers_valid(AppendBuffers b) {
  return b.factors && b.workspace && b.flags && b.prefixes && b.chunks && b.offsets && b.accepted;
}

// The caller/root transaction controller performs begin_append first and
// commit_append AFTER this body, in the SAME explicit stream. No host count,
// copy, synchronization, event query, timing receipt or CPU controller here.
// PRP is an injected real host launcher; it must use view/capacity as passed.
template<class ExactPrpLauncher>
inline cudaError_t enqueue_append_body(AppendBuffers b,CountView view,unsigned capacity,
    const unsigned* device_before,Frame frame,DeviceQueue queue,DeviceCounters counters,
    const cgbn_mem_t<1280u>* base,const cgbn_mem_t<1280u>* primorial,
    std::uint64_t anchor,unsigned q1_offset,cudaStream_t stream,ExactPrpLauncher prp) {
  if(!append_buffers_valid(b) || !device_before || !base || !primorial ||
      !queue.factors || !queue.count || !queue.error ||
      !::m157_device_count::host_valid(view,capacity,stream) ||
      capacity>queue.capacity || frame.begin>=frame.end)return cudaErrorInvalidValue;
  // queue.error is a real independent fatal in the existing pipeline. A null
  // upstream is illegal unless the two fatal pointers are actually identical.
  if(view.error!=queue.error && view.upstream_error!=queue.error)return cudaErrorInvalidValue;
  const auto grid=blocks(capacity);
  construct_q1_counted<<<grid,Threads,0,stream>>>(b.factors,view,capacity,base,primorial,
      anchor,q1_offset,b.workspace,b.flags);
  auto e=cudaGetLastError();if(e!=cudaSuccess)return e;
  e=prp(b.workspace,b.flags,view,capacity,stream);if(e!=cudaSuccess)return e;
  scan_flags_counted<<<grid,Threads,0,stream>>>(b.flags,view,capacity,b.prefixes,b.chunks);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  scan_chunks_counted<<<1,Threads,0,stream>>>(b.chunks,view,capacity,b.offsets,b.accepted);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  append_q1_counted<<<grid,Threads,0,stream>>>(b.factors,b.flags,view,capacity,
      b.prefixes,b.offsets,b.accepted,device_before,frame,queue,counters);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  commit_append_counted<<<1,1,0,stream>>>(queue,view,capacity,device_before,b.accepted);
  return cudaGetLastError();
}

template<class ExactPrpLauncher>
inline cudaError_t enqueue_drain_body(CountView rows,CountView physical,
    DeviceQueue queue,DeviceCounters counters,cgbn_mem_t<1280u>* workspace,
    std::uint8_t* flags,const cgbn_mem_t<1280u>* base,
    const cgbn_mem_t<1280u>* primorial,std::uint64_t anchor,
    const unsigned* offsets6,cudaStream_t stream,ExactPrpLauncher prp) {
  if(!workspace || !flags || !base || !primorial || !offsets6 || !queue.factors ||
      !queue.count || !queue.error || !queue.capacity || queue.capacity>UINT32_MAX/5u ||
      !::m157_device_count::host_valid(rows,queue.capacity,stream) ||
      !::m157_device_count::host_valid(physical,5u*queue.capacity,stream) ||
      rows.error!=physical.error || rows.upstream_error!=physical.upstream_error)
    return cudaErrorInvalidValue;
  if(rows.error!=queue.error && rows.upstream_error!=queue.error)return cudaErrorInvalidValue;
  construct_tail_counted<<<blocks(5u*queue.capacity),Threads,0,stream>>>(queue,rows,physical,
      base,primorial,anchor,offsets6,workspace,flags);
  auto e=cudaGetLastError();if(e!=cudaSuccess)return e;
  e=prp(workspace,flags,physical,5u*queue.capacity,stream);if(e!=cudaSuccess)return e;
  reduce_tail_counted<<<blocks(queue.capacity),Threads,0,stream>>>(flags,rows,queue,counters);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  commit_drain_counted<<<1,1,0,stream>>>(queue,rows);
  return cudaGetLastError();
}
}  // namespace m157_counted_tail
