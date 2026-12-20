#pragma once
#include "OwnedFrontierRing.hpp"
#include "FrontierEventTimeline.hpp"
#include "SubmittedPacketContract.hpp"
#include <array>
#include <cstdlib>
#include <memory>

// Private closed-session successor of the frozen RC7 producer. It does not
// change P/O, admission depths, PRP arithmetic or tuple verification.
namespace riecoin_continuous {
// Executes after the producer event and before ANY consumer read. A submitted
// handle is not host-ready data: admission remains exact, on the device.
__global__ void admit_submitted_packet(const std::uint32_t* count,
    const std::uint32_t* guard,const std::uint32_t* base_guard,
    std::uint32_t capacity) {
  if(!submitted_admission_ok(*count,guard[0],guard[1],*base_guard,capacity))
    asm volatile("trap;");
}
class NativeBackend {
public:
  struct Packet {
    cgbn_mem_t<1280u>* candidates{};
    std::uint64_t* factors{};
    std::uint8_t* cohort_verdicts{};
    std::uint32_t *count{},*macro_counts{},*guard{},*base_guard{};
    std::uint32_t* receipt{}; // pinned: entered, pack overflow, bad prime, base overflow
    std::array<cudaEvent_t,6> phases{};
    cudaEvent_t ready{},read_done{},consumer_begin{},consumer_end{},prp_begin{},prp_end{};
    std::array<double,5> producer_ms{};
    std::size_t slot{};
    std::uint64_t origin{},sequence{};
    bool returned{},harvested{};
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
  std::uint64_t sequence_{};
  bool trace_overflow_{};
  static constexpr std::size_t trace_limit_=32768;
  double consumer_device_ready_wait_ms_{};
  bool future_after_publish_pending_{}; // producer thread only
  Packet* future_packet_{}; // immutable until after_publish returns
  std::array<double,5> consumed_producer_ms_{};
  double producer_last_reader_wait_ms_{};
  double stamp(cudaEvent_t event) {
    float elapsed=0;cuda_check(cudaEventElapsedTime(&elapsed,epoch_,event),"R60 shared device clock");
    return elapsed;
  }
  void harvest(Packet& p) {
    if(!p.returned || p.harvested)return;
    if(p.receipt[0]>capacity_ || p.receipt[1] || p.receipt[2] || p.receipt[3])
      throw std::runtime_error("R96 completed packet failed exact admission");
    for(std::size_t i=0;i<5;++i){float elapsed=0;
      cuda_check(cudaEventElapsedTime(&elapsed,p.phases[i],p.phases[i+1]),"R96 completed producer interval");
      consumed_producer_ms_[i]+=elapsed;
    }
    if(timeline_.size()==trace_limit_){trace_overflow_=true;p.harvested=true;return;}
    timeline_.push_back({p.sequence,p.origin,p.receipt[0],stamp(p.phases[0]),
      stamp(p.phases[5]),stamp(p.ready),stamp(p.consumer_begin),
      stamp(p.prp_begin),stamp(p.prp_end),stamp(p.consumer_end)});
    p.harvested=true;
  }
public:
  static std::size_t slot_count() {
    const char* value=std::getenv("ASTRA_R60_PACKET_SLOTS");
    if(!value || !*value)return 4;
    char* end=nullptr;const auto n=std::strtoul(value,&end,10);
    if(*end || n<2 || n>64)throw std::runtime_error("R60 packet slots must be 2..64");
    return static_cast<std::size_t>(n);
  }
  NativeBackend(std::size_t slots,std::uint32_t* words,std::uint32_t word_count,
      std::uint32_t positions,const std::uint32_t* primes,const std::uint32_t* roots,
      std::uint32_t pair_count,const cgbn_mem_t<1280u>* base,
      const cgbn_mem_t<1280u>* primorial,std::uint32_t capacity)
      :slots_(slots),words_(words),word_count_(word_count),positions_(positions),
       pair_count_(pair_count),capacity_(capacity),primes_(primes),roots_(roots),
       primorial_(primorial),saved_events_(rlow_batch_producer::events) {
    cuda_check(cudaGetDevice(&device_),"R60 bound device");
    rlow_batch_producer::r100_admit_packet_geometry(slots);
    try {
      timeline_.reserve(trace_limit_);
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
        cuda_check(cudaMalloc(&p.count,4),"R60 entered packet");
        cuda_check(cudaMalloc(&p.macro_counts,rlow_queue::kMacros*4),"R60 segmented counts packet");
        cuda_check(cudaMalloc(&p.guard,8),"R60 terminal guard packet");
        cuda_check(cudaMalloc(&p.base_guard,4),"R96 immutable base guard packet");
        cuda_check(cudaMallocHost(&p.receipt,16),"R60 pinned admission receipt");
        for(auto& event:p.phases)cuda_check(cudaEventCreate(&event),"R60 producer phase event");
        cuda_check(cudaEventCreate(&p.ready),"R60 packet ready");
        cuda_check(cudaEventCreateWithFlags(&p.read_done,cudaEventDisableTiming),"R60 last reader");
        for(auto* event:{&p.consumer_begin,&p.consumer_end,&p.prp_begin,&p.prp_end})
          cuda_check(cudaEventCreate(event),"R60 independent consumer trace event");
      }
      cuda_check(cudaEventRecord(epoch_,cudaStreamPerThread),"R60 timeline epoch recorded");
      cuda_check(cudaEventSynchronize(epoch_),"R60 initialization before producer thread");
    } catch(...) {clean();throw;}
  }
  NativeBackend(const NativeBackend&)=delete;
  ~NativeBackend(){clean();}
  void clean() noexcept {
    // Ring must be joined first. Also close consumer reads on exceptional exit.
    cudaStreamSynchronize(cudaStreamPerThread);
    for(auto& p:slots_) {
      if(p.returned && p.read_done)cudaEventSynchronize(p.read_done);
      if(p.candidates)cudaFree(p.candidates);
      if(p.factors)cudaFree(p.factors);
      if(p.cohort_verdicts)cudaFree(p.cohort_verdicts);
      if(p.count)cudaFree(p.count);
      if(p.macro_counts)cudaFree(p.macro_counts);
      if(p.guard)cudaFree(p.guard);
      if(p.base_guard)cudaFree(p.base_guard);
      if(p.receipt)cudaFreeHost(p.receipt);
      for(auto e:p.phases)if(e)cudaEventDestroy(e);
      if(p.ready)cudaEventDestroy(p.ready);
      if(p.read_done)cudaEventDestroy(p.read_done);
      for(auto e:{p.consumer_begin,p.consumer_end,p.prp_begin,p.prp_end})if(e)cudaEventDestroy(e);
      p=Packet{};
    }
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
    if(p.returned) {
      const auto begin=std::chrono::steady_clock::now();
      cuda_check(cudaEventSynchronize(p.read_done),"R60 buffer actual last reader");
      producer_last_reader_wait_ms_+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
      harvest(p);
    }
    p.origin=origin;p.sequence=++sequence_;p.returned=false;p.harvested=false;
    rlow_batch_producer::events=p.phases;
    rlow_batch_producer::fill(words_,word_count_,positions_,primes_,roots_,pair_count_,
        origin,producer_base_,primorial_,p.candidates,p.factors,p.count,producer_entered_);
    cuda_check(cudaMemcpyAsync(p.macro_counts,rlow_queue::macro_counts,rlow_queue::kMacros*4,
        cudaMemcpyDeviceToDevice,cudaStreamPerThread),"R60 immutable segment counts");
    cuda_check(cudaMemcpyAsync(p.guard,rlow_batch_producer::terminal_status,8,
        cudaMemcpyDeviceToDevice,cudaStreamPerThread),"R60 immutable producer guard");
    cuda_check(cudaMemcpyAsync(p.receipt,p.count,4,cudaMemcpyDeviceToHost,cudaStreamPerThread),"R60 entered receipt");
    cuda_check(cudaMemcpyAsync(p.receipt+1,p.guard,8,cudaMemcpyDeviceToHost,cudaStreamPerThread),"R60 guard receipt");
    advance_q0_base<<<1,1>>>(producer_base_,primorial_,static_cast<std::uint32_t>(span),advance_overflow_);
    cuda_check(cudaGetLastError(),"R60 producer base advance");
    cuda_check(cudaMemcpyAsync(p.receipt+3,advance_overflow_,4,cudaMemcpyDeviceToHost,cudaStreamPerThread),"R60 base guard receipt");
    cuda_check(cudaMemcpyAsync(p.base_guard,advance_overflow_,4,cudaMemcpyDeviceToDevice,cudaStreamPerThread),"R96 immutable base guard");
    cuda_check(cudaEventRecord(p.ready,cudaStreamPerThread),"R60 immutable packet publication");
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
    future_after_publish_pending_=false;
    // This producer-only scratch fence is deliberately retained. It no longer
    // prevents the consumer from submitting its dependent calculation.
    if(!rlow_batch_producer::r100_enabled)
      cuda_check(cudaEventSynchronize(future_packet_->ready),"R96 producer scratch after publication");
    future_packet_=nullptr;
    finish_future_bank();
  }
  void thread_drain(){cuda_check(cudaStreamSynchronize(cudaStreamPerThread),"R60 native producer drained");}
  Packet& wait_ready(std::size_t slot,std::uint64_t expected,std::uint64_t) {
    auto& p=slots_.at(slot);
    if(p.origin!=expected)throw std::runtime_error("R96 submitted packet origin mismatch");
    cuda_check(cudaStreamWaitEvent(cudaStreamPerThread,p.ready,0),"R96 device-owned ready dependency");
    admit_submitted_packet<<<1,1,0,cudaStreamPerThread>>>(p.count,p.guard,p.base_guard,capacity_);
    cuda_check(cudaGetLastError(),"R96 exact device admission before reads");
    cuda_check(cudaEventRecord(p.consumer_begin,cudaStreamPerThread),"R60 consumer window begin");
    return p;
  }
  std::size_t index(Packet& p)const {
    if(p.slot>=slots_.size() || &slots_[p.slot]!=&p)
      throw std::runtime_error("R60 packet foreign ownership");
    return p.slot;
  }
  void return_after_reads(Packet& p) {
    cuda_check(cudaEventRecord(p.consumer_end,cudaStreamPerThread),"R60 consumer window end");
    cuda_check(cudaEventRecord(p.read_done,cudaStreamPerThread),"R60 consumer last read published");
    p.returned=true;
  }
  double device_ready_wait_ms()const{return consumer_device_ready_wait_ms_;}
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
    for(auto& p:slots_)if(p.returned && !p.harvested) {
      cuda_check(cudaEventSynchronize(p.read_done),"R60 final last reader trace");
      harvest(p);
    }
    std::sort(timeline_.begin(),timeline_.end(),[](const auto& a,const auto& b){return a.sequence<b.sequence;});
    const auto s=summarize(timeline_);
    std::cout<<"phase=r60_gpu_event_windows frames="<<s.frames<<" completed_entries="<<s.entered
      <<" span_ms="<<s.span_ms<<" producer_union_ms="<<s.producer_union_ms
      <<" consumer_union_ms="<<s.consumer_union_ms<<" q0_prp_union_ms="<<s.prp_union_ms
      <<" producer_consumer_overlap_ms="<<s.producer_consumer_overlap_ms
      <<" no_producer_or_consumer_window_ms="<<s.no_producer_or_consumer_window_ms
      <<" ready_to_consumer_sum_ms="<<s.ready_to_consumer_sum_ms
      <<" ready_to_consumer_max_ms="<<s.ready_to_consumer_max_ms
      <<" producer_actual_last_reader_wait_host_ms="<<producer_last_reader_wait_ms_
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
