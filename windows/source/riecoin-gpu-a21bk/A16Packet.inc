// Included in NativeBackend, private. Each flight owns its timing events and
// pinned receipt. Device storage belongs solely to the active physical slots.
// FIFO reader returns all occur on the SAME consumer PTDS.
  const bool a16_=a13_rows::a16_on();
  std::size_t a16_quantum_=4;
  a16_audit::Writer audit_;
  std::vector<Packet> delayed_;
  std::size_t oldest_=0,waiting_=0;

  void a16_init(bool bank_requested) {
    if(!bank_requested || capture_only_ || slots_.size()!=a13_rows::shape.slots || capacity_!=rlow_batch_producer::kCapacity ||
       positions_!=(1u<<19) || !a13_rows::a16_flag("ASTRA_CLAUDE_BANK_DENSE"))
      throw std::runtime_error("A16 requires the A13 dense packet contract");
    delayed_.resize(a13_rows::shape.receipts);
    a16_quantum_=a13_rows::shape.quantum;
    const char* q=std::getenv("ASTRA_CLAUDE_BANK_QUANTUM");
    if (q && *q) {
      if (q[1] || (*q!='2' && *q!='4' && *q!='8')) throw std::runtime_error("A16 publication size");
      a16_quantum_=std::min(slots_.size(),std::size_t(*q-'0'));
    }
    for (auto& p:delayed_) {
      cuda_check(cudaMallocHost(&p.receipt,16),"A16 rotating receipt");
      for(auto e:{&p.phases[0],&p.prp_begin,&p.prp_end,&p.consumer_end})
        cuda_check(cudaEventCreate(e),"A16 rotating timestamp");
    }
  }
  void a16_release() noexcept {
    for(auto& p:delayed_) {
      if(p.receipt) cudaFreeHost(p.receipt);
      for(auto e:{p.phases[0],p.prp_begin,p.prp_end,p.consumer_end})
        if(e) cudaEventDestroy(e);
      p=Packet{};
    }
  }
  void a16_harvest(std::size_t n) {
    if(!n) return;
    if(n>waiting_) throw std::runtime_error("A16 missing receipt");
    // All earlier consumer ends precede this end on the consumer stream.
    auto& last=delayed_[(oldest_+n-1)%delayed_.size()];
    const auto start=std::chrono::steady_clock::now();
    cuda_check(cudaEventSynchronize(last.consumer_end),"A16 delayed receipt batch");
    receipt_wait_host_ms_+=std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-start).count();
    for(std::size_t i=0;i<n;++i) {
      harvest(delayed_[oldest_]);
      oldest_=(oldest_+1)%delayed_.size();
      --waiting_;
    }
  }
  void a16_return(Packet& p) {
    if(waiting_==delayed_.size()) a16_harvest(delayed_.size()/2);
    // p.consumer_end is the actual last-reader fence. Wait on the device.
    cuda_check(cudaStreamWaitEvent(cudaStreamPerThread,p.consumer_end,0),"A16 physical slot reuse");
    auto& old=delayed_[(oldest_+waiting_)%delayed_.size()];
    old.slot=p.slot;old.sequence=p.sequence;old.origin=p.origin;
    old.returned=true;old.harvested=false;old.q0_submitted=p.q0_submitted;
    old.q0_sequence=p.q0_sequence;old.q0_trace_harvested=false;
    old.receipt_sequence=p.receipt_sequence;
    std::swap(old.receipt,p.receipt);
    std::swap(old.phases[0],p.phases[0]);
    std::swap(old.prp_begin,p.prp_begin);
    std::swap(old.prp_end,p.prp_end);
    std::swap(old.consumer_end,p.consumer_end);
    ++waiting_;
  }
  void a16_submit(const std::vector<std::size_t>& ids) {
    ::a20::enter(::a20::Producer);
    namespace ap=rlow_batch_producer::a16;
    using a13_rows::packet;
    if(!ap::pipe || ids.empty() || ids.size()>a16_quantum_)
      throw std::runtime_error("A16 missing cold source or invalid publication");
    auto& q=*ap::pipe;
    auto& b=q.list;
    const auto origin=slots_.at(ids.front()).origin;
    for(auto i:ids) cuda_check(cudaEventRecord(slots_.at(i).phases[0],cudaStreamPerThread),
                               "A16 publication start");
    if(!b.groups || b.submitted==b.view.packets) q.prepare(origin,producer_base_,primorial_);
    ap::Bundle args{};
    args.first=b.submitted;
    args.slots=static_cast<std::uint32_t>(slots_.size());
    args.size=static_cast<std::uint32_t>(ids.size());
    if(args.first+args.size>b.view.packets) throw std::runtime_error("A16 publication crosses group");
    for(std::uint32_t k=0;k<args.size;++k) {
      auto& p=slots_.at(ids[k]);
      if(p.sequence!=b.tickets+k+1 || p.slot!=(p.sequence-1)%args.slots || p.q0_submitted ||
         p.receipt_sequence || p.origin!=b.view.origin+std::uint64_t(args.first+k)*packet)
        throw std::runtime_error("A16 packet, source slot or generation mismatch");
      args.out[k]={p.candidates,p.factors,p.q0_slots,p.macro_counts,p.count,p.cohort_verdicts,
                   p.origin,p.sequence,static_cast<std::uint32_t>(p.slot)};
      cuda_check(cudaEventRecord(p.prp_begin,cudaStreamPerThread),"A16 shared PRP interval");
    }
    if(!args.first) q.dispatch();
    ap::publish<<<dim3(rlow_batch_producer::kMacros,args.size),128,0,cudaStreamPerThread>>>(
        b.view,args,producer_base_,primorial_,q.counters->p,rlow_queue::macro_counts);
    cuda_check(cudaGetLastError(),"A16 exact packet publication");
    ap::seal<<<1,1,0,cudaStreamPerThread>>>(b.view,args,producer_base_,primorial_,
                                           q.counters->p,producer_entered_);
    cuda_check(cudaGetLastError(),"A16 accounting and checked base advance");
    for(auto i:ids) {
      auto& p=slots_[i];
      cuda_check(cudaMemcpyAsync(p.receipt,p.count,16,cudaMemcpyDeviceToHost,cudaStreamPerThread),
                 "A16 immutable four-word receipt");
      p.receipt_sequence=p.sequence;
      ++receipt_submissions_;
      if(p.sequence!=1) ++deferred_receipt_submissions_;
    }
    for(auto i:ids) {
      auto& p=slots_[i];
      cuda_check(cudaEventRecord(p.prp_end,cudaStreamPerThread),"A16 publish after all checks");
      p.q0_sequence=p.sequence;p.q0_submitted=true;++q0_submissions_;
    }
    if(!b.tickets)
      cuda_check(cudaEventSynchronize(slots_[ids.front()].prp_end),"A16 first-cold admission");
    b.submitted+=args.size; b.tickets+=args.size;
    rlow_queue::fill_calls+=args.size;
    rlow_queue::added_d2h_bytes+=16u*args.size;
    if(!args.first)q.preview_next(producer_base_,primorial_);
    ::a20::leave(::a20::Producer);
  }
