#pragma once
#include "ExactTileRowIndex.hpp"

// Inert CPU/GPU capability, not integrated into any native route.
// Keep the original encoded cell; a small exact presence/rank directory avoids
// loading a large cell for empty tiles. rank(t)=prefix[t/64]+popcount(lowerbits).
// Publication must prove the complete presence/prefix/cell bijection and keep
// these arrays immutable for the entire query kernel, just like the old view.
#if defined(__CUDACC__)
#define R230_RANK_HD __host__ __device__ __forceinline__
#else
#define R230_RANK_HD inline
#endif
namespace riecoin_ranked_tile {
using riecoin_exact_tile::u64;using riecoin_exact_tile::u32;
using riecoin_exact_tile::Status;using riecoin_exact_tile::Result;
R230_RANK_HD unsigned popcount(u64 x){
#if defined(__CUDA_ARCH__)
 return __popcll(x);
#else
 x-=(x>>1)&0x5555555555555555ull;
 x=(x&0x3333333333333333ull)+((x>>2)&0x3333333333333333ull);
 x=(x+(x>>4))&0x0f0f0f0f0f0f0f0full;
 return unsigned((x*0x0101010101010101ull)>>56);
#endif
}
template<unsigned B>struct View{
 riecoin_exact_tile::View<B> source;
 const u64* present{};const u32* prefix{};const u64* cells{};
 u64 word_count{},nonzero_count{};
 bool published{};
};
template<unsigned B>R230_RANK_HD Result probe(const View<B>&v,u64 f,
 riecoin_r168::Domain expected,u64 generation){
 const auto& s=v.source;
 if(!v.published||!v.present||!v.prefix||!v.cells||!s.factors||!s.rows||
    s.rows>(u64(1)<<27)||!s.generation||s.generation!=generation||
    !expected.job||!expected.epoch||expected.begin>=expected.end||
    !riecoin_r168::same(s.domain,expected)||
    s.cell_count!=((expected.end-expected.begin-1)>>B)+1||
    v.word_count!=(s.cell_count+63)/64||!v.nonzero_count||v.nonzero_count>s.cell_count)
  return {Status::Unknown,0};
 if(f<expected.begin||f>=expected.end)return {Status::Absent,0};
 const u64 tile=(f-expected.begin)>>B,word=tile>>6;
 const u64 bit=u64(1)<<(tile&63),present=v.present[word];
 if(!(present&bit))return {Status::Absent,0};
 const u64 rank=u64(v.prefix[word])+popcount(present&(bit-1));
 if(rank>=v.nonzero_count)return {Status::Unknown,0};
 const u64 cell=v.cells[rank];if(!cell)return {Status::Unknown,0};
 // Reuse the ORIGINAL raw-cell codec and all its malformed-cell guards.
 // Only its one-cell coordinate changes; original source row ranks do not.
 auto one=s;one.cells=&cell;one.cell_count=1;
 one.domain.begin=expected.begin+(tile<<B);
 const u64 remaining=expected.end-one.domain.begin,width=u64(1)<<B;
 one.domain.end=one.domain.begin+(remaining<width?remaining:width);
 return riecoin_exact_tile::probe(one,f,one.domain,generation);
}
template<unsigned B>R230_RANK_HD u64 lookup_row(const View<B>&v,u64 generation,
 const u64* factors,u64 rows,const std::uint32_t* bloom,u64 block_mask,u64 seed,
 riecoin_r168::Domain expected,u64 f){
 if(v.source.factors==factors&&v.source.rows==rows){
  const auto r=probe(v,f,expected,generation);
  if(r.status==Status::Absent)return rows;
  if(r.status==Status::Present)return r.row;
 }
 if(!riecoin_r168::possible_member(bloom,riecoin_r168::membership_key(f,seed,block_mask)))return rows;
 const auto row=riecoin_r168::lower_bound(factors,rows,f);
 return row<rows&&factors[row]==f?row:rows;
}
}
#undef R230_RANK_HD
