#pragma once
#include "OwnedQ0CohortPlan.hpp"
namespace riecoin_cohort {
__global__ void identity_slots(std::uint32_t* slots,std::uint32_t n) {
  const auto i=blockIdx.x*blockDim.x+threadIdx.x;if(i<n)slots[i]=i;
}
__global__ void set_count(std::uint32_t* out,std::uint32_t n){*out=n;}
__global__ void gather_live(const cgbn_mem_t<1280u>* source,
    const std::uint32_t* slots,const std::uint32_t* total,std::uint32_t expected,
    std::uint32_t source_capacity,cgbn_mem_t<1280u>* dense,std::uint32_t* map) {
  if(*total!=expected)asm volatile("trap;");
  const auto word=blockIdx.x*blockDim.x+threadIdx.x;
  const auto row=word/40u,limb=word%40u;
  if(row>=expected)return;
  const auto slot=slots[row];if(slot>=source_capacity)asm volatile("trap;");
  dense[row]._limbs[limb]=source[slot]._limbs[limb];
  if(!limb)map[row]=slot;
}
__global__ void scatter_live(const std::uint8_t* dense,const std::uint32_t* map,
    std::uint8_t* original,std::uint32_t count,std::uint32_t capacity) {
  const auto row=blockIdx.x*blockDim.x+threadIdx.x;if(row>=count)return;
  const auto slot=map[row];if(slot>=capacity)asm volatile("trap;");
  original[slot]=dense[row];
}
__global__ void compare_verdicts(const std::uint8_t* a,const std::uint8_t* b,
    std::uint32_t count,std::uint32_t* errors) {
  const auto i=blockIdx.x*blockDim.x+threadIdx.x;
  if(i<count && a[i]!=b[i])atomicAdd(errors,1u);
}
// One immutable job; producer64-macro/calendar2^28 geometry is unchanged.
// Source packet leases survive gather, exact PRP, scatter and downstream reads.
class NativeOwnedQ0Cohort {
  using Packet=riecoin_continuous::NativeBackend::Packet;
  riecoin_continuous::NativeRing& ring_;
  std::vector<Packet*> packets_;
  std::uint32_t cursor_{},capacity_,credits_;
  std::uint64_t end_,span_,groups_{},rows_{},verification_rows_{};
  cgbn_mem_t<1280u>* dense_{};
  std::uint32_t *slots_{},*map_{},*total_{},*errors_{};
  std::uint8_t* verdicts_{};
  std::uint32_t *source_slots_,*source_total_;
  std::uint8_t* scratch_;
  std::array<cudaEvent_t,4> phases_{};
  double gather_ms_{},prp_ms_{},scatter_ms_{},verification_ms_{};
  bool active_{},qualified_{};
  void harvest() {
    if(!active_)return;
    cuda_check(cudaEventSynchronize(phases_[3]),"R68 completed cohort fence");
    for(unsigned i=0;i<3;++i){float ms=0;cuda_check(cudaEventElapsedTime(&ms,phases_[i],phases_[i+1]),"R68 actual cohort phase");
      (i==0?gather_ms_:i==1?prp_ms_:scatter_ms_)+=ms;}
    active_=false;
  }
  void prepare_source(Packet& p) {
    riecoin_lazy_base2_window::prepare_dense_q0<<<rlow_queue::kMacros,128u>>>(
        scratch_,p.macro_counts,rlow_queue::kMacros,rlow_queue::kMacroCapacity);
    cuda_check(cudaGetLastError(),"R68 inherited exact source worklist");
  }
public:
  NativeOwnedQ0Cohort(riecoin_continuous::NativeRing& ring,std::uint32_t capacity,
      std::uint32_t credits,std::uint64_t end,std::uint64_t span,
      std::uint32_t* source_slots,std::uint32_t* source_total,std::uint8_t* scratch)
      :ring_(ring),capacity_(capacity),credits_(credits),end_(end),span_(span),
       source_slots_(source_slots),source_total_(source_total),scratch_(scratch) {
    if(!capacity || capacity>UINT32_MAX/(max_packets*40u))throw std::runtime_error("R68 workspace bound");
    try {
      const auto n=capacity*max_packets;
      cuda_check(cudaMalloc(&dense_,std::size_t(n)*sizeof(*dense_)),"R68 dense owned N40 workspace");
      cuda_check(cudaMalloc(&slots_,std::size_t(n)*4),"R68 dense identity slots");
      cuda_check(cudaMalloc(&map_,std::size_t(n)*4),"R68 inverse slot mapping");
      cuda_check(cudaMalloc(&verdicts_,n),"R68 dense verdict workspace");
      cuda_check(cudaMalloc(&total_,4),"R68 cohort total");
      cuda_check(cudaMalloc(&errors_,4),"R68 qualification errors");
      for(auto& e:phases_)cuda_check(cudaEventCreate(&e),"R68 shared cohort phase event");
      identity_slots<<<(n+255u)/256u,256u>>>(slots_,n);
      cuda_check(cudaGetLastError(),"R68 identity slots initialized");
    }catch(...){clean();throw;}
  }
  NativeOwnedQ0Cohort(const NativeOwnedQ0Cohort&)=delete;
  ~NativeOwnedQ0Cohort(){clean();}
  void clean()noexcept {
    // Exceptional exit still holds all source leases until queued readers stop.
    cudaStreamSynchronize(cudaStreamPerThread);
    while(cursor_<packets_.size()){try{ring_.give_back(*packets_[cursor_]);}catch(...){}++cursor_;}
    for(auto e:phases_)if(e)cudaEventDestroy(e);
    if(dense_)cudaFree(dense_);if(slots_)cudaFree(slots_);if(map_)cudaFree(map_);
    if(verdicts_)cudaFree(verdicts_);if(total_)cudaFree(total_);if(errors_)cudaFree(errors_);
    dense_=nullptr;slots_=map_=total_=errors_=nullptr;verdicts_=nullptr;phases_={};
  }
  bool pending()const{return cursor_<packets_.size();}
  Packet& take(std::uint64_t origin) {
    if(pending()) {
      if(packets_[cursor_]->origin!=origin)throw std::runtime_error("R68 wrong pending prefix");
      return *packets_[cursor_];
    }
    harvest();packets_.clear();cursor_=0;
    Plan plan(origin,end_,span_,capacity_);
    const auto maximum=group_size(origin,end_,span_,credits_,groups_==0);
    for(unsigned i=0;i<maximum;++i) {
      const auto next=origin+std::uint64_t(i)*span_;
      Packet* p=i==0?&ring_.take(next):ring_.try_take(next);
      if(!p)break; // Never wait to form a larger group while genuine work exists.
      packets_.push_back(p); // Retain before any metadata validation can throw.
      plan.append(p->slot,p->origin,p->receipt[0]);
    }
    const auto count=static_cast<unsigned>(packets_.size());
    if(!count)throw std::runtime_error("R95 no actual ready input");
    cuda_check(cudaEventRecord(phases_[0],cudaStreamPerThread),"R68 gather begin");
    for(unsigned i=0;i<count;++i) {
      auto& p=*packets_[i];prepare_source(p);
      cuda_check(cudaMemsetAsync(p.cohort_verdicts,0,capacity_,cudaStreamPerThread),"R68 clear packet verdict domain");
      const auto rows=p.receipt[0];
      gather_live<<<std::max(1u,(rows*40u+255u)/256u),256u>>>(p.candidates,source_slots_,source_total_,rows,capacity_,dense_+plan.offsets[i],map_+plan.offsets[i]);
      cuda_check(cudaGetLastError(),"R68 live N40 gather");
    }
    set_count<<<1,1>>>(total_,plan.total());cuda_check(cudaGetLastError(),"R68 exact cohort total");
    cuda_check(cudaEventRecord(phases_[1],cudaStreamPerThread),"R68 gathered cohort ready");
    for(auto* p:packets_)cuda_check(cudaEventRecord(p->prp_begin,cudaStreamPerThread),"R68 packet shared Q0 begin");
    if(plan.total())cuda_check(r294_dense_dispatch(dense_,verdicts_,slots_,total_,plan.total(),cudaStreamPerThread),"R68 unchanged native Q0 on dense cohort");
    for(auto* p:packets_)cuda_check(cudaEventRecord(p->prp_end,cudaStreamPerThread),"R68 packet shared Q0 end");
    cuda_check(cudaEventRecord(phases_[2],cudaStreamPerThread),"R68 exact cohort Q0 complete");
    for(unsigned i=0;i<count;++i)if(packets_[i]->receipt[0]) {
      scatter_live<<<(packets_[i]->receipt[0]+255u)/256u,256u>>>(verdicts_+plan.offsets[i],map_+plan.offsets[i],packets_[i]->cohort_verdicts,packets_[i]->receipt[0],capacity_);
      cuda_check(cudaGetLastError(),"R68 exact source verdict scatter");
    }
    cuda_check(cudaEventRecord(phases_[3],cudaStreamPerThread),"R68 scattered cohort complete");
    active_=true;++groups_;rows_+=plan.total();
    // A cohort becomes CPU-consumable only after all shared Q0/scatter readers
    // finish. The independent producer may keep filling other packet credits.
    harvest();
    if(count>1 && !qualified_) {
      harvest();const auto start=std::chrono::steady_clock::now();
      cuda_check(cudaMemsetAsync(errors_,0,4,cudaStreamPerThread),"R68 first full cohort comparison reset");
      for(auto* p:packets_) {
        prepare_source(*p);
        cuda_check(r294_dense_dispatch(p->candidates,scratch_,source_slots_,source_total_,capacity_,cudaStreamPerThread),"R68 first full cohort original packet oracle");
        compare_verdicts<<<(capacity_+255u)/256u,256u>>>(scratch_,p->cohort_verdicts,capacity_,errors_);
        cuda_check(cudaGetLastError(),"R68 complete old/cohort verdict comparison");
        verification_rows_+=p->receipt[0];
      }
      std::uint32_t errors=0;cuda_check(cudaMemcpy(&errors,errors_,4,cudaMemcpyDeviceToHost),"R68 full first-cohort comparison receipt");
      if(errors)throw std::runtime_error("R68 first full cohort disagrees with original packet Q0");
      verification_ms_+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();qualified_=true;
      std::cout<<"phase=r68_first_full_cohort_pass packets="<<count<<" diagnostic_retests="<<verification_rows_<<" all_original_slot_verdicts_equal=1 errors=0\n";
    }
    return *packets_[0];
  }
  void give_back(Packet& p) {
    if(!pending()||packets_[cursor_]!=&p)throw std::runtime_error("R68 foreign/duplicate/out-of-order return");
    ring_.give_back(p);++cursor_;
    if(!pending())harvest();
  }
  double prp_ms()const{return prp_ms_;}
  void finish() {
    if(pending())throw std::runtime_error("R68 incomplete cohort at terminal boundary");
    harvest();
    std::cout<<"phase=r68_owned_cohort_complete groups="<<groups_<<" actual_q0_rows="<<rows_<<" gather_gpu_ms="<<gather_ms_<<" q0_gpu_ms="<<prp_ms_<<" scatter_gpu_ms="<<scatter_ms_<<" diagnostic_retests="<<verification_rows_<<" first_full_cohort_verify_wall_ms="<<verification_ms_<<" old_calendar_span=268435456 producer_macros=64 errors=0 counters_scope=consumed_prefix_no_virtual_rows\n";
  }
};
}
