#pragma once
#include "ExactTileRowIndex.hpp"

// Private capability only. Allocate/zero cells, then build, then validate ALL
// original keys on the same owned stream. Publish only after successful drain,
// zero errors, build_rows==validation_rows==rows and matching live ownership.
// These counts prove index construction, NOT primality/divisibility/source-copy
// credit. Original licensed factor/N40 ownership remains a prerequisite.
namespace riecoin_exact_tile {
#if defined(__CUDACC__)
#define R225_INDEX_DEVICE __device__ __forceinline__
#else
#define R225_INDEX_DEVICE inline
#endif
template<unsigned B>R225_INDEX_DEVICE void build_body(View<B>v,riecoin_r168::Domain expected,
 const riecoin_r168::Domain* live,const u64* live_generation,
 unsigned*error,unsigned long long*counts){
 if(!live||!live_generation||!riecoin_r168::same(*live,expected)||
    !riecoin_r168::same(v.domain,expected)||*live_generation!=v.generation||!v.generation||
    !expected.job||!expected.epoch||expected.begin>=expected.end||!v.cells||!v.factors||
    !v.rows||v.rows>(u64(1)<<27)||v.cell_count!=((expected.end-expected.begin-1)>>B)+1){
  atomicOr(error,1u);return;
 }
 for(u64 row=u64(blockIdx.x)*blockDim.x+threadIdx.x;row<v.rows;row+=u64(gridDim.x)*blockDim.x){
  const u64 f=v.factors[row];
  if(f<expected.begin||f>=expected.end||(row&&v.factors[row-1]>=f)){atomicOr(error,2u);continue;}
  atomicAdd(counts,1ull);const u64 tile=(f-expected.begin)>>B;
  if(row&&((v.factors[row-1]-expected.begin)>>B)==tile)continue;
  u64 end=row+1;
  while(end<v.rows&&v.factors[end]>=expected.begin&&((v.factors[end]-expected.begin)>>B)==tile)++end;
  u64 cell=0;if(!encode<B>(v.factors,v.rows,row,end,expected,cell)){atomicOr(error,4u);continue;}
  auto* target=reinterpret_cast<unsigned long long*>(const_cast<u64*>(v.cells)+tile);
  if(atomicCAS(target,0ull,static_cast<unsigned long long>(cell))!=0ull){atomicOr(error,8u);continue;}
  atomicAdd(counts+1,1ull);
 }
}
template<unsigned B>R225_INDEX_DEVICE void validate_body(View<B>v,riecoin_r168::Domain expected,
 const riecoin_r168::Domain* live,const u64* live_generation,
 unsigned*error,unsigned long long*counts){
 if(atomicOr(error,0u))return;
 if(!live||!live_generation||!riecoin_r168::same(*live,expected)||*live_generation!=v.generation){atomicOr(error,16u);return;}
 for(u64 row=u64(blockIdx.x)*blockDim.x+threadIdx.x;row<v.rows;row+=u64(gridDim.x)*blockDim.x){
  const auto result=probe(v,v.factors[row],expected,*live_generation);
  if(result.status!=Status::Present||result.row!=row){atomicOr(error,32u);continue;}
  atomicAdd(counts+2,1ull);
 }
}
template<unsigned B>__global__ void build(View<B>v,riecoin_r168::Domain expected,
 const riecoin_r168::Domain* live,const u64* live_generation,unsigned*error,unsigned long long*counts){
 build_body(v,expected,live,live_generation,error,counts);
}
template<unsigned B>__global__ void validate_all_keys(View<B>v,riecoin_r168::Domain expected,
 const riecoin_r168::Domain* live,const u64* live_generation,unsigned*error,unsigned long long*counts){
 validate_body(v,expected,live,live_generation,error,counts);
}
#undef R225_INDEX_DEVICE
} // namespace riecoin_exact_tile
