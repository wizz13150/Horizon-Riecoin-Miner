#pragma once
// SOURCE ONLY: no CUDA call has been executed to qualify this construction.
#include <cuda.h>
#include <cuda_runtime.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>
namespace m129_bank_export {
struct Identity {
  std::uint64_t job{},lease{},bank_generation{},source_sequence{},source_generation{};
  std::uint64_t origin{},end{};
  std::uint32_t ordinal{},sources{},source_slot{};
};
inline bool valid(Identity x) {
  return x.job && x.lease && x.bank_generation && x.source_sequence &&
    x.source_generation && x.sources && x.sources<=4 && x.ordinal<x.sources && x.source_slot<8 && x.origin<x.end;
}
inline bool same(Identity a,Identity b) {
  return a.job==b.job && a.lease==b.lease && a.bank_generation==b.bank_generation &&
    a.source_sequence==b.source_sequence && a.source_generation==b.source_generation &&
    a.ordinal==b.ordinal && a.sources==b.sources && a.source_slot==b.source_slot &&
    a.origin==b.origin && a.end==b.end;
}
inline bool same_bank(Identity a,Identity b) {
  return a.job==b.job && a.lease==b.lease && a.bank_generation==b.bank_generation;
}
inline void need(bool ok,const char* message) {if(!ok)throw std::runtime_error(message);}
inline void check(cudaError_t e,const char* message) {need(e==cudaSuccess,message);}
inline bool explicit_stream(cudaStream_t stream) {
  return stream && stream!=cudaStreamLegacy && stream!=cudaStreamPerThread;
}
// Phase meanings remain the ORIGINAL SIX adjacent intervals:
// reset; private sieve/scan/pack; queue compact; PRP; pass compact; tuple enqueue.
// In the Rail path the final tuple interval NEVER meant the deferred GPU tail.
// Native shared bank arithmetic is a SEPARATE event pair, counted once/bank.
struct TimingSample {
  Identity identity{};
  std::array<double,6> phase_ms{};
  double native_bank_ms{};
  bool completed{};
};
struct Reservation {
  Identity identity{};
  std::uint64_t serial{};
  std::uint32_t slot{};
};
struct Counts {
  std::uint64_t captured{},q0_submitted{},q0_completed{};
  std::uint64_t export_submitted{},export_committed{},export_factors{};
  std::uint64_t input_copies_completed{},tail_verified_frames{},exact_results_verified{};
  bool gpu_tail_drained{},exact_terminal{};
};
struct ExactTerminal {
  std::uint64_t job{},captured{},q0_submitted{},q0_completed{};
  std::uint64_t exact_enqueued{},exact_completed{},collector_drained{};
  std::uint64_t bank_pending{},export_pending{},tail_pending{};
  bool capture_joined{},submitter_joined{},snapshotter_joined{},collector_joined{},exact_joined{};
  std::uint32_t errors{};
};

// Preallocate one capsule per live BANK source segment (4*4=16), not per Rail
// slot. One host owner at a time, ownership transferred through bounded queues.
// No copy/move of event ownership. Caller closes only after all workers joined.
class TimingCapsule {
  std::array<cudaEvent_t,7> phases_{};
  std::array<cudaEvent_t,7> allocated_events_{};
  Identity identity_{};
  unsigned next_{};
  bool allocated_{},active_{},harvested_{},failed_{};
public:
  TimingCapsule()=default;
  TimingCapsule(const TimingCapsule&)=delete;
  TimingCapsule& operator=(const TimingCapsule&)=delete;
  void allocate() {
    need(!allocated_,"timing capsule double allocation");
    try { for(auto& e:phases_)check(cudaEventCreate(&e),"bank phase event create"); }
    catch(...) {for(auto& e:phases_)if(e){cudaEventDestroy(e);e=nullptr;}throw;}
    allocated_events_=phases_;allocated_=true;
  }
  void begin(Identity id) {
    need(allocated_ && valid(id) && !active_,"timing capsule stale/active begin");
    identity_=id;next_=0;active_=true;harvested_=failed_=false;
  }
  void record(unsigned phase,cudaStream_t stream) {
    need(active_ && !failed_ && phase==next_ && phase<7 && explicit_stream(stream),
      "bank phase order/explicit stream");
    const auto e=cudaEventRecord(phases_[phase],stream);
    if(e!=cudaSuccess){failed_=true;throw std::runtime_error("bank phase record failed");}
    ++next_; // acknowledgment only AFTER actual event submission succeeded
  }
  // The caller transfers ownership of the producing six-event capsule to THIS
  // same bank generation before source reuse. These handles are borrowed only
  // until sample copy; close destroys allocated_events_, never borrowed events.
  void adopt_submitted_phase(unsigned phase,cudaEvent_t event) {
    need(active_ && !failed_ && phase==next_ && phase<7 && event,
      "adopting stale/out-of-order producer phase");
    phases_[phase]=event;++next_;
  }
  cudaEvent_t phase(unsigned i)const {need(active_ && i<next_,"unsubmitted phase event");return phases_[i];}
  // This may block ONLY the separate snapshotter. Producer/PRP submitter must
  // never invoke it. A sample owns VALUES, not borrowed reusable event handles.
  TimingSample harvest(Identity expected,cudaEvent_t native_begin,cudaEvent_t native_end) {
    need(active_ && !failed_ && !harvested_ && next_==7 && same(identity_,expected) &&
      native_begin && native_end,"incomplete/stale timing harvest");
    check(cudaEventSynchronize(phases_[6]),"bank phase6 actual completion");
    TimingSample sample{};sample.identity=identity_;
    for(unsigned i=0;i<7;++i)check(cudaEventQuery(phases_[i]),"bank phase dependency incomplete");
    for(unsigned i=0;i<6;++i) {
      float ms=0;check(cudaEventElapsedTime(&ms,phases_[i],phases_[i+1]),"bank adjacent phase timing");
      need(std::isfinite(ms) && ms>=0,"invalid bank phase duration");sample.phase_ms[i]=ms;
    }
    // phase6 MUST depend on the native pair end. Missing dependency fails here,
    // rather than silently blocking producer work or claiming a zero interval.
    check(cudaEventQuery(native_end),"phase6 lacks native completion dependency");
    float native_ms=0;check(cudaEventElapsedTime(&native_ms,native_begin,native_end),"bank native timing");
    need(std::isfinite(native_ms) && native_ms>=0,"invalid native duration");
    sample.native_bank_ms=native_ms;sample.completed=true;harvested_=true;return sample;
  }
  void release_after_sample_copied() {
    need(active_ && harvested_ && !failed_,"releasing unobserved timing generation");
    active_=false;identity_={};next_=0;phases_=allocated_events_;
  }
  // Direct device-tail path deliberately has NO phase5/6 timing sample.
  // Caller must first successfully record the exact actual last-reader event
  // through Runtime.consume_bank, then call this BEFORE publishing bank Free.
  // next5 proves actual phase0..4 SUBMISSIONS, not GPU completion. Every old
  // event waiter is already submitted; no later harvest/query may use this
  // generation. Preserve event allocations, drop only the borrowed HOST view.
  // This is NOT abandon_after_streams_drained or release_after_sample_copied.
  void release_unmeasured_after_last_reader_recorded(Identity expected) {
    need(allocated_ && active_ && !failed_ && !harvested_ && next_==5 &&
      same(identity_,expected),"unmeasured timing release identity/submission mismatch");
    active_=false;identity_={};next_=0;phases_=allocated_events_;
  }

  // NEW storage-only transition. A captured bank has not executed Euler.
  // The proof can be constructed only after an exact, flushed snapshot write.
  template<class DurableProof>
  void release_captured_after_durable_storage(Identity expected,const DurableProof& proof) {
    need(allocated_ && active_ && !failed_ && !harvested_ && next_==4 &&
      same(identity_,expected) && proof.covers(expected),
      "R168 captured-to-durable-storage identity/proof mismatch");
    active_=false;identity_={};next_=0;phases_=allocated_events_;
  }

  // A different proof from disk durability: every retained factor has been
  // compared against the still-live original F and all40 original N40 words.
  template<class FactorProof>
  void release_captured_after_factor_retention(Identity expected,const FactorProof& proof) {
    need(allocated_ && active_ && !failed_ && !harvested_ && next_==4 &&
      same(identity_,expected) && proof.covers(expected),
      "R168 captured-to-factor-retention identity/proof mismatch");
    active_=false;identity_={};next_=0;phases_=allocated_events_;
  }

  // HOST ownership exchange, not an event re-record or a borrowed cursor.
  // Caller owns a Free->Capturing bank and one producer-only logical group.
  // The bank takes the actual phase0 allocation plus borrowed producer phases;
  // pending receives the inactive bank allocation for the NEXT logical group.
  void take_prefilled(TimingCapsule& pending,Identity expected) {
    need(this!=&pending && allocated_ && !active_ && !failed_ && next_==0 &&
      pending.allocated_ && pending.active_ && !pending.failed_ &&
      !pending.harvested_ && pending.next_==3 && same(pending.identity_,expected),
      "prefill timing ownership/identity/three submitted phases");
    phases_.swap(pending.phases_);allocated_events_.swap(pending.allocated_events_);
    std::swap(identity_,pending.identity_);std::swap(next_,pending.next_);
    std::swap(active_,pending.active_);std::swap(harvested_,pending.harvested_);
    // allocated_ is true and failed_ is false for BOTH objects by the guard.
  }
  // Error cleanup is a separate DRAINED path, not a successful timing sample.
  void abandon_after_streams_drained() {active_=false;identity_={};next_=0;failed_=false;phases_=allocated_events_;}
  void close_after_workers_joined() {
    need(!active_,"destroy timing events before generation drain");
    for(auto& e:allocated_events_)if(e){check(cudaEventDestroy(e),"bank timing event destroy");e=nullptr;}
    phases_={};
    allocated_=false;
  }
  // No automatic event destroy: an accidental missing join must not free a
  // live generation. The owning runtime MUST call close_after_workers_joined.
};
inline void validate_sample(const TimingSample& s,Identity id) {
  need(s.completed && same(s.identity,id),"wrong/incomplete timing sample");
  for(double v:s.phase_ms)need(std::isfinite(v) && v>=0,"invalid phase sample");
  need(std::isfinite(s.native_bank_ms) && s.native_bank_ms>=0,"invalid native sample");
}
} // namespace m129_bank_export
