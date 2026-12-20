#pragma once
#include "M194OwnedQ0SliceGraph.hpp"
// SOURCE ONLY. Real finite client wiring, NOT compiled/qualified/authorized to
// run. Reuses frozen native140 arithmetic + old reference/verifier, no H-prefix.
#include "NativeEagerQ0Frontier.cuh"
#include "BankFactorExport.cuh"
#include "M129SharedContextLease.cuh"
#include "AffineCaptureGuard.cuh"
#include "LiveCanaryGeometry.hpp"
#include "LiveFilterPolicy.hpp"
#include "NativeBankSpool.cuh"
#include "NativeFactorPlan.cuh"
#include "MemberMaskPublication.cuh"
#include "WideMemberAcceptance.cuh"
#include "DeferredMemberPublication.cuh"
#include "ReferenceWordBound.hpp"
#include "NativeFilterBankKernels.cuh"
#include "EarlyQuorumAdmission.cuh"
#include "M129RangeCount.hpp"
#include "M158Observation.cuh"
#include "M129Prefix28Resource.cuh"
#include <vector>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace riecoin_continuous {
inline bool m129_mode_requested() {
  const char* s=std::getenv("ASTRA_M129_CAPTURE_TAIL");
  if(!s || !*s || !std::strcmp(s,"0"))return false;
  if(std::strcmp(s,"1"))throw std::runtime_error("M129 opt-in must be0or1");
  return true;
}
inline bool m129_flag(const char* name,bool fallback) {
  const char* s=std::getenv(name);if(!s || !*s)return fallback;
  if(!std::strcmp(s,"0"))return false;if(!std::strcmp(s,"1"))return true;
  throw std::runtime_error(std::string(name)+" must be0or1");
}
__global__ void m129_job_stamp(std::uint64_t* stamp,std::uint64_t job) {
  if(!threadIdx.x && !blockIdx.x)*stamp=job;
}
__global__ void m129_commit_prefix(const riecoin_owned_bank::Header* h,
    const riecoin_owned_bank::Ticket* tickets,unsigned sources,
    unsigned long long* total,unsigned long long* source_prefix,
    const m129_affine_capture_v1::Receipt* affine,unsigned long long* affine_totals) {
  if(threadIdx.x || blockIdx.x)return;
  if(h->state!=riecoin_owned_bank::State::sealed || sources!=h->sources)asm volatile("trap;");
  auto base=*total;
  for(unsigned i=0;i<sources;++i) {
    if(tickets[i].offset>h->published || tickets[i].count>h->published-tickets[i].offset ||
       UINT64_MAX-base<tickets[i].count)asm volatile("trap;");
    const auto& r=affine[i];
    if(r.state!=m129_affine_capture_v1::FullChecked || r.error ||
       r.mode!=static_cast<std::uint32_t>(m129_affine_capture_v1::Mode::FullDestinationQualification) ||
       r.bank_generation!=h->generation || r.lease!=h->lease || r.count!=tickets[i].count ||
       r.sequence!=tickets[i].source.sequence || r.source_generation!=tickets[i].source.generation ||
       r.origin!=tickets[i].source.origin || r.rows!=tickets[i].count ||
       r.words!=std::uint64_t(tickets[i].count)*40 || r.destination_rows!=tickets[i].count)
      asm volatile("trap;");
    affine_totals[0]+=r.rows;affine_totals[1]+=r.words;affine_totals[2]+=r.destination_rows;
    base+=tickets[i].count;source_prefix[i]=base;
  }
  *total=base; // calc stream is the ONLY writer; source receipts stay immutable
}
__global__ void m129_require_zero(const std::uint32_t* error) {
  if(!threadIdx.x && !blockIdx.x && *error)asm volatile("trap;");
}
__global__ void m129_require_flags(const riecoin_owned_bank::Header* h,const std::uint8_t* flags) {
  for(std::uint32_t row=blockIdx.x*blockDim.x+threadIdx.x;row<h->published;row+=gridDim.x*blockDim.x)
    if(flags[row]>1u)asm volatile("trap;");
}

class M129DetachedPipeline {
  using Packet=NativeBackend::Packet;
  using N40=cgbn_mem_t<1280u>;
  using Frame=riecoin_result_sidecar::Frame;
  using Header=riecoin_owned_bank::Header;
  using Ticket=riecoin_owned_bank::Ticket;
  using Identity=m129_bank_export::Identity;
  enum class State { Free,Capturing,Calculation,Export };
  struct Bank {
    Header* header{};Ticket* tickets{};
    riecoin_owned_bank::BankView<N40> view{};
    std::uint8_t* oracle{};
    std::uint32_t* guard3{};
    std::uint64_t* job_stamp{};
    unsigned long long* source_prefix{};
    m129_affine_capture_v1::Receipt* affine{};
    std::array<m129_bank_export::TimingCapsule,4> phases;
    std::array<std::array<cudaEvent_t,6>,4> producer_phases{};
    std::array<Packet*,4> cold_sources{}; // NEVER dereferenced in steady-state calculation/export
    std::array<Identity,4> identities{};
    std::array<cudaEvent_t,4> copy_done{};
    std::array<cudaEvent_t,4> source_ready{},credit_done{};
    cudaEvent_t captured{},native_begin{},native_end{},calculated{};
    State state{State::Free};
    std::uint64_t generation{};
    bool cold{},cold_completed{},storage_retired{},factor_replay{};
  };
  // R168 adapter TYPECHECK ONLY. No runtime activation or miner gain.
  void r168_typecheck_snapshot_contract_only(Bank& b) {
    if(false) {
      auto snapshot=riecoin_r168_native_spool::Snapshot<Bank>::capture(b,bank_capacity_,calc_stream_);
      snapshot.write(L"R168-typecheck-never-run",268435456ull);
      snapshot.drop_payload_keep_manifest();
      snapshot.read(L"R168-typecheck-never-run",bank_capacity_,268435456ull);
      snapshot.restore(b,bank_capacity_,calc_stream_);
    }
  }
  bool r168_enabled_{};std::uint64_t r168_replay_rows_{};
  bool r168_members_enabled_{};
  unsigned r220_early_mode_{}; // 0=OFF,1=universal quorum,2=unchanged native acceptance policy
  unsigned r208_depth_percent_{100};std::uint64_t r208_divisor_high_{128000000000ull};
  bool r208_collect_masks_{};unsigned long long* r208_mask_hist_{};
  std::uint64_t r208_closed_quorum_{};
  std::uint64_t r220_closed_early_{};
  std::array<unsigned,7> r168_member_offsets_{};
  std::unique_ptr<m168_certificate_tail::Context> r168_member_tail_;
  std::uint64_t *r168_member_factors_{};riecoin_r213::WideWitness* r168_member_packed_{};
  unsigned *r168_member_masks_{},*r168_member_bank_masks_{};
  riecoin_r168_members::Binding *r168_member_binding_{},*r168_member_table_binding_{};
  riecoin_r168_members::Binding r168_member_table_host_{};
  riecoin_r168_members::Counts* r168_member_proofs_{};
  bool r225_requested_{},r225_enabled_{},r225_timing_{};
  unsigned *r225_proposed_{},*r225_oracle_{};
  std::uint64_t* r225_divisors_{};
  riecoin_r225::PendingPair *r225_bank_pending_{},*r225_pending_{};
  std::uint32_t* r225_reference_candidates_{};
  unsigned *r225_reference_indices_{},*r225_reference_count_{};
  unsigned r225_reference_words_{40},r225_reference_capacity_{};
  cudaEvent_t r225_proof_begin_{},r225_proof_end_{};
  double r225_proof_ms_{};std::uint64_t r225_proof_banks_{},r225_extra_bytes_{};
  std::uint64_t r168_member_rows_{},r168_member_offset_{};
  std::unique_ptr<riecoin_r168::FactorPlan<Bank>> r168_plan_;
  std::uint64_t* r168_witness_{};
  std::uint8_t* r168_composite_{};
  std::uint32_t *r168_slots_{},*r168_count_{},*r168_error_{};
  unsigned long long* r168_stats_{};
  riecoin_r168::Domain* r168_domain_{};
  riecoin_r168_bank::Counts* r168_counts_{};
  NativeBackend& backend_;
  riecoin_tail_rail::Rail& rail_;
  bool device_tail_{};
  std::unique_ptr<m157_continuous_tail::Runtime> device_runtime_;
  std::uint64_t unique_entries_{};
  bool device_exact_confirmed_{};
  std::array<Bank,4> banks_;
  // One logical four-source group may be filled while all physical banks live.
  // No extra candidates/F/slots/verdict payload and no fifth physical bank.
  std::array<m129_bank_export::TimingCapsule,4> prefill_phases_;
  bool prefill_before_bank_{}; // explicit runtime opt-in, default OFF
  std::array<unsigned,4> calc_queue_{},export_queue_{};
  std::uint64_t calc_head_{},calc_tail_{},export_head_{},export_tail_{};
  std::mutex mutex_;
  std::condition_variable changed_;
  std::exception_ptr error_;
  bool producer_done_{},calc_done_{},stopping_{},ran_{},joined_{},initial_cold_done_{};
  std::thread producer_,calculator_,exporter_;
  CUcontext context_{};int device_{};
  std::array<int,3> context_errors_{};
  CUmodule module_{};CUfunction native_{};
  m129_prefix28_resource_v1::Prepared prefix28_resource_; // bytes outlive module unload
  m129_prefix28_resource_v1::Prepared prefix_tail_resource_;
  CUmodule prefix_tail_module_{};CUfunction prefix_tail_native_{};
  bool prefix_tail_enabled_{};
  cudaStream_t capture_stream_{},calc_stream_{},export_stream_{},trace_stream_{};
  cudaEvent_t epoch_{};
  std::uint64_t* source_generations_{};
  m129_affine_capture_v1::JobAffine* affine_job_{}; // immutable once copied from original host B/P
  unsigned long long* affine_totals_{};
  std::uint32_t* mismatches_{};unsigned long long* compared_{};
  m129_bank_export::ExportWorkspace workspace_{};
  std::uint64_t first_,end_,span_,job_;
  std::uint64_t licensed_end_{},admitted_groups_{};
  double admission_wall_seconds_{};
  m129_range_count::TimedConfig timed_config_{};
  m194_q0_slices::Config sliced_cfg_{};
  std::array<std::unique_ptr<m194_q0_slices::OwnedGraph>,4> sliced_graphs_{};
  bool range_derived_;
  m129_range_count::Plan range_plan_;
  std::uint32_t capacity_,bank_capacity_,sample_limit_;
  unsigned long long* entries_;
  std::uint64_t* samples_;
  unsigned long long* rejected_;
  std::chrono::steady_clock::time_point started_;
  std::function<void(Packet&)> cold_check_;
  bool qualify_;
  bool original_dense_q0_{};
  m129_bank_export::CompactMode compact_mode_;
  m129_host_probe::Probe *producer_probe_,*calc_probe_,*export_probe_;
  static constexpr std::uint64_t lease_=0x4d31323942414e4bULL;
  std::uint64_t captured_frames_{},submitted_frames_{},exported_frames_{};
  std::uint64_t bank_admission_blocked_{};
  double bank_admission_host_ms_{}; // includes mutex/CV/scan, NOT GPU occupancy
  std::array<double,5> producer_ms_{};
  struct Trace {
    Identity identity{};
    double producer_begin{},producer_end{},source_ready{},bank_captured{},native_begin{},native_end{},capture_credit{};
  };
  std::array<Trace,256> trace_{};
  std::vector<Trace> range_trace_; // allocated ONCE before worker startup
  Trace& trace_row(std::uint64_t sequence){
    if(!sequence || sequence>range_plan_.sources)throw std::runtime_error("M129 trace sequence out of licensed range");
    return range_derived_?range_trace_[static_cast<std::size_t>(sequence-1)]:trace_[static_cast<std::size_t>(sequence-1)];
  }
  const Trace& trace_row(std::uint64_t sequence)const{
    if(!sequence || sequence>range_plan_.sources)throw std::runtime_error("M129 trace sequence out of licensed range");
    return range_derived_?range_trace_[static_cast<std::size_t>(sequence-1)]:trace_[static_cast<std::size_t>(sequence-1)];
  }

  static unsigned grid(std::uint32_t n,unsigned block) {return (n+block-1u)/block;}
  void remember(std::exception_ptr e) noexcept {
    {std::lock_guard<std::mutex> lock(mutex_);if(!error_)error_=e;stopping_=true;}
    changed_.notify_all();
  }
  void checked_current() {
    CUcontext now{};
    if(cuCtxGetCurrent(&now)!=CUDA_SUCCESS || now!=context_)
      throw std::runtime_error("M129 worker lost exact parent context");
  }
  void drain_one(cudaStream_t s) noexcept {if(s)cudaStreamSynchronize(s);}
  riecoin_owned_bank::SourceView<N40> source(Packet& p) {
    return {p.candidates,p.factors,p.q0_slots,source_generations_+p.slot,p.cohort_verdicts};
  }
  unsigned reserve_bank() {
    const auto begin=std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lock(mutex_);
    const auto available=[&]{
      unsigned chosen=4u;
      for(unsigned i=0;i<4;++i)if(banks_[i].state==State::Free){
        if(!device_tail_)return i; // preserve legacy first-Free selection
        if(chosen==4u || banks_[i].generation<banks_[chosen].generation)
          chosen=i; // virgin first, then oldest; NOT a GPU completion claim
      }
      return chosen;
    };
    if(available()==4u)++bank_admission_blocked_;
    changed_.wait(lock,[&]{return stopping_ || available()!=4u;});
    if(stopping_)throw std::runtime_error("M129 bank admission stopped");
    bank_admission_host_ms_+=std::chrono::duration<double,std::milli>(
      std::chrono::steady_clock::now()-begin).count();
    const auto i=available();banks_[i].state=State::Capturing;return i;
  }
  void push_calc(unsigned i) {
    // i remains the physical bank index, never a logical group sequence.
    {std::lock_guard<std::mutex> lock(mutex_);
      if(stopping_ || calc_tail_-calc_head_>=4)throw std::runtime_error("M129 bounded calculation queue");
      banks_[i].state=State::Calculation;calc_queue_[calc_tail_++%4]=i;}
    changed_.notify_all();
  }
  void push_export(unsigned i) {
    {std::lock_guard<std::mutex> lock(mutex_);
      if(stopping_ || export_tail_-export_head_>=4)throw std::runtime_error("M129 bounded export queue");
      banks_[i].state=State::Export;export_queue_[export_tail_++%4]=i;}
    changed_.notify_all();
  }
  void producer_body() {
    backend_.thread_enter();checked_current();
    cudaEvent_t last_source_ready=nullptr;
    for(std::uint64_t group=0;group<range_plan_.groups;++group) {
      // Producer-only admission decision, BEFORE taking a bank or generating
      // any source in the next group. Eight-source boundaries keep the full
      // future-frontier geometry. No count/D2H feedback or per-row host feed.
      if(timed_config_.enabled() && group>=8u && (group%2u)==0u){
        const double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-started_).count();
        if(m129_range_count::admission_stop(timed_config_,group,elapsed)){
          admission_wall_seconds_=elapsed;break;
        }
      }
      // Sources4..7 are virgin: do not serialize their first fill behind
      // source0's unchanged cold verifier. Only the first reuse0..3 needs it.
      if(group>=2) {
        std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait(lock,[&]{return stopping_ || initial_cold_done_;});
        if(stopping_)throw std::runtime_error("M129 cold gate failed before source reuse");
      }
      const auto generation=group+1;
      const auto acquire_capture_bank=[&]() -> Bank* {
        const auto index=reserve_bank();
        auto& bank=banks_[index];
        // reserve_bank acquired the exporter Free publication under mutex_.
        // Retire the OLD identity before advancing or resetting this bank.
        if(device_runtime_ && bank.generation && !bank.storage_retired)
          device_runtime_->retire_bank_before_capture_or_close(index,bank.generation,capture_stream_);
        bank.generation=generation;bank.cold=group==0;bank.cold_completed=false;
        bank.storage_retired=false;bank.factor_replay=false;
        riecoin_owned_bank::begin_device<<<1,1,0,capture_stream_>>>(bank.header,bank.generation,lease_,bank_capacity_);
        cuda_check(cudaGetLastError(),"M129 owned bank begin");
        m129_job_stamp<<<1,1,0,capture_stream_>>>(bank.job_stamp,job_);
        cuda_check(cudaGetLastError(),"M129 immutable job stamp");
        return &bank;
      };
      Bank* selected=prefill_before_bank_?nullptr:acquire_capture_bank();
      std::array<Identity,4> logical_ids{};
      for(unsigned ordinal=0;ordinal<4;++ordinal) {
        const auto seq=group*4+ordinal+1;
        auto& p=backend_.slots_[(seq-1)%8];
        const auto origin=first_+(seq-1)*span_;
        const Identity id{job_,lease_,generation,seq,seq,origin,origin+span_,ordinal,4,
          static_cast<std::uint32_t>((seq-1)%8)};
        logical_ids[ordinal]=id;
        if(selected){selected->identities[ordinal]=id;selected->cold_sources[ordinal]=&p;}
        if(p.returned) {
          const auto start=std::chrono::steady_clock::now();
          {m129_host_probe::Scope scope(producer_probe_,{m129_host_probe::Kind::SourceReuseWait,seq,generation,job_});
            cuda_check(cudaEventSynchronize(p.read_done),"M129 actual capture last reader before source reuse");}
          backend_.producer_last_reader_wait_ms_+=std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-start).count();
          p.returned=false; // wait has happened; avoid a second wait/legacy PRP harvest
        }
        auto& phases=prefill_before_bank_?prefill_phases_[ordinal]:selected->phases[ordinal];
        phases.begin(id);
        // Keep this timestamp at this source's own reset frontier rather than
        // before older producer work still queued in its inherited PTDS. The
        // dependency is producer-only; it does NOT wait for PRP/export/tail.
        if(last_source_ready)cuda_check(cudaStreamWaitEvent(trace_stream_,last_source_ready,0),
          "M129 reset timestamp after previous producer publication");
        phases.record(0,trace_stream_);
        cuda_check(cudaStreamWaitEvent(cudaStreamPerThread,phases.phase(0),0),"M129 reset begin before fill");
        backend_.capture_generation_hint_=generation;
        backend_.produce(p.slot,origin,span_);
        if(p.sequence!=seq || p.bank_generation!=generation)
          throw std::runtime_error("M129 source sequence/generation changed");
        // Transfer all six old producer events BEFORE source can record again.
        if(!prefill_before_bank_)std::swap(selected->producer_phases[ordinal],p.phases);
        // Before bank allocation these handles remain in this immutable source.
        // No next logical group/source reuse occurs before the transfer below.
        const auto& producer_events=prefill_before_bank_?p.phases:selected->producer_phases[ordinal];
        phases.adopt_submitted_phase(1,producer_events[0]);
        phases.adopt_submitted_phase(2,producer_events[5]);
        riecoin_owned_bank::stamp_source_generation<<<1,1,0,cudaStreamPerThread>>>(source_generations_+p.slot,p.sequence);
        cuda_check(cudaGetLastError(),"M129 source stamp");
        cuda_check(cudaEventRecord(p.ready,cudaStreamPerThread),"M129 source publication includes stamp");
        last_source_ready=p.ready;
        if(ordinal!=3)backend_.after_publish();
      }
      if(prefill_before_bank_) {
        // Only NOW request a bank. Existing eight sources bound look-ahead to
        // this one four-source group, each still behind its actual read_done.
        selected=acquire_capture_bank();
        for(unsigned ordinal=0;ordinal<4;++ordinal) {
          const auto& id=logical_ids[ordinal];
          auto& p=backend_.slots_[id.source_slot];
          if(p.sequence!=id.source_sequence || p.bank_generation!=id.bank_generation ||
            p.origin!=id.origin)throw std::runtime_error("M129 staged source changed before bank allocation");
          selected->identities[ordinal]=id;selected->cold_sources[ordinal]=&p;
          selected->phases[ordinal].take_prefilled(prefill_phases_[ordinal],id);
          // Transfer all producer event ownership BEFORE any source can refill.
          std::swap(selected->producer_phases[ordinal],p.phases);
        }
      }
      auto& b=*selected;
      for(unsigned ordinal=0;ordinal<4;++ordinal) {
        auto& p=*b.cold_sources[ordinal];
        cuda_check(cudaStreamWaitEvent(capture_stream_,p.ready,0),"M129 source ready before capture");
        std::swap(b.source_ready[ordinal],p.ready); // old READY timestamp cannot be rerecorded by source reuse
        riecoin_continuous::prepare_owned_q0_slots<<<rlow_queue::kMacros,128,0,capture_stream_>>>(
          p.cohort_verdicts,p.macro_counts,p.q0_slots,p.count,rlow_queue::kMacros,rlow_queue::kMacroCapacity,capacity_);
        cuda_check(cudaGetLastError(),"M129 original physical slot map");
        const riecoin_owned_bank::SourceTag tag{p.sequence,p.sequence,p.origin,
          static_cast<std::uint32_t>(p.slot),capacity_};
        riecoin_owned_bank::reserve_device<<<1,1,0,capture_stream_>>>(b.header,b.tickets+ordinal,
          tag,source_generations_+p.slot,p.count,p.guard,p.base_guard);
        cuda_check(cudaGetLastError(),"M129 reserve exact source ticket");
        {m129_host_probe::Scope scope(producer_probe_,{m129_host_probe::Kind::GatherEnqueue,p.sequence,b.generation,job_});
          // This replaces root gather+commit: verify the independent affine
          // identity and exact map, then read back the OWNED destination before
          // commit. A second PRP on the same bad N would not prove this relation.
          const m129_affine_capture_v1::ExpectedSource expected{b.generation,p.sequence,p.sequence,
            static_cast<std::uint32_t>(p.slot)};
          cuda_check(m129_affine_capture_v1::enqueue(affine_job_,expected,b.header,b.tickets+ordinal,
            source(p),b.view,p.macro_counts,b.job_stamp,b.affine+ordinal,
            m129_affine_capture_v1::Mode::FullDestinationQualification,capture_stream_),
            "M129 full source-to-owned affine capture guard before source credit");}
        cuda_check(cudaMemcpyAsync(b.guard3+ordinal*3,p.guard,8,cudaMemcpyDeviceToDevice,capture_stream_),"M129 captured producer guards");
        cuda_check(cudaMemcpyAsync(b.guard3+ordinal*3+2,p.base_guard,4,cudaMemcpyDeviceToDevice,capture_stream_),"M129 captured base guard");
        b.phases[ordinal].record(3,capture_stream_);
        if(!b.cold) {
          cuda_check(cudaEventRecord(b.credit_done[ordinal],capture_stream_),"M129 owned capture-credit timestamp");
          cuda_check(cudaEventRecord(p.consumer_end,capture_stream_),"M129 source capture end");
          cuda_check(cudaEventRecord(p.read_done,capture_stream_),"M129 source actual capture last reader");
          p.returned=true;
        }
        if(!device_tail_)rail_.note_captured(b.identities[ordinal]);++captured_frames_;
      }
      riecoin_owned_bank::seal_device<<<1,1,0,capture_stream_>>>(b.header);
      cuda_check(cudaGetLastError(),"M129 separate bank seal");
      cuda_check(cudaEventRecord(b.captured,capture_stream_),"M129 immutable captured bank");
      push_calc(static_cast<unsigned>(selected-banks_.data()));
      backend_.after_publish(); // original final source's deferred future work
      ++admitted_groups_; // producer-only; read by parent ONLY after join
    }
    backend_.thread_drain();
    if(rlow_batch_producer::r266_producer)
      cuda_check(cudaStreamSynchronize(rlow_batch_producer::r266_producer),"M129 inherited future producer drain");
    {std::lock_guard<std::mutex> lock(mutex_);producer_done_=true;}changed_.notify_all();
  }
  // Unchanged physical native calculation, factored for durable-bank replay.
  void calculate_bank(unsigned index,const std::uint64_t* retained_witness=nullptr,
      const riecoin_r168_members::Binding* early_binding=nullptr) {
    auto& b=banks_[index];
    m129_host_probe::Scope group_scope(calc_probe_,{m129_host_probe::Kind::SubmitGroup,
      b.identities[0].source_sequence,b.generation,job_});
    cuda_check(cudaStreamWaitEvent(calc_stream_,b.captured,0),"M129 calculation waits sealed capture");
    cuda_check(cudaMemsetAsync(b.view.verdicts,0xa5,bank_capacity_,calc_stream_),"M129 no-verdict sentinel before native");
    if(r168_enabled_) {
      cuda_check(cudaMemsetAsync(r168_stats_,0,32,calc_stream_),"R168 bank certificates reset");
      cuda_check(cudaMemsetAsync(r168_error_,0,4,calc_stream_),"R168 bank filter error reset");
      if(b.factor_replay) {
        // Retained descriptors remain alive until all replay/tail workers join.
        // Copy only actual rows; pointer identity is never used as a proof.
        cuda_check(cudaMemsetAsync(r168_witness_,0,std::size_t(bank_capacity_)*8,calc_stream_),"R168 divisor padding reset");
        if(retained_witness) {
          // Copy count is held by the verified restore result, not a new GPU read.
          const auto rows=r168_replay_rows_;
          cuda_check(cudaMemcpyAsync(r168_witness_,retained_witness,std::size_t(rows)*8,cudaMemcpyHostToDevice,calc_stream_),"R168 retained proper divisors");
        }
        const riecoin_r168::Domain binding{job_,lease_,first_,licensed_end_};
        cuda_check(cudaMemcpyAsync(r168_domain_,&binding,sizeof(binding),cudaMemcpyHostToDevice,calc_stream_),"R168 real job binding");
        auto* original_count=reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(b.header)+offsetof(Header,published));
        riecoin_r168::accept_witnesses<<<grid(bank_capacity_,256),256,0,calc_stream_>>>(
          reinterpret_cast<const std::uint32_t*>(b.view.candidates),40,b.view.slots,r168_witness_,
          original_count,bank_capacity_,binding,r168_domain_,r168_composite_,r168_stats_,r168_stats_+1,r168_error_);
        cuda_check(cudaGetLastError(),"R168 independent ACTUAL-N40 divisor acceptance");
        if(r220_early_mode_){
          if(!early_binding)throw std::runtime_error("R220 missing current verified member binding");
          riecoin_r220::mark_early_infeasible<<<grid(bank_capacity_,256),256,0,calc_stream_>>>(
            original_count,bank_capacity_,r168_member_bank_masks_,*early_binding,r168_member_binding_,
            r168_composite_,r220_early_mode_,r168_stats_+2,r168_error_);
          cuda_check(cudaGetLastError(),"R220 exact tuple infeasibility before physical Q0");
        }
        cuda_check(cudaMemsetAsync(r168_count_,0,4,calc_stream_),"R168 actual Euler worklist reset");
        riecoin_r168::select_native_rows<<<grid(bank_capacity_,256),256,0,calc_stream_>>>(b.view.slots,
          original_count,bank_capacity_,r168_composite_,r168_slots_,r168_count_,b.view.verdicts,r168_error_);
        cuda_check(cudaGetLastError(),"R168 original-slot native selection");
        m129_require_zero<<<1,1,0,calc_stream_>>>(r168_error_);cuda_check(cudaGetLastError(),"R168 fail closed before native");
        // Stack binding must outlive its asynchronous H2D read.
        cuda_check(cudaStreamSynchronize(calc_stream_),"R168 binding and selection completed");
      }
    }
    cuda_check(cudaEventRecord(b.native_begin,calc_stream_),"M129 actual native begin");
    CUdeviceptr input=reinterpret_cast<CUdeviceptr>(b.view.candidates);
    CUdeviceptr flags=reinterpret_cast<CUdeviceptr>(b.view.verdicts);
    CUdeviceptr slots=reinterpret_cast<CUdeviceptr>(b.view.slots);
    CUdeviceptr total=reinterpret_cast<CUdeviceptr>(b.header)+offsetof(Header,published);
    if(b.factor_replay){slots=reinterpret_cast<CUdeviceptr>(r168_slots_);total=reinterpret_cast<CUdeviceptr>(r168_count_);}
    auto capacity=bank_capacity_;void* args[]{&input,&flags,&slots,&total,&capacity};
    {m129_host_probe::Scope launch_scope(calc_probe_,{m129_host_probe::Kind::NativeCuLaunch,0,b.generation,job_});
      if(original_dense_q0_) {
        cuda_check(r294_dense_dispatch(reinterpret_cast<const void*>(input),
          reinterpret_cast<std::uint8_t*>(flags),reinterpret_cast<const std::uint32_t*>(slots),
          reinterpret_cast<const std::uint32_t*>(total),capacity,calc_stream_),
          "R217 original dynamic dense Q0 same physical filtered slots/count");
      } else if(sliced_graphs_[index])
        sliced_graphs_[index]->launch(calc_stream_,[](CUresult e,const char* m){riecoin_owned_bank::driver_check(e,m);});
      else {
        riecoin_owned_bank::driver_check(cuLaunchKernel(native_,grid(capacity,128),1,1,128,1,1,0,
          reinterpret_cast<CUstream>(calc_stream_),args,nullptr),"M129 unchanged native5arg launch");
      }}
    cuda_check(cudaEventRecord(b.native_end,calc_stream_),"M129 actual native end");
    if(qualify_) {
      cuda_check(cudaMemsetAsync(b.oracle,0xa5,bank_capacity_,calc_stream_),"M129 oracle no-verdict sentinel");
      auto* count=reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(b.header)+offsetof(Header,published));
      cuda_check(r294_dense_dispatch(b.view.candidates,b.oracle,b.view.slots,count,bank_capacity_,calc_stream_),
        "M129 unchanged same-bank full oracle");
      if(b.factor_replay&&r220_early_mode_){
        auto* count=reinterpret_cast<unsigned*>(reinterpret_cast<unsigned char*>(b.header)+offsetof(Header,published));
        riecoin_r220::compare_early_admission<<<grid(bank_capacity_,256),256,0,calc_stream_>>>(
          count,bank_capacity_,b.view.slots,b.view.verdicts,b.oracle,r168_composite_,r168_witness_,
          r168_member_bank_masks_,*early_binding,r168_member_binding_,r220_early_mode_,
          mismatches_,compared_,r168_stats_+3);
      }else if(b.factor_replay) {
        riecoin_r168_bank::compare_with_certified_filter<<<grid(bank_capacity_,256),256,0,calc_stream_>>>(
          b.header,b.view.verdicts,b.oracle,r168_composite_,r168_witness_,mismatches_,compared_);
      } else riecoin_owned_bank::compare_full_native_bank<<<grid(bank_capacity_,256),256,0,calc_stream_>>>(
        b.header,b.view.verdicts,b.oracle,mismatches_,reinterpret_cast<std::uint64_t*>(compared_));
      cuda_check(cudaGetLastError(),"M129 every native row comparison");
      m129_require_zero<<<1,1,0,calc_stream_>>>(mismatches_);
      cuda_check(cudaGetLastError(),"M129 comparison fatal guard");
    }
    m129_require_flags<<<grid(bank_capacity_,256),256,0,calc_stream_>>>(b.header,b.view.verdicts);
    cuda_check(cudaGetLastError(),"M129 every active native verdict completed");
    if(r168_enabled_) {
      const auto* actual=b.factor_replay?r168_count_:reinterpret_cast<const std::uint32_t*>(reinterpret_cast<const unsigned char*>(b.header)+offsetof(Header,published));
      riecoin_r168_bank::commit_completed_counts<<<1,1,0,calc_stream_>>>(b.header,actual,r168_stats_,qualify_,r168_counts_);
      cuda_check(cudaGetLastError(),"R168 PHYSICAL Euler and divisor conservation");
    }
    m129_commit_prefix<<<1,1,0,calc_stream_>>>(b.header,b.tickets,4,entries_,b.source_prefix,b.affine,affine_totals_);
    cuda_check(cudaGetLastError(),"M129 completed immutable source-prefix counts");
    cuda_check(m158_observation::observer.q0(b.header,b.tickets,b.view,b.affine,index,calc_stream_),"M158 observational primary Q0 sample");
    auto* total_count=reinterpret_cast<const std::uint32_t*>(
      reinterpret_cast<const unsigned char*>(b.header)+offsetof(Header,published));
    if(b.factor_replay&&r220_early_mode_){
      riecoin_r220::sample_actual_q0_rejects<<<grid(bank_capacity_,256),256,0,calc_stream_>>>(
        total_count,bank_capacity_,b.view.slots,b.view.verdicts,r168_composite_,b.view.factors,
        sample_limit_,samples_,rejected_,r168_error_);
      m129_require_zero<<<1,1,0,calc_stream_>>>(r168_error_);
    }else sample_q0_rejects<<<grid(bank_capacity_,256),256,0,calc_stream_>>>(b.view.verdicts,
      b.view.factors,total_count,bank_capacity_,sample_limit_,samples_,rejected_);
    cuda_check(cudaGetLastError(),"M129 original Q0 rejected sample operator");
    if(b.cold) {
      for(unsigned i=0;i<4;++i) {
        auto& p=*b.cold_sources[i];
        {m129_host_probe::Scope scatter_scope(calc_probe_,{m129_host_probe::Kind::ScatterEnqueue,p.sequence,b.generation,job_});
          riecoin_owned_bank::scatter_device<<<grid(capacity_,256),256,0,calc_stream_>>>(b.header,b.tickets+i,source(p),b.view);
          cuda_check(cudaGetLastError(),"M129 cold-only original scatter");}
      }
    }
    for(unsigned i=0;i<4;++i) {
      if(!b.factor_replay)b.phases[i].record(4,calc_stream_);
      if(!device_tail_)rail_.note_q0_submitted(b.identities[i]);++submitted_frames_;
    }
    if(device_runtime_)device_runtime_->select_bank(index,b.identities,calc_stream_);
    cuda_check(cudaEventRecord(b.calculated,calc_stream_),"M129 actual bank Q0 completion issued");
    push_export(index);
  }
  void calculate_body() {
    for(;;) {
      unsigned index;
      {std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait(lock,[&]{return stopping_ || calc_head_!=calc_tail_ || producer_done_;});
        if(stopping_)return;
        if(calc_head_==calc_tail_)break;
        index=calc_queue_[calc_head_++%4];}
      auto& bank=banks_[index];
      if(!r168_enabled_||bank.cold)calculate_bank(index);
      else {
        const auto proof=r168_plan_->save(bank,affine_job_);
        riecoin_r168_bank::retire_captured_storage<<<1,1,0,calc_stream_>>>(bank.header,bank.affine,
          bank.job_stamp,bank.generation,lease_,job_,unsigned(r168_plan_->last_rows()));
        cuda_check(cudaGetLastError(),"R168 storage-only retirement after live roundtrip proof");
        cuda_check(cudaStreamSynchronize(calc_stream_),"R168 captured storage drained");
        for(unsigned i=0;i<4;++i)bank.phases[i].release_captured_after_factor_retention(bank.identities[i],proof);
        {std::lock_guard<std::mutex> lock(mutex_);bank.storage_retired=true;bank.state=State::Free;}
        changed_.notify_all();
      }
    }
    if(r168_enabled_) {
      r168_plan_->seal(first_+admitted_groups_*4u*span_);
      std::cout<<"phase=r168_factor_retained banks="<<r168_plan_->saved_banks()<<" rows="<<r168_plan_->input_rows()<<" live_word_proof=1 native_completed=0\n";
      const auto* B=reinterpret_cast<const std::uint32_t*>(reinterpret_cast<const unsigned char*>(affine_job_)+offsetof(m129_affine_capture_v1::JobAffine,Bglobal));
      const auto* P=reinterpret_cast<const std::uint32_t*>(reinterpret_cast<const unsigned char*>(affine_job_)+offsetof(m129_affine_capture_v1::JobAffine,P));
      const bool r215_import=m129_flag("ASTRA_R215_PROPOSAL_IMPORT",false);
      const bool r215_roundtrip=m129_flag("ASTRA_R215_PROPOSAL_ROUNDTRIP",false);
      const bool r215_export=m129_flag("ASTRA_R215_PROPOSAL_EXPORT",false)||r215_roundtrip;
      if(r215_roundtrip&&(!qualify_||r215_import))throw std::runtime_error("R215 roundtrip requires qualification and no external import");
      const bool r215_active=r215_import||r215_export;
      riecoin_r215::Contract r215_contract{};
      if(r215_active){
        if(!r168_members_enabled_||r168_plan_->input_rows()>(1ull<<24))throw std::runtime_error("R215 current closed scope requires member route and <=2^24 retained rows");
        r215_contract.minimum=5;r215_contract.offsets=r168_member_offsets_;
        cuda_check(cudaMemcpyAsync(r215_contract.base.data(),B,40*4,cudaMemcpyDeviceToHost,calc_stream_),"R215 actual immutable B binding");
        cuda_check(cudaMemcpyAsync(r215_contract.primorial.data(),P,27*4,cudaMemcpyDeviceToHost,calc_stream_),"R215 actual immutable P binding");
        cuda_check(cudaStreamSynchronize(calc_stream_),"R215 host binding lifetime");
        for(unsigned i=40;i;--i)if(auto top=r215_contract.base[i-1]){unsigned bits=0;while(top){++bits;top>>=1;}r215_contract.target_bits=(i-1)*32+bits;break;}
        if(r215_contract.target_bits!=1153)throw std::runtime_error("R215 current checkpoint scope is fixed1153 only; defaultOFF leaves other widths unchanged");
        r215_contract=r168_plan_->checkpoint_contract(r215_contract);
      }
      std::uint64_t r215_lower=8000000000ull;
      if(const char* value=std::getenv("ASTRA_R215_DIVISOR_LOW")){
        if(!*value||(value[0]=='0'&&value[1]))throw std::runtime_error("R215 noncanonical divisor lower bound");
        r215_lower=0;for(const char* p=value;*p;++p){if(*p<'0'||*p>'9'||r215_lower>(16000000000000ull-unsigned(*p-'0'))/10)throw std::runtime_error("R215 divisor lower overflow");r215_lower=r215_lower*10+unsigned(*p-'0');}
      }
      if(r215_lower<8000000000ull||r215_lower>=r208_divisor_high_||((!r215_import||qualify_)&&r215_lower!=8000000000ull))throw std::runtime_error("R215 skipped range requires actual same-cohort import");
      if(r215_import){const bool complete=r168_plan_->checkpoint_full_cohort("../input-proposals.bin",r215_contract);
        if(r215_lower>8000000000ull&&!complete)throw std::runtime_error("R215 prefix proposals cannot claim whole-cohort divisor coverage");}
      const bool recover_all7=m129_flag("ASTRA_R212_RECOVER_ALL7",false);
      const auto live_filter_policy=riecoin_r223_live_filter::policy(
        m129_flag("ASTRA_R223_LIVE_DEEP_MEASURE",false),
        m129_flag("ASTRA_R217_LIVE_CANARY",false),range_derived_,qualify_,r215_import,
        prefix28_resource_.admitted||prefix_tail_enabled_);
      std::cout<<"phase=r223_live_filter_policy continuous_divisor_band="<<live_filter_policy.continuous_divisor_band
        <<" axis_prime_oracle="<<live_filter_policy.axis_reference
        <<" actual_N40_reference="<<(qualify_?1:0)<<" imported_proofs="<<(r215_import?1:0)
        <<" unknowns_use_original_Euler=1\n";

      auto ranges=(qualify_&&!live_filter_policy.continuous_divisor_band)?
        std::vector<riecoin_r168::DivisorRange>{{8000000000ull,8100000000ull},{64000000000ull,64001000000ull},{127999000000ull,128000000000ull}}:
        std::vector<riecoin_r168::DivisorRange>{{r215_lower,r208_divisor_high_}};
      auto member_ranges=ranges;
      if(recover_all7){if(!r168_members_enabled_)throw std::runtime_error("R212 ALL7 recovery requires member route");
        member_ranges.insert(member_ranges.begin(),(qualify_&&!r220_early_mode_)?riecoin_r168::DivisorRange{1000000000ull,1001000000ull}:riecoin_r168::DivisorRange{1000000000ull,8000000000ull});}
      std::cout<<"phase=r212_optional_band recovered="<<(recover_all7?1:0)<<" optional_lower=1000000000 optional_upper=8000000000 mandatory_band_unchanged=1\n";
      if(qualify_&&!live_filter_policy.continuous_divisor_band&&r208_divisor_high_>128000000000ull)member_ranges.push_back({r208_divisor_high_-1000000ull,r208_divisor_high_});
      const bool deep_first=m129_flag("ASTRA_R213_DEEP_FIRST",false);
      if(deep_first&&recover_all7&&member_ranges.size()>1)std::rotate(member_ranges.begin(),member_ranges.begin()+1,member_ranges.end());
      std::cout<<"phase=r213_divisor_order deep_first="<<(deep_first?1:0)<<" first_band_low="<<member_ranges.front().low_exclusive<<" first_band_high="<<member_ranges.front().high_inclusive<<" overlapping_bands_allowed=0\n";
      std::cout<<"phase=r213_divisor_envelope upper="<<r208_divisor_high_<<" wide_witness_bytes=16 composite_trial_divisors_allowed=1 actual_N40_verified=1 primality_of_trial_divisor_claim=0\n";
      if(r168_members_enabled_){
        r168_plan_->filter_members(member_ranges,B,40,P,27,r168_member_offsets_,5,live_filter_policy.axis_reference,536870912ull);
        if(r215_import)r168_plan_->import_checkpoint("../input-proposals.bin",r215_contract);
        if(r215_roundtrip)r168_plan_->qualification_checkpoint_roundtrip("R215-proposals.bin",r215_contract);
        else if(r215_export)r168_plan_->export_checkpoint("R215-proposals.bin",r215_contract);
        auto factors=r168_plan_->export_member_factors();r168_member_rows_=factors.size();
        if(!r168_member_rows_)throw std::runtime_error("R168 member table requires retained population");
        alloc(r168_member_factors_,r168_member_rows_);alloc(r168_member_masks_,r168_member_rows_);
        if(r225_requested_)prepare_r225_storage();
        r168_member_table_host_={{job_,lease_,first_+4u*span_,r168_plan_->prefix_end()},lease_,{},5};
        for(unsigned m=0;m<7;++m)r168_member_table_host_.offsets[m]=r168_member_offsets_[m];
        cuda_check(cudaMemcpyAsync(r168_member_factors_,factors.data(),factors.size()*8,cudaMemcpyHostToDevice,calc_stream_),"R168 global factor table");
        cuda_check(cudaMemsetAsync(r168_member_masks_,0,factors.size()*4,calc_stream_),"R168 initial unknown masks");
        cuda_check(cudaMemcpyAsync(r168_member_table_binding_,&r168_member_table_host_,sizeof(r168_member_table_host_),cudaMemcpyHostToDevice,calc_stream_),"R168 immutable table binding");
        cuda_check(cudaStreamSynchronize(calc_stream_),"R168 factor table upload and ownership publication");
        m168_certificate_tail::Table member_table{r168_member_factors_,r168_member_masks_,r168_member_rows_,r168_member_table_host_,r168_member_table_binding_};
        if(r225_enabled_){member_table.pending=r225_pending_;member_table.writable_masks=r168_member_masks_;
          member_table.productive_counts=r168_member_proofs_;member_table.reference_candidates=r225_reference_candidates_;
          member_table.lazy_reference=qualify_;member_table.reference_indices=r225_reference_indices_;
          member_table.reference_capacity=r225_reference_capacity_;member_table.reference_words=r225_reference_words_;}
        cuda_check(device_runtime_->activate_certificate_table(member_table),"R168 activate on actual tail stream");
      }else r168_plan_->filter(ranges,B,40,P,27,qualify_);
      std::cout<<"phase=r168_axis_completed primes="<<r168_plan_->primes()<<" pages="<<r168_plan_->pages()
        <<" proposed_certified="<<r168_plan_->certified()<<" pool_divisions="<<r168_plan_->divisions()
        <<" oracle_bitmap_words="<<r168_plan_->oracle_words()<<" oracle_primes="<<r168_plan_->oracle_primes()<<"\n";
      while(r168_plan_->remaining()) {
        const auto index=reserve_bank();auto& bank=banks_[index];
        if(bank.generation&&!bank.storage_retired)
          device_runtime_->retire_bank_before_capture_or_close(index,bank.generation,calc_stream_);
        bank.cold=false;bank.factor_replay=true;
        if(r168_members_enabled_){
          const auto restored=r168_plan_->restore_members_next(bank,affine_job_);
          bank.storage_retired=false;r168_replay_rows_=restored.rows;
          std::vector<std::uint64_t> q0(std::size_t(restored.rows),0);
          for(std::uint64_t i=0;i<restored.packed_count;++i){const auto w=restored.packed[i];
            if(!riecoin_r213::valid(w,restored.rows))throw std::runtime_error("R213 retained wide member decode");
            if(w.member==0){if(q0[w.row])throw std::runtime_error("R168 duplicate Q0 witness");q0[w.row]=w.divisor;}
          }
          auto binding=r168_member_table_host_;binding.generation=restored.generation;
          cuda_check(cudaMemcpyAsync(r168_member_binding_,&binding,sizeof(binding),cudaMemcpyHostToDevice,calc_stream_),"R168 restored member binding");
          if(restored.packed_count)cuda_check(cudaMemcpyAsync(r168_member_packed_,restored.packed,restored.packed_count*sizeof(riecoin_r213::WideWitness),cudaMemcpyHostToDevice,calc_stream_),"R168 retained packed member witnesses");
          cuda_check(cudaMemsetAsync(r168_member_bank_masks_,0,std::size_t(bank_capacity_)*4,calc_stream_),"R168 bank member masks reset");
          cuda_check(cudaMemsetAsync(r168_error_,0,4,calc_stream_),"R168 member integrity error reset");
          auto* count=reinterpret_cast<unsigned*>(reinterpret_cast<unsigned char*>(bank.header)+offsetof(Header,published));
          if(r225_timing_)cuda_check(cudaEventRecord(r225_proof_begin_,calc_stream_),"R225 proof timing begin");
          if(r225_enabled_){
            cuda_check(cudaMemsetAsync(r225_proposed_,0,std::size_t(restored.rows)*sizeof(unsigned),calc_stream_),"R225 proposal reset");
            cuda_check(cudaMemsetAsync(r225_divisors_,0,std::size_t(restored.rows)*7*sizeof(std::uint64_t),calc_stream_),"R225 pending divisor reset");
            if(qualify_)cuda_check(cudaMemsetAsync(r225_oracle_,0,std::size_t(restored.rows)*sizeof(unsigned),calc_stream_),"R225 all-proposal oracle reset");
            if(restored.packed_count)riecoin_r225::stage_and_audit<<<grid(restored.packed_count,256),256,0,calc_stream_>>>(
              reinterpret_cast<const std::uint32_t*>(bank.view.candidates),bank.view.slots,count,bank_capacity_,
              r168_member_packed_,restored.packed_count,binding,r168_member_binding_,r225_proposed_,r225_divisors_,
              r225_oracle_,r168_member_proofs_,r168_error_,qualify_);
            cuda_check(cudaGetLastError(),"R225 metadata stage and independent ALL-proposal actual-N40 audit");
            riecoin_r225::verify_decisive_rows<<<grid(restored.rows?restored.rows:1,256),256,0,calc_stream_>>>(
              reinterpret_cast<const std::uint32_t*>(bank.view.candidates),bank.view.slots,count,bank_capacity_,
              r225_proposed_,r225_divisors_,binding,r168_member_binding_,r168_member_bank_masks_,r225_bank_pending_,
              r225_oracle_,r168_member_proofs_,r168_error_,qualify_);
            cuda_check(cudaGetLastError(),"R225 decisive actual-N40 productive checks");
            riecoin_r225::publish_deferred<<<grid(restored.rows?restored.rows:1,256),256,0,calc_stream_>>>(
              bank.header,bank.job_stamp,bank.view.factors,bank.view.candidates,bank.view.slots,
              r168_member_bank_masks_,r225_bank_pending_,binding,r168_member_binding_,r168_member_factors_,
              r225_pending_,r225_reference_candidates_,r225_reference_indices_,r225_reference_count_,r225_reference_capacity_,
              r225_reference_words_,r168_member_offset_,r168_member_rows_,restored.rows,r168_error_);
            cuda_check(cudaGetLastError(),"R225 original-bank bound pending publication");
          }else if(restored.packed_count){
            if(m129_flag("ASTRA_R222_ADAPTIVE_CERT",false))riecoin_r213::accept_members_adaptive<<<grid(restored.packed_count,256),256,0,calc_stream_>>>(reinterpret_cast<const std::uint32_t*>(bank.view.candidates),bank.view.slots,count,bank_capacity_,r168_member_packed_,restored.packed_count,binding,r168_member_binding_,r168_member_bank_masks_,r168_member_proofs_,r168_error_,qualify_);
            else riecoin_r213::accept_members<<<grid(restored.packed_count,256),256,0,calc_stream_>>>(reinterpret_cast<const std::uint32_t*>(bank.view.candidates),bank.view.slots,count,bank_capacity_,r168_member_packed_,restored.packed_count,binding,r168_member_binding_,r168_member_bank_masks_,r168_member_proofs_,r168_error_,qualify_);
          }
          cuda_check(cudaGetLastError(),"R168 ACTUAL-N40 per-member factor verification");
          riecoin_r168_members::publish_verified_masks<<<grid(bank_capacity_,256),256,0,calc_stream_>>>(bank.header,bank.job_stamp,bank.view.factors,r168_member_bank_masks_,binding,r168_member_binding_,r168_member_factors_,r168_member_masks_,r168_member_offset_,r168_member_rows_,r168_error_,r208_mask_hist_);
          cuda_check(cudaGetLastError(),"R168 generation-bound factor/mask publication");
          if(r225_timing_)cuda_check(cudaEventRecord(r225_proof_end_,calc_stream_),"R225 proof timing end");
          m129_require_zero<<<1,1,0,calc_stream_>>>(r168_error_);cuda_check(cudaGetLastError(),"R168 member verification fatal guard");
          cuda_check(cudaStreamSynchronize(calc_stream_),"R168 binding lifetime and proof publication");
          if(r225_timing_){float ms=0;cuda_check(cudaEventElapsedTime(&ms,r225_proof_begin_,r225_proof_end_),"R225 completed proof elapsed");
            r225_proof_ms_+=ms;++r225_proof_banks_;}
          r168_member_offset_+=restored.rows;calculate_bank(index,q0.empty()?nullptr:q0.data(),&binding);
        }else{
          const auto restored=r168_plan_->restore_next(bank,affine_job_);
          bank.storage_retired=false;r168_replay_rows_=restored.rows;
          calculate_bank(index,restored.witnesses);
        }
      }
    }
    cuda_check(cudaStreamSynchronize(calc_stream_),"M129 calculation terminal drain");
    {std::lock_guard<std::mutex> lock(mutex_);calc_done_=true;}changed_.notify_all();
  }
  void export_body() {
    for(;;) {
      unsigned index;
      {std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait(lock,[&]{return stopping_ || export_head_!=export_tail_ || calc_done_;});
        if(stopping_)return;
        if(export_head_==export_tail_)break;
        index=export_queue_[export_head_++%4];}
      auto& b=banks_[index];
      cuda_check(cudaStreamWaitEvent(export_stream_,b.calculated,0),"M129 exporter waits actual Q0");
      if(b.cold) {
        cuda_check(cudaEventSynchronize(b.calculated),"M129 original cold queue guard dependency");
        cold_check_(*b.cold_sources[0]); // unchanged verifier on snapshotter, not calculator
        for(unsigned i=0;i<4;++i) {
          auto& p=*b.cold_sources[i];
          cuda_check(cudaEventRecord(b.credit_done[i],export_stream_),"M129 owned cold-credit timestamp");
          cuda_check(cudaEventRecord(p.consumer_end,export_stream_),"M129 cold source end");
          cuda_check(cudaEventRecord(p.read_done,export_stream_),"M129 cold actual source last reader");
          p.returned=true;
        }
        {std::lock_guard<std::mutex> lock(mutex_);b.cold_completed=true;initial_cold_done_=true;}
        changed_.notify_all();
      }
      if(device_runtime_) {
        const auto generation=b.generation; // immutable until all reuse edges issued
        {m129_host_probe::Scope scope(export_probe_,
            {m129_host_probe::Kind::DeviceTailBankEnqueue,
             b.identities[0].source_sequence,generation,job_});
          device_runtime_->consume_bank(index,generation);}
        // No phase5/6/harvest exists in this unmeasured route. Runtime has
        // recorded last-reader; SAME-bank acquisition/EOF will queue Wait/retire.
        if(!b.factor_replay)for(unsigned i=0;i<4;++i)
          b.phases[i].release_unmeasured_after_last_reader_recorded(b.identities[i]);
        exported_frames_+=4; // real four source identities, not four fake Q1 frames
        {std::lock_guard<std::mutex> lock(mutex_);b.state=State::Free;}
        changed_.notify_all();
        continue; // ZERO later reads of b.*, old timing harvest or Rail export
      }
      for(unsigned i=0;i<4;++i) {
        const auto id=b.identities[i];
        std::array<double,5> producer_ms{};
        // Source event handles are bank-owned now. phase4 completion implies
        // their real pack has completed, but synchronize via the actual event.
        cuda_check(cudaEventSynchronize(b.producer_phases[i][5]),"M129 immutable producer event completion");
        for(unsigned k=0;k<5;++k){float ms=0;cuda_check(cudaEventElapsedTime(&ms,
          b.producer_phases[i][k],b.producer_phases[i][k+1]),"M129 source producer phase");
          producer_ms[k]=ms;producer_ms_[k]+=ms;}
        m129_factor_snapshot::Input in{b.header,b.tickets+i,b.view.verdicts,b.view.factors,
          b.view.identities,b.job_stamp,b.generation,lease_,job_,id.origin,id.end};
        workspace_.source_prefix_entries=b.source_prefix+i;
        const auto elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-started_).count();
        const Frame frame{elapsed,0,id.source_sequence*rlow_queue::kMacros,
          id.source_sequence*span_,0,first_,id.end,0,0};
        // export_segment releases the capsule's handle view after copying the
        // sample. Retain this bank-owned allocation handle, not phase1/reset
        // END (the old producer_phases[0]), for the true source begin trace.
        const auto reset_begin=b.phases[i].phase(0);
        m129_bank_export::export_segment(rail_,id,b.phases[i],b.native_begin,b.native_end,in,
          b.guard3+i*3,workspace_,b.copy_done[i],id.origin,id.end,frame,true,producer_ms,
          compact_mode_,export_probe_);
        const auto stamp=[&](cudaEvent_t event){float ms=0;cuda_check(cudaEventElapsedTime(&ms,epoch_,event),
          "M129 owned raw event timestamp");return static_cast<double>(ms);};
        trace_row(id.source_sequence)={id,stamp(reset_begin),stamp(b.producer_phases[i][5]),
          stamp(b.source_ready[i]),stamp(b.captured),stamp(b.native_begin),stamp(b.native_end),stamp(b.credit_done[i])};
        ++exported_frames_;
      }
      riecoin_owned_bank::retire_device<<<1,1,0,export_stream_>>>(b.header,b.generation,lease_);
      cuda_check(cudaGetLastError(),"M129 retire after all bank factor reads");
      cuda_check(cudaStreamSynchronize(export_stream_),"M129 actual bank export last reader before credit");
      {std::lock_guard<std::mutex> lock(mutex_);b.state=State::Free;}changed_.notify_all();
    }
    cuda_check(cudaStreamSynchronize(export_stream_),"M129 exporter terminal drain");
  }
  template<class Body> void worker(unsigned index,Body body) noexcept {
    try {
      m129_capture_cut::SharedContextLease lease(context_,device_,context_errors_[index]);
      try {body();}catch(...) {remember(std::current_exception());}
      if(index==0) {
        cudaStreamSynchronize(cudaStreamPerThread);
        // after_publish may already have queued R266 scratch work when a
        // later source/capture operation throws. Drain that inherited stream
        // too, BEFORE dropping this worker's exact parent-context lease.
        drain_one(rlow_batch_producer::r266_producer);
        drain_one(capture_stream_);drain_one(trace_stream_);
      }
      if(index==1)drain_one(calc_stream_);
      if(index==2){drain_one(export_stream_);
        if(device_runtime_)device_runtime_->drain_export_worker_before_context_pop();}
      lease.close_after_drain();
    }catch(...) {remember(std::current_exception());}
    changed_.notify_all();
  }
  template<class P> static void alloc(P*& pointer,std::size_t count) {
    cuda_check(cudaMalloc(reinterpret_cast<void**>(&pointer),count*sizeof(P)),"M129 bounded device allocation");
  }
  template<class P> static void release(P*& pointer) noexcept {if(pointer)cudaFree(pointer);pointer=nullptr;}
  void prepare_r225_storage(){
    if(r225_enabled_||!r168_member_rows_)throw std::runtime_error("R225 one-shot storage admission");
    if(r168_member_rows_>UINT32_MAX)throw std::runtime_error("R225 reference row-index envelope");
    const auto pending_capacity=qualify_?r168_plan_->potential_optional_pending():0;
    if(pending_capacity>r168_member_rows_)throw std::runtime_error("R225 pending allocation count");
    const std::uint64_t per_row=sizeof(riecoin_r225::PendingPair)+(qualify_?sizeof(unsigned):0);
    const std::uint64_t bank_bytes=std::uint64_t(bank_capacity_)*(2*sizeof(unsigned)+7*sizeof(std::uint64_t)+sizeof(riecoin_r225::PendingPair));
    const std::uint64_t scratch_bytes=std::uint64_t(rlow_tail_host::queue.capacity)*sizeof(std::uint64_t);
    if(r168_member_rows_>(UINT64_MAX-bank_bytes-scratch_bytes)/per_row)throw std::runtime_error("R225 memory arithmetic overflow");
    const auto reference_bytes=pending_capacity*r225_reference_words_*sizeof(std::uint32_t);
    const auto extra=r168_member_rows_*per_row+bank_bytes+scratch_bytes+reference_bytes+(qualify_?sizeof(unsigned):0);
    std::size_t free=0,total=0;cuda_check(cudaMemGetInfo(&free,&total),"R225 conservative memory admission");
    constexpr std::uint64_t cap=12ull<<30,reserve=2ull<<30;
    const std::uint64_t used=total-free;
    if(used>cap||extra>cap-used||free<reserve||extra>free-reserve){
      std::cout<<"phase=r225_lazy_admission requested=1 effective=0 extra_bytes="<<extra<<" free_bytes="<<free<<" used_bytes="<<used<<" reason=memory_budget original_exact_fallback=1\n";return;
    }
    alloc(r225_proposed_,bank_capacity_);alloc(r225_oracle_,bank_capacity_);
    alloc(r225_divisors_,std::uint64_t(bank_capacity_)*7);alloc(r225_bank_pending_,bank_capacity_);
    alloc(r225_pending_,r168_member_rows_);
    if(qualify_){r225_reference_capacity_=unsigned(pending_capacity);
      alloc(r225_reference_indices_,r168_member_rows_);alloc(r225_reference_count_,1);
      cuda_check(cudaMemsetAsync(r225_reference_count_,0,sizeof(unsigned),calc_stream_),"R225 reference index counter init on producer stream");
      if(pending_capacity)alloc(r225_reference_candidates_,pending_capacity*r225_reference_words_);}
    r168_member_tail_->reserve_lazy_before_activation();
    r225_enabled_=true;r225_extra_bytes_=extra;
    std::cout<<"phase=r225_lazy_admission requested=1 effective=1 rows="<<r168_member_rows_<<" extra_bytes="<<extra
      <<" pending_bytes_per_row=16 reference_capacity="<<r225_reference_capacity_<<" reference_words="<<r225_reference_words_
      <<" reference_bytes="<<reference_bytes<<" omitted_original_limbs_checked_zero=1 full_proposal_audit="<<(qualify_?1:0)<<"\n";
  }
  void cleanup() noexcept {
    drain_one(capture_stream_);drain_one(calc_stream_);drain_one(export_stream_);drain_one(trace_stream_);
    // Original four stream drains precede this block; no borrowed-module unload.
    for(auto& g:sliced_graphs_)if(g) {
      try {g->close_after_existing_drain(true,
        [](cudaError_t e,const char* m){cuda_check(e,m);},
        [](CUresult e,const char* m){riecoin_owned_bank::driver_check(e,m);});}
      catch(...) {std::fputs("phase=m194_q0_graph_close_failed accepted=0\n",stderr);}
      g.reset();
    }
    r168_plan_.reset();
    release(r168_witness_);release(r168_composite_);release(r168_slots_);release(r168_count_);
    release(r168_error_);release(r168_stats_);release(r168_domain_);release(r168_counts_);
    device_runtime_.reset(); // actual tail stream drained/detached before member buffers
    r168_member_tail_.reset();
    release(r168_member_factors_);release(r168_member_packed_);release(r168_member_masks_);release(r168_member_bank_masks_);
    release(r168_member_binding_);release(r168_member_table_binding_);release(r168_member_proofs_);release(r208_mask_hist_);
    release(r225_proposed_);release(r225_oracle_);release(r225_divisors_);release(r225_bank_pending_);
    release(r225_pending_);release(r225_reference_candidates_);
    release(r225_reference_indices_);release(r225_reference_count_);
    for(auto e:{r225_proof_begin_,r225_proof_end_})if(e)cudaEventDestroy(e);
    r225_proof_begin_=r225_proof_end_=nullptr;
    rlow_batch_producer::events=backend_.saved_events_;
    for(auto& phase:prefill_phases_){phase.abandon_after_streams_drained();try{phase.close_after_workers_joined();}catch(...){}}
    for(auto& b:banks_) {
      for(auto& phase:b.phases) {phase.abandon_after_streams_drained();try{phase.close_after_workers_joined();}catch(...){}}
      for(auto& phases:b.producer_phases)for(auto& e:phases)if(e){cudaEventDestroy(e);e=nullptr;}
      for(auto& e:b.copy_done)if(e){cudaEventDestroy(e);e=nullptr;}
      for(auto& e:b.source_ready)if(e){cudaEventDestroy(e);e=nullptr;}
      for(auto& e:b.credit_done)if(e){cudaEventDestroy(e);e=nullptr;}
      for(auto e:{b.captured,b.native_begin,b.native_end,b.calculated})if(e)cudaEventDestroy(e);
      b.captured=b.native_begin=b.native_end=b.calculated=nullptr;
      release(b.header);release(b.tickets);release(b.view.candidates);release(b.view.factors);
      release(b.view.identities);release(b.view.slots);release(b.view.verdicts);release(b.oracle);
      release(b.guard3);release(b.job_stamp);release(b.source_prefix);release(b.affine);
    }
    release(source_generations_);release(mismatches_);release(compared_);release(affine_job_);release(affine_totals_);
    release(workspace_.factors);release(workspace_.receipt);release(workspace_.guard2);
    release(workspace_.chunks);release(workspace_.offsets);
    if(module_){cuModuleUnload(module_);module_=nullptr;native_=nullptr;}
    if(prefix_tail_module_){cuModuleUnload(prefix_tail_module_);prefix_tail_module_=nullptr;prefix_tail_native_=nullptr;}
    if(epoch_){cudaEventDestroy(epoch_);epoch_=nullptr;}
    for(auto s:{capture_stream_,calc_stream_,export_stream_,trace_stream_})if(s)cudaStreamDestroy(s);
    capture_stream_=calc_stream_=export_stream_=trace_stream_=nullptr;
  }
public:
  M129DetachedPipeline(NativeBackend& backend,riecoin_tail_rail::Rail& rail,
      const N40& Bglobal,const N40& primorial,
      std::uint64_t first,std::uint64_t end,std::uint64_t span,std::uint64_t job,
      unsigned long long* entries,std::uint32_t sample_limit,std::uint64_t* samples,
      unsigned long long* rejected,std::chrono::steady_clock::time_point started,
      std::function<void(Packet&)> cold_check,bool qualify,m129_bank_export::CompactMode compact_mode,
      m129_host_probe::Probe* producer_probe=nullptr,m129_host_probe::Probe* calc_probe=nullptr,
      m129_host_probe::Probe* export_probe=nullptr,bool range_derived=false,bool device_tail=false,unsigned cli_measurement_seconds=0)
      :backend_(backend),rail_(rail),device_tail_(device_tail),device_(backend.device_),first_(first),end_(end),span_(span),job_(job),
       range_derived_(range_derived),range_plan_(m129_range_count::derive(first,end,span,range_derived)),
       capacity_(backend.capacity_),bank_capacity_(backend.capacity_*4),sample_limit_(sample_limit),
       entries_(entries),samples_(samples),rejected_(rejected),started_(started),cold_check_(std::move(cold_check)),
       qualify_(qualify),compact_mode_(compact_mode),producer_probe_(producer_probe),calc_probe_(calc_probe),export_probe_(export_probe) {
    licensed_end_=end_;timed_config_=m129_range_count::timed_config();sliced_cfg_=m194_q0_slices::config();
    r225_reference_words_=riecoin_r225::reference_words_bound(Bglobal._limbs,primorial._limbs,licensed_end_);
    r168_enabled_=m129_flag("ASTRA_R168_WIDE_Q0",false);
    r168_members_enabled_=m129_flag("ASTRA_R168_MEMBER_MASK",false);
    if(r168_members_enabled_&&!r168_enabled_)throw std::runtime_error("R168 member mask requires its full native Q0 route");
    const auto r208_depth=::riecoin_filter_depth::parse(std::getenv("ASTRA_R208_DEPTH_PERCENT"));
    r208_depth_percent_=r208_depth.percent;r208_divisor_high_=r208_depth.upper();
    if(const char* high=std::getenv("ASTRA_R213_EXTREME_DIVISOR_HIGH")){char* end=nullptr;
      const auto value=std::strtoull(high,&end,10);
      if(!*high||*end||value<8000000000ull||value>riecoin_r213::maximum_divisor||!r168_members_enabled_)throw std::runtime_error("R213 explicit extreme depth");
      r208_divisor_high_=value;}
    if(!r208_depth.enabled()){r168_enabled_=false;r168_members_enabled_=false;}
    if(const char* mode=std::getenv("ASTRA_R220_EARLY_GATE")){
      if(!std::strcmp(mode,"0"))r220_early_mode_=0;
      else if(!std::strcmp(mode,"1"))r220_early_mode_=1;
      else if(!std::strcmp(mode,"2"))r220_early_mode_=2;
      else throw std::runtime_error("R220 early gate must be0,1or2");
    }
    if(r220_early_mode_&&!r168_members_enabled_)throw std::runtime_error("R220 requires current-N40 verified member route");
    r225_requested_=m129_flag("ASTRA_R225_LAZY_PROOFS",false);
    r225_timing_=m129_flag("ASTRA_R225_PROOF_TIMING",false);
    if(r225_requested_&&(!r168_members_enabled_||r220_early_mode_!=2||!m129_flag("ASTRA_R222_ADAPTIVE_CERT",false)))
      throw std::runtime_error("R225 requires original member route, adaptive exact verifier and native early policy2");
    if(r225_timing_&&!r168_members_enabled_)throw std::runtime_error("R225 proof timing requires member route");
    std::cout<<"phase=r220_early_control mode="<<r220_early_mode_
      <<" universal_quorum="<<(r220_early_mode_==1?1:0)<<" native_policy="<<(r220_early_mode_==2?1:0)
      <<" tuple_infeasibility_not_Q0_compositeness=1 full_Q0_oracle_in_qualification=1\n";
    r208_collect_masks_=r168_members_enabled_&&m129_flag("ASTRA_R208_MASK_CENSUS",false);
    std::cout<<"phase=r208_filter_control depth_percent="<<r208_depth_percent_
      <<" active="<<(r168_enabled_?1:0)<<" production_divisor_high="<<r208_divisor_high_
      <<" member_mask="<<(r168_members_enabled_?1:0)<<" mask_census="<<(r208_collect_masks_?1:0)
      <<" qualification_probe_ranges="<<(qualify_?1:0)<<" exact_unknowns_use_original_Euler=1\n";
    if(r168_enabled_&&(!device_tail_||!range_derived_||sliced_cfg_.enabled||(timed_config_.seconds&&!timed_config_.fixed_sources)))
      throw std::runtime_error("R168 requires direct fixed-work full-affine native route, no cached old-count slices");
    if(!m129_range_count::fixed_work_admissible(timed_config_,range_plan_))
      throw std::runtime_error("R86 fixed work must be a strict complete prefix of the unchanged licence");
    if(timed_config_.enabled() && (!device_tail_||!range_derived_||!::m183_q1_reservoir::requested()))
      throw std::runtime_error("M187 requires explicit direct reservoir lab route");
    if(timed_config_.seconds && (qualify_||cli_measurement_seconds!=timed_config_.seconds))
      throw std::runtime_error("M194 timed prefix requires the matching120or600s non-oracle lab measurement");
    if(timed_config_.qualification_sources && (!qualify_||cli_measurement_seconds!=30u||range_plan_.sources<=32u))
      throw std::runtime_error("M187 prefix32 is ONLY fresh all-row qualification inside a larger licence");
    m129_bank_export::need(backend.capture_only_ && backend.slots_.size()==8 && rail.bank_export_mode() && rlow_batch_producer::r100_enabled &&
      range_plan_.valid() && job && capacity_ &&
      capacity_<=262144 && entries && samples && rejected && static_cast<bool>(cold_check_),"M129 finite licensed range admission");
    if(device_tail_ && m129_flag("ASTRA_M158_OBSERVATION_EXPORT",false))
      throw std::runtime_error("M157 direct device tail does not support M158 observation");
    if(range_derived_)range_trace_.resize(static_cast<std::size_t>(range_plan_.sources));
    prefill_before_bank_=m129_flag("ASTRA_M129_PREFILL_BEFORE_BANK",false);
    if(cuCtxGetCurrent(&context_)!=CUDA_SUCCESS || !context_)throw std::runtime_error("M129 missing parent context");
    backend_.set_producer_host_probe(producer_probe_,job_);
    m129_affine_capture_v1::JobAffine host_job{};
    host_job.job_epoch=job_;host_job.lease=lease_;host_job.first=first_;host_job.end=end_;host_job.span=span_;
    host_job.version=m129_flag("ASTRA_R217_LIVE_CANARY",false)?m129_affine_capture_v1::LiveVersion:m129_affine_capture_v1::Version;host_job.positions=backend_.positions_;
    host_job.macros=rlow_queue::kMacros;host_job.macro_capacity=rlow_queue::kMacroCapacity;
    host_job.source_capacity=capacity_;host_job.p_words=27;
    for(unsigned w=0;w<40;++w){host_job.Bglobal[w]=Bglobal._limbs[w];host_job.P[w]=primorial._limbs[w];}
    // Bglobal MUST be the original host base, NOT Bglobal+P*first nor the rolling
    // producer base. This first finite route admits the PN113/850-bit-P shape
    // only; it is NOT a PN31/F126 or arbitrary-width production fallback.
    m129_bank_export::need(m129_affine_capture_v1::licensed_job(host_job),"M129 immutable versioned full-affine job shape");
    std::array<std::uint32_t,40> numeric_low{},numeric_high{};
    std::uint64_t low_carry=0,high_carry=0;
    for(unsigned w=0;w<40;++w){
      numeric_low[w]=m129_affine_capture_v1::affine_word(host_job,first_,w,low_carry);
      numeric_high[w]=m129_affine_capture_v1::affine_word(host_job,licensed_end_-1,w,high_carry);
    }
    std::uint64_t offset_carry=20;
    for(unsigned w=0;w<40&&offset_carry;++w){
      const auto sum=std::uint64_t(numeric_high[w])+offset_carry;
      numeric_high[w]=std::uint32_t(sum);offset_carry=sum>>32;
    }
    if(low_carry||high_carry||offset_carry)throw std::runtime_error("R217 numeric route endpoint overflow");
    original_dense_q0_=m129_flag("ASTRA_R217_LIVE_CANARY",false)&&
      !riecoin_r217_live::fixed_native1153(numeric_low.data(),numeric_high.data());
    if(original_dense_q0_&&(!riecoin_r217_live::original_dense38(numeric_low.data(),numeric_high.data())||
       m169_native_tail::requested()||m169_native_tail::prefix_resource_requested()))
      throw std::runtime_error("R217 non1153 live route requires original dense38 and original counted tail");
    if(original_dense_q0_)std::cout<<"phase=r217_original_dense_q0 minimum_bits="
      <<riecoin_r217_live::endpoint_bits(numeric_low.data())<<" maximum_bits="
      <<riecoin_r217_live::endpoint_bits(numeric_high.data())
      <<" fixed1153_module_skipped=1 original_arithmetic_unchanged=1\n";
    try {
      if(m129_prefix28_resource_v1::requested())prefix28_resource_.prepare(host_job,range_derived_,
          "ASTRA_M129_PREFIX28_MANIFEST","ASTRA_M129_PREFIX28_MANIFEST_SHA256",
          "m129_prefix28_route",timed_config_.enabled());
      if(sliced_cfg_.enabled) {
        m129_bank_export::need(device_tail_&&range_derived_&&timed_config_.enabled()&&
          ::m183_q1_reservoir::requested()&&prefix28_resource_.admitted&&
          (prefix28_resource_.manifest.cubin_sha=="9e483756224e4ff8a63d02a28c0a9f837cdf6e5d36becb9c95f80bb93008c5cd"||
          prefix28_resource_.manifest.cubin_sha=="fa6530616d8c5870f548a3d47ff493244bf8069c26c3be24153c16fbbaee6653"||
          prefix28_resource_.manifest.cubin_sha=="32cf17e9eb2ee2bf3b116de0b98796a9249db01898294529dd7764b5fb5427ed"),
          "M194 sliced Q0 needs exact closed two-entry resource and original timed reservoir lab");
      }
      if(prefix28_resource_.admitted) {
        prefix28_resource_.load(module_,native_,job_);
      } else if(!original_dense_q0_) {
        // OFF: exact inherited loader calls, no manifest/hash/GMP/file read.
        // Requested numeric refusal is explicit; resource errors throw instead.
        riecoin_owned_bank::driver_check(cuModuleLoadData(&module_,r105_native140_cubin),"M129 load existing native module once");
        riecoin_owned_bank::driver_check(cuModuleGetFunction(&native_,module_,"whole38_dense_native"),"M129 native entry once");
      }
      prefix_tail_enabled_=m169_native_tail::prefix_resource_requested();
      if(prefix_tail_enabled_) {
        m129_bank_export::need(device_tail_&&m169_native_tail::requested()&&
          !m169_native_tail::grid_requested()&&prefix28_resource_.admitted,
          "M169 prefix tail requires admitted main prefix and explicit nonembedded native tail");
        prefix_tail_resource_.prepare(host_job,range_derived_,
          "ASTRA_M169_PREFIX_TAIL_MANIFEST","ASTRA_M169_PREFIX_TAIL_MANIFEST_SHA256",
          "m169_prefix_tail_route",timed_config_.enabled());
        m129_bank_export::need(prefix_tail_resource_.admitted&&
          prefix_tail_resource_.manifest.target_hex==prefix28_resource_.manifest.target_hex,
          "M169 tail resource must admit SAME immutable numeric job/target");
        prefix_tail_resource_.load(prefix_tail_module_,prefix_tail_native_,job_,"m169_prefix_tail_route");
      }
      for(auto* s:{&capture_stream_,&calc_stream_,&export_stream_,&trace_stream_})
        cuda_check(cudaStreamCreateWithFlags(s,cudaStreamNonBlocking),"M129 explicit stream create");
      cuda_check(cudaEventCreate(&epoch_),"M129 shared event epoch");
      cuda_check(cudaEventRecord(epoch_,trace_stream_),"M129 immutable event epoch record");
      cuda_check(cudaEventSynchronize(epoch_),"M129 epoch before worker startup");
      alloc(source_generations_,8);cuda_check(cudaMemset(source_generations_,0,8*sizeof(std::uint64_t)),"M129 initial source stamps");
      alloc(affine_job_,1);cuda_check(cudaMemcpy(affine_job_,&host_job,sizeof(host_job),cudaMemcpyHostToDevice),
        "M129 immutable original host affine job once");
      if(r168_enabled_) {
        r168_plan_=std::make_unique<riecoin_r168::FactorPlan<Bank>>(
          riecoin_r168::Domain{job_,lease_,first_+4u*span_,end_},bank_capacity_,calc_stream_);
        alloc(r168_witness_,bank_capacity_);alloc(r168_composite_,bank_capacity_);alloc(r168_slots_,bank_capacity_);
        alloc(r168_count_,1);alloc(r168_error_,1);alloc(r168_stats_,4);alloc(r168_domain_,1);alloc(r168_counts_,1);
        cuda_check(cudaMemset(r168_counts_,0,sizeof(*r168_counts_)),"R168 physical counts reset once");
      }
      alloc(affine_totals_,3);cuda_check(cudaMemset(affine_totals_,0,3*sizeof(*affine_totals_)),"M129 actual affine coverage totals reset");
      if(qualify_){alloc(mismatches_,1);alloc(compared_,1);cuda_check(cudaMemset(mismatches_,0,4),"M129 mismatches reset");
        cuda_check(cudaMemset(compared_,0,8),"M129 compared reset");}
      for(auto& b:banks_) {
        alloc(b.header,1);cuda_check(cudaMemset(b.header,0,sizeof(Header)),"M129 initial empty bank");
        alloc(b.tickets,4);alloc(b.view.candidates,bank_capacity_);alloc(b.view.factors,bank_capacity_);
        alloc(b.view.identities,bank_capacity_);alloc(b.view.slots,bank_capacity_);alloc(b.view.verdicts,bank_capacity_);
        if(qualify_)alloc(b.oracle,bank_capacity_);
        alloc(b.guard3,12);alloc(b.job_stamp,1);alloc(b.source_prefix,4);
        alloc(b.affine,4);
        for(auto& phase:b.phases)phase.allocate();
        for(auto& phases:b.producer_phases)for(auto& e:phases)cuda_check(cudaEventCreate(&e),"M129 producer timing capsule");
        for(auto& e:b.copy_done)cuda_check(cudaEventCreateWithFlags(&e,cudaEventDisableTiming),"M129 copy last reader event");
        for(auto& e:b.source_ready)cuda_check(cudaEventCreate(&e),"M129 owned source READY capsule");
        for(auto& e:b.credit_done)cuda_check(cudaEventCreate(&e),"M129 owned capture-credit timestamp");
        cuda_check(cudaEventCreate(&b.captured),"M129 captured-bank timed event");
        cuda_check(cudaEventCreateWithFlags(&b.calculated,cudaEventDisableTiming),"M129 calculated dependency event");
        for(auto* e:{&b.native_begin,&b.native_end})cuda_check(cudaEventCreate(e),"M129 native timing event");
      }
      if(sliced_cfg_.enabled) {
        const auto m194_rt=[](cudaError_t e,const char* m){cuda_check(e,m);};
        const auto m194_drv=[](CUresult e,const char* m){riecoin_owned_bank::driver_check(e,m);};
        for(unsigned i=0;i<4;++i) {
          auto& b=banks_[i];sliced_graphs_[i]=std::make_unique<m194_q0_slices::OwnedGraph>();
          m194_q0_slices::Input binding{
            reinterpret_cast<CUdeviceptr>(b.view.candidates),reinterpret_cast<CUdeviceptr>(b.view.verdicts),
            reinterpret_cast<CUdeviceptr>(b.view.slots),
            reinterpret_cast<CUdeviceptr>(b.header)+offsetof(Header,published),bank_capacity_};
          sliced_graphs_[i]->prepare(native_,binding,calc_stream_,sliced_cfg_.bits,m194_rt,m194_drv);
          std::cout<<"phase=m194_q0_sliced_graph bank="<<i<<" nodes="<<sliced_graphs_[i]->nodes()
            <<" state_bytes="<<sliced_graphs_[i]->bytes()<<" slice_bits="<<sliced_cfg_.bits
            <<" host_submissions_per_bank=1 immutable_count_pointer=1 arithmetic_body_unchanged=1"<<std::endl;
        }
      }
      if(device_tail_) {
        if(r168_members_enabled_){
          if(r225_timing_){cuda_check(cudaEventCreate(&r225_proof_begin_),"R225 private proof begin event");
            cuda_check(cudaEventCreate(&r225_proof_end_),"R225 private proof end event");}
          r168_member_offsets_[0]=0;
          cuda_check(cudaMemcpy(r168_member_offsets_.data()+1,rlow_tail_host::member_offsets,6*sizeof(unsigned),cudaMemcpyDeviceToHost),"R168 actual immutable native pattern offsets");
          if(r168_member_offsets_[1]!=rlow_tail_host::q1_offset)throw std::runtime_error("R168 actual Q1 offset mismatch");
          r168_member_tail_=std::make_unique<m168_certificate_tail::Context>(rlow_tail_host::queue.capacity);
          alloc(r168_member_packed_,std::uint64_t(7)*bank_capacity_);alloc(r168_member_bank_masks_,bank_capacity_);
          alloc(r168_member_binding_,1);alloc(r168_member_table_binding_,1);alloc(r168_member_proofs_,1);
          if(r208_collect_masks_){alloc(r208_mask_hist_,128);cuda_check(cudaMemset(r208_mask_hist_,0,128*sizeof(unsigned long long)),"R208 verified mask census init");}
          cuda_check(cudaMemset(r168_member_proofs_,0,sizeof(*r168_member_proofs_)),"R168 actual member divisor counters reset once");
        }
        std::array<m157_bank_q1::Input,4> inputs{};
        for(unsigned i=0;i<4;++i){const auto& b=banks_[i];
          inputs[i]=m157_bank_q1::from_bank(b.header,b.tickets,b.view,b.job_stamp,
            b.affine,b.guard3,rlow_tail_host::queue.error,nullptr);}
        device_runtime_=std::make_unique<m157_continuous_tail::Runtime>(
          inputs,capacity_,bank_capacity_,first_,end_,job_,lease_,
          [this](cudaStream_t stream){rail_.publish_device_tail_results(stream);},
          prefix_tail_enabled_?prefix_tail_native_:(prefix28_resource_.admitted?nullptr:native_),qualify_,
          prefix_tail_enabled_?prefix_tail_resource_.manifest.registers:140u,prefix_tail_enabled_,r168_member_tail_.get());
        std::cout<<"phase=m157_direct_bank_q1 enabled=1 sources_per_bank=4 banks=4 input_count_device=1 "
          "interstage_count_d2h=0 private_input_d2d=0 per_generation_gpu_timing_available=0"<<std::endl;
      }
      workspace_.capacity=capacity_;workspace_.stream=export_stream_;
      if(m129_flag("ASTRA_M158_OBSERVATION_EXPORT",false))m158_observation::observer.prepare(host_job,qualify_);
      if(prefill_before_bank_){
        for(auto& phase:prefill_phases_)phase.allocate();
        std::cout<<"phase=m129_prefill_before_bank enabled=1 staged_sources=4 extra_candidate_payload_bytes=0 extra_timing_capsules=4 logical_group_before_physical_bank=1"<<std::endl;
      }
      if(!device_tail_) {
        alloc(workspace_.factors,capacity_);alloc(workspace_.receipt,1);alloc(workspace_.guard2,2);
        if(compact_mode_==m129_bank_export::CompactMode::ParallelFiveKernel){alloc(workspace_.chunks,grid(capacity_,256));alloc(workspace_.offsets,grid(capacity_,256));}
      }
    }catch(...){cleanup();throw;}
  }
  M129DetachedPipeline(const M129DetachedPipeline&)=delete;
  ~M129DetachedPipeline() {
    {std::lock_guard<std::mutex> lock(mutex_);stopping_=true;}changed_.notify_all();
    for(auto* t:{&producer_,&calculator_,&exporter_})if(t->joinable())t->join();
    cleanup(); // no parent context destruction/reset; all children are joined
  }
  std::uint64_t source_count()const{return range_plan_.sources;}
  std::uint64_t certified_quorum_rejected_after_join()const{
    if(!joined_)throw std::runtime_error("R208 quorum requested before actual joins");
    return r208_closed_quorum_;
  }
  std::uint64_t early_constellation_rejected_after_join()const{
    if(!joined_)throw std::runtime_error("R220 early count requested before actual joins");
    return r220_closed_early_;
  }
  std::uint64_t position_count()const{return range_plan_.positions;}
  bool device_tail_enabled()const{return device_tail_;}
  const ::m157_device_tail::TerminalSnapshot& terminal_after_join()const{
    if(!joined_ || !device_runtime_)throw std::runtime_error("M157 no direct joined terminal");
    return device_runtime_->snapshot();
  }
  std::uint64_t unique_entries_after_join()const{
    if(!joined_)throw std::runtime_error("M129 entries before joins");return unique_entries_;
  }
  std::optional<double> native_bank_ms_after_join()const{
    if(!joined_)throw std::runtime_error("M129 timing before joins");
    return device_runtime_?device_runtime_->native_bank_ms_after_join():std::nullopt;
  }
  void run() {
    if(ran_)throw std::runtime_error("M129 finite pipeline run twice");ran_=true;
    try {
      calculator_=std::thread([this]{worker(1,[this]{calculate_body();});});
      exporter_=std::thread([this]{worker(2,[this]{export_body();});});
      producer_=std::thread([this]{worker(0,[this]{producer_body();});});
    }catch(...){remember(std::current_exception());}
    for(auto* t:{&producer_,&calculator_,&exporter_})if(t->joinable())t->join();
    joined_=true;
    if(error_)std::rethrow_exception(error_);
    for(int e:context_errors_)if(e)throw std::runtime_error("M129 nonowning context lease error");
    if(timed_config_.enabled()){
      // All three writers and their GPU streams are now joined/drained. No
      // thread can observe a changing Plan; the original affine licence stays
      // immutable on device. Only the actually admitted PREFIX is closed.
      const auto sources=admitted_groups_*4u;
      if(sources<32u || sources%8u || sources>=range_plan_.sources ||
         admission_wall_seconds_<=0 ||
         (timed_config_.qualification_sources && sources!=32u) ||
          (timed_config_.fixed_sources && sources!=timed_config_.fixed_sources) ||
         (timed_config_.seconds && !timed_config_.fixed_sources && admission_wall_seconds_<double(timed_config_.seconds)))
        throw std::runtime_error("M187 exhausted licence or invalid timed-prefix admission; never call this600s");
      const auto effective_end=first_+sources*span_;
      if(effective_end<=first_||effective_end>=licensed_end_)throw std::runtime_error("M187 invalid licensed prefix");
      const auto admitted=m129_range_count::derive(first_,effective_end,span_,true);
      if(!admitted.valid()||admitted.groups!=admitted_groups_)throw std::runtime_error("M187 prefix geometry");
      end_=effective_end;range_plan_=admitted;
      std::cout<<"phase=m187_timed_prefix requested_seconds="<<timed_config_.seconds
        <<" qualification_sources="<<timed_config_.qualification_sources
         <<" fixed_sources="<<timed_config_.fixed_sources
        <<" admission_wall_seconds="<<admission_wall_seconds_
        <<" admitted_sources="<<sources<<" licensed_end="<<licensed_end_
        <<" admitted_end="<<end_<<" no_admitted_work_abandoned=1 network_authority=0\n";
    }
    if(!producer_done_ || !calc_done_ || !initial_cold_done_ || captured_frames_!=range_plan_.sources || submitted_frames_!=range_plan_.sources || exported_frames_!=range_plan_.sources ||
       calc_head_!=calc_tail_ || export_head_!=export_tail_)
      throw std::runtime_error("M129 real finite pipeline conservation failure");
    for(const auto& b:banks_)if(b.state!=State::Free)throw std::runtime_error("M129 bank not drained");
    if(device_runtime_) {
      // Final generations have no next writer. Preserve their actual retire
      // after ALL submitters join, rather than leaving sealed banks at EOF.
      for(unsigned index=0;index<4;++index)
        if(banks_[index].generation&&!banks_[index].storage_retired)
          device_runtime_->retire_bank_before_capture_or_close(index,banks_[index].generation,capture_stream_);
      cuda_check(cudaStreamSynchronize(capture_stream_),"M169 final same-bank retire drain");
      device_runtime_->finish_after_workers_once(range_plan_.groups,timed_config_.enabled()?end_:0u);
    }
    unsigned long long completed_entries=0,affine_totals[3]{};
    cuda_check(cudaMemcpy(&completed_entries,entries_,8,cudaMemcpyDeviceToHost),"M129 terminal unique Q0 entries");
    cuda_check(cudaMemcpy(affine_totals,affine_totals_,sizeof(affine_totals),cudaMemcpyDeviceToHost),"M129 terminal affine coverage");
    if(affine_totals[0]!=completed_entries || affine_totals[1]!=40*completed_entries || affine_totals[2]!=completed_entries)
      throw std::runtime_error("M129 source-to-owned affine coverage failure");
    unique_entries_=completed_entries;
    if(r168_enabled_) {
      riecoin_r168_bank::Counts actual{};
      cuda_check(cudaMemcpy(&actual,r168_counts_,sizeof(actual),cudaMemcpyDeviceToHost),"R168 terminal actual work");
      r220_closed_early_=actual.early_unreachable;
      if(actual.input!=completed_entries||!riecoin_r220::valid_work_partition(actual.input,actual.physical_euler,actual.certified,actual.divisions,actual.early_unreachable,actual.early_raw_positive,qualify_)||
         actual.divisions!=actual.certified||actual.certified!=r168_plan_->certified()||actual.launches!=range_plan_.groups)
        throw std::runtime_error("R168 terminal physical count mismatch");
      std::cout<<"phase=r168_physical_work input="<<actual.input<<" certified="<<actual.certified
        <<" euler="<<actual.physical_euler<<" divisions="<<actual.divisions
        <<" early_constellation_rejects="<<actual.early_unreachable
        <<" early_raw_q0_prp_positive="<<actual.early_raw_positive
        <<" pool_divisions="<<r168_plan_->divisions()<<" oracle_euler="<<actual.oracle_euler
        <<" full_cost_in_wall=1 old_input_count_unchanged=1\n";
    }
    if(r168_members_enabled_){
      if(r168_member_offset_!=r168_member_rows_)throw std::runtime_error("R168 global member row coverage");
      riecoin_r168_members::Counts proof{};cuda_check(cudaMemcpy(&proof,r168_member_proofs_,sizeof(proof),cudaMemcpyDeviceToHost),"R168 terminal actual member divisions");
      std::cout<<"phase=r168_member_mask_closed proposed="<<r168_plan_->member_proposals()<<" unknown_fallbacks="<<r168_plan_->member_unknown_fallbacks()<<" q0_recheck_charged=1 verifier=chunk19 qualification_reference="<<(qualify_?1:0);
      for(unsigned m=0;m<7;++m){if(proof.divisions[m]!=proof.certified[m])throw std::runtime_error("R168 member divisor conservation");std::cout<<" certified"<<m<<"="<<proof.certified[m]<<" divisions"<<m<<"="<<proof.divisions[m]<<" reference_divisions"<<m<<"="<<proof.qualification_reference_divisions[m];}
      const auto skip=r168_member_tail_->after_actual_tail_drain();r208_closed_quorum_=skip.quorum_rows;for(unsigned m=0;m<6;++m)std::cout<<" skipped"<<m+1<<"="<<skip.certified_skip[m];
      std::cout<<" quorum_rows="<<skip.quorum_rows<<" full_cost_in_wall=1 per_member_proper_divisor=1\n";
      if(r225_requested_||r225_timing_){
        unsigned reference_rows=0;
        if(r225_enabled_&&qualify_){cuda_check(cudaMemcpy(&reference_rows,r225_reference_count_,sizeof(unsigned),cudaMemcpyDeviceToHost),"R225 terminal dense-reference count");
          if(reference_rows!=r225_reference_capacity_)throw std::runtime_error("R225 dense-reference count conservation");}
        std::uint64_t late=0,reference=0,productive=0;
        for(unsigned m=0;m<7;++m){productive+=proof.divisions[m];reference+=proof.qualification_reference_divisions[m];}
        for(unsigned m=0;m<5;++m)late+=skip.late_productive[m];
        if(late>productive)throw std::runtime_error("R225 productive count conservation");
        std::cout<<"phase=r225_lazy_closed requested="<<(r225_requested_?1:0)<<" effective="<<(r225_enabled_?1:0)
          <<" raw_proposals="<<r168_plan_->member_proposals()<<" early_productive="<<productive-late<<" late_productive="<<late
          <<" all_bank_reference="<<reference<<" late_resolved_rows="<<skip.late_resolved_rows
          <<" late_original_N40_words="<<skip.late_reference_words<<" extra_bytes="<<r225_extra_bytes_
          <<" reference_rows="<<reference_rows<<" reference_words="<<r225_reference_words_
          <<" proof_gpu_ms="<<r225_proof_ms_<<" proof_timed_banks="<<r225_proof_banks_
          <<" late_gpu_time_not_in_proof_event=1\n";
      }
      if(r208_collect_masks_){unsigned long long histogram[128]{},sum=0;
        cuda_check(cudaMemcpy(histogram,r208_mask_hist_,sizeof(histogram),cudaMemcpyDeviceToHost),"R208 actual verified mask census");
        for(auto n:histogram)sum+=n;
        if(sum!=r168_member_rows_)throw std::runtime_error("R208 mask census row conservation");
        std::cout<<"phase="<<(r225_enabled_?"r225_initial_partial_mask_census":"r208_verified_mask_census")<<" rows="<<sum<<" actual_proper_factor_bits=1";
        for(unsigned m=0;m<128;++m)std::cout<<" h"<<m<<"="<<histogram[m];
        std::cout<<" no_verdict_or_selection_change=1\n";
      }
    }
    if(!device_tail_)m158_observation::observer.coverage_after_existing_full_guard(completed_entries,affine_totals);
    std::cout<<"phase=m129_affine_capture_full rows="<<affine_totals[0]<<" words="<<affine_totals[1]
      <<" destination_rows="<<affine_totals[2]<<" unique_q0="<<completed_entries
      <<" mode=FullDestinationQualification source_credit_after_checked_commit=1 errors=0\n";
    if(qualify_) {
      std::uint32_t errors=0;unsigned long long compared=0;
      cuda_check(cudaMemcpy(&errors,mismatches_,4,cudaMemcpyDeviceToHost),"M129 terminal mismatches");
      cuda_check(cudaMemcpy(&compared,compared_,8,cudaMemcpyDeviceToHost),"M129 terminal compared rows");
      if(errors || compared!=completed_entries)throw std::runtime_error("M129 full native qualification mismatch/count");
      std::cout<<"phase=m129_full_native_oracle compared="<<compared<<" mismatches=0 errors=0\n";
    }
    if(!device_tail_) {
      rlow_batch_producer::remainder_gpu_ms=producer_ms_[0];
      rlow_queue::sieve_gpu_ms=producer_ms_[1];rlow_queue::scan_gpu_ms=producer_ms_[2];
      rlow_queue::pack_gpu_ms=producer_ms_[3];rlow_queue::metadata_gpu_ms=producer_ms_[4];
    } else std::cout<<"phase=m157_component_gpu_timing available=0 reason=no_immutable_per_generation_events"<<std::endl;
    std::cout<<"phase=m129_detached_workers_joined source_slots=8 banks=4 quantum=4 captured="<<captured_frames_
      <<" q0_submitted="<<submitted_frames_<<" exported="<<exported_frames_
      <<" producer_actual_last_reader_wait_host_ms="<<backend_.producer_last_reader_wait_ms_
      <<" bank_admission_host_ms="<<bank_admission_host_ms_
      <<" bank_admission_blocked="<<bank_admission_blocked_
      <<" pending_banks=0 pending_queues=0 exact_terminal=0 errors=0\n";
  }
  void confirm_after_original_exact(std::uint64_t exact_enqueued,std::uint64_t exact_completed,
      std::uint64_t collector_drained) {
    if(!joined_)throw std::runtime_error("M129 terminal before actual worker joins");
    if(device_runtime_) {
      const auto& terminal=device_runtime_->snapshot();
      if(device_exact_confirmed_ || !::m157_device_tail::validate_terminal(terminal) ||
          exact_enqueued!=exact_completed || collector_drained!=exact_enqueued ||
          captured_frames_!=range_plan_.sources || submitted_frames_!=range_plan_.sources ||
          exported_frames_!=range_plan_.sources ||
          producer_.joinable() || calculator_.joinable() || exporter_.joinable())
        throw std::runtime_error("M157 direct original GMP/Collector terminal mismatch");
      device_exact_confirmed_=true;return;
    }
    m129_bank_export::ExactTerminal t{};t.job=job_;t.captured=captured_frames_;
    t.q0_submitted=submitted_frames_;t.q0_completed=exported_frames_;
    t.exact_enqueued=exact_enqueued;t.exact_completed=exact_completed;t.collector_drained=collector_drained;
    t.capture_joined=!producer_.joinable();t.submitter_joined=!calculator_.joinable();t.snapshotter_joined=!exporter_.joinable();
    t.collector_joined=true;t.exact_joined=true; // caller anchor is AFTER their successful real finish functions
    rail_.confirm_exact_terminal(t);
    m158_observation::observer.publish_after_all_workers_exact_and_tail_drained();
  }
  void write_gpu_trace_after_exact(const std::string& path)const {
    if(device_tail_)throw std::runtime_error("M157 direct route has no immutable per-generation GPU CSV; do not fabricate rows");
    if(!joined_ || !rail_.bank_counts_after_join().exact_terminal)
      throw std::runtime_error("M129 trace publication before exact terminal");
    std::ofstream out(path,std::ios::trunc);if(!out)throw std::runtime_error("M129 trace path unavailable");
    out<<"# CUDA_event_milliseconds_NOT_SM_occupancy;native_pair_repeated_per_source_group_once_for_analysis\n";
    out<<"sequence,bank_generation,origin,end,producer_begin_ms,producer_end_ms,source_ready_ms,bank_captured_ms,native_begin_ms,native_end_ms,capture_credit_ms,job_epoch\n";
    out<<std::setprecision(12);
    for(std::uint64_t i=1;i<=range_plan_.sources;++i){const auto& r=trace_row(i);out<<r.identity.source_sequence<<','<<r.identity.bank_generation<<','
      <<r.identity.origin<<','<<r.identity.end<<','<<r.producer_begin<<','<<r.producer_end<<','
      <<r.source_ready<<','<<r.bank_captured<<','<<r.native_begin<<','<<r.native_end<<','<<r.capture_credit<<','<<r.identity.job<<'\n';}
    out.close();if(!out)throw std::runtime_error("M129 raw GPU event trace write failed");
  }
};
} // namespace riecoin_continuous
