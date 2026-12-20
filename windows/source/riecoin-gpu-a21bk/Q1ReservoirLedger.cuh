#pragma once
// SOURCE ONLY. New representation verifier, NOT an assertion that the old
// per-bank Append/Drain transition history occurred. The compatibility view
// is published only after all v2 physical conservation relations are checked.
#include "Q1FactorReservoir.cuh"
#include "DeviceTailLedger.cuh"

namespace m183_q1_reservoir {
// Only after producer/calc/export joins, with all admitted frames consumed.
// No PRP/counter is changed. The suffix was NEVER admitted or counted.
__global__ void close_admitted_prefix(State* p,std::uint64_t first,
    std::uint64_t licensed_end,std::uint64_t prefix_end,std::uint64_t frames){
 if(blockIdx.x||threadIdx.x)return;
 if(!healthy(p))return;
 if(p->first!=first||p->end!=licensed_end||first>=prefix_end||prefix_end>=licensed_end||
    !frames||p->frames!=frames||p->next_frame!=prefix_end||p->copy_count||p->prepared_count){fail(p,BadOrder);return;}
 p->end=prefix_end;
}
enum class DrainSelection : unsigned { BeforeQ1=0, Threshold=1, Always=2 };
__global__ void prepare_optional_drain(State* p,m157_device_tail::State* scratch,
    const unsigned* queue_count,unsigned capacity,unsigned threshold,
    DrainSelection mode) {
  if(blockIdx.x||threadIdx.x)return;
  scratch->drain_count=0u;scratch->drain_prps=0u;
  if(!healthy(p))return;
  if(scratch->error||!queue_count||capacity!=p->input_capacity||
      !threshold||threshold>capacity){fail(p,BadBinding);return;}
  const unsigned n=*queue_count;
  if(n>capacity){fail(p,BadCount);return;}
  scratch->append_before=n; // real queue snapshot for post-drain validation
  const bool take=mode==DrainSelection::Always ||
      (mode==DrainSelection::BeforeQ1&&p->prepared_count!=0u) ||
      (mode==DrainSelection::Threshold&&n>=threshold);
  if(take){scratch->drain_count=n;scratch->drain_prps=5u*n;}
}
__global__ void commit_optional_drain(State* p,m157_device_tail::State* scratch,
    const unsigned* queue_count) {
  if(blockIdx.x||threadIdx.x||!healthy(p))return;
  if(scratch->error||!queue_count){fail(p,BadBinding);return;}
  const unsigned expected=scratch->drain_count?0u:scratch->append_before;
  if(*queue_count!=expected){fail(p,BadCount);return;}
  const auto after=p->optional_drained+scratch->drain_count;
  if(after<p->optional_drained||after>p->selected){fail(p,BadCount);return;}
  p->optional_drained=after;
}
__global__ void prepare_pooled_append(State* p,m157_device_tail::State* scratch,
    const unsigned* queue_count) {
  if(blockIdx.x||threadIdx.x||!healthy(p))return;
  if(scratch->error||!queue_count){fail(p,BadBinding);return;}
  const auto before=*queue_count;
  if(before>p->input_capacity||(p->prepared_count&&before!=0u)) {
    fail(p,BadCount);return;
  }
  scratch->append_before=before;scratch->append_count=p->prepared_count;
}
// Real inputs: independent Q0 selector total, counted exact Q1 and all FIVE
// optional counters, real observed Q1 pass counter, real queue.count, and the
// v2 owned-reservoir state. No reference result, expected prime count or CPU
// performance number is injected into this constructor.
__global__ void verify_and_project_terminal(State* p,
    m157_device_tail::State* compatibility,const std::uint64_t* independent_q0,
    const unsigned long long* tested,const unsigned long long* q1_passed,
    const unsigned* queue_count,std::uint64_t expected_frames,
    unsigned optional_threshold,const unsigned long long* skipped=nullptr,
    const unsigned long long* quorum=nullptr) {
  if(blockIdx.x||threadIdx.x)return;
  bool ok=healthy(p)&&compatibility->error==0u&&independent_q0&&tested&&
    q1_passed&&queue_count&&expected_frames&&optional_threshold&&bool(skipped)==bool(quorum);
  if(ok) {
    ok=p->pending==0u&&p->prepared_count==0u&&p->copy_count==0u&&
      p->next_frame==p->end&&p->frames==expected_frames&&
      p->selected==p->consumed&&p->selected==*independent_q0&&
      tested[0]<=p->consumed&&(skipped?skipped[0]:0ull)==p->consumed-tested[0]&&p->optional_drained==*q1_passed&&
      *queue_count==0u;
    for(unsigned i=1;ok&&i<6;++i){
      ok=tested[i]<=p->optional_drained;
      if(ok){const auto absent=p->optional_drained-tested[i];const auto certified=skipped?skipped[i]:0ull;
        ok=certified<=absent&&(quorum?*quorum:0ull)==absent-certified;}
    }
  }
  if(!ok) {
    fail(p,Unsealed);
    compatibility->error|=Unsealed;
    compatibility->phase=m157_device_tail::Phase::Poisoned;
    return;
  }
  // Typed compatibility POSTCONDITIONS, explicitly derived from v2 above;
  // legacy initialize/begin_append/commit_append were NOT executed here.
  m157_device_tail::State view{};
  view.job_epoch=p->job;view.first=p->first;view.end=p->end;
  view.cursor=p->next_frame;view.next_sequence=p->frames+1u;
  view.entered=p->consumed;view.accepted=*q1_passed;
  view.drained=p->optional_drained;view.completed_frames=p->frames;
  view.capacity=p->input_capacity;view.threshold=optional_threshold;
  view.phase=m157_device_tail::Phase::Closed;
  *compatibility=view;
}
} // namespace m183_q1_reservoir
