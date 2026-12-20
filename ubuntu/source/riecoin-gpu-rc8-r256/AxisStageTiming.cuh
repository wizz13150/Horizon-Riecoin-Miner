#pragma once
#include "AxisStageSamplePlan.hpp"
#ifndef RIECOIN_AXIS_TIMING_CPU_TEST
#include <cuda_runtime.h>
#endif
#include <array>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace riecoin_axis_timing {
// Diagnostic stream-timeline samples, NOT exclusive kernel execution time.
// Other streams may run between events; do not extrapolate full-axis time.
// https://docs.nvidia.com/cuda/archive/12.8.0/cuda-runtime-api/group__CUDART__EVENT.html
class Sampler{
 struct Stats{std::uint64_t pages{},samples{},odds{},first{},last{};std::array<double,6> ms{};};
 bool enabled_{};bool& healthy_;cudaStream_t stream_;Plan plan_;
 std::array<cudaEvent_t,edge_count> events_{};std::vector<Stats> stats_;
 void ck(cudaError_t e){if(e!=cudaSuccess){healthy_=false;throw std::runtime_error(std::string("axis timing CUDA: ")+cudaGetErrorString(e));}}
public:
 static bool requested(){
  const char* value=std::getenv("ASTRA_R230_AXIS_STAGE_TIMING");
  if(!value||std::string(value)=="0")return false;
  if(std::string(value)=="1")return true;
  throw std::runtime_error("axis timing flag canonical0/1");
 }
 Sampler(cudaStream_t stream,bool& healthy,std::size_t ranges,bool member_markers,std::uint64_t budget_ms)
  :enabled_(requested()),healthy_(healthy),stream_(stream){
  if(!enabled_)return;
  const char* fused=std::getenv("ASTRA_R230_FUSED_AXIS");
  if(!member_markers||!budget_ms||!ranges||ranges>64||!healthy_||
     (fused&&std::string(fused)!="0"))
   throw std::runtime_error("axis timing requires split member path/existing budgeted drains/healthy context");
  stats_.resize(ranges);
  for(auto& event:events_)ck(cudaEventCreate(&event));
 }
 ~Sampler()noexcept{
  if(!enabled_||!healthy_)return;
  // Normal productive path has already consumed at the ORIGINAL checked
  // batch drain. Only exceptional/incomplete unwinding may need a drain here.
  if(plan_.pending()&&cudaStreamSynchronize(stream_)!=cudaSuccess){healthy_=false;return;}
  for(auto event:events_)if(event&&cudaEventDestroy(event)!=cudaSuccess){healthy_=false;return;}
 }
 Sampler(const Sampler&)=delete;Sampler&operator=(const Sampler&)=delete;
 bool enabled()const{return enabled_;}
 void begin_page(std::uint64_t first,unsigned odds,unsigned range){
  if(!enabled_)return;
  if(range>=stats_.size())throw std::logic_error("axis timing range index");
  ++stats_[range].pages;
  if(plan_.begin_page(first,odds,range))mark(Edge::Begin);
 }
 void mark(Edge edge){
  if(enabled_&&plan_.mark(edge))ck(cudaEventRecord(events_[unsigned(edge)],stream_));
 }
 void after_original_checked_drain(){
  if(!enabled_||!plan_.pending())return;
  if(!plan_.complete())throw std::logic_error("axis timing missing boundary");
  // Elapsed-time calls are valid only after the original successful stream
  // drain and all seven recorded edges. Never re-record a pending sample.
  std::array<float,6> durations{};
  for(unsigned i=0;i<6;++i){ck(cudaEventElapsedTime(&durations[i],events_[i],events_[i+1]));
   if(!std::isfinite(durations[i])||durations[i]<0)throw std::runtime_error("axis timing invalid duration");}
  const auto sample=plan_.sample();auto& stats=stats_.at(sample.range);
  if(!stats.samples)stats.first=sample.first;stats.last=sample.last;
  ++stats.samples;stats.odds+=sample.odds;
  for(unsigned i=0;i<6;++i)stats.ms[i]+=durations[i];
  plan_.retire_completed_sample();
 }
 void report()const{
  if(!enabled_)return;
  if(plan_.pending()||!plan_.samples())throw std::logic_error("axis timing report without completed samples");
  static const char* labels[6]={"reset_roots_ms","sieve_ms","large_sieve_ms","pack_ms","prepare_ms","strike_ms"};
  for(std::size_t r=0;r<stats_.size();++r){const auto& s=stats_[r];if(!s.pages)continue;
   if(!s.samples)throw std::logic_error("axis timing populated range lacks sample");
   std::ostringstream line;line<<std::setprecision(9)<<"phase=r230_axis_stage_sample range="<<r
    <<" total_pages="<<s.pages<<" sampled_pages="<<s.samples<<" sampled_odds="<<s.odds
    <<" sample_first="<<s.first<<" sample_last="<<s.last;
   for(unsigned i=0;i<6;++i)line<<' '<<labels[i]<<'='<<s.ms[i];
   line<<" stream_timeline_not_exclusive_kernel_time=1 full_axis_extrapolated=0 original_drains_only=1 original_arithmetic_unchanged=1\n";
   std::cout<<line.str();
  }
 }
};
}
