#pragma once
#include "NativeRankedTileOwner.cuh"
#include "FusedWideMemberProposal.cuh"
#include "NativeExactTileOwner.cuh"
#include "NativeGpuAxisFilter.cuh"
#include "SparseMemberProposal.cuh"
#include "SharedMemberPrimeAxis.cuh"
#include "WideMemberProposal.cuh"
#include "SharedConstellationStrike.cuh"
#include "BloomFirstConstellationStrike.cuh"
#include "WideMemberColdVectors.cuh"
#include "HostQuotientCoordinates.hpp"
#include <array>
namespace riecoin_r168_members {
struct ProposedMembers {
 std::vector<u64> q0;std::vector<riecoin_r213::WideWitness> optional;
 u64 input_rows{},primes_prepared{},pages{},optional_unknown{};
 // These are proposals, NOT certificates before actual N40 verification.
};
struct SharedMembersResult {std::vector<ProposedMembers> pools;u64 unique_preparations{},pool_visits{},pages{};};
class MemberAxisFilter:public riecoin_r168::GpuAxisFilter {
 static u64 checked_count(u64 n,const Binding& b){
  if(!valid(b)||n>(u64(1)<<25))throw std::runtime_error("R168 member pool binding/bound");
  return n;
 }
 Binding binding_{};Binding* binding_device_{};
 riecoin_r254_bloom::Coverage* bloom_coverage_{};unsigned long long* bloom_coverage_counts_{};
 riecoin_exact_tile::NativeOwner exact_index_;
 riecoin_ranked_tile::NativeOwner ranked_index_;
 unsigned *seen_{},*optional_count_{};
 riecoin_r213::WideWitness* optional_{};unsigned optional_capacity_{};
 void close_members()noexcept{
  if(!healthy_)return;
  if(stream_&&cudaStreamSynchronize(stream_)!=cudaSuccess){healthy_=false;return;}
  for(void* p:{static_cast<void*>(binding_device_),static_cast<void*>(seen_),
      static_cast<void*>(optional_count_),static_cast<void*>(optional_),static_cast<void*>(bloom_coverage_),static_cast<void*>(bloom_coverage_counts_)})
   if(p&&cudaFree(p)!=cudaSuccess){healthy_=false;return;}
  binding_device_=nullptr;seen_=nullptr;optional_count_=nullptr;optional_=nullptr;bloom_coverage_=nullptr;bloom_coverage_counts_=nullptr;
 }
public:
 MemberAxisFilter(const u64* factors,u64 n,Binding b,cudaStream_t stream,
   bool qualification,u64 optional_queue_budget)
  :GpuAxisFilter(factors,checked_count(n,b),b.domain,stream,qualification),binding_(b){
  // Existing dense Q0 proposals are kept. Optional storage is bounded and
  // may conservatively saturate; it CANNOT consume Q0's reserved capacity.
  // Caller must charge seen4B/row, queue<=budget and ALL other native memory.
  optional_capacity_=unsigned(std::min<u64>(6*n,optional_queue_budget/sizeof(riecoin_r213::WideWitness)));
  if(!count_)return;
  try{
   alloc(binding_device_,1);alloc(seen_,count_);alloc(optional_count_,1);
   if(optional_capacity_)alloc(optional_,optional_capacity_);
   ck(cudaMemsetAsync(seen_,0,count_*4,stream_));
   ck(cudaMemsetAsync(optional_count_,0,4,stream_));
   ck(cudaMemcpyAsync(binding_device_,&binding_,sizeof(binding_),cudaMemcpyHostToDevice,stream_));
   exact_index_.build(factors_,count_,domain_,stamp_,stream_,healthy_);
   ranked_index_.build(exact_index_.view(),exact_index_.live_generation(),exact_index_.canonical_groups(),exact_index_.ready(),stream_,healthy_);
  }catch(...){close_members();throw;}
 }
 ~MemberAxisFilter(){close_members();}
 static SharedMembersResult run_many(const std::vector<MemberAxisFilter*>& pools,
   const std::vector<riecoin_r168::DivisorRange>& ranges,const std::uint32_t* B,unsigned bw,
   const std::uint32_t* P,unsigned pw){
  if(pools.empty()||pools.size()>4)throw std::runtime_error("R212 member pool count");
  SharedMembersResult out;out.pools.resize(pools.size());MemberAxisFilter* lead=nullptr;unsigned first=0;
  for(unsigned k=0;k<pools.size();++k){auto* v=pools[k];
   if(!v)throw std::runtime_error("R212 null pool");out.pools[k].input_rows=v->count_;
   if(v->count_&&!lead){lead=v;first=k;}
  }
  if(!lead)return out;
  auto& owner=*lead;
  const char* fast_requested=std::getenv("ASTRA_R223_FAST_AXIS");
  const bool fast_axis=fast_requested&&std::string(fast_requested)=="1";
  if(fast_requested&&std::string(fast_requested)!="0"&&!fast_axis)
    throw std::runtime_error("R223 fast-axis flag must be canonical0/1");
  const char* batched_requested=std::getenv("ASTRA_R223_BATCHED_INVERSE");
  const bool batched_inverse=batched_requested&&std::string(batched_requested)=="1";
  if(batched_requested&&std::string(batched_requested)!="0"&&!batched_inverse)
    throw std::runtime_error("R223 batched inverse flag must be canonical0/1");
  if(batched_inverse&&!fast_axis)throw std::runtime_error("R223 batched inverse requires fast axis");
  std::cout<<"phase=r223_batched_inverse enabled="<<batched_inverse
    <<" original_prepare_retained=1 exact_low20_lifting=1 original_N40_reference=1\n";
  const char* recover_requested=std::getenv("ASTRA_R223_RECOVER_Q01");
  const bool recover_q01=recover_requested&&std::string(recover_requested)=="1";
  if(recover_requested&&std::string(recover_requested)!="0"&&!recover_q01)
    throw std::runtime_error("R223 Q01 recovery flag must be canonical0/1");
  if(recover_q01&&!fast_axis)throw std::runtime_error("R223 Q01 recovery requires the qualified fast axis");
  std::cout<<"phase=r223_q01_lowband enabled="<<recover_q01
    <<" skip_mandatory_below8B="<<(!recover_q01)<<" proposal_only=1 original_N40_reference=1\n";
  const char* high32_requested=std::getenv("ASTRA_R223_HIGH32_REDUCER");
  const bool high32_reducer=high32_requested&&std::string(high32_requested)=="1";
  if(high32_requested&&std::string(high32_requested)!="0"&&!high32_reducer)
    throw std::runtime_error("R223 high32 reducer flag must be canonical0/1");
  if(high32_reducer&&(!fast_axis||!batched_inverse||recover_q01))
    throw std::runtime_error("R223 high32 requires measured batched inverse and no Q01 recovery");
  std::cout<<"phase=r223_high32_reducer enabled="<<high32_reducer
    <<" exact_two_corrections=1 small_divisor_original_fallback=1 original_N40_reference=1\n";
  const char* quotient_requested=std::getenv("ASTRA_R223_QUOTIENT_BASE");
  const bool quotient_base=quotient_requested&&std::string(quotient_requested)=="1";
  if(quotient_requested&&std::string(quotient_requested)!="0"&&!quotient_base)
    throw std::runtime_error("R223 quotient flag must be canonical0/1");
  if(quotient_base&&(!fast_axis||!batched_inverse||recover_q01))
    throw std::runtime_error("R223 quotient requires measured inverse/fast axis/no Q01 recovery");
  std::cout<<"phase=r223_fast_axis enabled="<<fast_axis
    <<" adaptive_Horner=1 bounded_offset_product=1 original_binary_inverse="<<(!batched_inverse)<<" original_N40_verifier=1\n";

  const char* scaled_requested=std::getenv("ASTRA_R227_SCALED_RECIPROCAL");
  const bool scaled_requested_on=scaled_requested&&std::string(scaled_requested)=="1";
  if(scaled_requested&&std::string(scaled_requested)!="0"&&!scaled_requested_on)
    throw std::runtime_error("R227 scaled reciprocal flag must be canonical0/1");
  if(scaled_requested_on&&(!quotient_base||!high32_reducer||!batched_inverse||!fast_axis||recover_q01))
    throw std::runtime_error("R227 scaled requires qualified quotient/high32/batched path");
  for(auto* v:pools)if(v->stream_!=owner.stream_||v->verify_!=owner.verify_||
      !riecoin_r168_shared_members::compatible_shape(owner.binding_,v->binding_))
    throw std::runtime_error("R212 shared member ownership/stream/shape");
  if(riecoin_exact_tile::NativeOwner::requested()&&(!fast_axis||!high32_reducer||recover_q01))
   throw std::runtime_error("R225 exact index requires measured high32/fast axis without Q01 recovery");
  const char* fused_value=std::getenv("ASTRA_R230_FUSED_AXIS");
  const bool fused_requested=fused_value&&std::string(fused_value)=="1";
  if(fused_value&&std::string(fused_value)!="0"&&!fused_requested)
   throw std::runtime_error("R230 fused axis flag must be canonical0/1");
  if(fused_requested&&(pools.size()!=1||!scaled_requested_on||!owner.exact_index_.ready()||recover_q01))
   throw std::runtime_error("R230 fused axis requires one pool/scaled/exact index/no Q01 recovery");
  const bool ranked_requested=riecoin_ranked_tile::NativeOwner::requested();
  if(ranked_requested&&(!fast_axis||!high32_reducer||recover_q01||fused_requested))
   throw std::runtime_error("R230 ranked path requires original split high32/exact path");
  for(auto*v:pools)if(ranked_requested&&v->count_&&!v->ranked_index_.ready())
   throw std::runtime_error("R230 ranked requested without actual complete publication");
  const char* presence_value=std::getenv("ASTRA_R230_PRESENCE_ONLY");
  const bool presence_requested=presence_value&&std::string(presence_value)=="1";
  if(presence_value&&std::string(presence_value)!="0"&&!presence_requested)
   throw std::runtime_error("R230 presence flag must be canonical0/1");
  if(presence_requested&&!ranked_requested)
   throw std::runtime_error("R230 presence requires actual verified directory publication");
   const char* shared_shift_value=std::getenv("ASTRA_R240_SHARED_SHIFTS");
   const bool shared_shift_requested=shared_shift_value&&std::string(shared_shift_value)=="1";
   if(shared_shift_value&&std::string(shared_shift_value)!="0"&&!shared_shift_requested)
    throw std::runtime_error("R240 shared-shift flag must be canonical0/1");
   const bool shared_shift_effective=shared_shift_requested&&riecoin_r240_shift::supported(owner.binding_.offsets);
   if(shared_shift_effective&&(!high32_reducer||fused_requested||recover_q01||ranked_requested||presence_requested))
    throw std::runtime_error("R240 shared shifts require original split high32 exact-index path");
   for(auto*v:pools)if(shared_shift_effective&&v->count_&&!v->exact_index_.ready())
    throw std::runtime_error("R240 shared shifts require actual exact-index publication");
   std::cout<<"phase=r240_shared_shifts requested="<<shared_shift_requested
    <<" effective="<<shared_shift_effective<<" default_OFF=1 generic_pattern_fallback=1"
    <<" original_N40_Euler_GMP_retained=1 full_cost_in_native_wall=1\n";
   const char* bloom_first_value=std::getenv("ASTRA_R254_BLOOM_FIRST");
   const bool bloom_first=bloom_first_value&&std::string(bloom_first_value)=="1";
   if(bloom_first_value&&std::string(bloom_first_value)!="0"&&!bloom_first)
    throw std::runtime_error("R254 Bloom-first flag must be canonical0/1");
   if(bloom_first&&(!high32_reducer||fused_requested||recover_q01||ranked_requested||presence_requested))
    throw std::runtime_error("R254 Bloom-first requires original split high32 exact-index path");
   for(auto*v:pools)if(bloom_first&&v->count_&&!v->exact_index_.ready())
    throw std::runtime_error("R254 Bloom-first requires actual index publication");
   std::cout<<"phase=r254_bloom_first enabled="<<bloom_first
    <<" default_OFF=1 existing_Bloom_reused=1 new_large_filter_bytes=0"
    <<" audit_then_finalize_then_consume=1 source_index_generations_distinct=1"
    <<" original_N40_Euler_GMP_retained=1 full_cost_in_native_wall=1\n";
  riecoin_r213::PreparedPhase* phases=nullptr;
  unsigned long long* counters=nullptr;
  riecoin_r223_quotient::Coordinates* coordinate_device=nullptr;
  try{
   if(!fused_requested)owner.alloc(phases,odd_capacity);owner.alloc(counters,10);
   owner.ck(cudaMemsetAsync(counters,0,10*sizeof(unsigned long long),owner.stream_));
   if(owner.verify_){riecoin_r213::cold_vectors<<<1,256,0,owner.stream_>>>(owner.error_,counters+4);owner.ck(cudaGetLastError());}
   if(quotient_base){
    if(!B||!P||!bw||bw>40||!pw||pw>40)throw std::runtime_error("R223 quotient input shape");
    std::array<std::uint32_t,40> host_B{},host_P{};
    owner.ck(cudaMemcpyAsync(host_B.data(),B,bw*4,cudaMemcpyDeviceToHost,owner.stream_));
    owner.ck(cudaMemcpyAsync(host_P.data(),P,pw*4,cudaMemcpyDeviceToHost,owner.stream_));
    owner.ck(cudaStreamSynchronize(owner.stream_));
    const auto coordinates=riecoin_r223_quotient::from_host_gmp(host_B.data(),bw,host_P.data(),pw);
    if(coordinates.usable){
     owner.alloc(coordinate_device,1);
     // The stack record stays alive through this explicit successful drain.
     owner.ck(cudaMemcpyAsync(coordinate_device,&coordinates,sizeof(coordinates),cudaMemcpyHostToDevice,owner.stream_));
     owner.ck(cudaStreamSynchronize(owner.stream_));
    }
    std::cout<<"phase=r223_quotient_base enabled=1 usable="<<coordinates.usable
      <<" quotient_words="<<coordinates.words<<" original_B_words="<<bw<<" P_words="<<pw
      <<" device_bytes="<<(coordinate_device?sizeof(coordinates):0)
      <<" GMP_once=1 independent_reconstruction=1 original_N40_reference=1 full_cost_in_wall=1\n";
   }else std::cout<<"phase=r223_quotient_base enabled=0 usable=0 full_cost_in_wall=1\n";
   const bool scaled_effective=scaled_requested_on&&coordinate_device&&high32_reducer;
   if(scaled_requested_on&&!scaled_effective)throw std::runtime_error("R227 requested path lacks exact usable quotient");
   std::cout<<"phase=r227_scaled_reciprocal requested="<<scaled_requested_on<<" effective="<<scaled_effective
     <<" default_OFF=1 canonical_member_inverse=1 no_LUT=1 original_N40_reference=1 full_cost_in_wall=1\n";
   std::cout<<"phase=r230_fused_axis enabled="<<fused_requested
    <<" materialized_phase_GPU_bytes="<<(phases?u64(odd_capacity)*sizeof(riecoin_r213::PreparedPhase):0)
    <<" original_split_OFF_retained=1 original_N40_GMP_retained=1 full_cost_in_wall=1\n";
   if(bloom_first)for(auto*v:pools)if(v->count_){
    if(v->bloom_coverage_||v->bloom_coverage_counts_)
     throw std::runtime_error("R254 duplicate source-coverage publication");
    owner.alloc(v->bloom_coverage_,1);owner.alloc(v->bloom_coverage_counts_,2);
    owner.ck(cudaMemsetAsync(v->bloom_coverage_,0,sizeof(riecoin_r254_bloom::Coverage),owner.stream_));
    owner.ck(cudaMemsetAsync(v->bloom_coverage_counts_,0,16,owner.stream_));
    riecoin_r254_bloom::audit_source_membership<<<unsigned((v->count_+255)/256),256,0,owner.stream_>>>(
      v->factors_,v->count_,v->bits_,v->blocks_-1,v->seed_,v->binding_,v->binding_device_,v->bloom_coverage_counts_,v->error_);
    owner.ck(cudaGetLastError());
    riecoin_r254_bloom::finalize_source_membership<<<1,1,0,owner.stream_>>>(
      v->factors_,v->count_,v->bits_,v->blocks_-1,v->seed_,v->binding_,v->binding_device_,
      v->exact_index_.live_generation(),v->bloom_coverage_counts_,v->bloom_coverage_,v->error_);
    owner.ck(cudaGetLastError());
   }
   out.pages=owner.visit_segments(ranges,[&](unsigned odds){
    if(fused_requested){
     riecoin_r213::prepare_and_strike_quotient_scaled_exact<<<512,256,0,owner.stream_>>>(
      owner.axis_primes_,owner.prime_count_,odds,B,bw,P,pw,coordinate_device,
      owner.binding_,owner.binding_device_,owner.factors_,owner.count_,owner.bits_,owner.blocks_-1,owner.seed_,
      owner.binding_,owner.binding_device_,owner.proposed_,owner.seen_,owner.optional_,owner.optional_capacity_,
      owner.optional_count_,owner.stats_+3,owner.error_,counters,owner.exact_index_.view(),owner.exact_index_.live_generation());
     owner.ck(cudaGetLastError());return;
    }
    if(scaled_effective)riecoin_r213::prepare_phases_quotient_scaled<<<512,256,0,owner.stream_>>>(
     owner.axis_primes_,owner.prime_count_,odds,B,bw,P,pw,owner.binding_,owner.binding_device_,phases,owner.error_,counters,coordinate_device);
    else if(coordinate_device&&high32_reducer)riecoin_r213::prepare_phases_quotient_high32<<<512,256,0,owner.stream_>>>(
     owner.axis_primes_,owner.prime_count_,odds,B,bw,P,pw,owner.binding_,owner.binding_device_,phases,owner.error_,counters,coordinate_device);
    else if(coordinate_device)riecoin_r213::prepare_phases_quotient<<<512,256,0,owner.stream_>>>(
     owner.axis_primes_,owner.prime_count_,odds,B,bw,P,pw,owner.binding_,owner.binding_device_,phases,owner.error_,counters,coordinate_device);
    else if(high32_reducer)riecoin_r213::prepare_phases_high32<<<512,256,0,owner.stream_>>>(
     owner.axis_primes_,owner.prime_count_,odds,B,bw,P,pw,owner.binding_,owner.binding_device_,phases,owner.error_,counters);
    else if(batched_inverse)riecoin_r213::prepare_phases_batched<<<512,256,0,owner.stream_>>>(
     owner.axis_primes_,owner.prime_count_,odds,B,bw,P,pw,owner.binding_,owner.binding_device_,phases,owner.error_,counters);
    else if(fast_axis)riecoin_r213::prepare_phases_fast<<<512,256,0,owner.stream_>>>(
     owner.axis_primes_,owner.prime_count_,odds,B,bw,P,pw,owner.binding_,owner.binding_device_,phases,owner.error_,counters);
    else riecoin_r213::prepare_phases<<<512,256,0,owner.stream_>>>(
     owner.axis_primes_,owner.prime_count_,odds,B,bw,P,pw,owner.binding_,owner.binding_device_,phases,owner.error_,counters);
    owner.ck(cudaGetLastError());owner.axis_stage(riecoin_axis_timing::Edge::Prepared);
    for(auto* v:pools){if(!v->count_)continue;
     if(recover_q01)riecoin_r213::strike_phases_full7<<<512,256,0,owner.stream_>>>(
      phases,owner.prime_count_,odds,owner.error_,owner.binding_,owner.binding_device_,v->factors_,v->count_,
      v->bits_,v->blocks_-1,v->seed_,v->binding_,v->binding_device_,v->proposed_,v->seen_,
      v->optional_,v->optional_capacity_,v->optional_count_,v->stats_+3,v->error_,counters+2);
     else if(presence_requested&&high32_reducer&&v->ranked_index_.ready())riecoin_r213::strike_phases_high32_presence<<<512,256,0,owner.stream_>>>(
      phases,owner.prime_count_,odds,owner.error_,owner.binding_,owner.binding_device_,v->factors_,v->count_,
      v->bits_,v->blocks_-1,v->seed_,v->binding_,v->binding_device_,v->proposed_,v->seen_,
      v->optional_,v->optional_capacity_,v->optional_count_,v->stats_+3,v->error_,counters+2,v->ranked_index_.view(),v->exact_index_.live_generation(),counters+6,counters+9);
     else if(high32_reducer&&v->ranked_index_.ready())riecoin_r213::strike_phases_high32_ranked<<<512,256,0,owner.stream_>>>(
      phases,owner.prime_count_,odds,owner.error_,owner.binding_,owner.binding_device_,v->factors_,v->count_,
      v->bits_,v->blocks_-1,v->seed_,v->binding_,v->binding_device_,v->proposed_,v->seen_,
      v->optional_,v->optional_capacity_,v->optional_count_,v->stats_+3,v->error_,counters+2,v->ranked_index_.view(),v->exact_index_.live_generation(),counters+6,counters+8);
     else if(bloom_first)riecoin_r213::strike_phases_high32_exact_bloom_first<<<512,256,0,owner.stream_>>>(
      phases,owner.prime_count_,odds,owner.error_,owner.binding_,owner.binding_device_,v->factors_,v->count_,
      v->bits_,v->blocks_-1,v->seed_,v->binding_,v->binding_device_,v->proposed_,v->seen_,
      v->optional_,v->optional_capacity_,v->optional_count_,v->stats_+3,v->error_,counters+2,v->exact_index_.view(),v->exact_index_.live_generation(),counters+6,v->bloom_coverage_,shared_shift_effective);
     else if(shared_shift_effective)riecoin_r213::strike_phases_high32_exact_shared<<<512,256,0,owner.stream_>>>(
      phases,owner.prime_count_,odds,owner.error_,owner.binding_,owner.binding_device_,v->factors_,v->count_,
      v->bits_,v->blocks_-1,v->seed_,v->binding_,v->binding_device_,v->proposed_,v->seen_,
      v->optional_,v->optional_capacity_,v->optional_count_,v->stats_+3,v->error_,counters+2,v->exact_index_.view(),v->exact_index_.live_generation(),counters+6);
     else if(high32_reducer&&v->exact_index_.ready())riecoin_r213::strike_phases_high32_exact<<<512,256,0,owner.stream_>>>(
      phases,owner.prime_count_,odds,owner.error_,owner.binding_,owner.binding_device_,v->factors_,v->count_,
      v->bits_,v->blocks_-1,v->seed_,v->binding_,v->binding_device_,v->proposed_,v->seen_,
      v->optional_,v->optional_capacity_,v->optional_count_,v->stats_+3,v->error_,counters+2,v->exact_index_.view(),v->exact_index_.live_generation(),counters+6);
     else if(high32_reducer)riecoin_r213::strike_phases_high32<<<512,256,0,owner.stream_>>>(
      phases,owner.prime_count_,odds,owner.error_,owner.binding_,owner.binding_device_,v->factors_,v->count_,
      v->bits_,v->blocks_-1,v->seed_,v->binding_,v->binding_device_,v->proposed_,v->seen_,
      v->optional_,v->optional_capacity_,v->optional_count_,v->stats_+3,v->error_,counters+2);
     else if(fast_axis)riecoin_r213::strike_phases_fast<<<512,256,0,owner.stream_>>>(
      phases,owner.prime_count_,odds,owner.error_,owner.binding_,owner.binding_device_,v->factors_,v->count_,
      v->bits_,v->blocks_-1,v->seed_,v->binding_,v->binding_device_,v->proposed_,v->seen_,
      v->optional_,v->optional_capacity_,v->optional_count_,v->stats_+3,v->error_,counters+2);
     else riecoin_r213::strike_phases<<<512,256,0,owner.stream_>>>(
      phases,owner.prime_count_,odds,owner.error_,owner.binding_,owner.binding_device_,v->factors_,v->count_,
      v->bits_,v->blocks_-1,v->seed_,v->binding_,v->binding_device_,v->proposed_,v->seen_,
      v->optional_,v->optional_capacity_,v->optional_count_,v->stats_+3,v->error_,counters+2);
     owner.ck(cudaGetLastError());
    }
    owner.axis_stage(riecoin_axis_timing::Edge::Struck);
   },1000000000ull,riecoin_r213::maximum_divisor,true);
   unsigned long long totals[10]{};
   owner.ck(cudaMemcpyAsync(totals,counters,sizeof(totals),cudaMemcpyDeviceToHost,owner.stream_));
   owner.ck(cudaStreamSynchronize(owner.stream_));
   if(owner.verify_&&totals[4]!=256)throw std::runtime_error("R213 wide cold vectors");
   if(owner.verify_)std::cout<<"phase=r213_wide_cold_vectors checked="<<totals[4]<<" max_divisor="<<riecoin_r213::maximum_divisor<<" producer_independent_exact_construction=1\n";
   if(totals[5]!=(scaled_effective?out.pages:0))throw std::runtime_error("R227 preparation page activation mismatch");
   std::cout<<"phase=r227_scaled_page_conservation effective="<<scaled_effective<<" executed_pages="<<totals[5]
     <<" total_pages="<<out.pages<<" all_original_N40_and_GMP_oracles_retained=1\n";
   unsigned indexed=0;for(auto* v:pools)indexed+=v->count_&&v->exact_index_.ready();
   if(totals[6]!=out.pages*indexed)throw std::runtime_error("R225 exact index page activation mismatch");
   std::cout<<"phase=r225_exact_index_pages indexed_pools="<<indexed<<" executed_pages="<<totals[6]
    <<" expected_pages="<<out.pages*indexed<<" original_N40_GMP_retained=1\n";
   if(totals[7]!=(fused_requested?out.pages:0))throw std::runtime_error("R230 fused axis page activation mismatch");
   std::cout<<"phase=r230_fused_axis_pages enabled="<<fused_requested<<" executed_pages="<<totals[7]
    <<" expected_pages="<<(fused_requested?out.pages:0)<<" no_phase_array_when_enabled=1\n";
   unsigned ranked_pools=0;for(auto*v:pools)ranked_pools+=!presence_requested&&v->count_&&v->ranked_index_.ready();
   if(totals[8]!=out.pages*ranked_pools)throw std::runtime_error("R230 ranked page activation mismatch");
   std::cout<<"phase=r230_ranked_pages requested="<<ranked_requested<<" ranked_pools="<<ranked_pools
    <<" executed_pages="<<totals[8]<<" expected_pages="<<out.pages*ranked_pools
    <<" original_N40_GMP_source_retained=1\n";
   unsigned presence_pools=0;for(auto*v:pools)presence_pools+=presence_requested&&v->count_&&v->ranked_index_.ready();
   if(totals[9]!=out.pages*presence_pools)throw std::runtime_error("R230 presence page activation mismatch");
   std::cout<<"phase=r230_presence_pages requested="<<presence_requested<<" presence_pools="<<presence_pools
    <<" executed_pages="<<totals[9]<<" expected_pages="<<out.pages*presence_pools
    <<" prefix_compact_query_loads=0 original_direct_index_retained=1 original_N40_GMP_source_retained=1\n";
   out.unique_preparations=totals[0];out.pool_visits=totals[2];
   unsigned live=0;for(auto* v:pools)live+=v->count_!=0;
   if(totals[1]!=out.pages||totals[2]!=totals[0]*live||totals[3]!=totals[1]*live)
    throw std::runtime_error("R212 unique prime/pool visit conservation");
   for(unsigned k=0;k<pools.size();++k){auto* v=pools[k];auto& result=out.pools[k];
    if(!v->count_)continue;
    unsigned error=0,n=0;unsigned long long stats[4]{};riecoin_r254_bloom::Coverage coverage{};
    owner.ck(cudaMemcpyAsync(&error,v->error_,4,cudaMemcpyDeviceToHost,owner.stream_));
    owner.ck(cudaMemcpyAsync(&n,v->optional_count_,4,cudaMemcpyDeviceToHost,owner.stream_));
    owner.ck(cudaMemcpyAsync(stats,v->stats_,sizeof(stats),cudaMemcpyDeviceToHost,owner.stream_));
    if(bloom_first)owner.ck(cudaMemcpyAsync(&coverage,v->bloom_coverage_,sizeof(coverage),cudaMemcpyDeviceToHost,owner.stream_));
    owner.ck(cudaStreamSynchronize(owner.stream_));
    if(error||n>v->optional_capacity_)throw std::runtime_error("R212 shared member proposal status");
    if(bloom_first){
     if(coverage.published!=riecoin_r254_bloom::published_tag||coverage.checked!=v->count_||
        coverage.rows!=v->count_||coverage.source_generation!=v->binding_.generation||
        coverage.generation!=v->exact_index_.view().generation||coverage.factors!=v->factors_||
        coverage.bits!=v->bits_||coverage.block_mask!=v->blocks_-1||coverage.seed!=v->seed_||
        !riecoin_r254_bloom::same_domain(coverage.domain,v->binding_.domain)||
        coverage.consumer_pages!=out.pages||coverage.fallback_pages)
      throw std::runtime_error("R254 source-coverage/consumer conservation refusal");
     std::cout<<"phase=r254_bloom_coverage source_rows="<<v->count_<<" actual_checked_rows="<<coverage.checked
      <<" index_generation="<<coverage.generation<<" source_generation="<<coverage.source_generation
      <<" actual_consumer_pages="<<coverage.consumer_pages<<" fallback_pages="<<coverage.fallback_pages
      <<" extra_GPU_bytes="<<(sizeof(coverage)+16)<<" no_extra_host_drain=1 original_N40_Euler_GMP_retained=1\n";
    }
    result.q0.resize(std::size_t(v->count_));result.optional.resize(n);
    owner.ck(cudaMemcpyAsync(result.q0.data(),v->proposed_,v->count_*8,cudaMemcpyDeviceToHost,owner.stream_));
    if(n)owner.ck(cudaMemcpyAsync(result.optional.data(),v->optional_,u64(n)*sizeof(riecoin_r213::WideWitness),cudaMemcpyDeviceToHost,owner.stream_));
    owner.ck(cudaStreamSynchronize(owner.stream_));
    result.optional_unknown=stats[3];
    if(k==first){result.primes_prepared=totals[0];result.pages=out.pages;}
   }
   if(coordinate_device){owner.ck(cudaFree(coordinate_device));coordinate_device=nullptr;}
   owner.ck(cudaFree(phases));phases=nullptr;owner.ck(cudaFree(counters));counters=nullptr;
  }catch(...){
   // Runtime errors poison the context: no further CUDA calls in that case.
   if(owner.healthy_){
    if(cudaStreamSynchronize(owner.stream_)!=cudaSuccess)owner.healthy_=false;
    if(owner.healthy_&&phases&&cudaFree(phases)!=cudaSuccess)owner.healthy_=false;
    if(owner.healthy_&&counters&&cudaFree(counters)!=cudaSuccess)owner.healthy_=false;
    if(owner.healthy_&&coordinate_device&&cudaFree(coordinate_device)!=cudaSuccess)owner.healthy_=false;
   }
   throw;
  }
  return out;
 }

 MemberAxisFilter(const MemberAxisFilter&)=delete;
 ProposedMembers run(const std::vector<riecoin_r168::DivisorRange>& ranges,
   const std::uint32_t* B,unsigned bw,const std::uint32_t* P,unsigned pw){auto batch=run_many({this},ranges,B,bw,P,pw);return std::move(batch.pools.front());}
};
} // namespace riecoin_r168_members
