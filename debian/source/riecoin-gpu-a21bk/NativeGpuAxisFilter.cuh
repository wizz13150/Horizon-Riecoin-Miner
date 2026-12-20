#pragma once
#include "TileIncidenceKernels.cuh"
#include "NativeSparseRootGenerator.cuh"
#include "AxisStageTiming.cuh"
#include "NativeSparseFilter.cuh"
#include "PrimeAxis.cuh"
#include "LargePrimeAxisStrike.cuh"
#include <algorithm>
#include "PageEffort.hpp"
#include "PageDrainBatch.hpp"
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
namespace riecoin_r168 {
class GpuAxisFilter:public SparseFilter {
protected:
 riecoin_axis_timing::Sampler* current_timing_{};
 void axis_stage(riecoin_axis_timing::Edge edge){if(current_timing_)current_timing_->mark(edge);}
 static constexpr unsigned odd_capacity=1u<<22;
 unsigned *small_{},*roots_{},*bitmap_{},*prime_count_{},*large_{};
 u64* axis_primes_{};unsigned small_count_{};bool verify_{},full_axis_{};
 unsigned split_count_{},split_cutoff_{};unsigned long long*split_execution_{};
 bool incidence_mode_{};unsigned *next_roots_{},*incidence_words_{};
 std::vector<unsigned> large_host_;
 u64 checked_words_{},checked_primes_{};
 static bool full_axis_requested(){
  const char* p=std::getenv("ASTRA_R216_FULL_AXIS_PRIMES");
  if(!p||std::string(p)=="0")return false;
  if(std::string(p)=="1")return true;
  throw std::runtime_error("R216 full-axis flag must be canonical0/1");
 }
 static unsigned requested_split(){
  const char*v=std::getenv("ASTRA_R230_AXIS_SPLIT");if(!v||std::string(v)=="0")return 0;
  std::size_t used=0;const auto n=std::stoul(v,&used);
  if(used!=std::string(v).size()||std::to_string(n)!=v||n<31||n>360000)
   throw std::runtime_error("R230 axis split canonical0 or31..360000");
  return unsigned(n);
 }
 static bool requested_incidence(){
  const char*v=std::getenv("ASTRA_R240_AXIS_INCIDENCE");if(!v||std::string(v)=="0")return false;
  if(std::string(v)=="1")return true;
  throw std::runtime_error("R240 incidence canonical0/1");
 }
 void close_axis()noexcept{
  if(!healthy_)return;
  if(axis_primes_&&cudaStreamSynchronize(stream_)!=cudaSuccess){healthy_=false;return;}
  for(void* p:{static_cast<void*>(small_),static_cast<void*>(roots_),static_cast<void*>(bitmap_),
      static_cast<void*>(prime_count_),static_cast<void*>(axis_primes_),static_cast<void*>(large_),static_cast<void*>(split_execution_),static_cast<void*>(next_roots_),static_cast<void*>(incidence_words_)})
   if(p&&cudaFree(p)!=cudaSuccess){healthy_=false;return;}
  small_=nullptr;roots_=nullptr;bitmap_=nullptr;prime_count_=nullptr;axis_primes_=nullptr;large_=nullptr;split_execution_=nullptr;next_roots_=nullptr;incidence_words_=nullptr;
 }
 void verify_segment(u64 first,unsigned odds){
  const unsigned words=(odds+31)/32;unsigned count=0;
  std::vector<unsigned> actual_bits(words),expected_bits(words,~0u);
  ck(cudaMemcpyAsync(&count,prime_count_,4,cudaMemcpyDeviceToHost,stream_));
  ck(cudaMemcpyAsync(actual_bits.data(),bitmap_,std::size_t(words)*4,cudaMemcpyDeviceToHost,stream_));
  ck(cudaStreamSynchronize(stream_));
  if(count>odds)throw std::runtime_error("R168 GPU-prime count overflow");
  std::vector<u64> actual(count),expected;u64 guard[8]{};
  if(count)ck(cudaMemcpyAsync(actual.data(),axis_primes_,std::size_t(count)*8,cudaMemcpyDeviceToHost,stream_));
  ck(cudaMemcpyAsync(guard,axis_primes_+odd_capacity,sizeof(guard),cudaMemcpyDeviceToHost,stream_));
  ck(cudaStreamSynchronize(stream_));
  for(auto x:guard)if(x!=0xa5a5a5a5a5a5a5a5ull)throw std::runtime_error("R168 GPU-prime guard changed");
  const u64 last=first+2*(u64(odds)-1);primesieve::iterator it(first,last);
  if(!full_axis_&&last>u64(riecoin_r168_axis::maximum_small_prime)*riecoin_r168_axis::maximum_small_prime){
   // Unchanged OFF oracle: exact coarse survivors may include composites.
   std::fill(expected_bits.begin(),expected_bits.end(),0u);
   if(odds&31)expected_bits.back()=~((1u<<(odds&31))-1u);
   primesieve::iterator bases(3,riecoin_r168_axis::maximum_small_prime);
   for(auto p=bases.next_prime();p<=riecoin_r168_axis::maximum_small_prime;p=bases.next_prime()){
    u64 hit=((first+p-1)/p)*p;if(!(hit&1))hit+=p;
    for(;hit<=last;hit+=2*p){const auto bit=(hit-first)/2;expected_bits[std::size_t(bit>>5)]|=1u<<(bit&31);}
   }
   for(unsigned bit=0;bit<odds;++bit)if(!(expected_bits[bit>>5]&(1u<<(bit&31))))expected.push_back(first+2*u64(bit));
  }else{
   // ON oracle uses the independent primesieve iterator, not our new kernel.
   for(auto p=it.next_prime();p<=last;p=it.next_prime()){
    const auto index=(p-first)/2;expected_bits[std::size_t(index>>5)]&=~(1u<<(index&31));expected.push_back(p);
   }
  }
  std::sort(actual.begin(),actual.end());
  if(actual_bits!=expected_bits||actual!=expected)
   throw std::runtime_error("R168 complete GPU-prime bitmap/set oracle mismatch");
  checked_words_+=words;checked_primes_+=expected.size();
 }
 template<class Visitor>
 u64 visit_segments(const std::vector<DivisorRange>& ranges,Visitor visit,u64 lower_floor=8000000000ull,u64 upper_ceiling=128000000000ull,bool member_stage_markers=false){
  if(ranges.empty())throw std::runtime_error("R213 empty divisor ranges");
  u64 pages=0,cold_initializations=0;const bool hybrid=split_cutoff_!=0;
  const u64 budget_ms=riecoin_r213::parse_effort_ms(std::getenv("ASTRA_R213_AXIS_BUDGET_MS"));
  riecoin_r213::PageEffort effort(budget_ms);
  const unsigned drain_cadence=riecoin_r223_axis::PageDrainBatch::parse(std::getenv("ASTRA_R223_AXIS_BATCH_PAGES"));
  riecoin_r223_axis::PageDrainBatch drain_batch(drain_cadence);u64 effort_drains=0;
  if(hybrid&&(!budget_ms||!drain_cadence))throw std::runtime_error("R230 hybrid requires original budgeted checked drains");

  const auto effort_started=std::chrono::steady_clock::now();
  if(current_timing_)throw std::logic_error("axis timing nested owner");
  riecoin_axis_timing::Sampler profiling(stream_,healthy_,ranges.size(),member_stage_markers,budget_ms);
  if(hybrid&&profiling.enabled())throw std::runtime_error("R230 old stage sampler labels require original generator order");
  struct ClearTiming{riecoin_axis_timing::Sampler*& pointer;~ClearTiming(){pointer=nullptr;}}clear_timing{current_timing_};
  current_timing_=profiling.enabled()?&profiling:nullptr;
  u64 attained_high=0,requested_high=0,band_low=0,band_high=0,last_page_high=0;unsigned completed_ranges=0;
  for(const auto& r:ranges)requested_high=std::max(requested_high,r.high_inclusive);
  const auto elapsed_ms=[&](){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-effort_started).count();};
  const auto finish_batch=[&](){return drain_batch.finish(effort,
    [&](){ck(cudaStreamSynchronize(stream_));++effort_drains;profiling.after_original_checked_drain();},elapsed_ms);};
  const auto report_effort=[&](bool stopped){
   if(hybrid){
    unsigned long long actual[2]{};
    ck(cudaMemcpyAsync(actual,split_execution_,sizeof(actual),cudaMemcpyDeviceToHost,stream_));
    ck(cudaStreamSynchronize(stream_));
    if(actual[0]!=pages||actual[1]!=pages*u64(small_count_-split_count_))
     throw std::runtime_error("R230 hybrid actual step execution conservation");
    std::cout<<(incidence_mode_?"phase=r240_tile_incidence_closed cutoff=":"phase=r230_horizontal_generator_closed cutoff=")<<split_cutoff_<<" split_primes="<<split_count_
     <<" tail_primes="<<(small_count_-split_count_)<<(incidence_mode_?" producer_kernels=":" actual_step_kernels=")<<actual[0]
     <<" actual_tail_prime_visits="<<actual[1]<<" completed_pages="<<pages
     <<" cold_initializations_queued="<<cold_initializations
     <<" original_bitmap_prime_set_oracle_retained=1 original_N40_Euler_GMP_retained=1 all_costs_in_native_wall=1\n";
   }
   profiling.report();
   if(budget_ms)std::cout<<"phase=r223_axis_drain cadence="<<drain_cadence
     <<" successful_effort_drains="<<effort_drains<<" all_queued_completed_pages_charged=1\n";

   if(budget_ms)std::cout<<"phase=r213_axis_effort budget_ms="<<budget_ms<<" actual_wall_ms="<<elapsed_ms()
    <<" attained_divisor_high="<<attained_high<<" requested_divisor_high="<<requested_high
    <<" last_completed_page_high="<<last_page_high<<" current_band_low="<<band_low<<" current_band_high="<<band_high
    <<" completed_ranges="<<completed_ranges<<" requested_ranges="<<ranges.size()
    <<" completed_pages="<<pages<<" effort_exhausted="<<(stopped?1:0)
    <<" unknowns_use_original_Euler=1 all_input_rows_preserved=1 physical_R_requires_actual_Euler=1\n";
  };
  if(lower_floor<1000000000ull||lower_floor>8000000000ull)throw std::runtime_error("R212 prime floor");
  if(upper_ceiling>16000000000000ull)throw std::runtime_error("R213 divisor ceiling");
  for(std::size_t i=0;i<ranges.size();++i){const auto& r=ranges[i];
    if(r.low_exclusive<lower_floor||r.low_exclusive>=r.high_inclusive||r.high_inclusive>upper_ceiling)throw std::runtime_error("R213 divisor interval");
    for(std::size_t j=0;j<i;++j)if(std::max(r.low_exclusive,ranges[j].low_exclusive)<std::min(r.high_inclusive,ranges[j].high_inclusive))throw std::runtime_error("R213 overlapping divisor intervals");}
  if(hybrid)ck(cudaMemsetAsync(split_execution_,0,2*sizeof(unsigned long long),stream_));
  for(const auto& range:ranges){
   bool cold=true;
   if(range.low_exclusive>=range.high_inclusive||range.high_inclusive>upper_ceiling)
    throw std::runtime_error("R168 divisor axis interval refusal");
   band_low=range.low_exclusive;band_high=range.high_inclusive;effort.begin_range((band_low+1)|1ull);
   for(u64 first=(range.low_exclusive+1)|1ull;first<=range.high_inclusive;){
    const u64 available=(range.high_inclusive-first)/2+1;
    const unsigned odds=unsigned(available<odd_capacity?available:odd_capacity);
    profiling.begin_page(first,odds,unsigned(&range-ranges.data()));
    ck(cudaMemsetAsync(prime_count_,0,4,stream_));
    if(!hybrid||cold){
     riecoin_r168_axis::roots<<<grid(small_count_),256,0,stream_>>>(small_,small_count_,first,roots_,error_);
     ck(cudaGetLastError());if(hybrid)++cold_initializations;
    }
    profiling.mark(riecoin_axis_timing::Edge::Roots);
    if(incidence_mode_){
     riecoin_tile_incidence_gpu::prepare<<<grid(small_count_),256,0,stream_>>>(
       small_,roots_,next_roots_,small_count_,split_count_,odds,incidence_words_,error_,split_execution_);
     ck(cudaGetLastError());
     riecoin_tile_incidence_gpu::sieve<<<(odds+riecoin_r168_axis::tile_odds-1)/riecoin_r168_axis::tile_odds,256,0,stream_>>>(
       small_,roots_,small_count_,split_count_,incidence_words_,odds,bitmap_,error_);
     ck(cudaGetLastError());
     // Both launches captured their immutable source pointer on this original
     // stream. The next producer cannot run until this consumer has finished.
     std::swap(roots_,next_roots_);cold=false;
    }else{
    riecoin_r168_axis::sieve_tiles<<<(odds+riecoin_r168_axis::tile_odds-1)/riecoin_r168_axis::tile_odds,256,0,stream_>>>(
      small_,roots_,hybrid?split_count_:small_count_,odds,bitmap_,error_);ck(cudaGetLastError());profiling.mark(riecoin_axis_timing::Edge::Sieve);
    if(hybrid){
     riecoin_sparse_root::step_counted<<<grid(small_count_),256,0,stream_>>>(small_,roots_,small_count_,split_count_,first,odds,bitmap_,error_,split_execution_);
     ck(cudaGetLastError());cold=false;
    }
    }
    const u64 last=first+2*(u64(odds)-1);
    if(full_axis_&&last>129600000000ull){
     u64 limit=u64(std::sqrt(double(last)));
     while((limit+1)*(limit+1)<=last)++limit;
     while(limit*limit>last)--limit;
     if(limit>riecoin_r216_axis::maximum_prime)throw std::runtime_error("R216 square-root licence");
     const auto active=unsigned(std::upper_bound(large_host_.begin(),large_host_.end(),unsigned(limit))-large_host_.begin());
     if(active){
      riecoin_r216_axis::strike_large<<<grid(active),256,0,stream_>>>(large_,active,first,odds,bitmap_,error_);
      ck(cudaGetLastError());
     }
    }
    profiling.mark(riecoin_axis_timing::Edge::LargeSieve);
    riecoin_r168_axis::pack<<<grid((odds+31)/32),256,0,stream_>>>(
      bitmap_,odds,first,axis_primes_,prime_count_,odds,error_);ck(cudaGetLastError());
    profiling.mark(riecoin_axis_timing::Edge::Pack);
    visit(odds);
    if(verify_)verify_segment(first,odds);
    ++pages;last_page_high=first+2*(u64(odds)-1);attained_high=std::max(attained_high,last_page_high);first+=u64(odds)*2;
    if(budget_ms){
      drain_batch.append(first-u64(odds)*2,odds);
      if((drain_batch.full()||first>range.high_inclusive)&&finish_batch()){
        report_effort(true);return pages;
      }
    }
   }
   ++completed_ranges;
  }
  report_effort(false);return pages;
 }
public:
 GpuAxisFilter(const u64* factors,u64 count,Domain domain,cudaStream_t stream,bool qualification)
  :SparseFilter(factors,count,domain,stream),verify_(qualification),full_axis_(full_axis_requested()){
  if(!count_)return;
  try{
   std::vector<unsigned> small;primesieve::iterator it(3,riecoin_r168_axis::maximum_small_prime);
   for(auto p=it.next_prime();p<=riecoin_r168_axis::maximum_small_prime;p=it.next_prime())small.push_back(unsigned(p));
   const unsigned prefix[]={3,5,7,11,13,17,19,23,29,31};
   if(small.size()<10||!std::equal(prefix,prefix+10,small.begin()))
    throw std::runtime_error("R168 smallprime presieve licence mismatch");
   small_count_=unsigned(small.size());split_cutoff_=requested_split();incidence_mode_=requested_incidence();
   if(incidence_mode_&&!split_cutoff_)throw std::runtime_error("R240 incidence requires explicit horizontal split");
   if(split_cutoff_){
    split_count_=unsigned(std::upper_bound(small.begin(),small.end(),split_cutoff_)-small.begin());
    if(split_count_<10||split_count_>small_count_)throw std::runtime_error("R230 hybrid sorted-prime prefix licence");
    alloc(split_execution_,2);ck(cudaMemsetAsync(split_execution_,0,2*sizeof(unsigned long long),stream_));
   }
   if(incidence_mode_){
    const unsigned groups=(small_count_-split_count_+31)/32;
    if(!groups)throw std::runtime_error("R240 incidence requires nonempty prime tail");
    alloc(next_roots_,small_count_);alloc(incidence_words_,u64(128)*groups);
    std::cout<<"phase=r240_tile_incidence enabled=1 groups="<<groups<<" tiles_capacity=128"
      <<" extra_GPU_bytes="<<(u64(small_count_)*4+u64(128)*groups*4)
      <<" immutable_current_roots=1 separate_next_roots=1 no_global_per_hit_atomics=1"
      <<" original_stream_order=1 all_costs_in_native_wall=1\n";
   }
   std::cout<<"phase=r230_horizontal_generator enabled="<<(split_cutoff_!=0)<<" cutoff="<<split_cutoff_
    <<" split_primes="<<split_count_<<" total_base_primes="<<small_count_
    <<" extra_GPU_bytes="<<(split_cutoff_?16:0)<<" original_OFF_and_large_sieve_retained=1\n";
   alloc(small_,small_count_);alloc(roots_,small_count_);alloc(bitmap_,(odd_capacity+31)/32);
   alloc(prime_count_,1);alloc(axis_primes_,u64(odd_capacity)+8);
   ck(cudaMemcpyAsync(small_,small.data(),small.size()*4,cudaMemcpyHostToDevice,stream_));
   ck(cudaMemsetAsync(axis_primes_,0xa5,(u64(odd_capacity)+8)*8,stream_));
   if(full_axis_){
    primesieve::iterator large_it(riecoin_r168_axis::maximum_small_prime+1,riecoin_r216_axis::maximum_prime);
    for(auto p=large_it.next_prime();p<=riecoin_r216_axis::maximum_prime;p=large_it.next_prime())large_host_.push_back(unsigned(p));
    if(large_host_.empty()||large_host_.front()<=360000||large_host_.back()>4000000||!std::is_sorted(large_host_.begin(),large_host_.end()))
     throw std::runtime_error("R216 large-prime table licence");
    alloc(large_,large_host_.size());
    ck(cudaMemcpyAsync(large_,large_host_.data(),large_host_.size()*4,cudaMemcpyHostToDevice,stream_));
    std::cout<<"phase=r216_full_axis_primes enabled=1 maximum_base=4000000 large_bases="<<large_host_.size()
     <<" extra_GPU_bytes="<<large_host_.size()*4<<" cost_in_native_wall=1 no_candidate_verdict=1\n";
   }
   ck(cudaStreamSynchronize(stream_));
  }catch(...){close_axis();throw;}
 }
 ~GpuAxisFilter(){close_axis();}
 FilterResult run(const std::vector<DivisorRange>& ranges,
   const std::uint32_t* Bglobal,unsigned bw,const std::uint32_t* P,unsigned pw){
  FilterResult out;out.input_rows=count_;out.witnesses.resize(std::size_t(count_));
  if(!count_)return out;
  out.pages=visit_segments(ranges,[&](unsigned odds){
    riecoin_r168_axis::prepare_and_strike<<<512,256,0,stream_>>>(axis_primes_,prime_count_,odds,
      Bglobal,bw,P,pw,factors_,count_,bits_,blocks_-1,seed_,domain_,stamp_,proposed_,error_,stats_+2);
    ck(cudaGetLastError());
  });
  accept_pooled_witnesses<<<grid(count_),256,0,stream_>>>(Bglobal,bw,P,pw,factors_,proposed_,count_,
    domain_,stamp_,composite_,stats_,stats_+1,error_);ck(cudaGetLastError());
  unsigned error=0;unsigned long long stats[4]{};
  ck(cudaMemcpyAsync(out.witnesses.data(),proposed_,count_*8,cudaMemcpyDeviceToHost,stream_));
  ck(cudaMemcpyAsync(&error,error_,4,cudaMemcpyDeviceToHost,stream_));
  ck(cudaMemcpyAsync(stats,stats_,32,cudaMemcpyDeviceToHost,stream_));
  ck(cudaStreamSynchronize(stream_));
  if(error)throw std::runtime_error("R168 GPU divisor-axis status="+std::to_string(error));
  u64 observed=0;for(auto p:out.witnesses)observed+=p!=0;
  if(observed!=stats[1]||stats[0]!=stats[1]||observed>count_||out.pages!=stats[3])
   throw std::runtime_error("R168 GPU divisor-axis conservation mismatch");
  out.physical_divisions=stats[0];out.certified=stats[1];out.primes_prepared=stats[2];return out;
 }
 u64 oracle_words()const{return checked_words_;}
 u64 oracle_primes()const{return checked_primes_;}
};
} // namespace riecoin_r168
