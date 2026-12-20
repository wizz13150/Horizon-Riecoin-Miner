#pragma once
#include "DeviceBankBridge.cuh"
#include "OwnedQ0SlotMap.cuh"
#include <cuda.h>
#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>
#include "native140-cubin.inc"
#include "HostContinuityProbe.hpp"

// UNCOMPILED native adapter. The embedded image is the previously assembled,
// numerically UNQUALIFIED 140-register module, never a production default.
namespace riecoin_owned_bank {
// A13 keeps all native R105 reservations, identities and scatters. Only the
// source of the sealed bank's Q0 verdict changes. Each ticket including an
// empty one must match a contiguous part of the ordered grouped worklist.
template<class N40>
__global__ void a13_verify_ticket(Header* h,const Ticket* t,BankView<N40> bank,
    rlow_batch_producer::a13_group::View v,std::uint32_t index) {
  using namespace rlow_batch_producer::a13_group;
  require(h,h->state==State::sealed && ticket_in_bank(*h,*t) && t->committed &&
            index<v.packets && t->source.origin==v.origin+L(index)*packet);
  const U first=v.prefix[index*blocks_per_packet];
  const U end=v.prefix[(index+1)*blocks_per_packet];
  require(h,first<=end && end<=v.total && end-first==t->count &&
            t->offset<=h->published && t->count<=h->published-t->offset);
  const U stride=blockDim.x*gridDim.x;
  for (U j=blockIdx.x*blockDim.x+threadIdx.x;j<t->count*40u;j+=stride) {
    const U row=j/40u, limb=j%40u, dst=t->offset+row, src=first+row;
    require(h,bank.candidates[dst]._limbs[limb]==v.numbers[src]._limbs[limb]);
    if (!limb) {
      require(h,v.keys[src]/packet==index && bank.factors[dst]==v.origin+v.keys[src] &&
                v.slots[src]==src && v.verdicts[src]<=1u);
      bank.verdicts[dst]=v.verdicts[src];
    }
  }
}
__global__ void compare_full_native_bank(const Header* h,const std::uint8_t* fresh,
    const std::uint8_t* qualified,std::uint32_t* mismatches,std::uint64_t* compared) {
  const std::uint64_t stride=static_cast<std::uint64_t>(gridDim.x)*blockDim.x;
  for(std::uint64_t row=static_cast<std::uint64_t>(blockIdx.x)*blockDim.x+threadIdx.x;
      row<h->published;row+=stride) {
    if(fresh[row]>1u || qualified[row]>1u || fresh[row]!=qualified[row])
      atomicAdd(mismatches,1u);
    atomicAdd(reinterpret_cast<unsigned long long*>(compared),1ULL);
  }
}
inline void driver_check(CUresult result,const char* operation) {
  if(result==CUDA_SUCCESS)return;
  const char* name=nullptr;cuGetErrorName(result,&name);
  throw std::runtime_error(std::string(operation)+": "+(name?name:"CUDA driver error"));
}
template<class Packet> class NativeOwnedBankRuntime {
  using N40=typename std::remove_pointer<decltype(Packet{}.candidates)>::type;
  struct Bank {
    Header* header{};
    Ticket* tickets{};
    BankView<N40> view{};
    std::uint8_t* oracle{};
    cudaStream_t stream{};
    cudaEvent_t last_reader{},begin{},end{};
    std::uint64_t generation{};
    bool submitted{};
  };
  std::array<Bank,4> banks_{};
  std::uint64_t* source_generations_{};
  std::size_t source_slots_{};
  std::uint32_t source_capacity_{},bank_capacity_{};
  // Keep the inherited eight SOURCE credits. Two independent groups of four
  // can be submitted before any consumer return; never relax r100's license.
  // Claude : taille de banque reglable (2, 4 ou 8 tranches par lancement), 4 par defaut comme a l'origine.
  static std::uint32_t claude_quantum() {
    const char* v=std::getenv("ASTRA_CLAUDE_BANK_QUANTUM");
    if(!v || !*v)return 4u;
    char* e=nullptr;const auto n=std::strtoul(v,&e,10);
    if(*e || (n!=2u && n!=4u && n!=8u))throw std::runtime_error("Claude bank quantum must be 2, 4 or 8");
    return static_cast<std::uint32_t>(n);
  }
  const std::uint32_t quantum_=claude_quantum();
  // Claude : banque testee par le noyau dense d'origine (r294, toutes largeurs) au lieu du noyau natif fige a 1153 bits.
  bool claude_dense_=false;
  // This token is process-local memory ownership, not an external GPU grant.
  // The existing owner offer/lease/ARM/GO remains mandatory outside this class.
  static constexpr std::uint64_t logical_lease_=0x5231303542414E4BULL;
  std::uint64_t groups_{};
  bool qualify_=true; // Default lab run compares EVERY row; not speed evidence.
  std::uint32_t* mismatches_{};
  std::uint64_t* compared_{};
  CUmodule module_{};
  CUfunction native_{};
  m129_host_probe::Probe* inline_probe_{}; // one PRODUCER writer in current inline control
  std::uint64_t probe_job_{};
  SourceView<N40> source(Packet& p) {
    return {p.candidates,p.factors,p.q0_slots,source_generations_+p.slot,p.cohort_verdicts,claude_dense_?1u:0u};
  }
  static unsigned grid(std::uint32_t capacity,unsigned block) {
    return static_cast<unsigned>((static_cast<std::uint64_t>(capacity)+block-1u)/block);
  }
  void launch_native(Bank& b) {
    // Driver params are addresses OF five host values, not a packed blob.
    CUdeviceptr input=reinterpret_cast<CUdeviceptr>(b.view.candidates);
    CUdeviceptr flags=reinterpret_cast<CUdeviceptr>(b.view.verdicts);
    CUdeviceptr slots=reinterpret_cast<CUdeviceptr>(b.view.slots);
    CUdeviceptr total=reinterpret_cast<CUdeviceptr>(b.header)+offsetof(Header,published);
    std::uint32_t capacity=bank_capacity_;
    void* params[]{&input,&flags,&slots,&total,&capacity};
    {m129_host_probe::Scope scope(inline_probe_,{m129_host_probe::Kind::NativeCuLaunch,
      0,b.generation,probe_job_});
      driver_check(cuLaunchKernel(native_,grid(capacity,128),1,1,128,1,1,0,
        reinterpret_cast<CUstream>(b.stream),params,nullptr),"R105 native140 bank launch");}
  }
public:
  NativeOwnedBankRuntime(std::size_t source_slots,std::uint32_t source_capacity)
      :source_slots_(source_slots),source_capacity_(source_capacity) {
    if(source_slots<quantum_ || source_slots>64 || !source_capacity ||
        source_capacity>(UINT32_MAX-127u)/quantum_)
      throw std::runtime_error("R105 invalid fixed-bank geometry");
    bank_capacity_=source_capacity*quantum_;
    const char* qualify=std::getenv("ASTRA_R105_NATIVE_QUALIFY");
    if(qualify && *qualify) {
      if(!std::strcmp(qualify,"0"))qualify_=false;
      else if(std::strcmp(qualify,"1"))throw std::runtime_error("R105 numerical gate must be0or1");
    }
    {const char* dense=std::getenv("ASTRA_CLAUDE_BANK_DENSE");
      if(dense && *dense) {
        if(!std::strcmp(dense,"1"))claude_dense_=true;
        else if(std::strcmp(dense,"0"))throw std::runtime_error("Claude bank dense must be 0 or 1");
      }
      if(claude_dense_)qualify_=false; // meme arithmetique que l'oracle : rien a comparer
      std::cout<<"phase=claude_bank requested_dense="<<(claude_dense_?1:0)<<" quantum="<<quantum_
        <<" arithmetic="<<(claude_dense_?"original_r294_dense_any_width":"native140_1153_only")
        <<" verdicts_identical_to_per_packet_q0_by_construction="<<(claude_dense_?1:0)<<std::endl;}
    try {
      // NativeBackend has already established the runtime context. Module
      // loading is only reached with the explicit, default-off lab opt-in.
      driver_check(cuModuleLoadData(&module_,r105_native140_cubin),"R105 immutable native module");
      driver_check(cuModuleGetFunction(&native_,module_,"whole38_dense_native"),"R105 native entry");
      cuda_check(cudaMalloc(&source_generations_,source_slots_*sizeof(std::uint64_t)),"R105 source stamps");
      cuda_check(cudaMemset(source_generations_,0,source_slots_*sizeof(std::uint64_t)),"R105 zero source stamps");
      if(qualify_) {
        cuda_check(cudaMalloc(&mismatches_,sizeof(*mismatches_)),"R105 full oracle mismatches");
        cuda_check(cudaMalloc(&compared_,sizeof(*compared_)),"R105 physical compared counter");
        cuda_check(cudaMemset(mismatches_,0,sizeof(*mismatches_)),"R105 zero mismatches once");
        cuda_check(cudaMemset(compared_,0,sizeof(*compared_)),"R105 zero compared once");
      }
      for(auto& b:banks_) {
        cuda_check(cudaStreamCreateWithFlags(&b.stream,cudaStreamNonBlocking),"R105 independent bank stream");
        cuda_check(cudaMalloc(&b.header,sizeof(Header)),"R105 bank header");
        cuda_check(cudaMemsetAsync(b.header,0,sizeof(Header),b.stream),"R105 first bank state only");
        cuda_check(cudaMalloc(&b.tickets,quantum_*sizeof(Ticket)),"R105 immutable in-flight tickets");
        cuda_check(cudaMalloc(&b.view.candidates,static_cast<std::size_t>(bank_capacity_)*sizeof(N40)),"R105 bank N40");
        cuda_check(cudaMalloc(&b.view.factors,static_cast<std::size_t>(bank_capacity_)*sizeof(std::uint64_t)),"R105 bank factors");
        cuda_check(cudaMalloc(&b.view.identities,static_cast<std::size_t>(bank_capacity_)*sizeof(Identity)),"R105 bank identities");
        cuda_check(cudaMalloc(&b.view.slots,static_cast<std::size_t>(bank_capacity_)*sizeof(std::uint32_t)),"R105 bank slots");
        cuda_check(cudaMalloc(&b.view.verdicts,bank_capacity_),"R105 bank verdicts");
        if(qualify_)cuda_check(cudaMalloc(&b.oracle,bank_capacity_),"R105 separate qualified oracle flags");
        cuda_check(cudaEventCreateWithFlags(&b.last_reader,cudaEventDisableTiming),"R105 last bank reader");
        cuda_check(cudaEventCreate(&b.begin),"R105 bank arithmetic begin");
        cuda_check(cudaEventCreate(&b.end),"R105 bank arithmetic end");
      }
    }catch(...){clean();throw;}
  }
  NativeOwnedBankRuntime(const NativeOwnedBankRuntime&)=delete;
  ~NativeOwnedBankRuntime(){clean();}
  std::size_t publication_quantum()const{return quantum_;}
  void set_inline_host_probe(m129_host_probe::Probe* probe,std::uint64_t job) {
    if(probe && !job)throw std::runtime_error("QPC needs immutable job epoch");
    if(groups_)throw std::runtime_error("QPC binding must precede producer startup");
    inline_probe_=probe;probe_job_=job;
  }
  std::uint64_t prospective_generation()const{return groups_==UINT64_MAX?0:groups_+1;}
  void stamp(Packet& p,cudaStream_t producer_stream) {
    if(p.slot>=source_slots_ || !p.sequence)
      throw std::runtime_error("R105 source stamp identity");
    stamp_source_generation<<<1,1,0,producer_stream>>>(source_generations_+p.slot,p.sequence);
    cuda_check(cudaGetLastError(),"R105 source generation before READY");
  }
  void submit(const std::vector<Packet*>& members,std::uint32_t macros,
              std::uint32_t macro_capacity) {
    if(members.empty() || members.size()>quantum_)
      throw std::runtime_error("R105 invalid bank publication quantum");
    auto& b=banks_[groups_%banks_.size()];
    if(b.submitted)
      cuda_check(cudaStreamWaitEvent(b.stream,b.last_reader,0),"R105 actual previous bank last reader");
    b.generation=++groups_;
    begin_device<<<1,1,0,b.stream>>>(b.header,b.generation,logical_lease_,bank_capacity_);
    cuda_check(cudaGetLastError(),"R105 begin next owned bank");
    for(std::size_t i=0;i<members.size();++i) {
      if(!members[i])throw std::runtime_error("R105 null member");
      auto& p=*members[i];
      if(p.slot>=source_slots_ || !p.sequence || p.q0_submitted)
        throw std::runtime_error("R105 duplicate or stale source submission");
      if(p.bank_generation!=b.generation)
        throw std::runtime_error("QPC/source prospective bank generation mismatch");
      for(std::size_t j=0;j<i;++j)
        if(members[j]->slot==p.slot || members[j]->sequence==p.sequence)
          throw std::runtime_error("R105 duplicate source in one bank");
      cuda_check(cudaStreamWaitEvent(b.stream,p.ready,0),"R105 immutable source READY");
      cuda_check(cudaEventRecord(p.consumer_begin,b.stream),"R105 bank member admission begin");
      riecoin_continuous::prepare_owned_q0_slots<<<macros,128,0,b.stream>>>(
        p.cohort_verdicts,p.macro_counts,p.q0_slots,p.count,macros,macro_capacity,source_capacity_);
      cuda_check(cudaGetLastError(),"R105 original unique source slot map");
      const SourceTag tag{p.sequence,p.sequence,p.origin,static_cast<std::uint32_t>(p.slot),source_capacity_};
      reserve_device<<<1,1,0,b.stream>>>(b.header,b.tickets+i,tag,source_generations_+p.slot,p.count,p.guard,p.base_guard);
      cuda_check(cudaGetLastError(),"R105 exact device count reserve");
      {m129_host_probe::Scope scope(inline_probe_,{m129_host_probe::Kind::GatherEnqueue,
        p.sequence,b.generation,probe_job_});
        gather_device<<<1024,256,0,b.stream>>>(b.header,b.tickets+i,source(p),b.view);
        cuda_check(cudaGetLastError(),"R105 own N40 factors and identity");}
      commit_device<<<1,1,0,b.stream>>>(b.header,b.tickets+i);
      cuda_check(cudaGetLastError(),"R105 commit after all gather CTAs");
    }
    seal_device<<<1,1,0,b.stream>>>(b.header);
    cuda_check(cudaGetLastError(),"R105 seal exact device total");
    for(auto* p:members)cuda_check(cudaEventRecord(p->prp_begin,b.stream),"R105 shared bank arithmetic begin");
    cuda_check(cudaEventRecord(b.begin,b.stream),"R105 independent bank timing begin");
    if(a13_rows::state) {
      auto* grouped=rlow_batch_producer::a13_group::batch.get();
      if(!claude_dense_ || !grouped || source_slots_!=8u)
        throw std::runtime_error("A13 requires the RC8 dense R105 bank");
      const auto first=grouped->submitted;
      grouped->launch_or_join(members.front()->origin,static_cast<std::uint32_t>(members.size()),b.stream);
      for(std::size_t i=0;i<members.size();++i) {
        a13_verify_ticket<<<1024,256,0,b.stream>>>(b.header,b.tickets+i,b.view,
            grouped->view,first+static_cast<std::uint32_t>(i));
        cuda_check(cudaGetLastError(),"A13 bind exact Q0 verdict to R105 ticket");
      }
      grouped->finish_reader(static_cast<unsigned>((groups_-1)%banks_.size()),b.stream);
    } else if(claude_dense_) {
      auto* claude_total=reinterpret_cast<std::uint32_t*>(
        reinterpret_cast<unsigned char*>(b.header)+offsetof(Header,published));
      cuda_check(r294_dense_dispatch(b.view.candidates,b.view.verdicts,b.view.slots,claude_total,
        bank_capacity_,b.stream),"Claude bank original dense arithmetic");
    } else launch_native(b);
    cuda_check(cudaEventRecord(b.end,b.stream),"R105 independent bank timing end");
    if(qualify_) {
      // Diagnostic ONLY: the old qualified implementation reads the IDENTICAL
      // dense bank and device count. This additional complete PRP is charged,
      // never reported as the performance of the new calculation alone.
      auto* total=reinterpret_cast<std::uint32_t*>(
        reinterpret_cast<unsigned char*>(b.header)+offsetof(Header,published));
      cuda_check(r294_dense_dispatch(b.view.candidates,b.oracle,b.view.slots,total,
        bank_capacity_,b.stream),"R105 complete original native arithmetic oracle");
      compare_full_native_bank<<<grid(bank_capacity_,256),256,0,b.stream>>>(
        b.header,b.view.verdicts,b.oracle,mismatches_,compared_);
      cuda_check(cudaGetLastError(),"R105 compare every physically entered verdict");
    }
    for(std::size_t i=0;i<members.size();++i) {
      {m129_host_probe::Scope scope(inline_probe_,{m129_host_probe::Kind::ScatterEnqueue,
        members[i]->sequence,b.generation,probe_job_});
        scatter_device<<<grid(source_capacity_,256),256,0,b.stream>>>(b.header,b.tickets+i,source(*members[i]),b.view);
        cuda_check(cudaGetLastError(),"R105 source-owned physical verdict scatter");}
    }
    // All completion records are issued before the host ring can publish any
    // member. These events mean native+scatter, never merely a reserved event.
    for(auto* p:members)cuda_check(cudaEventRecord(p->prp_end,b.stream),"R105 exact member completion issued");
    cuda_check(cudaEventRecord(b.last_reader,b.stream),"R105 bank immutable payload last reader");
    retire_device<<<1,1,0,b.stream>>>(b.header,b.generation,logical_lease_);
    cuda_check(cudaGetLastError(),"R105 retire after actual bank readers");
    b.submitted=true;
  }
  void drain() {
    for(auto& b:banks_)if(b.stream)
      cuda_check(cudaStreamSynchronize(b.stream),"R105 all bank calculations/scatters drained");
    if(qualify_) {
      std::uint32_t errors=0;std::uint64_t rows=0;
      // Post-run receipt, never a pre-dispatch count read or launch dependency.
      cuda_check(cudaMemcpy(&errors,mismatches_,sizeof(errors),cudaMemcpyDeviceToHost),"R105 actual complete comparison errors");
      cuda_check(cudaMemcpy(&rows,compared_,sizeof(rows),cudaMemcpyDeviceToHost),"R105 actual physical oracle rows");
      if(errors)throw std::runtime_error("R105 native140 differs from qualified original arithmetic");
      std::cout<<"phase=r105_complete_native_oracle rows="<<rows
        <<" mismatches="<<errors<<" all_entered_rows=1 diagnostic_retests_charged=1 timing_not_promoted=1\n";
    }
  }
  void clean() noexcept {
    // No storage/module is released while any possibly submitted bank uses it.
    for(auto& b:banks_)if(b.stream)cudaStreamSynchronize(b.stream);
    for(auto& b:banks_) {
      if(b.view.candidates)cudaFree(b.view.candidates);
      if(b.view.factors)cudaFree(b.view.factors);
      if(b.view.identities)cudaFree(b.view.identities);
      if(b.view.slots)cudaFree(b.view.slots);
      if(b.view.verdicts)cudaFree(b.view.verdicts);
      if(b.oracle)cudaFree(b.oracle);
      if(b.header)cudaFree(b.header);
      if(b.tickets)cudaFree(b.tickets);
      if(b.last_reader)cudaEventDestroy(b.last_reader);
      if(b.begin)cudaEventDestroy(b.begin);
      if(b.end)cudaEventDestroy(b.end);
      if(b.stream)cudaStreamDestroy(b.stream);
      b=Bank{};
    }
    if(source_generations_)cudaFree(source_generations_);
    if(mismatches_)cudaFree(mismatches_);
    if(compared_)cudaFree(compared_);
    source_generations_=nullptr;
    mismatches_=nullptr;compared_=nullptr;
    if(module_)cuModuleUnload(module_);
    module_=nullptr;native_=nullptr;
  }
};
}
