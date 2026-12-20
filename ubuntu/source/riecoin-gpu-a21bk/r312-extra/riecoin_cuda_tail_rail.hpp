#pragma once
#include "../BankExportTiming.cuh"
#include "../M129SharedContextLease.cuh"
#include "../HostContinuityProbe.hpp"
#include <memory>
#include <vector>
#include <utility>
#include <iostream>
#include <cstdlib>
#include <cstring>
// A14: owns Q1/optional-member CUDA work on a distinct host thread/PTDS.
// Producer grants immutable factor-buffer ownership through an event. Buffers
// return only after the consumer's stream completed their last read. No proof
// or counter from a later factor frontier can enter an earlier receipt.
namespace riecoin_tail_rail {
class Rail {
  using Frame = riecoin_result_sidecar::Frame;
  const std::size_t count_slots;
  bool direct_=false;
  std::uint64_t fused_=0;
  double fused_ms_=0, wait_ready_ms_=0;
  // Claude : vidage groupe (ASTRA_CLAUDE_RAIL_BATCH=1). Tant qu'une autre tranche attend deja dans la file, on ne fait pas
  // l'attente de fin de tranche : une seule attente a la fin du groupe, puis les voies du groupe sont rendues ensemble.
  bool claude_batch_{};
  std::vector<std::size_t> claude_deferred_;
  std::vector<std::pair<bool,Frame>> claude_publish_;
  struct Slot {
    a20_consumer::Receipt *host=nullptr,*mapped=nullptr;
    cudaEvent_t returned=nullptr;
    bool direct=false,has_reader=false;
    std::uint64_t* factors{};
    unsigned long long* entries{};
    cudaEvent_t ready{};
    Frame frame{};
    std::uint64_t begin{}, end{};
    std::uint32_t count{};
    bool busy{}, publish{};
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
    std::array<cudaEvent_t,7> phases{};
    std::array<cudaEvent_t,6> producer_phases{};
    std::uint32_t* receipt{}; // pass count, producer overflow, invalid prime
    std::array<double,5> owned_producer_ms{};
    bool owned_producer_timing{};
    bool bank_export{};
    m129_bank_export::Reservation export_reservation{};
    m129_bank_export::TimingSample bank_timing{};
#endif
  };
  std::vector<Slot> slots_;
  std::vector<std::size_t> queue_;
  std::size_t head_{}, tail_{};
  std::uint32_t capacity_{};
  const unsigned long long* entries_{};
  riecoin_result_sidecar::Collector& collector_;
  std::chrono::steady_clock::time_point started_;
  std::mutex mutex_;
  std::condition_variable work_, space_;
  std::thread worker_;
  std::exception_ptr error_;
  bool stop_{};
  bool device_tail_mode_{},device_tail_published_{},device_tail_exact_{};
  std::uint64_t device_sources_{},device_tranches_{},device_exact_results_{};
  int device_{};
  std::uint64_t admitted_{}, consumed_{}, max_pending_{};
  double enqueue_wait_ms_{};
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
  std::size_t reserved_ = count_slots;
  cudaEvent_t epoch_{};
  std::array<cudaEvent_t,6> original_producer_events_{};
  std::array<double,6> phase_ms_{};
  std::uint64_t passes_{};
  bool bank_mode_{};
  CUcontext parent_context_{};
  int context_cleanup_error_{};
  std::uint64_t export_serial_{};
  m129_bank_export::Counts bank_counts_{};
  m129_bank_export::Identity last_native_bank_{};
  std::uint32_t last_native_sources_seen_{};
  double native_bank_ms_{},last_native_ms_{};
  std::uint64_t bank_job_{};
  std::uint64_t bank_span_{},next_capture_origin_{};
  cudaStream_t bank_reserved_stream_{};
  m129_host_probe::Probe* tail_probe_{};
  bool early_input_credit_m157_{}; // OFF; only the M129 bank Rail path
#endif

  void clean() noexcept {
    for (auto& s : slots_) {
      if (s.busy && s.ready) cudaEventSynchronize(s.ready);
      if (s.ready) cudaEventDestroy(s.ready);
      if (s.host) cudaFreeHost(s.host);
      if (s.returned) cudaEventDestroy(s.returned);
      if (s.entries) cudaFreeHost(s.entries);
      if (s.factors) cudaFree(s.factors);
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
      if(s.receipt) cudaFreeHost(s.receipt);
      for(auto e:s.phases) if(e) cudaEventDestroy(e);
      for(auto e:s.producer_phases) if(e) cudaEventDestroy(e);
#endif
    }
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
    if(epoch_) cudaEventDestroy(epoch_);
#endif
  }
  void run() noexcept {
    std::unique_ptr<m129_capture_cut::SharedContextLease> context_lease;
    try {
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
      if(bank_mode_)context_lease.reset(new m129_capture_cut::SharedContextLease(
          parent_context_,device_,context_cleanup_error_));
      else
#endif
        cuda_check(cudaSetDevice(device_), "tail rail thread device");
      Frame last{};
      bool have_last = false;
      {const char* claude=std::getenv("ASTRA_CLAUDE_RAIL_BATCH");
        claude_batch_=claude && claude[0]=='1' && !claude[1] && !bank_mode_ && !early_input_credit_m157_;
        rlow_tail_host::claude_skip_copy_receipt=claude_batch_;
        std::cout<<"phase=claude_rail_batch active="<<claude_batch_<<std::endl;}
      for (;;) {
        std::size_t index;
        bool claude_more=false;
        {
          std::unique_lock<std::mutex> lock(mutex_);
          work_.wait(lock, [&]{ return stop_ || head_ != tail_; });
          if (head_ == tail_) break;
          index = queue_[head_++ % count_slots];
          claude_more=claude_batch_ && head_!=tail_;
        }
        auto& s = slots_[index];
        const auto start_wait=std::chrono::steady_clock::now();
        cuda_check(cudaEventSynchronize(s.ready), "tail rail immutable frame ready");
        if(s.direct) {
          wait_ready_ms_+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start_wait).count();
          *s.entries=s.host->entered;
          s.receipt[0]=s.host->passes;
          s.receipt[1]=s.host->overflow;
          s.receipt[2]=s.host->invalid;
        }
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
        if(s.receipt[0]>capacity_ || s.receipt[1] || s.receipt[2])
          throw std::runtime_error("async frontier guard failure: no frame admitted");
        s.count=s.receipt[0]; passes_+=s.count;
        s.frame.total_passes=passes_; s.frame.last_passes=s.count;
        float delta=0;
        if(s.bank_export) {
          const auto id=s.export_reservation.identity;
          m129_bank_export::validate_sample(s.bank_timing,id);
          for(std::size_t i=0;i<6;++i)phase_ms_[i]+=s.bank_timing.phase_ms[i];
          if(id.ordinal==0) {
            if(last_native_bank_.bank_generation)
              m129_bank_export::need(last_native_sources_seen_==last_native_bank_.sources,
                "previous bank timing source missing");
            m129_bank_export::need(!last_native_bank_.bank_generation ||
              id.bank_generation>last_native_bank_.bank_generation,"bank export order");
            last_native_bank_=id;last_native_sources_seen_=1;
            last_native_ms_=s.bank_timing.native_bank_ms;
            native_bank_ms_+=last_native_ms_; // ONCE per bank, not four source frames
          } else {
            m129_bank_export::need(m129_bank_export::same_bank(id,last_native_bank_) &&
              id.sources==last_native_bank_.sources && id.ordinal==last_native_sources_seen_ &&
              s.bank_timing.native_bank_ms==last_native_ms_,"shared bank timing identity/order");
            ++last_native_sources_seen_;
          }
          ++bank_counts_.export_committed;bank_counts_.export_factors+=s.count;
          s.frame.prp_gpu_ms=native_bank_ms_;
        } else {
          if(s.direct) {
            cuda_check(cudaEventElapsedTime(&delta,s.phases[0],s.phases[6]),"A20 fused duration");
            ++fused_; fused_ms_+=delta;
          } else for(std::size_t i=0;i<6;++i) {
            cuda_check(cudaEventElapsedTime(&delta,s.phases[i],s.phases[i+1]),"async Q0 phase");
            phase_ms_[i]+=delta;
          }
          s.frame.prp_gpu_ms=phase_ms_[3];
        }
        cuda_check(cudaEventElapsedTime(&delta,epoch_,s.ready),"async completed frontier clock");
        s.frame.elapsed_s=delta/1000.0;
#ifndef RIECOIN_R96_SUBMITTED_PACKET
        double* producer_times[]={&rlow_batch_producer::remainder_gpu_ms,&rlow_queue::sieve_gpu_ms,
          &rlow_queue::scan_gpu_ms,&rlow_queue::pack_gpu_ms,&rlow_queue::metadata_gpu_ms};
        for(std::size_t i=0;i<5;++i) {
          if(s.owned_producer_timing) *producer_times[i]+=s.owned_producer_ms[i];
          else {
            cuda_check(cudaEventElapsedTime(&delta,s.producer_phases[i],s.producer_phases[i+1]),"async producer phase");
            *producer_times[i]+=delta;
          }
        }
#endif // R96 backend harvests consumed producer events after actual last read
#endif
        // Everything read after early credit MUST be this immutable host copy.
        // The exporter can refill s.{factors,entries,receipt,frame,ready} at once.
        const auto frame_count=s.count;
        const auto frame_begin=s.begin,frame_end=s.end;
        const auto frame_value=s.frame;
        const auto frame_entries=*s.entries;
        const bool frame_publish=s.publish;
        ::a20::enter(::a20::Tail);
        bool input_credit_returned=false;
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
        const bool frame_bank=s.bank_export;
        const auto frame_export=s.export_reservation;
#endif
        {m129_host_probe::Scope scope(
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
          tail_probe_,{m129_host_probe::Kind::TailFlush,frame_bank?frame_export.identity.source_sequence:0,
            frame_bank?frame_export.identity.bank_generation:0,bank_job_}
#else
          nullptr,{}
#endif
          );rlow_tail_host::flush(false);}
        {m129_host_probe::Scope scope(
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
          tail_probe_,{m129_host_probe::Kind::TailAppend,frame_bank?frame_export.identity.source_sequence:0,
            frame_bank?frame_export.identity.bank_generation:0,bank_job_}
#else
          nullptr,{}
#endif
          );
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
        rlow_tail_host::claude_skip_copy_receipt=claude_batch_ || s.direct;
        if(early_input_credit_m157_) {
          const auto release_input=[&]{
            {
              std::lock_guard<std::mutex> lock(mutex_);
              m129_bank_export::need(!input_credit_returned && s.busy &&
                s.export_reservation.serial==frame_export.serial &&
                m129_bank_export::same(s.export_reservation.identity,frame_export.identity),
                "M157 stale/double Rail input credit");
              s.busy=false;input_credit_returned=true;
            }
            space_.notify_one();
          };
          rlow_tail_host::append_with_input_credit_m157(
            s.factors,frame_count,frame_begin,frame_end,release_input);
        } else
#endif
          rlow_tail_host::append(s.factors,frame_count,frame_begin,frame_end);
        // append may defer input copies: readiness is a buffer-lifetime
        // condition, not a wait on the main search thread/stream.
        if(s.direct) {
          cuda_check(cudaEventRecord(s.returned,cudaStreamPerThread),"A20 Q1 last reader");
          s.has_reader=true;
        } else if(!claude_more)cuda_check(cudaStreamSynchronize(cudaStreamPerThread), "tail rail frame consumed");}
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
        if(frame_bank)++bank_counts_.input_copies_completed;
#endif
        ::a20::leave(::a20::Tail);
        ::a20::probe();
        last = frame_value;
        last.fixed_entries = true;
        last.entries = frame_entries;
        last.pending = rlow_tail_host::pending_total();
        have_last = true;
        if(claude_batch_) {
          claude_deferred_.push_back(index);claude_publish_.emplace_back(frame_publish,last);
          if(claude_more)continue; // la suite du groupe est deja en file : pas d'attente, pas de liberation maintenant
          for(const auto& f:claude_publish_)if(f.first)collector_.submit(f.second);
          {
            std::lock_guard<std::mutex> lock(mutex_);
            for(const auto i:claude_deferred_)slots_[i].busy=false;
            consumed_+=claude_deferred_.size();
          }
          claude_deferred_.clear();claude_publish_.clear();
          space_.notify_all();
          continue;
        }
        if (frame_publish) collector_.submit(last);
        {
          std::lock_guard<std::mutex> lock(mutex_);
          // Never clear a newly refilled generation of this physical slot.
          if(!input_credit_returned)s.busy = false;
          ++consumed_;
        }
        if(!input_credit_returned)space_.notify_one();
      }
      if(direct_)cuda_check(cudaStreamSynchronize(cudaStreamPerThread),"A20 final Rail reader drain");
      if (!have_last) throw std::runtime_error("tail rail empty claimed window");
      {m129_host_probe::Scope scope(
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
        tail_probe_,{m129_host_probe::Kind::FinalDrain,0,last_native_bank_.bank_generation,bank_job_}
#else
        nullptr,{}
#endif
        );::a20::enter(::a20::Tail);
        rlow_tail_host::finish(last.factor_next, last.total_passes);
        ::a20::leave(::a20::Tail);}
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
      if(bank_mode_) {
        m129_bank_export::need(last_native_sources_seen_==last_native_bank_.sources,
          "last bank segment not exported");
        bank_counts_.gpu_tail_drained=true; // NOT exact verifier completion
      }
#endif
      last.elapsed_s = std::chrono::duration<double>(
          std::chrono::steady_clock::now() - started_).count();
      last.pending = 0;
      collector_.submit(last, true);
    } catch (...) {
      // Ensure outstanding consumer reads are complete even on failure before
      // root unwinds and reclaims immutable device slots.
      cudaStreamSynchronize(cudaStreamPerThread);
      { std::lock_guard<std::mutex> lock(mutex_); error_ = std::current_exception(); }
      space_.notify_all();
    }
    if(context_lease) {
      try { context_lease->close_after_drain(); }
      catch(...) {std::lock_guard<std::mutex> lock(mutex_);if(!error_)error_=std::current_exception();}
    }
  }
public:
  Rail(std::uint32_t capacity, const unsigned long long* entries,
       riecoin_result_sidecar::Collector& collector,
        std::chrono::steady_clock::time_point started,
        bool bank_export_mode=false,m129_host_probe::Probe* tail_probe=nullptr,
        std::uint64_t bank_frame_span=0,bool device_tail_mode=false)
      : count_slots(bank_export_mode?4:a20_consumer::credits()), slots_(count_slots), queue_(count_slots),
        capacity_(capacity), entries_(entries), collector_(collector), started_(started) {
#ifndef RIECOIN_RLOW_ASYNC_FRONTIER
    if(bank_export_mode || tail_probe || device_tail_mode)throw std::runtime_error("bank export requires async frontier build");
#endif
    try {
      cuda_check(cudaGetDevice(&device_), "tail rail producer device");
      if(!bank_export_mode && a20_consumer::requested()) {
        int can=0;
        cuda_check(cudaDeviceGetAttribute(&can,cudaDevAttrCanMapHostMemory,device_),"A20 mapped support");
        direct_=can!=0;
        std::cout<<"phase=a20_consumer direct="<<direct_<<" slots="<<count_slots<<std::endl;
      }
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
      bank_mode_=bank_export_mode;device_tail_mode_=device_tail_mode;
      if(device_tail_mode_ && (!bank_mode_ || tail_probe))
        throw std::runtime_error("device tail Rail requires M129 and no fictitious tail worker probe");
      if(const char* value=std::getenv("ASTRA_M157_TAIL_INPUT_CREDIT")) {
        if(std::strcmp(value,"0") && std::strcmp(value,"1"))
          throw std::runtime_error("M157 input credit accepts only 0/1");
        early_input_credit_m157_=std::strcmp(value,"1")==0;
      }
      if(early_input_credit_m157_ && !bank_mode_)
        throw std::runtime_error("M157 input credit is M129-bank-only");
#if !defined(RIECOIN_RLOW_Q1_INPUT_BATCH) || defined(RIECOIN_RLOW_DEFER_Q1_COPY_RECEIPT)
      if(early_input_credit_m157_)
        throw std::runtime_error("M157 input credit requires nondeferred private Q1 batch");
#endif
      bank_span_=bank_frame_span;
      if(bank_mode_ && !bank_span_)throw std::runtime_error("bank Rail requires immutable frame span");
      tail_probe_=tail_probe;
      if(tail_probe_ && !bank_mode_)throw std::runtime_error("tail probe requires bank export mode");
      if(bank_mode_) {
        m129_bank_export::need(cuCtxGetCurrent(&parent_context_)==CUDA_SUCCESS && parent_context_,
          "bank Rail needs the already-owned parent context");
      }
      if(device_tail_mode_) {
        // Runtime owns the real direct bank factor path. No legacy Rail slots,
        // worker, Q1 batching, process_frame/flush or controller.finish starts.
        phase_ms_.fill(std::numeric_limits<double>::quiet_NaN());
        native_bank_ms_=std::numeric_limits<double>::quiet_NaN();
        return;
      }
      cuda_check(cudaEventCreate(&epoch_),"async epoch event");
      cuda_check(cudaEventRecord(epoch_),"async epoch begin");
      original_producer_events_=rlow_batch_producer::events;
#endif
      for (auto& s : slots_) {
        if(direct_) {
          cuda_check(cudaHostAlloc(reinterpret_cast<void**>(&s.host),sizeof(a20_consumer::Receipt),
                      cudaHostAllocMapped),"A20 immutable receipt");
          cuda_check(cudaHostGetDevicePointer(reinterpret_cast<void**>(&s.mapped),s.host,0),"A20 device alias");
          cuda_check(cudaEventCreateWithFlags(&s.returned,cudaEventDisableTiming),"A20 read fence");
        }
        cuda_check(cudaMalloc(reinterpret_cast<void**>(&s.factors),
            static_cast<std::size_t>(capacity) * sizeof(std::uint64_t)), "tail rail factor slot");
        cuda_check(cudaMallocHost(reinterpret_cast<void**>(&s.entries), sizeof(*s.entries)),
            "tail rail entry receipt");
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
#ifdef RIECOIN_RLOW_BLOCKING_READY
        // Same device event, timing and immutable-frame ownership. Only the
        // host wait sleeps instead of burning a CPU while Q0 is running.
        cuda_check(cudaEventCreateWithFlags(&s.ready,cudaEventBlockingSync), "tail rail blocking ready event");
#else
        cuda_check(cudaEventCreate(&s.ready), "tail rail ready event");
#endif
        cuda_check(cudaMallocHost(reinterpret_cast<void**>(&s.receipt),3*sizeof(std::uint32_t)),"async pinned guard");
        if(!bank_mode_) {
          for(auto& e:s.phases) cuda_check(cudaEventCreate(&e),"async Q0 event slot");
          for(auto& e:s.producer_phases) cuda_check(cudaEventCreate(&e),"async producer event slot");
        }
#else
        cuda_check(cudaEventCreateWithFlags(&s.ready, cudaEventDisableTiming), "tail rail ready event");
#endif
      }
      worker_ = std::thread([this]{ run(); });
    } catch (...) { clean(); throw; }
  }
  Rail(const Rail&) = delete;
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
  bool device_tail_mode()const{return device_tail_mode_;}
  void publish_device_tail_results(cudaStream_t stream) {
    m129_bank_export::need(device_tail_mode_ && !worker_.joinable() &&
      !device_tail_published_ && !error_ && !context_cleanup_error_,
      "result-only prefix outside active device-tail lifetime");
    // Full notification slots may coalesce; the device journal and mandatory
    // final Frame conserve every result. CUDA/admission failures still throw.
    (void)collector_.submit_results(stream);
  }
  void finish_device_tail(const ::m157_device_tail::TerminalSnapshot& terminal,
      Frame frame,std::uint64_t sources,std::uint64_t tranches) {
    m129_bank_export::need(device_tail_mode_ && !worker_.joinable() &&
      !device_tail_published_ && !error_ && !context_cleanup_error_ &&
      ::m157_device_tail::validate_terminal(terminal),"device tail terminal before true close");
    const auto& s=terminal.ledger;
    m129_bank_export::need(sources && sources%4u==0 && tranches==sources/4u &&
      s.completed_frames==tranches && bank_span_ && sources<=UINT64_MAX/bank_span_ &&
      frame.factor_begin==s.first && frame.factor_next==s.end &&
      frame.positions==sources*bank_span_ && frame.positions==s.end-s.first &&
      frame.loops==sources*rlow_queue::kMacros && frame.pending==0 &&
      frame.total_passes==s.entered && frame.fixed_entries && frame.entries>=s.entered &&
      frame.last_passes==s.append_count && std::isfinite(frame.elapsed_s) && frame.elapsed_s>0 &&
      (std::isnan(frame.prp_gpu_ms) || (std::isfinite(frame.prp_gpu_ms) && frame.prp_gpu_ms>=0)),
      "device tail final Frame/source/tranche/input binding mismatch");
    passes_=s.entered;bank_job_=s.job_epoch;native_bank_ms_=frame.prp_gpu_ms;
    device_sources_=sources;device_tranches_=tranches;
    for(unsigned i=0;i<6;++i)rlow_tail_host::physical_tests[i]=terminal.physical_tail[i];
    // No legacy r292_tests, controller cursor or fake host accepted count.
    const auto unavailable=std::numeric_limits<double>::quiet_NaN();
    rlow_tail_host::q1_gpu_ms=rlow_tail_host::tail_gpu_ms=unavailable;
    rlow_tail_host::q1_prp_gpu_ms=rlow_tail_host::tail_prp_gpu_ms=unavailable;
#ifdef RIECOIN_RLOW_Q1_INPUT_BATCH
    rlow_tail_host::input_copy_gpu_ms=unavailable;
#endif
    // Append-only proof journal is now immutable. The ORIGINAL Collector
    // copies its real complete prefix and feeds the unchanged GMP worker.
    m129_bank_export::need(collector_.submit(frame,true),"device tail mandatory Collector submit failed");
    device_tail_published_=true;
  }
  void confirm_device_exact_after_join(std::uint64_t job,std::uint64_t enqueued,
      std::uint64_t completed,std::uint64_t collector_drained) {
    m129_bank_export::need(device_tail_mode_ && device_tail_published_ && !worker_.joinable() &&
      !device_tail_exact_ && job==bank_job_ && !error_ && !context_cleanup_error_ &&
      enqueued==completed && collector_drained==completed,
      "device tail original exact/Collector final mismatch");
    device_exact_results_=completed;device_tail_exact_=true;
    std::cout<<"phase=m157_device_tail_exact_terminal sources="<<device_sources_
      <<" tranches="<<device_tranches_<<" exact_results="<<device_exact_results_
      <<" collector_drained="<<collector_drained<<" exact_terminal=1 errors=0\n";
  }
#endif
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
  bool direct() const { return direct_; }
  a20_consumer::Dest destination() {
    if(!direct_ || reserved_==count_slots)throw std::runtime_error("A20 absent reservation");
    auto& s=slots_[reserved_];
    if(!s.busy || s.direct || !s.mapped)throw std::runtime_error("A20 double destination");
    s.direct=true;
    return {s.factors,s.mapped};
  }
  std::array<cudaEvent_t,7>& acquire(bool use_all=true) {
    if(device_tail_mode_)throw std::runtime_error("device tail cannot reserve a legacy Rail slot");
    if(bank_mode_)throw std::runtime_error("bank Rail must not reserve legacy Q0 events");
    const auto begin=std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lock(mutex_);
    auto free_slot=[&]{for(std::size_t i=0;i<(use_all?count_slots:4);++i)if(!slots_[i].busy)return i;return count_slots;};
    space_.wait(lock,[&]{return error_ || free_slot()!=count_slots;});
    enqueue_wait_ms_+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
    if(error_)std::rethrow_exception(error_);
    if(reserved_!=count_slots || stop_)throw std::runtime_error("async slot ownership violation");
    reserved_=free_slot(); slots_[reserved_].busy=true;
    auto& next=slots_[reserved_];
    next.direct=false;
    lock.unlock();
    // The tail PTDS still owns the input until this dependency resolves.
    if(next.has_reader)
      cuda_check(cudaStreamWaitEvent(cudaStreamPerThread,next.returned,0),"A20 prior reader");
#ifndef RIECOIN_R60_CONTINUOUS
    rlow_batch_producer::events=slots_[reserved_].producer_phases;
#endif
    return slots_[reserved_].phases;
  }
  // Upstream announcements describe source FRAMES, not PRP tests/candidates.
  // Their producer/submitter owners call these after the real enqueue succeeds.
  void note_captured(m129_bank_export::Identity id) {
    std::lock_guard<std::mutex> lock(mutex_);
    m129_bank_export::need(bank_mode_ && m129_bank_export::valid(id) &&
      (!bank_job_ || bank_job_==id.job) &&
      id.source_sequence==bank_counts_.captured+1 && id.end-id.origin==bank_span_ &&
      (!bank_counts_.captured || id.origin==next_capture_origin_),"capture identity/order/span");
    if(!bank_job_)bank_job_=id.job; // immutable after first capture, before first frame publication
    ++bank_counts_.captured;
    next_capture_origin_=id.end;
  }
  void note_q0_submitted(m129_bank_export::Identity id) {
    std::lock_guard<std::mutex> lock(mutex_);
    m129_bank_export::need(bank_mode_ && m129_bank_export::valid(id) && id.job==bank_job_ &&
      id.source_sequence==bank_counts_.q0_submitted+1 &&
      id.source_sequence<=bank_counts_.captured,"Q0 submission identity/order");
    ++bank_counts_.q0_submitted;
  }
  void note_q0_completed(const m129_bank_export::TimingSample& sample) {
    m129_bank_export::validate_sample(sample,sample.identity);
    std::lock_guard<std::mutex> lock(mutex_);
    m129_bank_export::need(bank_mode_ && sample.identity.job==bank_job_ &&
      sample.identity.source_sequence==bank_counts_.q0_completed+1 &&
      sample.identity.source_sequence<=bank_counts_.q0_submitted,"Q0 completion identity/order");
    ++bank_counts_.q0_completed;
  }
  m129_bank_export::Reservation acquire_bank_export(m129_bank_export::Identity id) {
    if(device_tail_mode_)throw std::runtime_error("device tail cannot reserve a legacy Rail slot");
    m129_bank_export::need(bank_mode_ && m129_bank_export::valid(id),"bank export mode/identity");
    const auto begin=std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lock(mutex_);
    if(reserved_!=count_slots || stop_)throw std::runtime_error("bank export double reservation/stop");
    auto free_slot=[&]{for(std::size_t i=0;i<count_slots;++i)if(!slots_[i].busy)return i;return count_slots;};
    space_.wait(lock,[&]{return error_ || stop_ || free_slot()!=count_slots;});
    enqueue_wait_ms_+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
    if(error_)std::rethrow_exception(error_);
    if(stop_)throw std::runtime_error("bank export acquire after stop");
    m129_bank_export::need(id.job==bank_job_ && id.source_sequence<=bank_counts_.q0_completed &&
      export_serial_!=UINT64_MAX,"export not Q0-completed/serial overflow");
    reserved_=free_slot();auto& s=slots_[reserved_];s.busy=true;s.bank_export=true;
    bank_reserved_stream_=nullptr;
    s.export_reservation={id,++export_serial_,static_cast<std::uint32_t>(reserved_)};
    // No legacy phase event is reserved, recorded, or borrowed here.
    return s.export_reservation;
  }
  void submit_bank_async_on(m129_bank_export::Reservation token,cudaStream_t stream,
      const std::uint64_t* factors,const std::uint32_t* count,
      std::uint64_t begin,std::uint64_t end,Frame frame,bool publish,
      const std::uint32_t* owned_guard,const std::array<double,5>& producer_ms,
      const m129_bank_export::TimingSample& timing,const unsigned long long* owned_entries) {
    m129_bank_export::validate_sample(timing,token.identity);
    m129_bank_export::need(bank_mode_ && m129_bank_export::explicit_stream(stream) &&
      factors && count && owned_guard && owned_entries && begin==token.identity.origin && end==token.identity.end &&
      end-begin==bank_span_ && frame.factor_next==end,"bank export arguments/stream/frame");
    for(double v:producer_ms)m129_bank_export::need(std::isfinite(v) && v>=0,"invalid producer timing");
    {
      std::lock_guard<std::mutex> lock(mutex_);
      m129_bank_export::need(!stop_ && reserved_==token.slot && token.slot<count_slots &&
        slots_[token.slot].export_reservation.serial==token.serial &&
        m129_bank_export::same(slots_[token.slot].export_reservation.identity,token.identity) &&
        token.identity.source_sequence==bank_counts_.export_submitted+1,"stale/duplicate export token");
    }
    bank_reserved_stream_=stream;
    auto& s=slots_[token.slot];s.frame=frame;s.begin=begin;s.end=end;s.publish=publish;
    s.owned_producer_timing=true;s.owned_producer_ms=producer_ms;s.bank_timing=timing;
    // Caller retains scratch through bank_export_copy_done, recorded immediately
    // after this call on SAME explicit stream. Slot ready is the Rail ownership
    // fence; no pre-dispatch count D2H has been added.
    cuda_check(cudaMemcpyAsync(s.factors,factors,static_cast<std::size_t>(capacity_)*sizeof(*factors),
      cudaMemcpyDeviceToDevice,stream),"bank Rail immutable F64 copy");
    cuda_check(cudaMemcpyAsync(s.receipt,count,sizeof(*count),cudaMemcpyDeviceToHost,stream),"bank Rail exact count");
    cuda_check(cudaMemcpyAsync(s.receipt+1,owned_guard,2*sizeof(*count),cudaMemcpyDeviceToHost,stream),"bank Rail fatal guard");
    cuda_check(cudaMemcpyAsync(s.entries,owned_entries,sizeof(*s.entries),cudaMemcpyDeviceToHost,stream),
      "bank Rail immutable source-prefix entries");
    cuda_check(cudaEventRecord(s.ready,stream),"bank Rail immutable frame ready");
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if(early_input_credit_m157_)
        m129_bank_export::need(tail_-head_<count_slots,"M157 bounded Rail queue overflow");
      queue_[tail_++%count_slots]=token.slot;reserved_=count_slots;bank_reserved_stream_=nullptr;
      ++admitted_;++bank_counts_.export_submitted;
      max_pending_=(std::max)(max_pending_,admitted_-consumed_);
    }
    work_.notify_one();
  }
  // Failed enqueue cleanup, only on the snapshotter and only after stopping
  // further admission. No partial export is retried as a second candidate set.
  void abort_bank_reservation_after_drain(m129_bank_export::Reservation token,cudaStream_t stream) {
    m129_bank_export::need(m129_bank_export::explicit_stream(stream),"abort stream");
    cuda_check(cudaStreamSynchronize(stream),"bank export failed stream drained");
    {std::lock_guard<std::mutex> lock(mutex_);
      m129_bank_export::need(reserved_==token.slot && token.slot<count_slots &&
        slots_[token.slot].export_reservation.serial==token.serial,"abort stale reservation");
      slots_[token.slot].busy=false;reserved_=count_slots;bank_reserved_stream_=nullptr;
    }
    space_.notify_all();
  }
  // Call ONLY after finish() joined Rail and the original Collector + exact
  // worker actually joined successfully at r178 2880/2888. A GPU input-copy
  // receipt is not proof of exact downstream verification.
  void confirm_exact_terminal(const m129_bank_export::ExactTerminal& t) {
    m129_bank_export::need(bank_mode_ && !worker_.joinable() && !error_ && !bank_counts_.exact_terminal &&
      !context_cleanup_error_ && t.job==bank_job_ && t.capture_joined && t.submitter_joined &&
      t.snapshotter_joined && t.collector_joined && t.exact_joined && !t.errors &&
      !t.bank_pending && !t.export_pending && !t.tail_pending &&
      bank_counts_.gpu_tail_drained && t.exact_enqueued==t.exact_completed &&
      t.collector_drained==t.exact_enqueued &&
      t.captured==bank_counts_.captured && t.q0_submitted==bank_counts_.q0_submitted &&
      t.q0_completed==bank_counts_.q0_completed &&
      bank_counts_.captured==bank_counts_.q0_submitted &&
      bank_counts_.q0_submitted==bank_counts_.q0_completed &&
      bank_counts_.q0_completed==bank_counts_.export_submitted &&
      bank_counts_.export_submitted==bank_counts_.export_committed &&
      bank_counts_.input_copies_completed==bank_counts_.export_committed,
      "bank pipeline/exact terminal conservation failure");
    bank_counts_.tail_verified_frames=bank_counts_.export_committed;
    bank_counts_.exact_results_verified=t.exact_completed;bank_counts_.exact_terminal=true;
  }
  m129_bank_export::Counts bank_counts_after_join()const {
    m129_bank_export::need(!worker_.joinable(),"live counts are not a terminal snapshot");
    return bank_counts_;
  }
  double native_bank_ms_after_join()const {
    m129_bank_export::need(bank_mode_ && !worker_.joinable() && !error_ &&
      bank_counts_.gpu_tail_drained,"native timing is not a successful joined bank result");return native_bank_ms_;
  }
  bool bank_export_mode()const{return bank_mode_;}
  void submit_async(const std::uint64_t* factors,const std::uint32_t* count,
                    std::uint64_t begin,std::uint64_t end,Frame frame,bool publish,
                    const std::uint32_t* owned_guard=nullptr,
                    const std::array<double,5>* owned_producer_ms=nullptr) {
    if(device_tail_mode_)throw std::runtime_error("device tail cannot submit a legacy Rail frame");
    if(bank_mode_)throw std::runtime_error("bank Rail requires explicit-stream export API");
    if(reserved_==count_slots || begin>=end)throw std::runtime_error("async unowned submission");
    auto& s=slots_[reserved_];s.bank_export=false;s.frame=frame;s.begin=begin;s.end=end;s.publish=publish;
    s.owned_producer_timing=owned_producer_ms!=nullptr;
    if(owned_producer_ms)s.owned_producer_ms=*owned_producer_ms;
    if(!s.direct) {
    cuda_check(cudaMemcpyAsync(s.factors,factors,static_cast<std::size_t>(capacity_)*sizeof(*factors),cudaMemcpyDeviceToDevice,cudaStreamPerThread),"async immutable factors");
    cuda_check(cudaMemcpyAsync(s.receipt,count,sizeof(*count),cudaMemcpyDeviceToHost,cudaStreamPerThread),"async pass receipt");
    cuda_check(cudaMemcpyAsync(s.receipt+1,owned_guard?owned_guard:rlow_batch_producer::terminal_status,2*sizeof(*count),cudaMemcpyDeviceToHost,cudaStreamPerThread),"async producer guard receipt");
    cuda_check(cudaMemcpyAsync(s.entries,entries_,sizeof(*s.entries),cudaMemcpyDeviceToHost,cudaStreamPerThread),"async entry receipt");
    }
    cuda_check(cudaEventRecord(s.ready,cudaStreamPerThread),"async frame publish");
    {std::lock_guard<std::mutex> lock(mutex_);queue_[tail_++%count_slots]=reserved_;reserved_=count_slots;++admitted_;max_pending_=(std::max)(max_pending_,admitted_-consumed_);}
    work_.notify_one();
  }
  std::uint64_t total_passes()const{return passes_;}
  const std::array<double,6>& timings()const{return phase_ms_;}
#endif
  Rail& operator=(const Rail&) = delete;
  ~Rail() {
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
    if(reserved_!=count_slots) {
      if(bank_mode_ && bank_reserved_stream_)cudaStreamSynchronize(bank_reserved_stream_);
      else cudaStreamSynchronize(cudaStreamPerThread);
    }
#endif
    try { finish(); } catch (...) {} clean();
  }
  void submit(const std::uint64_t* factors, std::uint32_t count,
              std::uint64_t begin, std::uint64_t end, Frame frame, bool publish) {
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
    if(bank_mode_)throw std::runtime_error("bank Rail cannot mix legacy synchronous frames");
#endif
    if(device_tail_mode_)throw std::runtime_error("device tail cannot submit a legacy Rail frame");
    if (count > capacity_ || begin >= end) throw std::runtime_error("tail rail invalid frame");
    const auto waiting = std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lock(mutex_);
    auto available = [&] {
      for (std::size_t i=0; i<count_slots; ++i) if (!slots_[i].busy) return i;
      return count_slots;
    };
    space_.wait(lock, [&]{ return error_ || available() != count_slots; });
    enqueue_wait_ms_ += std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - waiting).count();
    if (error_) std::rethrow_exception(error_);
    if (stop_) throw std::runtime_error("tail rail append after stop");
    const auto index = available();
    auto& s = slots_[index];
    s.busy = true; s.frame=frame; s.begin=begin; s.end=end; s.count=count; s.publish=publish;
    try {
      if (count) cuda_check(cudaMemcpyAsync(s.factors, factors,
          static_cast<std::size_t>(count)*sizeof(std::uint64_t), cudaMemcpyDeviceToDevice,
          cudaStreamPerThread), "tail rail immutable frame copy");
      cuda_check(cudaMemcpyAsync(s.entries, entries_, sizeof(*s.entries),
          cudaMemcpyDeviceToHost, cudaStreamPerThread), "tail rail frontier receipt");
      cuda_check(cudaEventRecord(s.ready, cudaStreamPerThread), "tail rail frame publish");
    } catch (...) {
      cudaStreamSynchronize(cudaStreamPerThread); s.busy=false; throw;
    }
    queue_[tail_++ % count_slots]=index;
    ++admitted_;
    max_pending_=(std::max)(max_pending_, admitted_-consumed_);
    lock.unlock();
    work_.notify_one();
  }
  void finish() {
    if(device_tail_mode_) {
      if(!device_tail_published_)throw std::runtime_error("device tail Rail has no real published terminal");
      return;
    }
    if (!worker_.joinable()) return;
    { std::lock_guard<std::mutex> lock(mutex_); stop_=true; }
    work_.notify_one();
    worker_.join();
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
    rlow_batch_producer::events=original_producer_events_;
    if(context_cleanup_error_)throw std::runtime_error("bank Rail context cleanup failed");
    if(bank_mode_ && reserved_!=count_slots)
      throw std::runtime_error("bank Rail finished with an unpublished export reservation");
#endif
    if (error_) std::rethrow_exception(error_);
    if (admitted_ != consumed_ || head_ != tail_)
      throw std::runtime_error("tail rail frame conservation failure");
    if(direct_)std::cout<<"phase=a20_drained fused="<<fused_<<" frames="<<consumed_
      <<" merged_event_ms="<<fused_ms_<<" tail_ready_wait_ms="<<wait_ready_ms_
      <<" acquire_ms="<<enqueue_wait_ms_<<" errors=0"<<std::endl;
    std::cout << "phase=cuda_tail_rail_drained admitted=" << admitted_
              << " consumed=" << consumed_ << " max_pending=" << max_pending_
              << " enqueue_wait_ms=" << enqueue_wait_ms_ << " errors=0 pending=0" << std::endl;
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
    if(bank_mode_)std::cout<<"phase=bank_exports_gpu_tail_drained captured="<<bank_counts_.captured
      <<" q0_submitted="<<bank_counts_.q0_submitted<<" q0_completed="<<bank_counts_.q0_completed
      <<" export_committed="<<bank_counts_.export_committed
      <<" input_copies_completed="<<bank_counts_.input_copies_completed
      <<" exact_terminal=0 native_timing_scope=nonadditive_bank_event_sum\n";
#endif
  }
};
} // namespace riecoin_tail_rail
