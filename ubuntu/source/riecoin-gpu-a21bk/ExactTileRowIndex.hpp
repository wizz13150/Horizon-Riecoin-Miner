#pragma once
#include "WideSparseDivisor.hpp"
#include <cstdint>

// Independent R225/R226 structural candidate, not wired into the R227 pair.
// Replace probabilistic membership THEN global binary search with an EXACT
// tile cell carrying local low bits AND original row rank. Small-container
// precedent (not our exact layout): https://arxiv.org/abs/1402.6407
// Preserved relation: probe(F)==Present(row) iff original_sorted_F[row]==F.
// Unknown metadata NEVER licenses a negative: caller must use the old lookup.
#if defined(__CUDACC__)
#define R227T_HD __host__ __device__ __forceinline__
#else
#define R227T_HD inline
#endif
namespace riecoin_exact_tile {
using u64=std::uint64_t;using u32=std::uint32_t;
enum class Status:u32 { Absent=0,Present=1,Unknown=2 };
struct Result {Status status;u32 row;};
constexpr u64 row_mask=(u64(1)<<27)-1;
constexpr u64 tag_mask=u64(3)<<62;
template<unsigned Bits>struct View {
 static_assert(Bits>=8&&Bits<=17,"bounded two-value cell packing");
 const u64* cells=nullptr;const u64* factors=nullptr;
 u64 rows=0,cell_count=0;
 riecoin_r168::Domain domain{};u64 generation=0;
};
template<unsigned B>R227T_HD Result probe(const View<B>&v,u64 f,
 riecoin_r168::Domain expected,u64 generation){
 constexpr u64 low_mask=(u64(1)<<B)-1,count_mask=(u64(1)<<(B+1))-1;
 if(!v.cells||!v.factors||!v.rows||v.rows>(u64(1)<<27)||
    !v.generation||v.generation!=generation||!riecoin_r168::same(v.domain,expected)||
    !expected.job||!expected.epoch||expected.begin>=expected.end)
  return {Status::Unknown,0};
 if(f<expected.begin||f>=expected.end)return {Status::Absent,0};
 const u64 tile=(f-expected.begin)>>B;if(tile>=v.cell_count)return {Status::Unknown,0};
 const u64 cell=v.cells[tile],tag=cell>>62,low=(f-expected.begin)&low_mask;
 if(!tag)return {cell?Status::Unknown:Status::Absent,0};
 u64 row=0;
 if(tag==1){
  const u64 allowed=tag_mask|(row_mask<<B)|low_mask;
  if(cell&~allowed)return {Status::Unknown,0};
  if((cell&low_mask)!=low)return {Status::Absent,0};
  row=(cell>>B)&row_mask;
 }else if(tag==2){
  const u64 allowed=tag_mask|(row_mask<<(2*B))|((u64(1)<<(2*B))-1);
  if(cell&~allowed)return {Status::Unknown,0};
  const auto first=cell&low_mask,second=(cell>>B)&low_mask;
  if(first>=second)return {Status::Unknown,0};
  if(low!=first&&low!=second)return {Status::Absent,0};
  row=((cell>>(2*B))&row_mask)+(low==second);
 }else{
  const u64 allowed=tag_mask|row_mask|(count_mask<<27);
  if(cell&~allowed)return {Status::Unknown,0};
  const u64 begin=cell&row_mask,count=(cell>>27)&count_mask;
  if(count<3||count>(u64(1)<<B)||begin>v.rows||count>v.rows-begin)return {Status::Unknown,0};
  u64 lo=begin,hi=begin+count;
  while(lo<hi){const u64 mid=lo+(hi-lo)/2;if(v.factors[mid]<f)lo=mid+1;else hi=mid;}
  if(lo==begin+count||v.factors[lo]!=f)return {Status::Absent,0};
  row=lo;
 }
 if(row>=v.rows||v.factors[row]!=f)return {Status::Unknown,0};
 return {Status::Present,static_cast<u32>(row)};
}

// Native bridge: Unknown/stale/mismatched index uses the ORIGINAL Bloom plus
// exact global lookup. An index never grants a divisor or source-copy credit.
template<unsigned B>R227T_HD u64 lookup_row(const View<B>&v,const u64* generation,
 const u64* factors,u64 rows,const std::uint32_t* bloom,u64 block_mask,u64 seed,
 riecoin_r168::Domain expected,u64 f){
 if(generation&&v.factors==factors&&v.rows==rows){
  const auto result=probe(v,f,expected,*generation);
  if(result.status==Status::Absent)return rows;
  if(result.status==Status::Present)return result.row;
 }
 if(!riecoin_r168::possible_member(bloom,riecoin_r168::membership_key(f,seed,block_mask)))return rows;
 const auto row=riecoin_r168::lower_bound(factors,rows,f);
 return row<rows&&factors[row]==f?row:rows;
}

// One immutable cell from a sorted, licensed contiguous tile group. Producer
// validates strict factor order/range and sole tile ownership BEFORE activation.
template<unsigned B>R227T_HD bool encode(const u64* factors,u64 rows,u64 begin,u64 end,
 riecoin_r168::Domain domain,u64&cell){
 constexpr u64 mask=(u64(1)<<B)-1;
 if(!factors||begin>=end||end>rows||rows>(u64(1)<<27)||domain.begin>=domain.end||
    factors[begin]<domain.begin||factors[end-1]>=domain.end)return false;
 const u64 tile=(factors[begin]-domain.begin)>>B;
 if(((factors[end-1]-domain.begin)>>B)!=tile||end-begin>(u64(1)<<B))return false;
 const u64 low=(factors[begin]-domain.begin)&mask,count=end-begin;
 if(count==1)cell=(u64(1)<<62)|(begin<<B)|low;
 else if(count==2){
  const u64 other=(factors[begin+1]-domain.begin)&mask;if(low>=other)return false;
  cell=(u64(2)<<62)|(begin<<(2*B))|(other<<B)|low;
 }else cell=tag_mask|(count<<27)|begin;
 return true;
}
} // namespace riecoin_exact_tile
#undef R227T_HD
