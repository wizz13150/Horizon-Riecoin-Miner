#pragma once
#include <cstdint>
// Include after the original exact-index definitions. Private research only.
// Negative membership is licensed by a completed source-coverage audit, never
// by a host enable flag. It is an absence proof, NOT a divisor/prime verdict.
#ifdef __CUDACC__
#define R254_BLOOM_HD __host__ __device__
#else
#define R254_BLOOM_HD
#endif
namespace riecoin_r254_bloom {
using u64=std::uint64_t;
constexpr unsigned published_tag=0x42435031u;
struct Coverage {
 const u64* factors=nullptr;
 const std::uint32_t* bits=nullptr;
 u64 rows=0,block_mask=0,seed=0,generation=0,source_generation=0,checked=0;
 riecoin_r168::Domain domain{};
 unsigned published=0;
 // Consumer accounting is separate from immutable publication metadata.
 unsigned long long consumer_pages=0,fallback_pages=0;
};
R254_BLOOM_HD inline bool same_domain(riecoin_r168::Domain a,riecoin_r168::Domain b){
 return a.job==b.job&&a.epoch==b.epoch&&a.begin==b.begin&&a.end==b.end;
}
class Bound {
 const std::uint32_t* bits_=nullptr;
 u64 block_mask_=0,seed_=0;
 bool licensed_=false;
public:
 R254_BLOOM_HD Bound()=default;
 // Bind ONCE outside the divisor/member loops. The original stream must order
 // audit -> finalize -> consumer, and source arrays remain immutable until drain.
 R254_BLOOM_HD static Bound bind(const Coverage* c,const u64* generation,
   const u64* factors,u64 rows,const std::uint32_t* bits,u64 mask,u64 seed,
   riecoin_r168::Domain domain,u64 source_generation){
  Bound b;
  if(!c||!generation||!bits||!factors||!rows||domain.begin>=domain.end)return b;
  if(c->published!=published_tag||c->checked!=rows||c->rows!=rows||
    c->factors!=factors||c->bits!=bits||c->block_mask!=mask||c->seed!=seed||
    c->generation!=*generation||c->source_generation!=source_generation||
    !same_domain(c->domain,domain))return b;
  b.bits_=bits;b.block_mask_=mask;b.seed_=seed;b.licensed_=true;return b;
 }
 R254_BLOOM_HD bool licensed()const{return licensed_;}
 R254_BLOOM_HD bool absent(u64 factor)const{
  return licensed_&&!riecoin_r168::possible_member(bits_,riecoin_r168::membership_key(factor,seed_,block_mask_));
 }
 template<unsigned B> R254_BLOOM_HD u64 lookup(const riecoin_exact_tile::View<B>& index,
   const u64* generation,const u64* factors,u64 rows,const std::uint32_t* bits,
   u64 mask,u64 seed,riecoin_r168::Domain domain,u64 factor)const{
  if(absent(factor))return rows;
  return riecoin_exact_tile::lookup_row(index,generation,factors,rows,bits,mask,seed,domain,factor);
 }
};
}
#undef R254_BLOOM_HD
