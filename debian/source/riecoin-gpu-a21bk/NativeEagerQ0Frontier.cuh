#pragma once
#define RIECOIN_R103_OBSERVER_HEADER_PRESENT 20261018
#include "OwnedFrontierRing.hpp"
#include "FrontierEventTimeline.hpp"
#include "SubmittedPacketContract.hpp"
#include "OwnedQ0SlotMap.cuh"
#include "NativeOwnedBankRuntime.cuh"
#include "A16Audit.cuh"
#include <array>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <memory>

// Private closed-session successor of the frozen RC7 producer. It does not
// change P/O, admission depths, PRP arithmetic or tuple verification.
namespace riecoin_continuous {
class M129DetachedPipeline;
// Executes after the producer event and before ANY consumer read. A submitted
// handle is not host-ready data: admission remains exact, on the device.
__global__ void admit_submitted_packet(const std::uint32_t* count,
    const std::uint32_t* guard,const std::uint32_t* base_guard,
    std::uint32_t capacity) {
  if(!submitted_admission_ok(*count,guard[0],guard[1],*base_guard,capacity))
    asm volatile("trap;");
}
class NativeBackend {
  friend class M129DetachedPipeline;
public:
  struct Packet {
    cgbn_mem_t<1280u>* candidates{};
    std::uint64_t* factors{};
    std::uint8_t* cohort_verdicts{};
    std::uint32_t *count{},*macro_counts{},*guard{},*base_guard{};
    std::uint32_t* q0_slots{};
    cudaStream_t q0_stream{};
    std::uint32_t* receipt{}; // pinned: entered, pack overflow, bad prime, base overflow
    std::array<cudaEvent_t,6> phases{};
    cudaEvent_t ready{},read_done{},receipt_done{},consumer_begin{},consumer_end{},prp_begin{},prp_end{};
    std::array<double,5> producer_ms{};
    std::size_t slot{};
    std::uint64_t origin{},sequence{};
    std::uint64_t bank_generation{}; // immutable host tag for this source generation
    bool returned{},harvested{},q0_submitted{},q0_trace_harvested{};
    std::uint64_t q0_sequence{};
    std::uint64_t receipt_sequence{};
    bool receipt_observed{};
    bool claude_prepared{}; // Claude : attente de reutilisation deja faite avant la mise en file du groupe
  };
private:
  std::vector<Packet> slots_;
  std::uint32_t* words_;
  std::uint32_t word_count_,positions_,pair_count_,capacity_;
  const std::uint32_t *primes_,*roots_;
  const cgbn_mem_t<1280u>* primorial_;
  cgbn_mem_t<1280u>* producer_base_{};
  unsigned long long* producer_entered_{};
  std::uint32_t* advance_overflow_{};
  std::array<cudaEvent_t,6> saved_events_;
  int device_{};
  cudaEvent_t epoch_{};
  std::vector<EventWindow> timeline_;
  struct Q0Window {
    std::uint64_t sequence,origin;
    std::uint32_t entered;
    double begin_ms,end_ms;
    bool consumed;
  };
  std::vector<Q0Window> q0_timeline_;
  std::unique_ptr<riecoin_owned_bank::NativeOwnedBankRuntime<Packet>> owned_bank_;
  std::uint64_t q0_submissions_{};
  std::uint64_t sequence_{};
  bool trace_overflow_{};
  static constexpr std::size_t trace_limit_=262144; // Claude 13 dec : 32768 paquets = ~234 s a 140 paquets/s, tuait les etages longs
  double consumer_device_ready_wait_ms_{};
  bool future_after_publish_pending_{}; // producer thread only
  Packet* future_packet_{}; // immutable until after_publish returns
  std::array<double,5> consumed_producer_ms_{};
  double consumed_q0_prp_ms_{};
  bool eager_q0_=true;
  bool separate_observers_=false; // Explicit laboratory flag; not production activation.
  double receipt_wait_host_ms_{};
  std::uint64_t receipt_submissions_{},deferred_receipt_submissions_{};
  double producer_last_reader_wait_ms_{};
  bool capture_only_{};
  std::uint64_t capture_generation_hint_{};
  m129_host_probe::Probe* producer_probe_{};
  std::uint64_t probe_job_{};
#include "A16Packet.inc"
  void finish_receipt_submission(Packet& p,cudaStream_t stream,bool deferred) {
    if(p.receipt_sequence)throw std::runtime_error("R103 duplicate observer generation");
    cuda_check(cudaEventRecord(p.receipt_done,stream),"R103 observer copy generation fence");
    p.receipt_sequence=p.sequence;
    ++receipt_submissions_;if(deferred)++deferred_receipt_submissions_;
  }
  void submit_private_observers(Packet& p) {
    // Never read mutable producer scratch from this independent stream.
    // All device admission snapshots precede READY; observers follow Q0.
    cuda_check(cudaMemcpyAsync(p.receipt,p.count,4,cudaMemcpyDeviceToHost,p.q0_stream),"R103 private entered observer");
    cuda_check(cudaMemcpyAsync(p.receipt+1,p.guard,8,cudaMemcpyDeviceToHost,p.q0_stream),"R103 private producer guard observer");
    cuda_check(cudaMemcpyAsync(p.receipt+3,p.base_guard,4,cudaMemcpyDeviceToHost,p.q0_stream),"R103 private base guard observer");
    finish_receipt_submission(p,p.q0_stream,true);
  }
  void await_receipt(Packet& p) {
    if(p.receipt_sequence!=p.sequence)
      throw std::runtime_error("R103 host observer generation not submitted");
    if(p.receipt_observed)return;
    const auto begin=std::chrono::steady_clock::now();
    cuda_check(cudaEventSynchronize(p.receipt_done),"R103 actual observer last reader before host read/reuse");
    receipt_wait_host_ms_+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
    p.receipt_observed=true;
  }
  double stamp(cudaEvent_t event) {
    float elapsed=0;cuda_check(cudaEventElapsedTime(&elapsed,epoch_,event),"R60 shared device clock");
    return elapsed;
  }
  void record_q0_trace(Packet& p,bool consumed) {
    if(!p.q0_submitted || p.q0_trace_harvested)return;
    // A16 orders its receipt before prp_end on the same stream. The reader
    // batch fence (or final producer drain) has already completed here.
    if(!a16_) await_receipt(p);
    else if(p.receipt_sequence!=p.sequence || p.receipt[1] || p.receipt[2] || p.receipt[3])
      throw std::runtime_error("A16 completed receipt failed");
    if(p.q0_sequence!=p.sequence || p.receipt[0]>capacity_)
      throw std::runtime_error("R101 trace generation/count mismatch");
    if(!a16_) cuda_check(cudaEventQuery(p.prp_end),"R101 trace requires actual Q0 completion");
    if(consumed) audit_.packet(p);
    if(q0_timeline_.size()==trace_limit_)throw std::runtime_error("R101 full arithmetic trace capacity exceeded");
    q0_timeline_.push_back({p.sequence,p.origin,p.receipt[0],
      stamp(p.prp_begin),stamp(p.prp_end),consumed});
    p.q0_trace_harvested=true;
  }
  void harvest(Packet& p) {
    if(!p.returned || p.harvested)return;
    if(!p.q0_submitted || p.q0_sequence!=p.sequence)
      throw std::runtime_error("R101 completed packet lost its Q0 generation");
    record_q0_trace(p,true);
    if(p.receipt[0]>capacity_ || p.receipt[1] || p.receipt[2] || p.receipt[3])
      throw std::runtime_error("R96 completed packet failed exact admission");
    if(a16_) {
      if(timeline_.size()==trace_limit_) throw std::runtime_error("A16 trace capacity");
      const auto& entry=q0_timeline_.back();
      const double t=stamp(p.phases[0]),r=entry.begin_ms;
      timeline_.push_back({p.sequence,p.origin,p.receipt[0],t,r,r,r,r,entry.end_ms,stamp(p.consumer_end)});
      p.harvested=true;
      return;
    }
    for(std::size_t i=0;i<5;++i){float elapsed=0;
      cuda_check(cudaEventElapsedTime(&elapsed,p.phases[i],p.phases[i+1]),"R96 completed producer interval");
      consumed_producer_ms_[i]+=elapsed;
    }
    {float elapsed=0;cuda_check(cudaEventElapsedTime(&elapsed,p.prp_begin,p.prp_end),"R97 completed native Q0 interval");
      consumed_q0_prp_ms_+=elapsed;}
    if(timeline_.size()==trace_limit_){trace_overflow_=true;p.harvested=true;return;}
    timeline_.push_back({p.sequence,p.origin,p.receipt[0],stamp(p.phases[0]),
      stamp(p.phases[5]),stamp(p.ready),stamp(p.consumer_begin),
      stamp(p.prp_begin),stamp(p.prp_end),stamp(p.consumer_end)});
    p.harvested=true;
  }
public:
  static std::size_t slot_count() {
    if(a13_rows::a16_on())return a13_rows::shape.slots;
    const char* value=std::getenv("ASTRA_R60_PACKET_SLOTS");
    if(!value || !*value)return 4;
    char* end=nullptr;const auto n=std::strtoul(value,&end,10);
    if(*end || n<2 || n>64)throw std::runtime_error("R60 packet slots must be 2..64");
    return static_cast<std::size_t>(n);
  }
  NativeBackend(std::size_t slots,std::uint32_t* words,std::uint32_t word_count,
      std::uint32_t positions,const std::uint32_t* primes,const std::uint32_t* roots,
      std::uint32_t pair_count,const cgbn_mem_t<1280u>* base,
      const cgbn_mem_t<1280u>* primorial,std::uint32_t capacity,bool capture_only=false)
      :slots_(slots),words_(words),word_count_(word_count),positions_(positions),
       pair_count_(pair_count),capacity_(capacity),primes_(primes),roots_(roots),
        primorial_(primorial),saved_events_(rlow_batch_producer::events),capture_only_(capture_only) {
    cuda_check(cudaGetDevice(&device_),"R60 bound device");
    audit_.open(base,primorial);
    rlow_batch_producer::r100_admit_packet_geometry(slots);
    const char* mode=std::getenv("ASTRA_R101_EAGER_Q0");
    if(mode && *mode) {
      if(!std::strcmp(mode,"0"))eager_q0_=false;
      else if(std::strcmp(mode,"1"))throw std::runtime_error("R101 eager mode must be 0 or 1");
    }
    const char* observer_mode=std::getenv("ASTRA_R103_SEPARATE_OBSERVERS");
    if(observer_mode && *observer_mode) {
      if(!std::strcmp(observer_mode,"1"))separate_observers_=true;
      else if(std::strcmp(observer_mode,"0"))throw std::runtime_error("R103 observer mode must be 0 or 1");
    }
    const char* bank_mode=std::getenv("ASTRA_R105_OWNED_BANK");
    bool bank_requested=false;
    if(bank_mode && *bank_mode) {
      if(!std::strcmp(bank_mode,"1"))bank_requested=true;
      else if(std::strcmp(bank_mode,"0"))throw std::runtime_error("R105 mode must be0or1");
    }
    // Claude : 16 voies admises avec la banque de 8 tranches, ou de 4 tranches si elle est demandee explicitement
    // (ASTRA_CLAUDE_BANK_QUANTUM=4 : quatre groupes en vol, un par banque de test ; la reutilisation d'une banque reste
    // gardee par le retour des quatre voies de son groupe).
    const char* claude_q=std::getenv("ASTRA_CLAUDE_BANK_QUANTUM");
    const bool claude_wide=claude_q && (!std::strcmp(claude_q,"8") || !std::strcmp(claude_q,"4")) && slots==16u;
    if(bank_requested && (!eager_q0_ || !separate_observers_ || (!a16_ && slots!=8u && !claude_wide)))
      throw std::runtime_error("R105 private lab needs eager1,separate_observers1,8source slots");
    if(capture_only_ && !bank_requested)
      throw std::runtime_error("M129 capture-only requires explicit owned-bank request and its guards");
    if(capture_only_)eager_q0_=false; // new pipeline, never the old inline Q0 path
    if(capture_only_)std::cout<<"phase=m129_capture_only_source source_slots=8 inherited_bitmap_guard=1 "
      <<"source_last_reader=capture observer_owner=bank no_inline_q0=1 integration_unqualified=1\n";
    else if(a16_) {
      std::cout<<"phase=a16_observers same_stream=1 deferred_receipts="<<a13_rows::shape.receipts<<" first_cold=1 "
               <<"arithmetic=r294_dense_dispatch completion=checked_publication"<<std::endl;
    } else {
    std::cout<<"phase=r103_observer_boundary separate="<<separate_observers_
      <<" device_guards_before_ready=1 first_cold_unchanged=1 reuse_requires_both_fences=1\n";
    std::cout<<"phase=r101_q0_submission eager="<<eager_q0_
      <<" trigger="<<(eager_q0_?"producer_publication":"consumer_acquisition")
      <<" arithmetic=unchanged_native38 packet_owned=1\n";
    }
    try {
      if(a16_) a16_init(bank_requested);
      timeline_.reserve(trace_limit_);
      q0_timeline_.reserve(trace_limit_);
      cuda_check(cudaEventCreate(&epoch_),"R60 shared device timeline epoch");
      cuda_check(cudaMalloc(&producer_base_,sizeof(*producer_base_)),"R60 producer base");
      cuda_check(cudaMemcpy(producer_base_,base,sizeof(*base),cudaMemcpyDeviceToDevice),"R60 initial owned base");
      cuda_check(cudaMalloc(&producer_entered_,sizeof(*producer_entered_)),"R60 speculative entered");
      cuda_check(cudaMemset(producer_entered_,0,sizeof(*producer_entered_)),"R60 speculative counter reset");
      cuda_check(cudaMalloc(&advance_overflow_,4),"R60 base guard");
      cuda_check(cudaMemset(advance_overflow_,0,4),"R60 base guard reset");
      for(std::size_t i=0;i<slots_.size();++i) {
        auto& p=slots_[i];p.slot=i;
        cuda_check(cudaMalloc(&p.candidates,static_cast<std::size_t>(capacity_)*sizeof(*p.candidates)),"R60 immutable N packet");
        cuda_check(cudaMalloc(&p.factors,static_cast<std::size_t>(capacity_)*8),"R60 immutable F packet");
        cuda_check(cudaMalloc(&p.cohort_verdicts,capacity_),"R68 packet-owned Q0 verdicts");
        cuda_check(cudaMalloc(&p.count,a16_?16:4),"R60 entered packet");
        cuda_check(cudaMalloc(&p.macro_counts,rlow_queue::kMacros*4),"R60 segmented counts packet");
        if(a16_) { p.guard=p.count+1; p.base_guard=p.count+3; }
        else {
          cuda_check(cudaMalloc(&p.guard,8),"R60 terminal guard packet");
          cuda_check(cudaMalloc(&p.base_guard,4),"R96 immutable base guard packet");
        }
        cuda_check(cudaMalloc(&p.q0_slots,static_cast<std::size_t>(capacity_)*4),"R97 packet-owned native sparse slot list");
        cuda_check(cudaStreamCreateWithFlags(&p.q0_stream,cudaStreamNonBlocking),"R97 independent packet Q0 stream");
        cuda_check(cudaMallocHost(&p.receipt,16),"R60 pinned admission receipt");
        for(auto& event:p.phases)cuda_check(cudaEventCreate(&event),"R60 producer phase event");
        cuda_check(cudaEventCreate(&p.ready),"R60 packet ready");
        cuda_check(cudaEventCreateWithFlags(&p.read_done,cudaEventDisableTiming),"R60 last reader");
        cuda_check(cudaEventCreateWithFlags(&p.receipt_done,cudaEventDisableTiming),"R103 observer completion");
        for(auto* event:{&p.consumer_begin,&p.consumer_end,&p.prp_begin,&p.prp_end})
          cuda_check(cudaEventCreate(event),"R60 independent consumer trace event");
      }
      cuda_check(cudaEventRecord(epoch_,cudaStreamPerThread),"R60 timeline epoch recorded");
      cuda_check(cudaEventSynchronize(epoch_),"R60 initialization before producer thread");
      if(bank_requested && !capture_only_ && !a16_) {
        owned_bank_=std::make_unique<riecoin_owned_bank::NativeOwnedBankRuntime<Packet>>(slots,capacity_);
        std::cout<<"phase=r105_owned_bank enabled=1 source_slots=8 banks=4 quantum=4 native_registers=140 physical_capacity="
          <<static_cast<std::uint64_t>(capacity_)*4u
          <<" host_count_dispatch=0 first_return_gate=0 source_legacy_last_reader_retained=1 per_source_q0_intervals_nonadditive=1 numerical_module_unqualified=1\n";
      }
    } catch(...) {clean();throw;}
  }
  NativeBackend(const NativeBackend&)=delete;
  ~NativeBackend(){clean();}
  void clean() noexcept {
    // Ring must be joined first. Also close consumer reads on exceptional exit.
    // Owned banks drain before any source storage or immutable module is freed.
    owned_bank_.reset();
    cudaStreamSynchronize(cudaStreamPerThread);
    for(auto& p:slots_) {
      // Also covers exceptional exit after Q0 submission but before host return.
      if(p.q0_stream)cudaStreamSynchronize(p.q0_stream);
      if(p.returned && p.read_done)cudaEventSynchronize(a16_?p.consumer_end:p.read_done);
      if(p.candidates)cudaFree(p.candidates);
      if(p.factors)cudaFree(p.factors);
      if(p.cohort_verdicts)cudaFree(p.cohort_verdicts);
      if(p.count)cudaFree(p.count);
      if(p.macro_counts)cudaFree(p.macro_counts);
      if(!a16_ && p.guard)cudaFree(p.guard);
      if(!a16_ && p.base_guard)cudaFree(p.base_guard);
      if(p.q0_slots)cudaFree(p.q0_slots);
      if(p.q0_stream)cudaStreamDestroy(p.q0_stream);
      if(p.receipt)cudaFreeHost(p.receipt);
      for(auto e:p.phases)if(e)cudaEventDestroy(e);
      if(p.ready)cudaEventDestroy(p.ready);
      if(p.read_done)cudaEventDestroy(p.read_done);
      if(p.receipt_done)cudaEventDestroy(p.receipt_done);
      for(auto e:{p.consumer_begin,p.consumer_end,p.prp_begin,p.prp_end})if(e)cudaEventDestroy(e);
      p=Packet{};
    }
    if(a16_) a16_release();
    if(producer_base_)cudaFree(producer_base_);
    if(producer_entered_)cudaFree(producer_entered_);
    if(advance_overflow_)cudaFree(advance_overflow_);
    if(epoch_)cudaEventDestroy(epoch_);
    epoch_=nullptr;
    producer_base_=nullptr;producer_entered_=nullptr;advance_overflow_=nullptr;
    rlow_batch_producer::events=saved_events_;
  }
  void thread_enter(){cuda_check(cudaSetDevice(device_),"R60 producer thread device");}
  void produce(std::size_t slot,std::uint64_t origin,std::uint64_t span) {
    auto& p=slots_.at(slot);
    if(span!=static_cast<std::uint64_t>(positions_)*rlow_queue::kMacros || span>UINT32_MAX)
      throw std::runtime_error("R60 native frontier geometry changed");
    if(a16_ && p.returned) a16_return(p);
    else if(p.returned && !p.claude_prepared) {
      const auto begin=std::chrono::steady_clock::now();
      {m129_host_probe::Scope scope(producer_probe_,{m129_host_probe::Kind::SourceReuseWait,
        sequence_+1,owned_bank_?owned_bank_->prospective_generation():0,probe_job_});
        cuda_check(cudaEventSynchronize(p.read_done),"R60 buffer actual last reader");}
      producer_last_reader_wait_ms_+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
      if(!capture_only_)harvest(p);
    }
    p.claude_prepared=false;
    p.origin=origin;p.sequence=++sequence_;p.returned=false;p.harvested=false;
    p.bank_generation=capture_only_?capture_generation_hint_:
      (owned_bank_?owned_bank_->prospective_generation():0);
    p.q0_submitted=false;p.q0_sequence=0;p.q0_trace_harvested=false;
    p.receipt_sequence=0;p.receipt_observed=false;
    if(a16_ && p.sequence!=1) return; // the group submitter owns all hot packet writes
    const bool defer_observers=separate_observers_ && p.sequence!=1;
    rlow_batch_producer::events=p.phases;
    {m129_host_probe::Scope scope(producer_probe_,{m129_host_probe::Kind::SourceFill,
      p.sequence,p.bank_generation,probe_job_});
      rlow_batch_producer::fill(words_,word_count_,positions_,primes_,roots_,pair_count_,
        origin,producer_base_,primorial_,p.candidates,p.factors,p.count,producer_entered_);}
    if(a16_) return; // first cold packet is compared again by publish
    cuda_check(cudaMemcpyAsync(p.macro_counts,rlow_queue::macro_counts,rlow_queue::kMacros*4,
        cudaMemcpyDeviceToDevice,cudaStreamPerThread),"R60 immutable segment counts");
    cuda_check(cudaMemcpyAsync(p.guard,rlow_batch_producer::terminal_status,8,
        cudaMemcpyDeviceToDevice,cudaStreamPerThread),"R60 immutable producer guard");
    if(!defer_observers) {
      cuda_check(cudaMemcpyAsync(p.receipt,p.count,4,cudaMemcpyDeviceToHost,cudaStreamPerThread),"R60 entered receipt");
      cuda_check(cudaMemcpyAsync(p.receipt+1,p.guard,8,cudaMemcpyDeviceToHost,cudaStreamPerThread),"R60 guard receipt");
    }
    advance_q0_base<<<1,1>>>(producer_base_,primorial_,static_cast<std::uint32_t>(span),advance_overflow_);
    cuda_check(cudaGetLastError(),"R60 producer base advance");
    if(!defer_observers)
      cuda_check(cudaMemcpyAsync(p.receipt+3,advance_overflow_,4,cudaMemcpyDeviceToHost,cudaStreamPerThread),"R60 base guard receipt");
    cuda_check(cudaMemcpyAsync(p.base_guard,advance_overflow_,4,cudaMemcpyDeviceToDevice,cudaStreamPerThread),"R96 immutable base guard");
    if(!defer_observers)finish_receipt_submission(p,cudaStreamPerThread,false);
    if(owned_bank_)owned_bank_->stamp(p,cudaStreamPerThread);
    cuda_check(cudaEventRecord(p.ready,cudaStreamPerThread),"R60 immutable packet publication");
    // Independent arithmetic is submitted BEFORE publishing the handle to the
    // host consumer. It never borrows the producer scratch or legacy worklist.
    if(eager_q0_ && !owned_bank_)submit_q0(p);
    // Native future-bank builders reuse producer scratch. Keep that ownership
    // serial in this first mapping, while Q0 on the other PTDS is independent.
    // This cost is deliberately not hidden as a claimed speed improvement.
    // Preserve the original first-cold oracle boundary exactly. Subsequent
    // handles are submitted before completion: the consumer queues its CUDA
    // dependency without a CPU completion->wake->launch round trip.
    if(p.sequence==1) {
      cuda_check(cudaEventSynchronize(p.ready),"R96 first-cold native gate");
      finish_future_bank();
    } else {
      future_packet_=&p;future_after_publish_pending_=true;
    }
  }
  void finish_future_bank() {
    rlow_batch_producer::r260_submit_after_prp();
    if(rlow_batch_producer::r266_producer && !rlow_batch_producer::r100_enabled)
      cuda_check(cudaStreamSynchronize(rlow_batch_producer::r266_producer),"R95 future scratch before next producer");
  }
  void after_publish() {
    if(!future_after_publish_pending_)return;
    m129_host_probe::Scope scope(producer_probe_,{m129_host_probe::Kind::AfterPublish,
      future_packet_?future_packet_->sequence:0,
      future_packet_?future_packet_->bank_generation:0,probe_job_});
    future_after_publish_pending_=false;
    // This producer-only scratch fence is deliberately retained. It no longer
    // prevents the consumer from submitting its dependent calculation.
    if(!rlow_batch_producer::r100_enabled)
      cuda_check(cudaEventSynchronize(future_packet_->ready),"R96 producer scratch after publication");
    future_packet_=nullptr;
    finish_future_bank();
  }
  void thread_drain(){
    cuda_check(cudaStreamSynchronize(cudaStreamPerThread),"R101 producer drained");
    if(a16_) rlow_batch_producer::a16::drain();
    if(owned_bank_)owned_bank_->drain();
    // Includes speculative/unconsumed packets; host consumption is not a
    // prerequisite for an eager Q0 kernel to be in flight.
    for(auto& p:slots_)if(p.q0_stream)
      cuda_check(cudaStreamSynchronize(p.q0_stream),"R101 every packet Q0 drained");
  }
  void submit_q0(Packet& p) {
    if(p.q0_submitted)throw std::runtime_error("R101 duplicate packet Q0 submission");
    cuda_check(cudaStreamWaitEvent(p.q0_stream,p.ready,0),"R97 packet Q0 ready dependency");
    cuda_check(cudaEventRecord(p.consumer_begin,p.q0_stream),"R97 independent consumer window begin");
    admit_submitted_packet<<<1,1,0,p.q0_stream>>>(p.count,p.guard,p.base_guard,capacity_);
    cuda_check(cudaGetLastError(),"R96 exact device admission before reads");
    prepare_owned_q0_slots<<<rlow_queue::kMacros,128u,0,p.q0_stream>>>(
      p.cohort_verdicts,p.macro_counts,p.q0_slots,p.count,
      rlow_queue::kMacros,rlow_queue::kMacroCapacity,capacity_);
    cuda_check(cudaGetLastError(),"R97 packet-owned exact sparse slot list");
    cuda_check(cudaEventRecord(p.prp_begin,p.q0_stream),"R97 independent native Q0 begin");
    cuda_check(r294_dense_dispatch(p.candidates,p.cohort_verdicts,p.q0_slots,
      p.count,capacity_,p.q0_stream),"R97 unchanged native arithmetic independent packet");
    cuda_check(cudaEventRecord(p.prp_end,p.q0_stream),"R97 independent native Q0 end");
    if(separate_observers_ && p.sequence!=1)submit_private_observers(p);
    if(p.receipt_sequence!=p.sequence)
      throw std::runtime_error("R103 Q0 publication lacks same-generation observer fence");
    // Event record MUST have been issued before the submitted flag is visible
    // through ring publication. Never wait on an unrecorded generation.
    p.q0_sequence=p.sequence;p.q0_submitted=true;++q0_submissions_;
  }
  bool bank_mode_enabled()const{return a16_ || static_cast<bool>(owned_bank_);}
  // Claude : mode 'un lot par groupe'. Toutes les attentes hote d'un groupe sont faites AVANT de mettre quoi que ce soit en file.
  // L'anneau est construit avant que le crible lise ses drapeaux : on lit donc la variable ici, directement.
  bool claude_group_batch()const{const char* v=std::getenv("ASTRA_CLAUDE_GROUP_BATCH");
    const bool on=v && v[0]=='1' && !v[1] && static_cast<bool>(owned_bank_) && !capture_only_;
    std::cout<<"phase=claude_group_batch_ring active="<<on<<std::endl;return on;}
  void claude_prepare_reuse(std::size_t slot) {
    auto& p=slots_.at(slot);
    if(!p.returned || p.claude_prepared)return;
    const auto begin=std::chrono::steady_clock::now();
    cuda_check(cudaEventSynchronize(p.read_done),"Claude group batch last reader before reuse");
    producer_last_reader_wait_ms_+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
    harvest(p);p.claude_prepared=true;
  }
  void claude_flush() {
    // Une interrogation suffit a envoyer a la carte tout ce que ce fil a mis en file ; NotReady est la reponse normale.
    const auto a=cudaStreamQuery(cudaStreamPerThread);
    if(a!=cudaSuccess && a!=cudaErrorNotReady)cuda_check(a,"Claude group batch send");
    if(rlow_batch_producer::r266_producer){const auto b=cudaStreamQuery(rlow_batch_producer::r266_producer);
      if(b!=cudaSuccess && b!=cudaErrorNotReady)cuda_check(b,"Claude group batch send future stream");}
  }
  void set_producer_host_probe(m129_host_probe::Probe* probe,std::uint64_t job) {
    if(sequence_)throw std::runtime_error("QPC probe binding after producer startup");
    if(probe && !job)throw std::runtime_error("QPC producer needs job epoch");
    producer_probe_=probe;probe_job_=job;
    if(owned_bank_)owned_bank_->set_inline_host_probe(probe,job);
  }
  std::size_t publication_quantum()const{return a16_?a16_quantum_:owned_bank_?owned_bank_->publication_quantum():1u;}
  std::function<void(const std::vector<std::size_t>&)> group_submitter() {
    if(a16_) return [this](const std::vector<std::size_t>& ids){a16_submit(ids);};
    if(!owned_bank_)return {};
    return [this](const std::vector<std::size_t>& group){submit_owned_group(group);};
  }
  void submit_owned_group(const std::vector<std::size_t>& group) {
    if(!owned_bank_)throw std::runtime_error("R105 missing native bank");
    m129_host_probe::Scope submit_scope(producer_probe_,{m129_host_probe::Kind::SubmitGroup,
      group.empty()?0:slots_.at(group.front()).sequence,owned_bank_->prospective_generation(),probe_job_});
    std::vector<Packet*> members;members.reserve(group.size());
    for(const auto slot:group)members.push_back(&slots_.at(slot));
    owned_bank_->submit(members,rlow_queue::kMacros,rlow_queue::kMacroCapacity);
    for(auto* member:members) {
      auto& p=*member;
      if(separate_observers_ && p.sequence!=1) {
        m129_host_probe::Scope scope(producer_probe_,{m129_host_probe::Kind::ObserverSubmission,
          p.sequence,p.bank_generation,probe_job_});
        cuda_check(cudaStreamWaitEvent(p.q0_stream,p.prp_end,0),"R105 observers after actual bank source completion");
        submit_private_observers(p);
      }
      if(p.receipt_sequence!=p.sequence)
        throw std::runtime_error("R105 same-generation observer fence missing");
      p.q0_sequence=p.sequence;p.q0_submitted=true;++q0_submissions_;
    }
  }
  Packet& wait_ready(std::size_t slot,std::uint64_t expected,std::uint64_t) {
    auto& p=slots_.at(slot);
    if(p.origin!=expected)throw std::runtime_error("R101 submitted packet origin mismatch");
    if(!eager_q0_ && !owned_bank_)submit_q0(p);
    if(!p.q0_submitted || p.q0_sequence!=p.sequence)
      throw std::runtime_error("R101 Q0 completion generation not submitted");
    // Main stream orders compaction/snapshot, not the next packet's arithmetic.
    cuda_check(cudaStreamWaitEvent(cudaStreamPerThread,p.prp_end,0),"R97 main snapshot waits actual packet Q0");
    audit_.capture(p);
    return p;
  }
  std::size_t index(Packet& p)const {
    if(p.slot>=slots_.size() || &slots_[p.slot]!=&p)
      throw std::runtime_error("R60 packet foreign ownership");
    return p.slot;
  }
  void return_after_reads(Packet& p) {
    cuda_check(cudaEventRecord(p.consumer_end,cudaStreamPerThread),"R60 consumer window end");
    if(!a16_) cuda_check(cudaEventRecord(p.read_done,cudaStreamPerThread),"R60 consumer last read published");
    p.returned=true;
  }
  double device_ready_wait_ms()const{return consumer_device_ready_wait_ms_;}
  double completed_q0_prp_ms()const{return consumed_q0_prp_ms_;}
  void publish_completed_producer_timings() {
    // Only after ring join, tail-rail join and report_timeline harvest. No
    // unfinished event or borrowed packet is queried; speculative work omitted.
    rlow_batch_producer::remainder_gpu_ms=consumed_producer_ms_[0];
    rlow_queue::sieve_gpu_ms=consumed_producer_ms_[1];
    rlow_queue::scan_gpu_ms=consumed_producer_ms_[2];
    rlow_queue::pack_gpu_ms=consumed_producer_ms_[3];
    rlow_queue::metadata_gpu_ms=consumed_producer_ms_[4];
    std::cout<<"phase=r96_completed_producer_timing scope=consumed_only deferred_until_actual_last_reader=1\n";
  }
  void report_timeline() {
    // Called only after producer join and tail-rail drain. It never reads an
    // event that the producer can concurrently re-record.
    if(a16_) a16_harvest(waiting_);
    for(auto& p:slots_)if(p.returned && !p.harvested) {
      cuda_check(cudaEventSynchronize(a16_?p.consumer_end:p.read_done),"R60 final last reader trace");
      harvest(p);
    }
    for(auto& p:slots_)if(p.q0_submitted && !p.q0_trace_harvested)
      record_q0_trace(p,false); // charge/observe speculative computation too
    if(q0_timeline_.size()!=q0_submissions_)
      throw std::runtime_error("R101 arithmetic trace lost a submitted generation");
    audit_.finish();
    std::sort(q0_timeline_.begin(),q0_timeline_.end(),[](const auto& a,const auto& b){return a.sequence<b.sequence;});
    std::uint64_t speculative_entries=0,speculative_packets=0;
    for(const auto& q:q0_timeline_)if(!q.consumed){speculative_entries+=q.entered;++speculative_packets;}
    std::cout<<"phase=r101_q0_complete_trace submitted="<<q0_submissions_
      <<" speculative_packets="<<speculative_packets<<" speculative_entries="<<speculative_entries
      <<" all_submitted_generations_visible=1 timing=GPU_event_ms_not_physical_ns\n";
    const char* raw_path=std::getenv("ASTRA_R101_Q0_TRACE_PATH");
    const char* base_path=std::getenv("ASTRA_R60_TRACE_PATH");
    const std::string q0_path=raw_path&&*raw_path?raw_path:
      (base_path&&*base_path?std::string(base_path)+".q0.csv":"");
    if(!q0_path.empty()) {
      std::ofstream raw(q0_path,std::ios::trunc);
      if(!raw)throw std::runtime_error("R101 raw arithmetic trace open failed");
      raw<<"sequence,origin,entered,q0_begin_ms,q0_end_ms,consumed\n"<<std::setprecision(12);
      for(const auto& q:q0_timeline_)raw<<q.sequence<<','<<q.origin<<','<<q.entered<<','
        <<q.begin_ms<<','<<q.end_ms<<','<<(q.consumed?1:0)<<'\n';
      if(!raw)throw std::runtime_error("R101 raw arithmetic trace write failed");
    }
    std::sort(timeline_.begin(),timeline_.end(),[](const auto& a,const auto& b){return a.sequence<b.sequence;});
    const auto s=summarize(timeline_);
    if(a16_) {
      // Members of one publication share their interval. Never sum it N times.
      consumed_q0_prp_ms_=s.prp_union_ms;
      consumed_producer_ms_[1]=s.producer_union_ms;
      std::cout<<"phase=a16_timing prp_scope=dispatch_publish_seal_receipt_union "
               <<"producer_scope=adopt_scan_pack_union future_not_additive=1"<<std::endl;
    }
    std::cout<<"phase=r60_gpu_event_windows frames="<<s.frames<<" completed_entries="<<s.entered
      <<" span_ms="<<s.span_ms<<" producer_union_ms="<<s.producer_union_ms
      <<" consumer_union_ms="<<s.consumer_union_ms<<" q0_prp_union_ms="<<s.prp_union_ms
      <<" producer_consumer_overlap_ms="<<s.producer_consumer_overlap_ms
      <<" no_producer_or_consumer_window_ms="<<s.no_producer_or_consumer_window_ms
      <<" ready_to_consumer_sum_ms="<<s.ready_to_consumer_sum_ms
      <<" ready_to_consumer_max_ms="<<s.ready_to_consumer_max_ms
      <<" producer_actual_last_reader_wait_host_ms="<<producer_last_reader_wait_ms_
      <<" observer_fence_wait_host_ms="<<receipt_wait_host_ms_
      <<" observer_submissions_including_speculative="<<receipt_submissions_
      <<" observer_deferred_including_speculative="<<deferred_receipt_submissions_
      <<" trace_overflow="<<trace_overflow_
      <<" scope=recorded_device_event_windows_NOT_SM_occupancy speculative_excluded=1\n";
    const char* path=std::getenv("ASTRA_R60_TRACE_PATH");
    if(path && *path) {
      if(std::ifstream(path).good())throw std::runtime_error("R60 trace target already exists");
      std::ofstream out(path,std::ios::out|std::ios::binary);
      out<<std::setprecision(12)<<"sequence,origin,entered,producer_begin_ms,producer_end_ms,ready_ms,consumer_begin_ms,prp_begin_ms,prp_end_ms,consumer_end_ms\n";
      for(const auto& w:timeline_)out<<w.sequence<<','<<w.origin<<','<<w.entered<<','
        <<w.producer_begin<<','<<w.producer_end<<','<<w.ready<<','<<w.consumer_begin<<','
        <<w.prp_begin<<','<<w.prp_end<<','<<w.consumer_end<<'\n';
      out.close();if(!out)throw std::runtime_error("R60 exact event trace write failure");
    }
  }
};
using NativeRing=OwnedFrontierRing<NativeBackend>;
}
