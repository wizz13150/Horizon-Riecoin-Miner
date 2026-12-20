#pragma once
// SOURCE ONLY: not compiled, not integrated, not numerical acceptance.
// Global include after DeviceCountView.cuh. One explicit nonblocking tail
// stream owns metadata; Q0 producer/calculator streams remain independent.
// A bank is borrowed only until ingest_copy completes. PRP reads OWNED pool.
#include <cuda_runtime.h>
#include <cstdint>
#include "DeviceCountView.cuh"

namespace m183_q1_reservoir {
enum : std::uint32_t { BadBinding=1u, BadCount=2u, BadFactor=4u,
                      BadOrder=8u, UnpaidPRP=16u, Unsealed=32u };
struct State {
  std::uint64_t job, lease, first, end, next_frame;
  std::uint64_t selected, consumed, frames, q1_tested_before;
  std::uint64_t q1_certified_before;
  std::uint64_t nonempty_flushes, empty_flushes;
  std::uint64_t optional_drained;
  std::uint64_t copy_begin, copy_end;
  std::uint32_t input_capacity, threshold, capacity, pending;
  std::uint32_t copy_count, copy_offset, prepared_count, error;
  std::uint32_t max_pending, max_prepared;
  std::uint32_t* upstream_error;
};
__device__ inline void fail(State* s,std::uint32_t bit) {
  atomicOr(&s->error,bit);
  if(s->upstream_error)atomicOr(s->upstream_error,bit);
}
__device__ inline bool healthy(State* s) {
  return atomicAdd(&s->error,0u)==0u && s->upstream_error &&
    atomicAdd(s->upstream_error,0u)==0u;
}
// FRESH setup only. Caller must provide disjoint real allocations, an already
// initialized job fatal, and host_valid CountViews on every subsequent use.
__global__ void initialize(State* s,std::uint32_t* fatal,std::uint64_t job,
    std::uint64_t lease,std::uint64_t first,std::uint64_t end,
    std::uint32_t input_capacity,std::uint32_t threshold) {
  if(blockIdx.x||threadIdx.x)return;
  *s=State{};s->upstream_error=fatal;s->job=job;s->lease=lease;
  s->first=first;s->end=end;s->next_frame=first;
  if(!fatal||!job||!lease||first>=end||!input_capacity||
      input_capacity>(1u<<24)||!threshold||threshold>input_capacity) {
    fail(s,BadBinding);return;
  }
  s->input_capacity=input_capacity;s->threshold=threshold;
  s->capacity=input_capacity+threshold-1u;
}
__global__ void plan_ingest(State* s,m157_device_count::CountView loan,
    std::uint64_t job,std::uint64_t lease,std::uint64_t begin,std::uint64_t end) {
  if(blockIdx.x||threadIdx.x)return;
  s->copy_count=0u;
  if(!healthy(s))return;
  std::uint32_t count=0u;
  if(!m157_device_count::bounded_count(loan,s->input_capacity,count)||
      !m157_device_count::healthy(loan)){fail(s,BadCount);return;}
  if(job!=s->job||lease!=s->lease||begin!=s->next_frame||begin>=end||
      end>s->end||s->prepared_count||s->pending>=s->threshold) {
    fail(s,BadOrder);return;
  }
  if(count>s->capacity-s->pending){fail(s,BadCount);return;}
  s->copy_offset=s->pending;s->copy_count=count;
  s->copy_begin=begin;s->copy_end=end;
}
__global__ void ingest_copy(State* s,const std::uint64_t* borrowed,
    std::uint64_t* owned) {
  if(!borrowed||!owned){if(!blockIdx.x&&!threadIdx.x)fail(s,BadBinding);return;}
  if(!healthy(s))return;
  const std::uint32_t count=s->copy_count,offset=s->copy_offset;
  for(std::uint32_t i=blockIdx.x*blockDim.x+threadIdx.x;i<count;
      i+=gridDim.x*blockDim.x) {
    const auto factor=borrowed[i];
    if(factor<s->copy_begin||factor>=s->copy_end){fail(s,BadFactor);return;}
    owned[offset+i]=factor;
  }
}
// Record the INPUT LOAN last-reader event after ingest_copy, not after PRP.
// This commit reads only OWNED metadata, never the bank's factors/header.
__global__ void commit_ingest(State* s) {
  if(blockIdx.x||threadIdx.x||!healthy(s))return;
  const std::uint64_t next=s->selected+s->copy_count;
  if(next<s->selected||next>s->end-s->first){fail(s,BadCount);return;}
  s->pending=s->copy_offset+s->copy_count;s->selected=next;
  if(s->pending>s->max_pending)s->max_pending=s->pending;
  s->next_frame=s->copy_end;++s->frames;s->copy_count=0u;
}
// Count remains GPU-side. Always enqueue the same finite pipeline; count0
// makes its arithmetic kernels no-ops, without host feedback or a CPU fence.
__global__ void plan_flush(State* s,const unsigned long long* q1_tested,
    bool force,const unsigned long long* certified_skip=nullptr) {
  if(blockIdx.x||threadIdx.x)return;
  s->prepared_count=0u;
  if(!healthy(s))return;
  if(!q1_tested){fail(s,BadBinding);return;}
  if(s->pending>s->capacity){fail(s,BadCount);return;}
  s->q1_tested_before=atomicAdd(const_cast<unsigned long long*>(q1_tested),0ull);
  s->q1_certified_before=certified_skip?
    atomicAdd(const_cast<unsigned long long*>(certified_skip),0ull):0ull;
  if(force||s->pending>=s->threshold)
    s->prepared_count=s->pending<s->input_capacity?s->pending:s->input_capacity;
  if(s->prepared_count>s->max_prepared)s->max_prepared=s->prepared_count;
}
// External adapter MUST first conditionally drain the optional queue, then
// run the SAME exact Q1 construct/PRP/scan/append body with CountView:
// {&s->prepared_count,&s->error,s->upstream_error},capacity=input_capacity.
// Factors were checked at ingest against EACH actual frame's exact bounds;
// downstream pooled Frame uses immutable full-job bounds, not fake bank IDs.
// Each logical row pays EITHER one actual Q1 test OR one independently
// certified composite skip. Never relabel a skip as a physical PRP.
__global__ void compact_residual(State* s,std::uint64_t* owned) {
  if(!healthy(s)||!s->prepared_count)return;
  if(!owned){if(!blockIdx.x&&!threadIdx.x)fail(s,BadBinding);return;}
  const auto take=s->prepared_count;
  if(take>s->pending){if(!blockIdx.x&&!threadIdx.x)fail(s,BadCount);return;}
  const auto left=s->pending-take;
  // A partial flush necessarily consumed input_capacity; left<threshold<=
  // input_capacity, hence source[take,take+left) and dest[0,left) DISJOINT.
  if(left&&(take!=s->input_capacity||left>=s->threshold||left>take)) {
    if(!blockIdx.x&&!threadIdx.x)fail(s,BadCount);return;
  }
  for(std::uint32_t i=blockIdx.x*blockDim.x+threadIdx.x;i<left;
      i+=gridDim.x*blockDim.x)owned[i]=owned[take+i];
}
__global__ void commit_flush(State* s,const unsigned long long* q1_tested,
    const unsigned long long* certified_skip=nullptr) {
  if(blockIdx.x||threadIdx.x||!healthy(s))return;
  if(!q1_tested){fail(s,BadBinding);return;}
  const auto after=atomicAdd(const_cast<unsigned long long*>(q1_tested),0ull);
  const auto certified_after=certified_skip?
    atomicAdd(const_cast<unsigned long long*>(certified_skip),0ull):0ull;
  if(after<s->q1_tested_before||certified_after<s->q1_certified_before||
      after-s->q1_tested_before>s->prepared_count||
      certified_after-s->q1_certified_before!=
        s->prepared_count-(after-s->q1_tested_before)) {
    fail(s,UnpaidPRP);return;
  }
  if(s->prepared_count>s->pending){fail(s,BadCount);return;}
  if(s->prepared_count)++s->nonempty_flushes;else ++s->empty_flushes;
  s->pending-=s->prepared_count;s->consumed+=s->prepared_count;
  s->prepared_count=0u;
}
// EOF performs TWO force-flush pipelines: capacity=input_capacity+threshold-1
// <2*input_capacity. No unknown host count or unbounded device wait is needed.
__global__ void seal(State* s,std::uint64_t expected_frames) {
  if(blockIdx.x||threadIdx.x||!healthy(s))return;
  if(s->pending||s->prepared_count||s->copy_count||s->selected!=s->consumed||
      s->next_frame!=s->end||s->frames!=expected_frames)fail(s,Unsealed);
}
} // namespace m183_q1_reservoir
