#pragma once
#include "WideSparseDivisor.cuh"
#include <primesieve.hpp>
#include <vector>
#include <stdexcept>
#include <string>
namespace riecoin_r168 {
// This immutable input view is NOT a forged GPU append/retirement history.
// Its CPU owner has validated full original capture receipts and factor order.
__global__ void build_factor_membership(const u64* factors,u64 count,unsigned* bits,
 u64 block_mask,u64 seed){
 const u64 row=u64(blockIdx.x)*blockDim.x+threadIdx.x;if(row>=count)return;
 const auto k=membership_key(factors[row],seed,block_mask);
 atomicOr(bits+k.block*16+(k.a>>5),1u<<(k.a&31));
 atomicOr(bits+k.block*16+(k.b>>5),1u<<(k.b&31));
}
__global__ void strike_factor_set(const Phase* phases,u64 phase_count,
 const u64* factors,u64 count,const unsigned* bits,u64 block_mask,u64 seed,
 Domain expected,const Domain* current,u64* proposed,unsigned* error){
 if(!same(expected,*current)){atomicOr(error,1u);return;}
 const u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;if(i>=phase_count)return;
 const auto phase=phases[i];u64 hit;
 if(!first_hit(phase,expected.begin,expected.end,hit))return;
 do{
  if(!possible_member(bits,membership_key(hit,seed,block_mask)))continue;
  const auto row=lower_bound(factors,count,hit);
  if(row<count&&factors[row]==hit)
   atomicCAS(reinterpret_cast<unsigned long long*>(proposed+row),0ull,
             static_cast<unsigned long long>(phase.divisor));
 }while(next_hit(phase,expected.end,hit));
}
struct DivisorRange {u64 low_exclusive,high_inclusive;};
struct FilterResult {
 std::vector<u64> witnesses;
 u64 input_rows{},primes_prepared{},pages{},physical_divisions{},certified{};
};
class SparseFilter {
protected:
 static constexpr unsigned page_capacity=65536;
 cudaStream_t stream_{};Domain domain_{};bool healthy_=true;
 u64 count_{},blocks_{},seed_{};
 u64 *factors_{},*proposed_{},*divisors_{},*host_page_{};
 unsigned *bits_{},*error_{};std::uint8_t* composite_{};
 unsigned long long* stats_{};Phase* phases_{};Domain* stamp_{};
 cudaEvent_t copied_{};
 void ck(cudaError_t e){if(e!=cudaSuccess){healthy_=false;
  throw std::runtime_error("R168 sparse filter CUDA status="+std::to_string(int(e)));}}
 template<class T>void alloc(T*& p,u64 n){ck(cudaMalloc(&p,std::size_t(n)*sizeof(T)));}
 static unsigned grid(u64 n){return unsigned((n+255)/256);}
public:
 SparseFilter(const u64* factors,u64 count,Domain domain,cudaStream_t stream)
  :stream_(stream),domain_(domain),count_(count){
  if(!stream||!domain.job||!domain.epoch||domain.begin>=domain.end||count_>(u64(1)<<26)||(!factors&&count_))
   throw std::runtime_error("R168 factor-set licence/capacity refusal");
  for(u64 i=0;i<count_;++i)if(factors[i]<domain.begin||factors[i]>=domain.end||
      (i&&factors[i-1]>=factors[i]))throw std::runtime_error("R168 original factor ordering refusal");
  if(!count_)return;
  //512-bit blocks, about32 keys/block. Two probes share one64-byte block.
  blocks_=1;while(blocks_<(count_+31)/32)blocks_<<=1;
  seed_=domain.job^(domain.epoch*0x9e3779b97f4a7c15ull)^domain.begin;
  try{
   alloc(factors_,count_);alloc(proposed_,count_);alloc(composite_,count_);
   alloc(bits_,blocks_*16);alloc(error_,1);alloc(stats_,4);alloc(stamp_,1);
   alloc(divisors_,page_capacity);alloc(phases_,page_capacity);
   ck(cudaMallocHost(&host_page_,page_capacity*sizeof(u64)));
   ck(cudaEventCreateWithFlags(&copied_,cudaEventDisableTiming));
   ck(cudaMemcpyAsync(factors_,factors,count_*8,cudaMemcpyHostToDevice,stream_));
   ck(cudaMemcpyAsync(stamp_,&domain_,sizeof(domain_),cudaMemcpyHostToDevice,stream_));
   ck(cudaMemsetAsync(proposed_,0,count_*8,stream_));
   ck(cudaMemsetAsync(bits_,0,blocks_*64,stream_));
   ck(cudaMemsetAsync(error_,0,4,stream_));ck(cudaMemsetAsync(stats_,0,32,stream_));
   build_factor_membership<<<grid(count_),256,0,stream_>>>(factors_,count_,bits_,blocks_-1,seed_);
   ck(cudaGetLastError());
  }catch(...){close();throw;}
 }
 SparseFilter(const std::vector<u64>& factors,Domain domain,cudaStream_t stream)
  :SparseFilter(factors.data(),factors.size(),domain,stream){}
 SparseFilter(const SparseFilter&)=delete;SparseFilter& operator=(const SparseFilter&)=delete;
 ~SparseFilter(){close();}
 void close()noexcept{
  if(!healthy_)return; // no more CUDA calls after a runtime/context failure
  if(stream_&&factors_&&cudaStreamSynchronize(stream_)!=cudaSuccess){healthy_=false;return;}
  if(copied_&&cudaEventDestroy(copied_)!=cudaSuccess){healthy_=false;return;}copied_=nullptr;
  if(host_page_&&cudaFreeHost(host_page_)!=cudaSuccess){healthy_=false;return;}host_page_=nullptr;
  for(void* p:{static_cast<void*>(factors_),static_cast<void*>(proposed_),static_cast<void*>(composite_),
      static_cast<void*>(bits_),static_cast<void*>(error_),static_cast<void*>(stats_),
      static_cast<void*>(stamp_),static_cast<void*>(divisors_),static_cast<void*>(phases_)})
   if(p&&cudaFree(p)!=cudaSuccess){healthy_=false;return;}
  factors_=nullptr;proposed_=nullptr;composite_=nullptr;bits_=nullptr;error_=nullptr;
  stats_=nullptr;stamp_=nullptr;divisors_=nullptr;phases_=nullptr;
 }
 FilterResult run(const std::vector<DivisorRange>& ranges,
   const std::uint32_t* Bglobal,unsigned bw,const std::uint32_t* P,unsigned pw){
  FilterResult out;out.input_rows=count_;out.witnesses.resize(std::size_t(count_));
  if(!count_)return out;
  u64 previous=8000000000ull;
  for(const auto& r:ranges){
   if(r.low_exclusive<previous||r.low_exclusive>=r.high_inclusive||r.high_inclusive>128000000000ull)
    throw std::runtime_error("R168 divisor interval refusal");
   previous=r.high_inclusive;
   // Upstream iterator is single-threaded and bounded-memory. No40GiB prime
   // cache is required; both CPU generation and GPU stalls enter worker wall.
   primesieve::iterator it(r.low_exclusive+1,r.high_inclusive);auto prime=it.next_prime();
   while(prime<=r.high_inclusive){unsigned n=0;
    while(n<page_capacity&&prime<=r.high_inclusive){host_page_[n++]=prime;prime=it.next_prime();}
    ck(cudaMemcpyAsync(divisors_,host_page_,std::size_t(n)*8,cudaMemcpyHostToDevice,stream_));
    ck(cudaEventRecord(copied_,stream_));
    prepare_page<<<grid(n),256,0,stream_>>>(divisors_,n,Bglobal,bw,P,pw,0,domain_,stamp_,phases_,error_);
    ck(cudaGetLastError());
    strike_factor_set<<<grid(n),256,0,stream_>>>(phases_,n,factors_,count_,bits_,blocks_-1,
      seed_,domain_,stamp_,proposed_,error_);ck(cudaGetLastError());
    // Release only the HOST page's actual H2D read. Following kernels retain
    // their own device page and are ordered before its NEXT overwrite.
    ck(cudaEventSynchronize(copied_));out.primes_prepared+=n;++out.pages;
   }
  }
  accept_pooled_witnesses<<<grid(count_),256,0,stream_>>>(Bglobal,bw,P,pw,factors_,proposed_,count_,
   domain_,stamp_,composite_,stats_,stats_+1,error_);ck(cudaGetLastError());
  unsigned error=0;unsigned long long stats[2]{};
  ck(cudaMemcpyAsync(out.witnesses.data(),proposed_,count_*8,cudaMemcpyDeviceToHost,stream_));
  ck(cudaMemcpyAsync(&error,error_,4,cudaMemcpyDeviceToHost,stream_));
  ck(cudaMemcpyAsync(stats,stats_,16,cudaMemcpyDeviceToHost,stream_));
  ck(cudaStreamSynchronize(stream_));
  if(error)throw std::runtime_error("R168 exact factor certificate refusal="+std::to_string(error));
  u64 observed=0;for(auto p:out.witnesses)observed+=p!=0;
  if(observed!=stats[1]||stats[0]!=stats[1]||observed>count_)
   throw std::runtime_error("R168 physical divisor count conservation refusal");
  out.physical_divisions=stats[0];out.certified=stats[1];return out;
 }
};
} // namespace riecoin_r168
