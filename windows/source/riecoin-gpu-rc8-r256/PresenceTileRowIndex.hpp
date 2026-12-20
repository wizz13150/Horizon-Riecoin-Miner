#pragma once
#include "RankedTileRowIndex.hpp"

// Independent cost witness: use the already fully verified presence directory,
// but read a nonempty cell from the ORIGINAL direct table. No rank/prefix or
// compact-cell load. This is not wired into a native executable.
#if defined(__CUDACC__)
#define R230_PRESENCE_HD __host__ __device__ __forceinline__
#else
#define R230_PRESENCE_HD inline
#endif
namespace riecoin_presence_tile {
using riecoin_exact_tile::u64;using riecoin_exact_tile::Status;
using riecoin_exact_tile::Result;
template<unsigned B>R230_PRESENCE_HD Result probe(const riecoin_ranked_tile::View<B>&v,u64 f,
 riecoin_r168::Domain expected,u64 generation){
 const auto&s=v.source;
 if(!v.published||!v.present||!s.cells||!s.factors||!s.rows||s.rows>(u64(1)<<27)||
    !s.generation||s.generation!=generation||!expected.job||!expected.epoch||
    expected.begin>=expected.end||!riecoin_r168::same(s.domain,expected)||
    s.cell_count!=((expected.end-expected.begin-1)>>B)+1||
    v.word_count!=(s.cell_count+63)/64||!v.nonzero_count||v.nonzero_count>s.cell_count)
  return {Status::Unknown,0};
 if(f<expected.begin||f>=expected.end)return {Status::Absent,0};
 const u64 tile=(f-expected.begin)>>B;
 if(!(v.present[tile>>6]&(u64(1)<<(tile&63))))return {Status::Absent,0};
 // Preserve the original raw-cell decoder, malformed-cell guards and row rank.
 return riecoin_exact_tile::probe(s,f,expected,generation);
}
template<unsigned B>R230_PRESENCE_HD u64 lookup_row(const riecoin_ranked_tile::View<B>&v,u64 generation,
 const u64*factors,u64 rows,const std::uint32_t*bloom,u64 block_mask,u64 seed,
 riecoin_r168::Domain expected,u64 f){
 if(v.source.factors==factors&&v.source.rows==rows){
  const auto r=riecoin_presence_tile::probe(v,f,expected,generation);
  if(r.status==Status::Absent)return rows;
  if(r.status==Status::Present)return r.row;
 }
 if(!riecoin_r168::possible_member(bloom,riecoin_r168::membership_key(f,seed,block_mask)))return rows;
 const auto row=riecoin_r168::lower_bound(factors,rows,f);
 return row<rows&&factors[row]==f?row:rows;
}
}
#undef R230_PRESENCE_HD
