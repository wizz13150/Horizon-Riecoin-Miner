#pragma once
#include "NativeSparseFilter.cuh"
#include "PrimeAxis.cuh"
#include "SharedPrimeAxis.cuh"
#include <algorithm>
namespace riecoin_r168 {
class SharedGpuAxisFilter:public SparseFilter {
protected:
 static constexpr unsigned odd_capacity=1u<<22;
 unsigned *small_{},*roots_{},*bitmap_{},*prime_count_{};
 u64* axis_primes_{};unsigned small_count_{};bool verify_{};
 u64 checked_words_{},checked_primes_{};
 Phase* shared_phases_{};unsigned long long* shared_stats_{};cudaEvent_t shared_times_[3]{};
 void close_shared()noexcept{
  if(!healthy_)return;
  if((shared_phases_||shared_stats_)&&cudaStreamSynchronize(stream_)!=cudaSuccess){healthy_=false;return;}
  for(auto& e:shared_times_)if(e){if(cudaEventDestroy(e)!=cudaSuccess){healthy_=false;return;}e=nullptr;}
  if(shared_phases_&&cudaFree(shared_phases_)!=cudaSuccess){healthy_=false;return;}shared_phases_=nullptr;
  if(shared_stats_&&cudaFree(shared_stats_)!=cudaSuccess){healthy_=false;return;}shared_stats_=nullptr;
 }
 void close_axis()noexcept{
  if(!healthy_)return;
  if(axis_primes_&&cudaStreamSynchronize(stream_)!=cudaSuccess){healthy_=false;return;}
  for(void* p:{static_cast<void*>(small_),static_cast<void*>(roots_),static_cast<void*>(bitmap_),
      static_cast<void*>(prime_count_),static_cast<void*>(axis_primes_)})
   if(p&&cudaFree(p)!=cudaSuccess){healthy_=false;return;}
  small_=nullptr;roots_=nullptr;bitmap_=nullptr;prime_count_=nullptr;axis_primes_=nullptr;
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
  for(auto p=it.next_prime();p<=last;p=it.next_prime()){
   const auto index=(p-first)/2;expected_bits[std::size_t(index>>5)]&=~(1u<<(index&31));expected.push_back(p);
  }
  std::sort(actual.begin(),actual.end());
  if(actual_bits!=expected_bits||actual!=expected)
   throw std::runtime_error("R168 complete GPU-prime bitmap/set oracle mismatch");
  checked_words_+=words;checked_primes_+=expected.size();
 }
 template<class Visitor>
 u64 visit_segments(const std::vector<DivisorRange>& ranges,Visitor visit){
  u64 pages=0;
  u64 previous=8000000000ull;
  for(const auto& range:ranges){
   if(range.low_exclusive<previous||range.low_exclusive>=range.high_inclusive||range.high_inclusive>128000000000ull)
    throw std::runtime_error("R168 divisor axis interval refusal");
   previous=range.high_inclusive;
   for(u64 first=(range.low_exclusive+1)|1ull;first<=range.high_inclusive;){
    const u64 available=(range.high_inclusive-first)/2+1;
    const unsigned odds=unsigned(available<odd_capacity?available:odd_capacity);
    ck(cudaMemsetAsync(prime_count_,0,4,stream_));
    riecoin_r168_axis::roots<<<grid(small_count_),256,0,stream_>>>(small_,small_count_,first,roots_,error_);
    ck(cudaGetLastError());
    riecoin_r168_axis::sieve_tiles<<<(odds+riecoin_r168_axis::tile_odds-1)/riecoin_r168_axis::tile_odds,256,0,stream_>>>(
      small_,roots_,small_count_,odds,bitmap_,error_);ck(cudaGetLastError());
    riecoin_r168_axis::pack<<<grid((odds+31)/32),256,0,stream_>>>(
      bitmap_,odds,first,axis_primes_,prime_count_,odds,error_);ck(cudaGetLastError());
    visit(odds);
    if(verify_)verify_segment(first,odds);
    ++pages;first+=u64(odds)*2;
   }
  }
  return pages;
 }
public:
 SharedGpuAxisFilter(const u64* factors,u64 count,Domain domain,cudaStream_t stream,bool qualification)
  :SparseFilter(factors,count,domain,stream),verify_(qualification){
  if(!count_)return;
  try{
   std::vector<unsigned> small;primesieve::iterator it(3,riecoin_r168_axis::maximum_small_prime);
   for(auto p=it.next_prime();p<=riecoin_r168_axis::maximum_small_prime;p=it.next_prime())small.push_back(unsigned(p));
   const unsigned prefix[]={3,5,7,11,13,17,19,23,29,31};
   if(small.size()<10||!std::equal(prefix,prefix+10,small.begin()))
    throw std::runtime_error("R168 smallprime presieve licence mismatch");
   small_count_=unsigned(small.size());
   alloc(small_,small_count_);alloc(roots_,small_count_);alloc(bitmap_,(odd_capacity+31)/32);
   alloc(prime_count_,1);alloc(axis_primes_,u64(odd_capacity)+8);
   ck(cudaMemcpyAsync(small_,small.data(),small.size()*4,cudaMemcpyHostToDevice,stream_));
   ck(cudaMemsetAsync(axis_primes_,0xa5,(u64(odd_capacity)+8)*8,stream_));
   ck(cudaStreamSynchronize(stream_)); // actual H2D last read of local small vector
  }catch(...){close_axis();throw;}
 }
 ~SharedGpuAxisFilter(){close_shared();close_axis();}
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
public:
 struct BatchResult {
  std::vector<FilterResult> pools;
  u64 unique_preparations{},pages{},pool_visits{};
  float axis_gpu_ms{},accept_gpu_ms{};
 };
 static BatchResult run_many(const std::vector<SharedGpuAxisFilter*>& pools,
   const std::vector<DivisorRange>& ranges,const std::uint32_t* B,unsigned bw,
   const std::uint32_t* P,unsigned pw) {
  if(pools.empty()||pools.size()>4||ranges.empty()||!B||!P||!bw||!pw)
   throw std::runtime_error("R196 shared batch admission refusal");
  BatchResult out;out.pools.resize(pools.size());
  SharedGpuAxisFilter* owner=nullptr;std::size_t owner_index=0;u64 total_rows=0,nonempty=0;
  for(std::size_t k=0;k<pools.size();++k){
   auto* s=pools[k];
   if(!s||s->count_>(u64(1)<<25)||s->count_>100000000ull-total_rows)
    throw std::runtime_error("R196 shared retained row bound");
   total_rows+=s->count_;out.pools[k].input_rows=s->count_;
   out.pools[k].witnesses.resize(std::size_t(s->count_));
   if(!s->count_)continue;
   if(!owner){owner=s;owner_index=k;}
   if(s->stream_!=owner->stream_||s->domain_.job!=owner->domain_.job||
      s->domain_.epoch!=owner->domain_.epoch||s->verify_!=owner->verify_)
    throw std::runtime_error("R196 shared phase binding or stream mismatch");
   ++nonempty;
  }
  if(!owner)return out;
  try{
   owner->alloc(owner->shared_phases_,odd_capacity);
   owner->alloc(owner->shared_stats_,2);
   owner->ck(cudaMemsetAsync(owner->shared_stats_,0,16,owner->stream_));
   for(auto& e:owner->shared_times_)owner->ck(cudaEventCreate(&e));
   owner->ck(cudaEventRecord(owner->shared_times_[0],owner->stream_));
   u64 previous=8000000000ull;
   for(const auto& range:ranges){
    if(range.low_exclusive<previous||range.low_exclusive>=range.high_inclusive||
       range.high_inclusive>128000000000ull)
     throw std::runtime_error("R196 shared divisor interval refusal");
    previous=range.high_inclusive;
    for(u64 first=(range.low_exclusive+1)|1ull;first<=range.high_inclusive;){
     const u64 available=(range.high_inclusive-first)/2+1;
     const unsigned odds=unsigned(available<odd_capacity?available:odd_capacity);
     owner->ck(cudaMemsetAsync(owner->prime_count_,0,4,owner->stream_));
     riecoin_r168_axis::roots<<<grid(owner->small_count_),256,0,owner->stream_>>>(
       owner->small_,owner->small_count_,first,owner->roots_,owner->error_);
     owner->ck(cudaGetLastError());
     riecoin_r168_axis::sieve_tiles<<<(odds+riecoin_r168_axis::tile_odds-1)/riecoin_r168_axis::tile_odds,256,0,owner->stream_>>>(
       owner->small_,owner->roots_,owner->small_count_,odds,owner->bitmap_,owner->error_);
     owner->ck(cudaGetLastError());
     riecoin_r168_axis::pack<<<grid((odds+31)/32),256,0,owner->stream_>>>(
       owner->bitmap_,odds,first,owner->axis_primes_,owner->prime_count_,odds,owner->error_);
     owner->ck(cudaGetLastError());
     riecoin_r168_shared_axis::prepare_phases<<<512,256,0,owner->stream_>>>(
       owner->axis_primes_,owner->prime_count_,odds,B,bw,P,pw,owner->domain_,
       owner->stamp_,owner->shared_phases_,owner->error_,owner->shared_stats_);
     owner->ck(cudaGetLastError());
     for(auto* s:pools)if(s->count_){
      riecoin_r168_shared_axis::strike_phases<<<512,256,0,owner->stream_>>>(
       owner->shared_phases_,owner->prime_count_,odds,s->factors_,s->count_,s->bits_,
       s->blocks_-1,s->seed_,owner->domain_,s->domain_,s->stamp_,s->proposed_,
       s->error_,s->stats_+2);
      owner->ck(cudaGetLastError());
     }
     if(owner->verify_)owner->verify_segment(first,odds);
     ++out.pages;first+=u64(odds)*2;
    }
   }
   owner->ck(cudaEventRecord(owner->shared_times_[1],owner->stream_));
   for(auto* s:pools)if(s->count_){
    accept_pooled_witnesses<<<grid(s->count_),256,0,owner->stream_>>>(B,bw,P,pw,
      s->factors_,s->proposed_,s->count_,s->domain_,s->stamp_,s->composite_,
      s->stats_,s->stats_+1,s->error_);
    owner->ck(cudaGetLastError());
   }
   owner->ck(cudaEventRecord(owner->shared_times_[2],owner->stream_));
   struct HostProof {unsigned error{};unsigned long long stats[4]{};};
   std::vector<HostProof> proofs(pools.size());unsigned long long shared[2]{};
   for(std::size_t k=0;k<pools.size();++k){auto* s=pools[k];if(!s->count_)continue;
    owner->ck(cudaMemcpyAsync(out.pools[k].witnesses.data(),s->proposed_,s->count_*8,cudaMemcpyDeviceToHost,owner->stream_));
    owner->ck(cudaMemcpyAsync(&proofs[k].error,s->error_,4,cudaMemcpyDeviceToHost,owner->stream_));
    owner->ck(cudaMemcpyAsync(proofs[k].stats,s->stats_,32,cudaMemcpyDeviceToHost,owner->stream_));
   }
   owner->ck(cudaMemcpyAsync(shared,owner->shared_stats_,16,cudaMemcpyDeviceToHost,owner->stream_));
   owner->ck(cudaStreamSynchronize(owner->stream_));
   if(shared[1]!=out.pages)throw std::runtime_error("R196 unique page conservation");
   out.unique_preparations=shared[0];
   for(std::size_t k=0;k<pools.size();++k){auto* s=pools[k];if(!s->count_)continue;
    const auto& proof=proofs[k];auto& r=out.pools[k];u64 observed=0;
    for(auto d:r.witnesses)observed+=d!=0;
    if(proof.error||proof.stats[0]!=observed||proof.stats[1]!=observed||observed>s->count_||
       proof.stats[2]!=shared[0]||proof.stats[3]!=shared[1])
     throw std::runtime_error("R196 pool/unique/accepted conservation");
    r.physical_divisions=proof.stats[0];r.certified=observed;
    // Count actual preparation once. Pool-search visits are separate, not erased.
    r.primes_prepared=k==owner_index?shared[0]:0;r.pages=k==owner_index?shared[1]:0;
    out.pool_visits+=proof.stats[2];
   }
   if(out.pool_visits!=out.unique_preparations*nonempty)
    throw std::runtime_error("R196 shared target visit conservation");
   owner->ck(cudaEventElapsedTime(&out.axis_gpu_ms,owner->shared_times_[0],owner->shared_times_[1]));
   owner->ck(cudaEventElapsedTime(&out.accept_gpu_ms,owner->shared_times_[1],owner->shared_times_[2]));
   return out;
  }catch(...){
   // One shared context: do not issue cleanup CUDA calls on another pool after
   // a runtime/context failure in this batch. The owned process/OS drains it.
   for(auto* s:pools)if(s)s->healthy_=false;
   throw;
  }
 }

};
} // namespace riecoin_r168
