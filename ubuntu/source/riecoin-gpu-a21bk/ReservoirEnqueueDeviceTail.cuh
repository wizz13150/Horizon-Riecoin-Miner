#pragma once
// GLOBAL include, AFTER EnqueueDeviceTail.cuh has defined its legacy types.
// SOURCE ONLY until independently compiled and GPU-qualified. Default OFF.
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include "Q1ReservoirLedger.cuh"

namespace m183_q1_reservoir {
inline bool requested() {
  const char* v=std::getenv("ASTRA_M183_Q1_RESERVOIR");
  if(!v||!std::strcmp(v,"0"))return false;
  if(!std::strcmp(v,"1"))return true;
  throw std::runtime_error("ASTRA_M183_Q1_RESERVOIR must be exactly 0 or 1");
}

template<class Bodies> class Enqueuer {
  using LegacyState=::m157_device_tail::State;
  using InputLoan=::m157_device_tail::InputLoan;
  LegacyState* scratch_{};Bodies& bodies_;cudaStream_t stream_{};
  State* state_{};State* pinned_{};std::uint64_t* factors_{};
  std::uint64_t lease_{},job_{},first_{},end_{},next_begin_{},frames_{};
  unsigned capacity_{},optional_threshold_{};
  bool initialized_{},sealed_{},failed_{},input_reader_pending_{};
  cudaError_t check(cudaError_t e){if(e!=cudaSuccess)failed_=true;return e;}
  cudaError_t launched(){return check(cudaPeekAtLastError());}
  cudaError_t drain_optional(DrainSelection selection) {
    prepare_optional_drain<<<1,1,0,stream_>>>(state_,scratch_,bodies_.queue_count(),
      capacity_,optional_threshold_,selection);
    auto e=launched();if(e!=cudaSuccess)return e;
    e=check(bodies_.drain(stream_,scratch_));if(e!=cudaSuccess)return e;
    commit_optional_drain<<<1,1,0,stream_>>>(state_,scratch_,bodies_.queue_count());
    return launched();
  }
  cudaError_t flush_q1(bool force) {
    plan_flush<<<1,1,0,stream_>>>(state_,bodies_.counters.tested,force,
      bodies_.q1_certified_skips());
    auto e=launched();if(e!=cudaSuccess)return e;
    e=drain_optional(DrainSelection::BeforeQ1);if(e!=cudaSuccess)return e;
    prepare_pooled_append<<<1,1,0,stream_>>>(state_,scratch_,bodies_.queue_count());
    if((e=launched())!=cudaSuccess)return e;
    e=check(bodies_.append_reservoir(stream_,scratch_,state_,factors_,first_,end_,capacity_));
    if(e!=cudaSuccess)return e;
    // This is AFTER the real Q1 PRP/scan/append's last OWNED-factor reader.
    compact_residual<<<128,256,0,stream_>>>(state_,factors_);
    if((e=launched())!=cudaSuccess)return e;
    commit_flush<<<1,1,0,stream_>>>(state_,bodies_.counters.tested,
      bodies_.q1_certified_skips());
    if((e=launched())!=cudaSuccess)return e;
    return drain_optional(DrainSelection::Threshold);
  }
public:
  Enqueuer(LegacyState* scratch,Bodies& body,cudaStream_t stream,std::uint64_t lease)
    :scratch_(scratch),bodies_(body),stream_(stream),lease_(lease){}
  Enqueuer(const Enqueuer&)=delete;Enqueuer& operator=(const Enqueuer&)=delete;
  // Owning Runtime MUST have drained stream and all loan owners first. No
  // hidden hot-path synchronization or destructor-based progress mechanism.
  ~Enqueuer(){if(pinned_)cudaFreeHost(pinned_);if(factors_)cudaFree(factors_);if(state_)cudaFree(state_);}
  cudaStream_t stream()const{return stream_;}
  cudaError_t initialize_fresh(std::uint64_t job,std::uint64_t first,std::uint64_t end,
      unsigned capacity,unsigned optional_threshold) {
    constexpr unsigned target=32768u;
    if(initialized_||failed_||!scratch_||!stream_||stream_==cudaStreamLegacy||
      stream_==cudaStreamPerThread||!job||!lease_||first>=end||capacity<target||
      capacity>(1u<<24)||!optional_threshold||optional_threshold>capacity||
      !bodies_.queue_count()||!bodies_.upstream_error()||!bodies_.native_prp||
      !bodies_.counters.tested||!bodies_.counters.observed_pass)
      return check(cudaErrorInvalidValue);
    capacity_=capacity;optional_threshold_=optional_threshold;
    job_=job;first_=first;end_=end;next_begin_=first;
    auto e=check(cudaMalloc(reinterpret_cast<void**>(&state_),sizeof(State)));
    if(e!=cudaSuccess)return e;
    e=check(cudaMallocHost(reinterpret_cast<void**>(&pinned_),sizeof(State)));
    if(e!=cudaSuccess)return e;
    e=check(cudaMalloc(reinterpret_cast<void**>(&factors_),
      std::size_t(capacity+target-1u)*sizeof(std::uint64_t)));
    if(e!=cudaSuccess)return e;
    e=check(cudaMemsetAsync(scratch_,0,sizeof(LegacyState),stream_));
    if(e!=cudaSuccess)return e;
    initialize<<<1,1,0,stream_>>>(state_,bodies_.upstream_error(),job,lease_,first,end,capacity,target);
    if((e=launched())!=cudaSuccess)return e;
    initialized_=true;
    std::cout<<"phase=m183_q1_reservoir enabled=1 version=2 threshold="<<target
      <<" input_capacity="<<capacity<<" pool_capacity="<<(capacity+target-1u)
      <<" pool_bytes="<<(std::uint64_t(capacity+target-1u)*8u)
      <<" hot_count_d2h=0 bank_credit_before_q1=1 timed_q1_forces=0 compatibility_projection=2\n";
    return cudaSuccess;
  }
  cudaError_t append_after_ready(const InputLoan& in) {
    if(!initialized_||sealed_||failed_||input_reader_pending_||!in.factors||!in.count||
      !in.selection_error||in.frame.job_epoch!=job_||in.frame.sequence!=frames_+1u||
      in.frame.begin!=next_begin_||in.frame.begin>=in.frame.end||in.frame.end>end_||
      in.frame.capacity!=capacity_)return check(cudaErrorInvalidValue);
    const ::m157_device_count::CountView loan{in.count,
      const_cast<std::uint32_t*>(in.selection_error),bodies_.upstream_error()};
    if(!::m157_device_count::host_valid(loan,capacity_,stream_))return check(cudaErrorInvalidValue);
    plan_ingest<<<1,1,0,stream_>>>(state_,loan,job_,lease_,in.frame.begin,in.frame.end);
    auto e=launched();if(e!=cudaSuccess)return e;
    ingest_copy<<<128,256,0,stream_>>>(state_,in.factors,factors_);
    if((e=launched())!=cudaSuccess)return e;
    commit_ingest<<<1,1,0,stream_>>>(state_);
    if((e=launched())!=cudaSuccess)return e;
    // Caller now records the bank's ACTUAL last-reader event on this stream.
    // Do not enqueue Q1 before that event; it would delay input reuse again.
    next_begin_=in.frame.end;++frames_;input_reader_pending_=true;return cudaSuccess;
  }
  cudaError_t after_input_last_reader() {
    if(!initialized_||sealed_||failed_||!input_reader_pending_)return check(cudaErrorInvalidValue);
    input_reader_pending_=false;return flush_q1(false);
  }
  cudaError_t force_drain() {
    if(!initialized_||sealed_||failed_||input_reader_pending_)return check(cudaErrorInvalidValue);
    // Preserve the optional-result progress-point drain. Deliberately NOT a
    // Q1 force; reservoir adds bounded-by-count latency, explicitly measured.
    return drain_optional(DrainSelection::Always);
  }
  cudaError_t close_prefix_after_workers(std::uint64_t first,std::uint64_t prefix,std::uint64_t frames){
    if(!initialized_||sealed_||failed_||input_reader_pending_||first!=first_||
       prefix<=first_||prefix>=end_||next_begin_!=prefix||frames_!=frames||!frames)
      return check(cudaErrorInvalidValue);
    close_admitted_prefix<<<1,1,0,stream_>>>(state_,first_,end_,prefix,frames);
    const auto e=launched();if(e==cudaSuccess)end_=prefix;return e;
  }
  cudaError_t seal(const std::uint64_t* independent_q0,cudaEvent_t terminal,
      const unsigned long long* skipped=nullptr,const unsigned long long* quorum=nullptr) {
    if(!initialized_||sealed_||failed_||input_reader_pending_||!independent_q0||
      !terminal||!frames_||next_begin_!=end_)return check(cudaErrorInvalidValue);
    auto e=flush_q1(true);if(e!=cudaSuccess)return e;
    e=flush_q1(true);if(e!=cudaSuccess)return e;
    e=drain_optional(DrainSelection::Always);if(e!=cudaSuccess)return e;
    m183_q1_reservoir::seal<<<1,1,0,stream_>>>(state_,frames_);
    if((e=launched())!=cudaSuccess)return e;
    verify_and_project_terminal<<<1,1,0,stream_>>>(state_,scratch_,independent_q0,
      bodies_.counters.tested,bodies_.counters.observed_pass,bodies_.queue_count(),
      frames_,optional_threshold_,skipped,quorum);
    if((e=launched())!=cudaSuccess)return e;
    e=check(cudaMemcpyAsync(pinned_,state_,sizeof(State),cudaMemcpyDeviceToHost,stream_));
    if(e!=cudaSuccess)return e;
    e=check(cudaEventRecord(terminal,stream_));if(e==cudaSuccess)sealed_=true;return e;
  }
  // Caller proves the terminal stream barrier completed. This reads ONLY
  // the snapshot already copied by seal(); no new GPU query or transfer.
  void diagnose_terminal_after_actual_barrier()const {
    if(!sealed_||!pinned_)return;
    const auto& p=*pinned_;
    std::cerr<<"phase=m183_terminal_software_guard error="<<p.error
      <<" selected="<<p.selected<<" consumed="<<p.consumed
      <<" pending="<<p.pending<<" prepared="<<p.prepared_count
      <<" copy_count="<<p.copy_count<<" q1_tested_before="<<p.q1_tested_before
      <<" q1_certified_before="<<p.q1_certified_before
      <<" optional_drained="<<p.optional_drained<<" frames="<<p.frames
      <<" next_frame="<<p.next_frame<<" end="<<p.end<<" extra_GPU_reads=0\n";
  }
  cudaError_t finish_after_parent_drain(std::uint64_t expected_frames) {
    if(!sealed_||failed_||!pinned_||pinned_->error||pinned_->job!=job_||
      pinned_->lease!=lease_||pinned_->frames!=expected_frames||frames_!=expected_frames||
      pinned_->pending||pinned_->prepared_count||pinned_->copy_count||
      pinned_->selected!=pinned_->consumed||pinned_->next_frame!=end_)
      return check(cudaErrorUnknown);
    std::cout<<"phase=m183_q1_reservoir_closed version=2 selected="<<pinned_->selected
      <<" consumed="<<pinned_->consumed<<" optional_drained="<<pinned_->optional_drained
      <<" pending="<<pinned_->pending<<" error="<<pinned_->error
      <<" nonempty_flushes="<<pinned_->nonempty_flushes<<" empty_flushes="<<pinned_->empty_flushes
      <<" max_pending="<<pinned_->max_pending<<" max_prepared="<<pinned_->max_prepared
      <<" extra_factor_bytes="<<(8u*pinned_->selected)
      <<" frames="<<pinned_->frames<<" projection_physical_verifier=2\n";
    return cudaSuccess;
  }
};

// Legacy branch is kept byte-for-byte in its existing class. No work, pool
// allocation or new stream is created when the explicitly opt-in path is OFF.
template<class Bodies> class ChoiceRunner {
  bool enabled_;::m157_device_tail::Enqueuer<Bodies> old_;Enqueuer<Bodies> pool_;
public:
  ChoiceRunner(::m157_device_tail::State* s,Bodies& b,cudaStream_t stream,std::uint64_t lease)
    :enabled_(requested()),old_(s,b,stream),pool_(s,b,stream,lease){}
  cudaStream_t stream()const{return old_.stream();}
  cudaError_t initialize_fresh(std::uint64_t j,std::uint64_t b,std::uint64_t e,unsigned c,unsigned t){
    return enabled_?pool_.initialize_fresh(j,b,e,c,t):old_.initialize_fresh(j,b,e,c,t);}
  cudaError_t append_after_ready(const ::m157_device_tail::InputLoan& in){
    return enabled_?pool_.append_after_ready(in):old_.append_after_ready(in);}
  cudaError_t after_input_last_reader(){return enabled_?pool_.after_input_last_reader():cudaSuccess;}
  cudaError_t force_drain(){return enabled_?pool_.force_drain():old_.force_drain();}
  cudaError_t close_prefix_after_workers(std::uint64_t first,std::uint64_t prefix,std::uint64_t n){
    return enabled_?pool_.close_prefix_after_workers(first,prefix,n):cudaErrorInvalidValue;}
  cudaError_t seal(const std::uint64_t* q,cudaEvent_t e,const unsigned long long* skipped=nullptr,
      const unsigned long long* quorum=nullptr){return enabled_?pool_.seal(q,e,skipped,quorum):old_.seal(q,e);}
  cudaError_t finish_after_parent_drain(std::uint64_t n){return enabled_?pool_.finish_after_parent_drain(n):cudaSuccess;}
  void diagnose_terminal_after_actual_barrier()const {
    if(enabled_)pool_.diagnose_terminal_after_actual_barrier();
  }
};
} // namespace m183_q1_reservoir
