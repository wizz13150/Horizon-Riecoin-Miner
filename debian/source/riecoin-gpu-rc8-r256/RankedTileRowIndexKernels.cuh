#pragma once
#include "RankedTileRowIndex.hpp"

// Bounded setup only: <=2^24 source cells, <=262144 bitmap words and <=1024
// prefix groups. A serial scan per small group avoids a new CUB/library or
// synchronization contract. Every key AND every original cell is checked
// before native publication. These counts grant no primality/source credit.
namespace riecoin_ranked_tile {
#if defined(__CUDACC__)
#define R230_RANK_DEV __device__ __forceinline__
#else
#define R230_RANK_DEV inline
#endif
constexpr u64 max_cells=u64(1)<<24;
constexpr unsigned prefix_group=256;
template<unsigned B>R230_RANK_DEV bool source_ok(riecoin_exact_tile::View<B>s,
 const u64* generation,unsigned*error){
 if(!generation||!s.cells||!s.factors||!s.rows||!s.generation||*generation!=s.generation||
    !s.domain.job||!s.domain.epoch||s.domain.begin>=s.domain.end||s.rows>(u64(1)<<27)||
    s.cell_count!=((s.domain.end-s.domain.begin-1)>>B)+1||s.cell_count>max_cells){atomicOr(error,1u);return false;}
 return !atomicOr(error,0u);
}
template<unsigned B>R230_RANK_DEV void presence_body(riecoin_exact_tile::View<B>s,
 const u64* generation,u64*present,u64 words,unsigned*error){
 if(!source_ok(s,generation,error)||words!=(s.cell_count+63)/64){atomicOr(error,2u);return;}
 for(u64 word=u64(blockIdx.x)*blockDim.x+threadIdx.x;word<words;word+=u64(gridDim.x)*blockDim.x){
  u64 bits=0;for(unsigned b=0;b<64&&64*word+b<s.cell_count;++b)if(s.cells[64*word+b])bits|=u64(1)<<b;
  present[word]=bits;
 }
}
R230_RANK_DEV void local_prefix_body(const u64*present,u64 words,u32*partial,u32*sums){
 const u64 groups=(words+prefix_group-1)/prefix_group;
 for(u64 group=u64(blockIdx.x)*blockDim.x+threadIdx.x;group<groups;group+=u64(gridDim.x)*blockDim.x){
  u32 sum=0;for(u64 word=group*prefix_group;word<words&&word<(group+1)*prefix_group;++word){partial[word]=sum;sum+=popcount(present[word]);}
  sums[group]=sum;
 }
}
R230_RANK_DEV void top_prefix_body(const u32*sums,u64 groups,u32*offset,u32*prefix,
 u64 words,u64 expected,unsigned*error){
 if(blockIdx.x||threadIdx.x)return;
 if(!groups||groups>1024||expected>max_cells){atomicOr(error,4u);return;}
 u64 sum=0;for(u64 g=0;g<groups;++g){offset[g]=u32(sum);sum+=sums[g];}
 if(sum!=expected||sum>max_cells){atomicOr(error,8u);return;}
 prefix[words]=u32(sum);
}
template<unsigned B>R230_RANK_DEV void scatter_body(riecoin_exact_tile::View<B>s,
 const u64*present,const u32*partial,const u32*offset,u32*prefix,u64*compact,
 u64 words,u64 count,unsigned*error){
 if(atomicOr(error,0u))return;
 for(u64 word=u64(blockIdx.x)*blockDim.x+threadIdx.x;word<words;word+=u64(gridDim.x)*blockDim.x){
  u64 at=u64(partial[word])+offset[word/prefix_group];prefix[word]=u32(at);
  const u64 bits=present[word];for(unsigned b=0;b<64;++b)if(bits&(u64(1)<<b)){
   const u64 tile=64*word+b;if(tile>=s.cell_count||at>=count){atomicOr(error,16u);continue;}
   compact[at++]=s.cells[tile];
  }
 }
}
template<unsigned B>R230_RANK_DEV void validate_cells_body(View<B>v,const u64*generation,
 unsigned*error,unsigned long long*counts){
 if(!source_ok(v.source,generation,error))return;
 u64 checked=0;
 for(u64 word=u64(blockIdx.x)*blockDim.x+threadIdx.x;word<v.word_count;word+=u64(gridDim.x)*blockDim.x){
  u64 at=v.prefix[word];const u64 end=v.prefix[word+1],bits=v.present[word];
  if(end<at||end>v.nonzero_count||end-at!=popcount(bits)){atomicOr(error,32u);continue;}
  for(unsigned b=0;b<64;++b){const u64 tile=64*word+b;const bool present=(bits>>b)&1;
   if(tile>=v.source.cell_count){if(present)atomicOr(error,64u);continue;}
   const u64 raw=v.source.cells[tile];
   if(present!=bool(raw)){atomicOr(error,128u);continue;}
   if(present){if(at>=end||v.cells[at++]!=raw){atomicOr(error,256u);continue;}}
   ++checked;
  }
 }
 if(checked)atomicAdd(counts+1,static_cast<unsigned long long>(checked));
}
template<unsigned B>R230_RANK_DEV void validate_keys_body(View<B>v,const u64*generation,
 unsigned*error,unsigned long long*counts){
 if(!source_ok(v.source,generation,error))return;
 // This is a candidate being VERIFIED, not a published native capability.
 v.published=true;u64 checked=0;
 for(u64 row=u64(blockIdx.x)*blockDim.x+threadIdx.x;row<v.source.rows;row+=u64(gridDim.x)*blockDim.x){
  const auto r=probe(v,v.source.factors[row],v.source.domain,*generation);
  if(r.status!=Status::Present||r.row!=row){atomicOr(error,512u);continue;}++checked;
 }
 if(checked)atomicAdd(counts,static_cast<unsigned long long>(checked));
}
template<unsigned B>__global__ void make_presence(riecoin_exact_tile::View<B>s,const u64*g,u64*p,u64 words,unsigned*e){presence_body(s,g,p,words,e);}
__global__ void local_prefix(const u64*p,u64 words,u32*partial,u32*sums){local_prefix_body(p,words,partial,sums);}
__global__ void top_prefix(const u32*s,u64 groups,u32*offset,u32*prefix,u64 words,u64 count,unsigned*e){top_prefix_body(s,groups,offset,prefix,words,count,e);}
template<unsigned B>__global__ void scatter(riecoin_exact_tile::View<B>s,const u64*p,const u32*part,const u32*off,u32*prefix,u64*c,u64 words,u64 count,unsigned*e){scatter_body(s,p,part,off,prefix,c,words,count,e);}
template<unsigned B>__global__ void validate_cells(View<B>v,const u64*g,unsigned*e,unsigned long long*c){validate_cells_body(v,g,e,c);}
template<unsigned B>__global__ void validate_keys(View<B>v,const u64*g,unsigned*e,unsigned long long*c){validate_keys_body(v,g,e,c);}
#undef R230_RANK_DEV
}
