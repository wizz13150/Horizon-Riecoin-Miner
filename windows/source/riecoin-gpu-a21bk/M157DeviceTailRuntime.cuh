#pragma once
// Include INSIDE the existing unnamed stage namespace AFTER ActiveTailBodies
// and BankTailConsumer. F3FAdapter/StoragePlan and Enqueue are preloaded in
// their coordinated global scope. Never create a second bank/Header ABI.
// Preload <array>,<algorithm>,<chrono>,<functional>,<memory>,<optional>,<stdexcept>,<string>,<limits>
// GLOBALLY before entering the unnamed namespace, never first include here.

namespace m157_continuous_tail {
class Runtime {
  using Runner=::m183_q1_reservoir::ChoiceRunner<ActiveTailBodies>;
  using Snapshot=::m157_device_tail::TerminalSnapshot;
  std::array<::m157_bank_q1::Input,4> inputs_{};
  std::array<::m157_bank_q1::Storage,4> storage_{};
  std::array<::m157_bank_q1::Lane,4> lanes_{};
  ActiveTailBodies bodies_{};
  m169_native_tail::Context native_prp_;
  std::unique_ptr<Runner> runner_;
  std::unique_ptr<BankTailConsumer> consumer_;
  ::m157_device_tail::State* state_{};
  std::uint64_t* selected_total_{};
  Snapshot* device_terminal_{};
  Snapshot* pinned_terminal_{};
  cudaStream_t stream_{};
  cudaEvent_t terminal_{};
  std::uint64_t job_{},lease_{},first_{},end_{},consumed_banks_{};
  std::uint32_t source_capacity_{},bank_capacity_{};
  std::chrono::steady_clock::time_point last_wall_drain_{};
  bool finished_{};
  std::function<void(cudaStream_t)> publish_results_;
  static void must(cudaError_t e,const char* what){
    if(e!=cudaSuccess)throw std::runtime_error(std::string(what)+": "+cudaGetErrorString(e));
  }
  template<class T> static void allocate(T*& p,std::uint64_t n){
    if(!n || n>std::numeric_limits<std::size_t>::max()/sizeof(T))
      throw std::runtime_error("M157 device allocation size overflow");
    must(cudaMalloc(reinterpret_cast<void**>(&p),static_cast<std::size_t>(n)*sizeof(T)),"M157 setup device allocation");
  }
  template<class T> static void release(T*& p)noexcept{if(p)cudaFree(p);p=nullptr;}
  void cleanup()noexcept{
    // Parent joins/drains capture/calculation/export BEFORE destroying Runtime.
    // This final/error barrier is not an interstage feedback operation.
    const auto actual_drain=stream_?cudaStreamSynchronize(stream_):cudaSuccess;
    if(bodies_.certificate_tail)bodies_.certificate_tail->detach_after_actual_drain(actual_drain==cudaSuccess);
    consumer_.reset();runner_.reset();
    native_prp_.destroy_after_parent_drain();
    for(auto& lane:lanes_)lane.destroy_after_parent_drain();
    for(auto& s:storage_){release(s.receipt);release(s.chunks);release(s.offsets);
      release(s.compact_factors);release(s.dense_rows);}
    release(state_);release(selected_total_);release(device_terminal_);
    if(pinned_terminal_)cudaFreeHost(pinned_terminal_);pinned_terminal_=nullptr;
    if(terminal_)cudaEventDestroy(terminal_);terminal_=nullptr;
    if(stream_)cudaStreamDestroy(stream_);stream_=nullptr;
  }
public:
  Runtime(std::array<::m157_bank_q1::Input,4> input,std::uint32_t source_capacity,
      std::uint32_t bank_capacity,std::uint64_t first,std::uint64_t end,
      std::uint64_t job,std::uint64_t lease,std::function<void(cudaStream_t)> publish_results,CUfunction generic_native,bool qualify_native,unsigned native_registers=140u,bool prefix_grid=false,m168_certificate_tail::Context* certificate_tail=nullptr)
    :inputs_(input),job_(job),lease_(lease),first_(first),end_(end),
     source_capacity_(source_capacity),bank_capacity_(bank_capacity),publish_results_(std::move(publish_results)){
    if(!job||!lease||first>=end||!source_capacity||source_capacity>262144u||
        bank_capacity!=source_capacity*4u || !publish_results_)throw std::runtime_error("M157 invalid real bank geometry/result publisher");
    try{
      must(bind_active_tail(false,bodies_),"M157 bind real counted tail bodies");
      bodies_.certificate_tail=certificate_tail;
      must(cudaStreamCreateWithFlags(&stream_,cudaStreamNonBlocking),"M157 explicit tail stream");
      if(certificate_tail&&!certificate_tail->bind_setup_stream(stream_))throw std::runtime_error("R168 original tail-stream binding");
      if(::m183_q1_reservoir::requested()&&(!prefix_grid||!m169_native_tail::requested()))
        throw std::runtime_error("M183 reservoir requires sealed prefix tail and native PRP");
      if(m169_native_tail::requested()){
        if(!generic_native)throw std::runtime_error("M169 requires an independently licensed native function");
        must(native_prp_.prepare(generic_native,5u*bodies_.queue.capacity,stream_,qualify_native,native_registers,prefix_grid),"M169 setup generic native tail");
        bodies_.native_prp=&native_prp_;
        std::cout<<"phase=m169_native_tail enabled=1 generic_source140="<<(prefix_grid?0:1)<<" prefix_grid="<<(prefix_grid?1:0)<<" expected_registers="<<native_registers<<" device_count=1 identity_slots=1 extra_count_d2h=0 per_launch_allocations=0 qualification="<<(qualify_native?1:0)<<"\n";
      }
      must(cudaEventCreateWithFlags(&terminal_,cudaEventDisableTiming),"M157 terminal event");
      allocate(state_,1);allocate(selected_total_,1);allocate(device_terminal_,1);
      must(cudaMallocHost(reinterpret_cast<void**>(&pinned_terminal_),sizeof(Snapshot)),"M157 pinned terminal setup");
      must(cudaMemsetAsync(selected_total_,0,sizeof(*selected_total_),stream_),"M157 selected total reset ONCE");
      const auto output_capacity=(std::min)(bank_capacity_,bodies_.queue.capacity);
      for(unsigned i=0;i<4;++i){auto& s=storage_[i];
        if(inputs_[i].run_error!=bodies_.queue.error)
          throw std::runtime_error("M157 input fatal must be ACTUAL queue.error");
        inputs_[i].global_selected_total=selected_total_;
        s.input_capacity=bank_capacity_;s.output_capacity=output_capacity;
        allocate(s.receipt,1);allocate(s.chunks,::m157_bank_q1::blocks(bank_capacity_));
        allocate(s.offsets,::m157_bank_q1::blocks(bank_capacity_));
        allocate(s.compact_factors,output_capacity);
        // No observational dense-row payload in the timed route.
      }
      if(!::m157_bank_q1::disjoint_four_lanes(storage_,inputs_))
        throw std::runtime_error("M157 setup aliased or unlicensed lane allocations");
      for(unsigned i=0;i<4;++i)must(lanes_[i].create(storage_[i]),"M157 lane events setup");
      runner_=std::make_unique<Runner>(state_,bodies_,stream_,lease_);
      must(runner_->initialize_fresh(job_,first_,end_,bodies_.queue.capacity,512u),"M157 fresh device ledger");
      consumer_=std::make_unique<BankTailConsumer>(*runner_,bodies_,job_,lease_);
      // Existing tail setup may initialize on the legacy/PTDS stream. Pay ONE
      // explicit setup publication fence before workers, never in the hot loop.
      must(cudaDeviceSynchronize(),"M157 setup publication before nonblocking workers");
      last_wall_drain_=std::chrono::steady_clock::now();
    }catch(...){cleanup();throw;}
  }
  Runtime(const Runtime&)=delete;Runtime& operator=(const Runtime&)=delete;
  ~Runtime(){cleanup();}
  void select_bank(unsigned index,const std::array<m129_bank_export::Identity,4>& ids,
      cudaStream_t calc_stream){
    if(finished_||index>=4)throw std::runtime_error("M157 invalid selection bank/phase");
    ::m157_bank_q1::Expected expected{};
    if(!::m157_bank_q1::expected_from_f3f(ids,source_capacity_,expected)||
        expected.job!=job_||expected.lease!=lease_)
      throw std::runtime_error("M157 real source identity mismatch");
    must(lanes_[index].enqueue_selection(inputs_[index],expected,calc_stream),"M157 bank device selection");
  }
  void retire_bank_before_capture_or_close(unsigned index,std::uint64_t previous_generation,cudaStream_t capture_stream){
    if(finished_||index>=4||!previous_generation)
      throw std::runtime_error("M169 invalid same-bank reuse generation");
    must(lanes_[index].before_bank_reuse(capture_stream,previous_generation),
      "M169 last reader before SAME bank retire/write or EOF");
  }
  void consume_bank(unsigned index,std::uint64_t generation){
    if(finished_||index>=4)throw std::runtime_error("M157 invalid Q1 consume bank/phase");
    must(::m157_bank_q1::consume_and_record_last_reader(lanes_[index],generation,stream_,
      bodies_.queue.error,*consumer_),"M169 input last reader record");
    must(runner_->after_input_last_reader(),"M183 Q1 only after input credit publication");
    ++consumed_banks_;
    // Preserve old250ms flush checks at progress points, not an autonomous
    // timer guarantee. ONLY this exporter submits these commands; count and
    // pending stay DEVICE. Queue/backlog/producer stalls still cost latency.
    const auto now=std::chrono::steady_clock::now();
    if(now-last_wall_drain_>=std::chrono::microseconds(250000)){
      must(runner_->force_drain(),"M157 progress-point250ms device force drain");
      // Only the completed-result frontier is copied; all calculation counts
      // stay device-side and no synthetic statistics Frame is constructed.
      publish_results_(stream_);
      last_wall_drain_=now;
    }
  }
  // Worker EOF only, before its nonowning parent-context lease closes. Not a
  // count receipt; final optional FORCE DRAIN/terminal happens after all joins.
  void drain_export_worker_before_context_pop(){
    must(cudaStreamSynchronize(stream_),"M157 exporter EOF stream/context drain");
  }
  void finish_after_workers_once(std::uint64_t expected_banks,std::uint64_t admitted_prefix_end=0){
    if(finished_||!expected_banks||consumed_banks_!=expected_banks)
      throw std::runtime_error("M157 terminal before complete real bank submission");
    if(admitted_prefix_end){
      if(!m129_range_count::timed_config().enabled()||admitted_prefix_end<=first_||admitted_prefix_end>=end_)
        throw std::runtime_error("M187 unlicensed prefix terminal");
      must(runner_->close_prefix_after_workers(first_,admitted_prefix_end,expected_banks),"M187 exact admitted prefix after all worker joins");
      end_=admitted_prefix_end;
    }
    must(runner_->seal(selected_total_,terminal_,
      bodies_.certificate_tail?bodies_.certificate_tail->device_skips():nullptr,
      bodies_.certificate_tail?bodies_.certificate_tail->device_quorum():nullptr),"M157 forced final drain and device close");
    publish_results_(stream_);
    bool host_snapshot_ready=false;
    const auto terminal_status=collect_terminal_after_seal(state_,bodies_,device_terminal_,
      pinned_terminal_,stream_,&host_snapshot_ready);
    if(terminal_status!=cudaSuccess&&host_snapshot_ready)
      runner_->diagnose_terminal_after_actual_barrier();
    must(terminal_status,"M157 ONE pinned terminal receipt");
    if(pinned_terminal_->ledger.job_epoch!=job_ || pinned_terminal_->ledger.first!=first_ ||
        pinned_terminal_->ledger.end!=end_ ||
        pinned_terminal_->ledger.completed_frames!=expected_banks)
      throw std::runtime_error("M157 terminal real job/range/bank conservation mismatch");
    if(bodies_.native_prp)must(native_prp_.finish_after_parent_drain(),"M169 complete tail PRP qualification after terminal drain");
    must(runner_->finish_after_parent_drain(expected_banks),"M183 v2 physical reservoir conservation");
    finished_=true;
  }
  const Snapshot& snapshot()const{
    if(!finished_||!pinned_terminal_)throw std::runtime_error("M157 terminal requested before join/drain");
    return *pinned_terminal_;
  }
  cudaError_t activate_certificate_table(m168_certificate_tail::Table table){
    return bodies_.certificate_tail?bodies_.certificate_tail->activate_once(table,stream_):cudaErrorInvalidValue;
  }
  std::uint64_t submitted_banks()const{return consumed_banks_;}
  // No per-generation native events retained: do not synthesize a zero clock.
  std::optional<double> native_bank_ms_after_join()const{
    if(!finished_)throw std::runtime_error("M157 timing requested before terminal");return std::nullopt;
  }
};
} // namespace m157_continuous_tail
