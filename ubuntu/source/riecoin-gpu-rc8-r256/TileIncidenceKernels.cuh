#pragma once
#include "PrimeAxis.cuh"

// Alternative physical mapping of the SAME prime generator, not a new
// compositeness predicate. A warp uniquely writes the membership word for
// (32 base primes, one tile). Tile-owned consumers strike shared memory.
// Current roots stay immutable until all consumers finish; next roots require
// a disjoint allocation. The stream owner may swap those pointers ONLY after
// enqueueing the consumer on that same stream. No event/reuse credit is issued.
namespace riecoin_tile_incidence_gpu {
using u64=riecoin_r168::u64;
constexpr unsigned tile_odds=riecoin_r168_axis::tile_odds;
constexpr unsigned tile_words=riecoin_r168_axis::tile_words;

__global__ void prepare(const unsigned*small,const unsigned*current,
 unsigned*next,unsigned count,unsigned split,unsigned odds,unsigned*matrix,
 unsigned*error,unsigned long long*execution){
 if(blockDim.x!=256||count<10||split<10||split>count||!odds||odds>(1u<<22)||
    current==next){if(!threadIdx.x)atomicOr(error,4096u);return;}
 const unsigned id=blockIdx.x*blockDim.x+threadIdx.x,stride=gridDim.x*blockDim.x;
 const unsigned tail=count-split,groups=(tail+31)/32,tiles=(odds+tile_odds-1)/tile_odds;
 // Prefix and tail use disjoint unique stores; no root is updated in place.
 for(unsigned i=id;i<split;i+=stride){
  const unsigned p=small[i],r=current[i];
  if(p<3||!(p&1)||p>360000||r>=p){atomicOr(error,4096u);continue;}
  const unsigned d=odds%p;next[i]=r>=d?r-d:r+p-d;
 }
 if(execution&&id==0)atomicAdd(execution,1ull);
 const unsigned group=id/32,lane=threadIdx.x&31;
 if(group>=groups)return; // Uniform for all lanes of this warp.
 const unsigned i=split+id;
 bool valid=i<count;
 unsigned p=1,hit=odds;
 if(valid){
  p=small[i];hit=current[i];
  if(p<3||!(p&1)||p>360000||hit>=p){atomicOr(error,4096u);valid=false;hit=odds;}
  else{const unsigned d=odds%p;next[i]=hit>=d?hit-d:hit+p-d;}
 }
 for(unsigned tile=0;tile<tiles;++tile){
  const unsigned end0=(tile+1)*tile_odds,end=end0<odds?end0:odds;
  const bool present=valid&&hit<end;
  const unsigned word=__ballot_sync(0xffffffffu,present);
  if(lane==0)matrix[u64(tile)*groups+group]=word;
  // There may be several multiples inside a tile. Record membership once;
  // the consumer reconstructs the ENTIRE progression, not just its first hit.
  if(present)hit+=((end-hit+p-1)/p)*p;
 }
 if(execution){
  if(lane==0)atomicAdd(execution+1,static_cast<unsigned long long>(tail-id<32?tail-id:32));
 }
}

__global__ void sieve(const unsigned*small,const unsigned*current,unsigned count,
 unsigned split,const unsigned*matrix,unsigned odds,unsigned*composite,unsigned*error){
 __shared__ unsigned plane[tile_words];
 if(blockDim.x!=256||count<10||split<10||split>count||!odds||odds>(1u<<22)){
  if(!threadIdx.x)atomicOr(error,4096u);return;
 }
 const unsigned tid=threadIdx.x,begin=blockIdx.x*tile_odds;
 if(begin>=odds)return;
 const unsigned length=odds-begin<tile_odds?odds-begin:tile_odds;
 // This is the original ten-prime word mask, unchanged.
 for(unsigned w=tid;w<tile_words;w+=256){const unsigned word=(begin>>5)+w;
  plane[w]=riecoin_r168_axis::word_mask<3>(current[0],word)|riecoin_r168_axis::word_mask<5>(current[1],word)|
   riecoin_r168_axis::word_mask<7>(current[2],word)|riecoin_r168_axis::word_mask<11>(current[3],word)|
   riecoin_r168_axis::word_mask<13>(current[4],word)|riecoin_r168_axis::word_mask<17>(current[5],word)|
   riecoin_r168_axis::word_mask<19>(current[6],word)|riecoin_r168_axis::word_mask<23>(current[7],word)|
   riecoin_r168_axis::word_mask<29>(current[8],word)|riecoin_r168_axis::word_mask<31>(current[9],word);
 }
 __syncthreads();
 for(unsigned i=10+tid;i<split;i+=256){const unsigned p=small[i],r=current[i];
  if(p<3||!(p&1)||p>360000||r>=p){atomicOr(error,4096u);continue;}
  const unsigned shift=begin%p;unsigned hit=r>=shift?r-shift:r+p-shift;
  for(;hit<length;hit+=p)atomicOr(plane+(hit>>5),1u<<(hit&31));
 }
 const unsigned groups=(count-split+31)/32,lane=tid&31,warp=tid>>5;
 for(unsigned group=warp;group<groups;group+=8){
  const unsigned mask=matrix[u64(blockIdx.x)*groups+group];
  if(mask&(1u<<lane)){
   const unsigned i=split+group*32+lane;
   if(i>=count){atomicOr(error,4096u);continue;}
   const unsigned p=small[i],r=current[i];
   if(p<3||!(p&1)||p>360000||r>=p){atomicOr(error,4096u);continue;}
   const unsigned shift=begin%p;unsigned hit=r>=shift?r-shift:r+p-shift;
   for(;hit<length;hit+=p)atomicOr(plane+(hit>>5),1u<<(hit&31));
  }
 }
 __syncthreads();
 const unsigned words=(length+31)/32;
 for(unsigned w=tid;w<words;w+=256){unsigned value=plane[w];
  if(w+1==words&&(length&31))value|=~((1u<<(length&31))-1u);
  composite[(begin>>5)+w]=value;
 }
}
} // namespace riecoin_tile_incidence_gpu
