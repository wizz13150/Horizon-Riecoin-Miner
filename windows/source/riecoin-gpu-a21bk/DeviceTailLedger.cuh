#pragma once
#include <cstdint>

// SOURCE ONLY. Not compiled, GPU-qualified or installed in image215C.
// All transitions and readers execute in ONE ordered CUDA compute stream.
// No host feedback, spinning, cross-CTA barrier or concurrent state writer.
#ifdef __CUDACC__
#define M157_DTC_HD __host__ __device__
#else
#define M157_DTC_HD
#endif

namespace m157_device_tail {
enum class Phase : std::uint32_t { Unbound=0, Idle=1, Append=2, Drain=3, Closed=4, Poisoned=5 };
enum Error : std::uint32_t {
  Geometry=0x10000, WrongPhase=0x20000, Identity=0x40000, Range=0x80000,
  Capacity=0x100000, Count=0x200000, Upstream=0x400000, Overflow=0x800000,
  NotDrained=0x1000000
};
struct Frame {
  std::uint64_t job_epoch{}, sequence{}, begin{}, end{};
  std::uint32_t capacity{};
};
struct State {
  std::uint64_t job_epoch{}, first{}, end{}, cursor{}, next_sequence{};
  std::uint64_t entered{}, accepted{}, drained{}, completed_frames{};
  std::uint64_t append_end{}, append_sequence{};
  std::uint32_t capacity{}, threshold{}, pending{}, append_count{}, append_before{}, drain_count{}, drain_prps{};
  std::uint32_t error{};
  Phase phase{Phase::Unbound};
};

M157_DTC_HD inline bool poison(State& s, std::uint32_t error) {
  s.error |= error; s.phase=Phase::Poisoned; return false;
}
M157_DTC_HD inline bool upstream_ok(State& s, std::uint32_t error) {
  if(s.error || s.phase==Phase::Poisoned)return false;
  return error==0 ? true : poison(s,Upstream|error);
}
M157_DTC_HD inline bool add_ok(std::uint64_t a,std::uint64_t b) {
  return b<=UINT64_MAX-a;
}
M157_DTC_HD inline bool initialize(State& s,std::uint64_t epoch,std::uint64_t first,
    std::uint64_t end,std::uint32_t capacity,std::uint32_t threshold) {
  // Initialization of fresh storage only; reset/rebind must not erase a failure.
  if(s.phase!=Phase::Unbound || s.error)return poison(s,WrongPhase);
  if(!epoch || first>=end || !capacity || capacity>UINT32_MAX/5u ||
      !threshold || threshold>capacity)return poison(s,Geometry);
  s.job_epoch=epoch;s.first=first;s.end=end;s.cursor=first;s.next_sequence=1;
  s.capacity=capacity;s.threshold=threshold;s.phase=Phase::Idle;return true;
}

M157_DTC_HD inline bool begin_append(State& s,const Frame& f,std::uint32_t input_count,
    std::uint32_t queue_count,std::uint32_t upstream_error) {
  if(!upstream_ok(s,upstream_error))return false;
  if(s.phase!=Phase::Idle)return poison(s,WrongPhase);
  if(f.job_epoch!=s.job_epoch || f.sequence!=s.next_sequence)return poison(s,Identity);
  if(f.begin!=s.cursor || f.begin>=f.end || f.end>s.end)return poison(s,Range);
  if(s.pending>s.capacity || queue_count!=s.pending)return poison(s,Count);
  if(input_count>f.capacity || f.capacity>s.capacity || input_count>s.capacity-s.pending)
    return poison(s,Capacity);
  if(!add_ok(s.entered,input_count) || s.next_sequence==UINT64_MAX ||
      s.completed_frames==UINT64_MAX)return poison(s,Overflow);
  s.append_count=input_count;s.append_before=s.pending;
  s.append_end=f.end;s.append_sequence=f.sequence;s.phase=Phase::Append;return true;
}

M157_DTC_HD inline bool commit_append(State& s,std::uint32_t accepted_count,
    std::uint32_t queue_count,std::uint32_t upstream_error) {
  if(!upstream_ok(s,upstream_error))return false;
  if(s.phase!=Phase::Append)return poison(s,WrongPhase);
  if(accepted_count>s.append_count || accepted_count>s.capacity-s.append_before ||
      queue_count!=s.append_before+accepted_count)return poison(s,Count);
  if(!add_ok(s.accepted,accepted_count))return poison(s,Overflow);
  s.entered+=s.append_count;s.accepted+=accepted_count;s.pending=queue_count;
  s.cursor=s.append_end;s.next_sequence=s.append_sequence+1;++s.completed_frames;
  s.phase=Phase::Idle;return true;
}

M157_DTC_HD inline bool begin_drain(State& s,std::uint32_t queue_count,
    std::uint32_t upstream_error,bool force) {
  if(!upstream_ok(s,upstream_error))return false;
  if(s.phase!=Phase::Idle)return poison(s,WrongPhase);
  if(s.pending>s.capacity || queue_count!=s.pending)return poison(s,Count);
  s.drain_count=(force || s.pending>=s.threshold)?s.pending:0;
  s.drain_prps=5u*s.drain_count;
  s.phase=Phase::Drain;return true;
}
// Required BEFORE append: threshold alone is not a capacity admission rule.
// next_input_count is loaded from the actual device publication, not host.
M157_DTC_HD inline bool begin_prepare_append(State& s,std::uint32_t next_input_count,
    std::uint32_t queue_count,std::uint32_t upstream_error) {
  if(!upstream_ok(s,upstream_error))return false;
  if(s.phase!=Phase::Idle)return poison(s,WrongPhase);
  if(s.pending>s.capacity || queue_count!=s.pending)return poison(s,Count);
  if(next_input_count>s.capacity)return poison(s,Capacity);
  return begin_drain(s,queue_count,0,next_input_count>s.capacity-s.pending);
}
M157_DTC_HD inline bool commit_drain(State& s,std::uint32_t queue_count,
    std::uint32_t upstream_error) {
  if(!upstream_ok(s,upstream_error))return false;
  if(s.phase!=Phase::Drain)return poison(s,WrongPhase);
  const std::uint32_t expected=s.drain_count?s.pending-s.drain_count:s.pending;
  if(queue_count!=expected || s.drain_count>s.pending)return poison(s,Count);
  if(!add_ok(s.drained,s.drain_count))return poison(s,Overflow);
  s.drained+=s.drain_count;s.pending=queue_count;s.phase=Phase::Idle;return true;
}
M157_DTC_HD inline bool close(State& s,std::uint64_t expected_entered,
    std::uint32_t queue_count,std::uint32_t upstream_error) {
  if(!upstream_ok(s,upstream_error))return false;
  if(s.phase!=Phase::Idle)return poison(s,WrongPhase);
  if(s.cursor!=s.end || s.pending || queue_count || s.drained!=s.accepted)
    return poison(s,NotDrained);
  if(s.entered!=expected_entered)return poison(s,Count);
  s.phase=Phase::Closed;return true;
}

// The separate co-designed DeviceCountView.cuh owns the PRP-facing view.
// Q1 points to append_count; optional5 to drain_prps. Its error pointer is
// &State.error and its upstream pointer is the REAL construction/queue error.
// Validate allocation bound and use atomic error reads when other lanes may
// atomicOr the same word. No copied host count or second State-shaped view.

#ifdef __CUDACC__
// One control thread, ordinary ordered kernels. No output readback here.
// Upstream is also written by compaction on another stream. A plain read
// racing its atomicOr is illegal; this monotone word needs an atomic load.
__device__ __forceinline__ std::uint32_t load_upstream(const std::uint32_t* error) {
  return atomicAdd(const_cast<std::uint32_t*>(error),0u);
}
// Caller must publish State{} to FRESH storage once before this initializer.
// cudaMalloc alone does not initialize State; no failure-reset on existing jobs.
__global__ void initialize_kernel(State* s,std::uint64_t epoch,std::uint64_t first,
    std::uint64_t end,std::uint32_t capacity,std::uint32_t threshold) {
  if(blockIdx.x==0 && threadIdx.x==0)initialize(*s,epoch,first,end,capacity,threshold);
}
__global__ void begin_prepare_append_kernel(State* s,const std::uint32_t* input_count,
    const std::uint32_t* queue_count,const std::uint32_t* error) {
  if(blockIdx.x==0 && threadIdx.x==0)begin_prepare_append(*s,*input_count,*queue_count,load_upstream(error));
}
__global__ void begin_append_kernel(State* s,Frame f,const std::uint32_t* input_count,
    const std::uint32_t* queue_count,const std::uint32_t* error) {
  if(blockIdx.x==0 && threadIdx.x==0)begin_append(*s,f,*input_count,*queue_count,load_upstream(error));
}
__global__ void commit_append_kernel(State* s,const std::uint32_t* accepted_count,
    const std::uint32_t* queue_count,const std::uint32_t* error) {
  if(blockIdx.x==0 && threadIdx.x==0)commit_append(*s,*accepted_count,*queue_count,load_upstream(error));
}
__global__ void begin_drain_kernel(State* s,const std::uint32_t* queue_count,
    const std::uint32_t* error,bool force) {
  if(blockIdx.x==0 && threadIdx.x==0)begin_drain(*s,*queue_count,load_upstream(error),force);
}
__global__ void commit_drain_kernel(State* s,const std::uint32_t* queue_count,
    const std::uint32_t* error) {
  if(blockIdx.x==0 && threadIdx.x==0)commit_drain(*s,*queue_count,load_upstream(error));
}
__global__ void close_kernel(State* s,const std::uint64_t* expected_entered,
    const std::uint32_t* queue_count,const std::uint32_t* error) {
  if(blockIdx.x==0 && threadIdx.x==0)close(*s,*expected_entered,*queue_count,load_upstream(error));
}
#endif
} // namespace m157_device_tail
#undef M157_DTC_HD
