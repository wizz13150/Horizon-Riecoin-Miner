#pragma once
#include <cuda_runtime.h>
#include "DeviceTailLedger.cuh"
#include "TerminalPhysicalConservation.hpp"

// SOURCE integration skeleton with REAL device control launches, no fake PRP.
// Bodies is the separately supplied exact count-aware RNS adapter. No class
// instantiation can compile until that adapter implements append/drain below.
namespace m157_device_tail {
struct InputLoan {
  Frame frame{};
  const std::uint64_t* factors{};
  const std::uint32_t* count{};
  const std::uint32_t* selection_error{}; // real mutable receipt error, for v2 ingest
  // CRT BankQ1Lease alone owns ready/last-reader/reuse edges. This controller
  // must not issue a second, competing event protocol for the same bank.
};

// Bodies contract (actual implementations required; none replaced with stubs):
// queue_count()/accepted_count()/upstream_error() -> live device pointers.
// append(stream,state,loan): construct, unchanged exact PRP, stable scan,
//   append at state.append_before, queue publication; count0 writes accepted0.
// drain(stream,state): use state.drain_count/drain_prps; publish queue reset
//   ONLY for a selected drain. All body launches use THIS stream, no D2H,
//   Event/StreamSynchronize, Query, host count or host pending controller.
template<class Bodies> class Enqueuer {
  State* state_{}; Bodies& bodies_; cudaStream_t stream_{};
  std::uint64_t epoch_{}, next_sequence_{1}, next_begin_{};
  std::uint32_t capacity_{};
  bool initialized_{}, sealed_{}, failed_{};

  cudaError_t check(cudaError_t e) { if(e!=cudaSuccess)failed_=true;return e; }
  cudaError_t launch_status() { return check(cudaPeekAtLastError()); }
  cudaError_t commit_drain() {
    commit_drain_kernel<<<1,1,0,stream_>>>(state_,bodies_.queue_count(),bodies_.upstream_error());
    return launch_status();
  }
  cudaError_t drain_body_and_commit() {
    auto e=check(bodies_.drain(stream_,state_));
    return e==cudaSuccess?commit_drain():e;
  }
 public:
  Enqueuer(State* fresh_state,Bodies& bodies,cudaStream_t compute)
    :state_(fresh_state),bodies_(bodies),stream_(compute){}
  Enqueuer(const Enqueuer&)=delete;
  Enqueuer& operator=(const Enqueuer&)=delete;
  cudaStream_t stream() const {return stream_;}

  // fresh_state MUST be a new job-owned allocation, never a live/failed job.
  // No destructor frees asynchronously used storage; owning stage joins it.
  cudaError_t initialize_fresh(std::uint64_t epoch,std::uint64_t first,std::uint64_t end,
      std::uint32_t capacity,std::uint32_t threshold) {
    if(initialized_||failed_||!state_||!stream_||!epoch||first>=end||!capacity||
       capacity>UINT32_MAX/5u||!threshold||threshold>capacity||!bodies_.queue_count()||
       !bodies_.accepted_count()||!bodies_.upstream_error())return check(cudaErrorInvalidValue);
    auto e=check(cudaMemsetAsync(state_,0,sizeof(State),stream_));if(e!=cudaSuccess)return e;
    initialize_kernel<<<1,1,0,stream_>>>(state_,epoch,first,end,capacity,threshold);
    e=launch_status();if(e!=cudaSuccess)return e;
    epoch_=epoch;next_begin_=first;capacity_=capacity;initialized_=true;return cudaSuccess;
  }

  // ONLY called from CRT consume_and_queue_reuse after its ready-wait, on the
  // SAME stream. Return is after enqueueing append_q1, its LAST factor reader;
  // CRT records last-reader and queues capture reuse only after this succeeds.
  cudaError_t append_after_ready(const InputLoan& in) {
    if(!initialized_||sealed_||failed_||!in.factors||!in.count||
       in.frame.job_epoch!=epoch_||in.frame.sequence!=next_sequence_||
       in.frame.begin!=next_begin_||in.frame.begin>=in.frame.end||!in.frame.capacity||
       in.frame.capacity>capacity_)
      return check(cudaErrorInvalidValue);
    cudaError_t e=cudaSuccess;
    // Capacity and threshold are decided from REAL device input/pending counts.
    begin_prepare_append_kernel<<<1,1,0,stream_>>>(state_,in.count,bodies_.queue_count(),bodies_.upstream_error());
    if((e=launch_status())!=cudaSuccess)return e;
    if((e=drain_body_and_commit())!=cudaSuccess)return e;
    begin_append_kernel<<<1,1,0,stream_>>>(state_,in.frame,in.count,bodies_.queue_count(),bodies_.upstream_error());
    if((e=launch_status())!=cudaSuccess)return e;
    if((e=check(bodies_.append(stream_,state_,in)))!=cudaSuccess)return e;
    commit_append_kernel<<<1,1,0,stream_>>>(state_,bodies_.accepted_count(),bodies_.queue_count(),bodies_.upstream_error());
    if((e=launch_status())!=cudaSuccess)return e;
    ++next_sequence_;next_begin_=in.frame.end;return cudaSuccess;
  }

  cudaError_t force_drain() {
    if(!initialized_||sealed_||failed_)return check(cudaErrorInvalidValue);
    begin_drain_kernel<<<1,1,0,stream_>>>(state_,bodies_.queue_count(),bodies_.upstream_error(),true);
    auto e=launch_status();return e==cudaSuccess?drain_body_and_commit():e;
  }

  cudaError_t seal(const std::uint64_t* independent_q0_passed,cudaEvent_t terminal) {
    if(!independent_q0_passed||!terminal)return check(cudaErrorInvalidValue);
    auto e=force_drain();if(e!=cudaSuccess)return e;
    close_kernel<<<1,1,0,stream_>>>(state_,independent_q0_passed,bodies_.queue_count(),bodies_.upstream_error());
    if((e=launch_status())!=cudaSuccess)return e;
    e=check(cudaEventRecord(terminal,stream_));if(e==cudaSuccess)sealed_=true;return e;
  }
};

// One device packet, copied to pinned host storage only AFTER terminal work.
struct TerminalSnapshot {
  State ledger{};
  std::uint64_t q1_passed{}, physical_tail[6]{};
  std::uint64_t certified_skip[6]{},quorum_rows{};
};
__global__ void pack_terminal_kernel(const State* state,const unsigned long long* q1_passed,
    const unsigned long long* physical,TerminalSnapshot* out,
    const unsigned long long* certified_skip=nullptr,const unsigned long long* quorum=nullptr) {
  if(blockIdx.x==0 && threadIdx.x==0) {
    out->ledger=*state;out->q1_passed=*q1_passed;
    for(unsigned i=0;i<6;++i){out->physical_tail[i]=physical[i];out->certified_skip[i]=certified_skip?certified_skip[i]:0ull;}
    out->quorum_rows=quorum?*quorum:0ull;
  }
}

inline bool validate_terminal(const TerminalSnapshot& s) {
  if(s.ledger.error||s.ledger.phase!=Phase::Closed||s.ledger.pending||
     s.ledger.cursor!=s.ledger.end||s.ledger.accepted!=s.ledger.drained||
     s.ledger.accepted!=s.q1_passed)return false;
  return physical_conservation(s.ledger.entered,s.ledger.drained,s.physical_tail,s.certified_skip,s.quorum_rows);
}
} // namespace m157_device_tail
#include "ReservoirEnqueueDeviceTail.cuh"
