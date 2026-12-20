#pragma once
// Inside rlow_batch_producer. One host writer. The producer PTDS owns the
// ordered Q0 list, packet images and base. A second stream owns only the
// next bitmap. There is NO late R259 reader of that bitmap after cold fill.
namespace a16 {
using namespace a13_rows;
using a13_group::Number;
using a13_group::View;
using a13_group::blocks_per_packet;
constexpr U blocks_per_macro=blocks_per_packet/kMacros;
static_assert(kMacros==macros_per_packet && entries_per_packet==kCapacity &&
              sizeof(Number)==160 && blocks_per_packet%kMacros==0,"A16 consumer ABI");
#include "A16Publication.cu"

#include "A21Preview.cuh"
struct Pipeline {
  bool staged=false,eligible=false;
  L previews=0;
  a13_group::Grouped list;
  Owner<Ledger> counters;
  cudaStream_t sieve=nullptr;
  cudaEvent_t filtered=nullptr;
  bool overlap=false,pending=false;
  const U capacity=shape.capacity(), step=shape.positions();
  U dense=0,prime_count=0,planes=0,q0_blocks=0;
  L ahead=0;
  ~Pipeline() {
    if (sieve) cudaStreamDestroy(sieve);
    if (filtered) cudaEventDestroy(filtered);
  }
  void init() {
    overlap=a16_flag("ASTRA_A16_OVERLAP",!a21_on());
    if(const char* limit=std::getenv("ASTRA_A16_Q0_BLOCKS")) {
      char* end=nullptr;
      const auto blocks=std::strtoul(limit,&end,10);
      if(end==limit || *end || blocks>4096)
        throw std::runtime_error("A16 Q0_BLOCKS requires an active exact-width Claude kernel and 1..4096 or 0");
      q0_blocks=(claude36::dense || claudew::dense!=0u)?U(blocks):0;
    }
    if (overlap) {
      ck(cudaStreamCreateWithFlags(&sieve,cudaStreamNonBlocking),"A16 future sieve");
      ck(cudaEventCreateWithFlags(&filtered,cudaEventDisableTiming),"A16 future ready");
    }
    list.init();
    if(!state->numbers || state->numbers->n!=size_t(capacity)*40)
      throw std::runtime_error("A16 admission reservation mismatch");
    counters=std::make_unique<Buffer<Ledger>>(1);
    ck(cudaMemsetAsync(counters->p,0,sizeof(Ledger),cudaStreamPerThread),"A16 ledger reset");
    std::cout<<"phase=a16_pipeline capacity="<<capacity<<" overlap="<<overlap
             <<" small_cta="<<a16_small()<<" source_slots="<<shape.slots<<" prefetch_groups="<<overlap
             <<" q0_blocks="<<q0_blocks<<" packets="<<shape.packets()<<" receipt_slots="<<shape.receipts
             <<" timing=packet_windows_including_shared_dispatch_not_occupancy"<<std::endl;
  }
  void build(L origin,cudaStream_t stream) {
    auto& c=*state;
    if (origin>=r259_limit || origin<c.start || (origin-c.start)%step ||
        (r259_limit-origin)%packet || origin!=r217::next_origin || origin!=r212::phase_origin)
      throw std::runtime_error("A16 invalid future extent");
    const L left=(r259_limit-origin)/packet;
    a21_pair_build=a21_pair_requested() && a21_trial(1+(origin-c.start)/step);
    c.origin=origin;
    c.packets=left<shape.packets()?U(left):shape.packets();
    for (U f=0;8*f<c.packets;++f) {
      a13_producer::build_prefix(c,f,c.primes,c.roots,dense,prime_count,planes,stream);
      filter_frame(c,f,stream);
    }
  }
  void prepare(L origin,const Number* base,const Number* wheel) {

    auto& c=*state;
    auto& b=list;
    if (b.groups) {
      if (b.submitted!=b.view.packets || origin-b.view.origin!=step)
        throw std::runtime_error("A16 missing group suffix");
      if (overlap) {
        if (!pending) throw std::runtime_error("A16 absent lookahead");
        ck(cudaStreamWaitEvent(cudaStreamPerThread,filtered,0),"A16 adopt exact future bitmap");
        pending=false;
      } else if(staged) {
        if(c.origin!=origin || !a21_trial(b.groups+1))
          throw std::runtime_error("A21 preview origin");
        staged=false;
      } else build(origin,cudaStreamPerThread);
    }
    if (!c.packets || c.packets>shape.packets() || c.origin!=origin || origin<c.start ||
        L(c.packets)*packet>r259_limit-origin)
      throw std::runtime_error("A16 bitmap identity");
    // Cold A13 already accounted for its first physical front. Only adopted
    // fronts increment R217/R212. Speculative preparation has no Q0 credit.
    for (U f=b.groups?0u:1u;8*f<c.packets;++f) {
      const L at=origin+L(f)*F;
      if (at!=r217::next_origin || at!=r212::phase_origin || at>UINT64_MAX-F)
        throw std::runtime_error("A16 discontinuous frontier");
      r217::next_origin=r212::phase_origin=at+F;
      ++r217::steps; ++r212::calls; ++c.published;
      ++rlow_sparse_event_sieve::scatter_launches;
    }
    const U blocks=c.packets*blocks_per_packet;
    a13_group::block_counts<<<blocks,256>>>(c.bits->p,b.counts->p,c.error->p);
    ck(cudaGetLastError(),"A16 exact counts and sticky admission");
    size_t bytes=b.bytes;
    ck(cub::DeviceScan::ExclusiveSum(b.scratch->p,bytes,b.counts->p,b.prefix->p,
        int(blocks+1),cudaStreamPerThread),"A16 ordered scan");
    // View.total is an allocation bound here. The exact count stays at prefix[blocks].
    b.view={reinterpret_cast<Number*>(c.numbers->p),c.keys->p,c.slots->p,b.prefix->p,c.verdicts->p,origin,c.packets,c.packets*kCapacity};
    a13_group::pack_group<<<blocks,256>>>(c.bits->p,b.view,base,wheel);
    ck(cudaGetLastError(),"A16 pack");
    ck(cudaEventRecord(c.packed,cudaStreamPerThread),"A16 bitmap last reader");
    b.submitted=0;
    ++b.groups;
  }
  // Only B -> B. Advance one necessary sieve on the same stream.
  void preview_next(const Number* base,const Number* wheel) {
    auto& b=list;
    if(!eligible || !a21_trial(b.groups) || !a21_trial(b.groups+1) ||
       r259_limit-b.view.origin<=step)return;
    if(staged || b.submitted>=b.view.packets || !b.submitted)
      throw std::runtime_error("A21 preview lifetime");
    auto& c=*state;
    build(b.view.origin+step,cudaStreamPerThread);
    auto out=::a20::buffer(::a20::current);
    size_t bytes=b.bytes;
    a13_group::block_counts<<<blocks_per_packet,256>>>(c.bits->p,b.counts->p,c.error->p);
    ck(cudaGetLastError(),"A21 first packet counts");
    ck(cub::DeviceScan::ExclusiveSum(b.scratch->p,bytes,b.counts->p,out.prefix,
       int(blocks_per_packet+1),cudaStreamPerThread),"A21 preview ranks");
    ck(cudaMemsetAsync(out.numbers,0,size_t(out.width)*sizeof(Number),cudaStreamPerThread),"A21 padding");
    preview<<<blocks_per_packet,256>>>(c.bits->p,out,base,wheel,step-b.submitted*packet);
    ck(cudaGetLastError(),"A21 immutable preview");
    ::a20::stage(::a20::current,b.groups+1);
    staged=true;
    ++previews;
  }
  void dispatch() {
    auto& b=list;
    const View v=b.view;
    const U* exact=v.prefix+v.packets*blocks_per_packet;
    ::a20::Dispatch adv=claude36::dense? ::a20::dense36:nullptr;
    switch(claudew::dense){case 20u:adv=::a20::dense20;break;case 22u:adv=::a20::dense22;break;case 24u:adv=::a20::dense24;break;case 26u:adv=::a20::dense26;break;case 28u:adv=::a20::dense28;break;case 30u:adv=::a20::dense30;break;case 32u:adv=::a20::dense32;break;case 34u:adv=::a20::dense34;break;case 38u:adv=::a20::dense38;break;case 40u:adv=::a20::dense40;break;default:break;}
#ifdef RIECOIN_R347_WIDTH_LAB
    if(!claudew::dense && r347::dense_wide)adv=nullptr;
#endif
    eligible=adv && !q0_blocks && !overlap && ::a20::current;
    ::a20::dense_fence(::a20::Producer);
    auto advice=::a20::claim(::a20::current,b.groups);
    if(advice.ready) {
      if(!eligible || !a21_trial(b.groups))throw std::runtime_error("A21 unsupported advice");
      ck(adv(v.numbers,v.verdicts,v.slots,exact,v.total,cudaStreamPerThread,advice),"A20 Q0");
    } else if(q0_blocks) {
      auto dispatch_grid=a16_grid_36;
      switch(claudew::dense){case 20u:dispatch_grid=a16_grid_20;break;case 22u:dispatch_grid=a16_grid_22;break;case 24u:dispatch_grid=a16_grid_24;break;case 26u:dispatch_grid=a16_grid_26;break;case 28u:dispatch_grid=a16_grid_28;break;case 30u:dispatch_grid=a16_grid_30;break;case 32u:dispatch_grid=a16_grid_32;break;case 34u:dispatch_grid=a16_grid_34;break;case 38u:dispatch_grid=a16_grid_38;break;case 40u:dispatch_grid=a16_grid_40;break;default:break;}
      ck(dispatch_grid(v.numbers,v.verdicts,v.slots,exact,v.total,q0_blocks,cudaStreamPerThread),
         "A16 grid-stride dispatch");
    } else {
      ck(r294_dense_dispatch(v.numbers,v.verdicts,v.slots,exact,v.total,cudaStreamPerThread),
         "A16 original device-counted dense");
    }

    ++b.launches;
    if (overlap && r259_limit-v.origin>step) {
      // pack -> Q0 and pack -> filter are siblings. No host poll, count
      // readback, allocation or source-credit return sits between launches.
      ck(cudaStreamWaitEvent(sieve,state->packed,0),"A16 wait final bitmap reader");
      build(v.origin+step,sieve);
      ck(cudaEventRecord(filtered,sieve),"A16 future complete");
      pending=true;
      ++ahead;
    }
  }
};
static std::unique_ptr<Pipeline> pipe;
static void cold(L origin,const U* primes,const U* roots,U dense,U count,U planes) {
  if (pipe || !state || !cold_reference_checked || origin!=state->start ||
      state->primes!=primes || state->roots!=roots || state->published!=1 ||
      !a13_v0_enabled || !r100_enabled || r259_initialized ||
      a16_flag("ASTRA_R259_INJECT_GENERATION"))
    throw std::runtime_error("A16 cold contract");
  pipe=std::make_unique<Pipeline>();
  pipe->dense=dense;pipe->prime_count=count;pipe->planes=planes;
  pipe->init();
}
static void drain() {
  if (pipe && pipe->sieve) ck(cudaStreamSynchronize(pipe->sieve),"A16 drain prefetched work");
}
static void close() {
  if (!pipe) return;
  auto& q=*pipe;
  auto& b=q.list;
  ck(cudaDeviceSynchronize(),"A16 all publishers and readers drained");
  Ledger l{};
  q.counters->get(&l);
  if (!l.groups || l.groups!=b.groups || l.groups!=b.launches || l.tickets!=b.tickets ||
      l.tickets!=rlow_queue::fill_calls || (l.tickets+shape.packets()-1)/shape.packets()!=l.groups ||
      l.entered>l.evaluated || (q.overlap && q.ahead+1!=l.groups+L(q.pending)))
    throw std::runtime_error("A16 ledger or lookahead mismatch");
  std::cout<<"phase=a13_grouped_complete groups="<<l.groups<<" tickets="<<l.tickets
    <<" evaluated_including_lookahead="<<l.evaluated<<" size_readbacks=0 errors=0"<<std::endl;
  std::cout<<"phase=a16_complete groups="<<l.groups<<" tickets="<<l.tickets
    <<" evaluated_including_lookahead="<<l.evaluated<<" size_readbacks=0 overlap="<<q.overlap
    <<" errors=0 entered_including_speculative="<<l.entered
    <<" future_groups="<<q.ahead<<" unused_future="<<q.pending<<std::endl;
  if(a21_on())std::cout<<"phase=a21_pipeline previews="<<q.previews
     <<" unused="<<q.staged<<" abba="<<a16_flag("ASTRA_A21_ABBA")
     <<" pair="<<a21_pair_requested()<<" worker="<<a16_flag("ASTRA_A21_WORKER",true)
     <<" fuse="<<a16_flag("ASTRA_A21_FUSE",true)<<" errors=0"<<std::endl;
  pipe.reset();
}
} // namespace a16
