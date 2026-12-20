#pragma once
#include <cstdint>
#if defined(__CUDACC__)
#include <cuda_runtime.h>
#define R230_ROOT_BODY __device__ __forceinline__
#else
#define R230_ROOT_BODY inline
#endif

// Orthogonal construction: small primes stay tile-owned/shared-memory;
// remaining base primes own their entire page and OR the original bitmap.
// Roots and source-prime order are unchanged. No candidate verdict/credit.
namespace riecoin_sparse_root {
// Reordering successor: run AFTER coarse(prefix), replacing the old roots
// launch. Advance prefix roots to the NEXT contiguous page; compute/strike
// remaining roots for THIS page. Only a cold range boundary needs old roots.
// The native owner must serialize this transition on its original stream;
// this primitive itself does not grant publication or stale-state immunity.
R230_ROOT_BODY void step_body(const unsigned*small,unsigned*root,unsigned count,
 unsigned split,std::uint64_t first_odd,unsigned odds,unsigned*bitmap,
 unsigned*error,unsigned id,unsigned stride){
 if(!stride||!small||!root||!bitmap||!error)return;
 if(count<10||split<10||split>count||!odds||odds>(1u<<22)||
    !first_odd||!(first_odd&1)){atomicOr(error,1024u);return;}
 for(unsigned i=id;i<count;i+=stride){
  const unsigned p=small[i];
  if(p<3||!(p&1)||p>360000){atomicOr(error,512u);continue;}
  if(i<split){
   const unsigned r=root[i];if(r>=p){atomicOr(error,512u);continue;}
   const unsigned delta=odds%p;root[i]=r>=delta?r-delta:r+p-delta;
  }else{
   const auto residue=first_odd%p;
   const unsigned r=unsigned(((residue?p-residue:0)*std::uint64_t((p+1)/2))%p);
   for(unsigned hit=r;hit<odds;hit+=p)atomicOr(bitmap+(hit>>5),1u<<(hit&31));
  }
 }
}
R230_ROOT_BODY void strike_body(const unsigned*small,const unsigned*root,
 unsigned count,unsigned split,unsigned odds,unsigned*bitmap,unsigned*error,
 unsigned id,unsigned stride){
 if(!stride||!small||!root||!bitmap||!error)return;
 if(count<10||split<10||split>count||!odds||odds>(1u<<22)){
  atomicOr(error,1024u);return;
 }
 for(unsigned i=split+id;i<count;i+=stride){
  const unsigned p=small[i],r=root[i];
  if(p<3||!(p&1)||p>360000||r>=p){atomicOr(error,512u);continue;}
  for(unsigned hit=r;hit<odds;hit+=p)atomicOr(bitmap+(hit>>5),1u<<(hit&31));
 }
}
#if defined(__CUDACC__)
__global__ void step(const unsigned*small,unsigned*root,unsigned count,
 unsigned split,std::uint64_t first_odd,unsigned odds,unsigned*bitmap,unsigned*error){
 step_body(small,root,count,split,first_odd,odds,bitmap,error,
  blockIdx.x*blockDim.x+threadIdx.x,gridDim.x*blockDim.x);
}
__global__ void strike(const unsigned*small,const unsigned*root,unsigned count,
 unsigned split,unsigned odds,unsigned*bitmap,unsigned*error){
 strike_body(small,root,count,split,odds,bitmap,error,
  blockIdx.x*blockDim.x+threadIdx.x,gridDim.x*blockDim.x);
}
#endif
}
#undef R230_ROOT_BODY
