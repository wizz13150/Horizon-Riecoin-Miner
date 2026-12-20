#pragma once
#include "StableBankQ1.cuh"

namespace m157_bank_q1 {
// One instance per PHYSICAL bank, all methods protected by the caller's host
// ownership mutex, or called by one orchestrator. No method queries GPU state.
struct Packet {
  const std::uint64_t* factors;
  const std::uint32_t* count;
  const std::uint32_t* selection_error;
  std::uint32_t* run_error;
  std::uint32_t capacity;
  std::uint64_t job,generation,lease,begin,end,first_source_sequence;
};
class Lane {
  enum class HostPhase { Uncreated,Fresh,ReadyRecorded,ConsumerWaitIssued,
    LastReaderRecorded,ReuseWaitInstalled,Failed,Destroyed };
  Storage storage_{};Input input_{};Expected expected_{};
  cudaEvent_t ready_{},last_reader_{};
  cudaStream_t consumer_{};
  HostPhase phase_{HostPhase::Uncreated};
  cudaError_t failed(cudaError_t e){phase_=HostPhase::Failed;return e;}
  static bool explicit_stream(cudaStream_t s){
    return s && s!=cudaStreamLegacy && s!=cudaStreamPerThread;
  }
public:
  Lane()=default;Lane(const Lane&)=delete;Lane& operator=(const Lane&)=delete;
  // Storage is caller-owned, setup-allocated ONCE and pairwise nonaliasing.
  // This creates empty events, which are NOT permitted as wait dependencies.
  cudaError_t create(Storage s){
    if(phase_!=HostPhase::Uncreated || !s.receipt || !s.chunks || !s.offsets ||
        !s.compact_factors || !s.input_capacity || s.input_capacity>MaxInput ||
        !s.output_capacity || s.output_capacity>s.input_capacity)return cudaErrorInvalidValue;
    auto e=cudaEventCreateWithFlags(&ready_,cudaEventDisableTiming);
    if(e!=cudaSuccess)return failed(e);
    e=cudaEventCreateWithFlags(&last_reader_,cudaEventDisableTiming);
    if(e!=cudaSuccess){cudaEventDestroy(ready_);ready_=nullptr;return failed(e);}
    storage_=s;phase_=HostPhase::Fresh;return cudaSuccess;
  }
  // Call AFTER this generation's Q0 plus existing prefix/affine/reject/sample
  // consumers in the SAME calculation stream. No extra calculated-event wait
  // or host receipt. Bank remains held; the old export_body is NOT also called.
  cudaError_t enqueue_selection(Input in,Expected e,cudaStream_t calculation_stream){
    if(!explicit_stream(calculation_stream) ||
        (phase_!=HostPhase::Fresh && phase_!=HostPhase::ReuseWaitInstalled))
      return failed(cudaErrorInvalidValue);
    if(phase_==HostPhase::ReuseWaitInstalled){
      if(e.generation<=expected_.generation || e.job!=expected_.job ||
          e.lease!=expected_.lease || in.header!=input_.header)
        return failed(cudaErrorInvalidValue);
      // Also protects compact output/receipt/scratch on a distinct stream.
      auto err=cudaStreamWaitEvent(calculation_stream,last_reader_,0);
      if(err!=cudaSuccess)return failed(err);
    }
    auto err=m157_bank_q1::enqueue(in,e,storage_,calculation_stream);
    if(err!=cudaSuccess)return failed(err);
    err=cudaEventRecord(ready_,calculation_stream);
    if(err!=cudaSuccess)return failed(err);
    input_=in;expected_=e;consumer_=nullptr;phase_=HostPhase::ReadyRecorded;
    return cudaSuccess;
  }
  // Record(ready) must have been CALLED successfully before this Wait API.
  // CUDA captures that recorded generation, not a future rerecording.
  cudaError_t wait_q1(cudaStream_t stream,std::uint64_t generation,Packet& packet){
    if(phase_!=HostPhase::ReadyRecorded || !explicit_stream(stream) ||
        generation!=expected_.generation)return failed(cudaErrorInvalidValue);
    const auto err=cudaStreamWaitEvent(stream,ready_,0);
    if(err!=cudaSuccess)return failed(err);
    packet={storage_.compact_factors,&storage_.receipt->count,&storage_.receipt->error,
      input_.run_error,storage_.output_capacity,expected_.job,expected_.generation,
      expected_.lease,expected_.source[0].source.origin,expected_.source[3].end,
      expected_.source[0].source.sequence};
    consumer_=stream;phase_=HostPhase::ConsumerWaitIssued;return cudaSuccess;
  }
  // Legacy: AFTER constructQ1 + exactPRP + scan + append_q1, its last reader.
  // Opt-in M183 v2: AFTER ingest_copy into OWNED reservoir; all downstream
  // PRP/scan/append read that owned copy, never this lane. Caller publishes
  // this exact event BEFORE submitting the deferred Q1 body.
  cudaError_t record_q1_last_reader(cudaStream_t stream,std::uint64_t generation){
    if(phase_!=HostPhase::ConsumerWaitIssued || stream!=consumer_ ||
        generation!=expected_.generation)return failed(cudaErrorInvalidValue);
    const auto e=cudaEventRecord(last_reader_,stream);
    if(e!=cudaSuccess)return failed(e);
    phase_=HostPhase::LastReaderRecorded;return cudaSuccess;
  }
  // Call BEFORE root publishes the bank as reusable, and BEFORE any reset,
  // new begin/gather or output overwrite. Returns after enqueuing device wait,
  // NOT after GPU completion. All future bank writers use this capture stream.
  cudaError_t before_bank_reuse(cudaStream_t capture_stream,std::uint64_t generation){
    if(phase_!=HostPhase::LastReaderRecorded || !explicit_stream(capture_stream) ||
        generation!=expected_.generation)return failed(cudaErrorInvalidValue);
    auto e=cudaStreamWaitEvent(capture_stream,last_reader_,0);
    if(e!=cudaSuccess)return failed(e);
    bank::retire_device<<<1,1,0,capture_stream>>>(const_cast<bank::Header*>(input_.header),
      expected_.generation,expected_.lease);
    e=cudaGetLastError();if(e!=cudaSuccess)return failed(e);
    phase_=HostPhase::ReuseWaitInstalled;return cudaSuccess;
  }
  // Final/error cleanup ONLY after parent joins submitters and drains every
  // involved stream/context. No implicit synchronize/reset/kill/destructor.
  cudaError_t destroy_after_parent_drain(){
    if(phase_==HostPhase::Destroyed || phase_==HostPhase::Uncreated)
      return cudaErrorInvalidValue;
    cudaError_t e=cudaSuccess;
    if(ready_){e=cudaEventDestroy(ready_);ready_=nullptr;}
    if(last_reader_){const auto f=cudaEventDestroy(last_reader_);if(e==cudaSuccess)e=f;last_reader_=nullptr;}
    phase_=HostPhase::Destroyed;return e;
  }
};
} // namespace m157_bank_q1
