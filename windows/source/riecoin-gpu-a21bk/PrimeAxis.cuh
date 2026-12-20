#pragma once
#include "WideSparseDivisor.hpp"
#include <cuda_runtime.h>
namespace riecoin_r168_axis {
using namespace riecoin_r168;
constexpr unsigned tile_words=1024,tile_odds=tile_words*32;
constexpr unsigned maximum_small_prime=360000;
__host__ __device__ constexpr unsigned pattern(unsigned q){unsigned bits=0;
 for(unsigned k=0;k<32;k+=q)bits|=1u<<k;return bits;}
template<unsigned Q> __device__ inline unsigned word_mask(unsigned root,unsigned word){
 const unsigned offset=(word*32)%Q;
 const unsigned hit=root>=offset?root-offset:root+Q-offset;
 return pattern(Q)<<hit;
}
// Every composite <=128B has a prime divisor <360000. All represented numbers
// exceed8B, hence every small divisor hit is a PROPER composite; no q^2 start
// repair is necessary. Odd-coordinate index i represents firstOdd+2*i.
__global__ void roots(const unsigned* small,unsigned count,u64 first_odd,
 unsigned* root,unsigned* error){
 const unsigned i=blockIdx.x*blockDim.x+threadIdx.x;if(i>=count)return;
 const unsigned p=small[i];
 if(p<3||!(p&1)||p>maximum_small_prime){atomicOr(error,512u);root[i]=0;return;}
 const u64 residue=first_odd%p;
 root[i]=unsigned(((residue?p-residue:0)*u64((p+1)/2))%p);
}
__global__ void sieve_tiles(const unsigned* small,const unsigned* root,unsigned count,
 unsigned odd_count,unsigned* composite,unsigned* error){
 __shared__ unsigned plane[tile_words];
 if(blockDim.x!=256||count<10){if(!threadIdx.x)atomicOr(error,1024u);return;}
 const unsigned tid=threadIdx.x,begin=blockIdx.x*tile_odds;
 if(begin>=odd_count)return;
 const unsigned length=odd_count-begin<tile_odds?odd_count-begin:tile_odds;
 // First ten supplied primes MUST be3,5,7,11,13,17,19,23,29,31.
 // Exact periodic word masks remove their long atomic-mark loops entirely.
 for(unsigned w=tid;w<tile_words;w+=256){const unsigned word=(begin>>5)+w;
  plane[w]=word_mask<3>(root[0],word)|word_mask<5>(root[1],word)|
   word_mask<7>(root[2],word)|word_mask<11>(root[3],word)|word_mask<13>(root[4],word)|
   word_mask<17>(root[5],word)|word_mask<19>(root[6],word)|word_mask<23>(root[7],word)|
   word_mask<29>(root[8],word)|word_mask<31>(root[9],word);
 }
 __syncthreads();
 for(unsigned i=10+tid;i<count;i+=256){const unsigned p=small[i];
  if(p<3||!(p&1)||p>maximum_small_prime){atomicOr(error,512u);continue;}
  const unsigned shift=begin%p,r=root[i];
  unsigned hit=r>=shift?r-shift:r+p-shift;
  for(;hit<length;hit+=p)atomicOr(plane+(hit>>5),1u<<(hit&31));
 }
 __syncthreads();
 const unsigned words=(length+31)/32;
 for(unsigned w=tid;w<words;w+=256){unsigned value=plane[w];
  if(w+1==words&&(length&31))value|=~((1u<<(length&31))-1u);
  composite[(begin>>5)+w]=value;
 }
}
__global__ void pack(const unsigned* composite,unsigned odd_count,u64 first_odd,
 u64* primes,unsigned* prime_count,unsigned capacity,unsigned* error){
 __shared__ unsigned warp_base[8],base,total,bad;
 if(blockDim.x!=256){if(!threadIdx.x)atomicOr(error,1024u);return;}
 const unsigned tid=threadIdx.x,lane=tid&31,warp=tid>>5;
 const unsigned word=blockIdx.x*256+tid,words=(odd_count+31)/32;
 unsigned mask=word<words?~composite[word]:0;
 const unsigned count=__popc(mask);unsigned inclusive=count;
 for(unsigned step=1;step<32;step<<=1){const auto before=__shfl_up_sync(0xffffffffu,inclusive,step);
  if(lane>=step)inclusive+=before;}
 if(lane==31)warp_base[warp]=inclusive;
 __syncthreads();
 if(tid==0){unsigned sum=0;
  for(unsigned w=0;w<8;++w){const unsigned n=warp_base[w];warp_base[w]=sum;sum+=n;}
  total=sum;base=atomicAdd(prime_count,sum);bad=base>capacity||sum>capacity-base;
  if(bad)atomicOr(error,2048u);
 }
 __syncthreads();if(bad)return;
 unsigned at=base+warp_base[warp]+inclusive-count;
 while(mask){const auto bit=unsigned(__ffs(mask)-1);mask&=mask-1;
  const u64 index=u64(word)*32+bit;
  if(index>=odd_count){atomicOr(error,4096u);return;}
  primes[at++]=first_odd+2*index;
 }
}
// Direct GPU divisor-axis producer -> affine phase -> exact sparse lookup.
// No billions-of-primes CPU iterator, host copy, retained table, or disk cache.
__global__ void prepare_and_strike(const u64* primes,const unsigned* prime_count,
 unsigned capacity,
 const std::uint32_t* Bglobal,unsigned bw,const std::uint32_t* P,unsigned pw,
 const u64* factors,u64 count,const unsigned* bits,u64 block_mask,u64 seed,
 Domain expected,const Domain* current,u64* proposed,unsigned* error,
 unsigned long long* prepared_and_segments){
 if(!same(expected,*current)){atomicOr(error,1u);return;}
 const unsigned n=*prime_count;
 if(n>capacity){atomicOr(error,2048u);return;}
 if(!blockIdx.x&&!threadIdx.x){prepared_and_segments[0]+=n;++prepared_and_segments[1];}
 const u64 stride=u64(gridDim.x)*blockDim.x;
 for(u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;i<n;i+=stride){
  const auto p=primes[i];
  if(p<=8000000000ull||p>128000000000ull){atomicOr(error,256u);continue;}
  const auto mu=~u64(0)/p;
  const auto pm=words_mod37(P,pw,p,mu),bm=words_mod37(Bglobal,bw,p,mu),iv=inverse_mod(pm,p);
  if(!iv)continue;
  const Phase phase{p,product37(bm?p-bm:0,iv,p,mu)};u64 hit;
  if(!first_hit(phase,expected.begin,expected.end,hit))continue;
  do{
   if(!possible_member(bits,membership_key(hit,seed,block_mask)))continue;
   const auto row=lower_bound(factors,count,hit);
   if(row<count&&factors[row]==hit)
    atomicCAS(reinterpret_cast<unsigned long long*>(proposed+row),0ull,
              static_cast<unsigned long long>(p));
  }while(next_hit(phase,expected.end,hit));
 }
}
} // namespace riecoin_r168_axis
