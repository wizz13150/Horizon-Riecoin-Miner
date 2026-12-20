#pragma once
#include "WideSparseDivisor.hpp"
#include "ChunkedMemberCertificate.hpp"
#include <cstdint>

// Independent wide/extreme lane. Not wired into the source326 native miner.
// p<=16T gives x below2^61 in the existing split16 modular products, so the
// reciprocal estimate can be checked against the entire uint64 input bound.
// No need to replace these operations merely because their old name says37.
namespace riecoin_r213 {
using u64=std::uint64_t;
constexpr u64 maximum_divisor=16000000000000ull;
#ifdef __CUDACC__
#define R213_HD __host__ __device__
#else
#define R213_HD
#endif
struct WideWitness {u64 divisor;std::uint32_t row;std::uint32_t member;};
static_assert(sizeof(WideWitness)==16,"Wide proof must not truncate a44bit divisor");
R213_HD inline bool valid_member_divisor(unsigned member,u64 divisor){
 return member<7&&divisor>1000000000ull&&divisor<=maximum_divisor&&(divisor&1u);
}
R213_HD inline bool valid(WideWitness w,u64 rows){
 return rows<=(u64(1)<<27)&&w.row<rows&&valid_member_divisor(w.member,w.divisor);
}
// a*x == u (mod p), a*y == v (mod p); halving an odd coefficient adds p
// before division by2. p<2^44 makes both additions provably non-overflowing.
// This is a variable-time binary extendedGCD, not a claim to implement safegcd.
// Defensive fallback preserves semantics; it is explicitly observable in tests.
R213_HD inline u64 inverse_binary(u64 a,u64 p,unsigned* operations=nullptr,bool* fallback=nullptr){
 if(operations)*operations=0;if(fallback)*fallback=false;
 if(p<3||p>maximum_divisor||!(p&1)||!a||a>=p)return 0;
 u64 u=a,v=p,x=1,y=0;unsigned work=0;
 while(u&&v&&u!=1&&v!=1){
  while(u&&!(u&1)){u>>=1;x=(x&1)?(x+p)>>1:x>>1;++work;}
  while(v&&!(v&1)){v>>=1;y=(y&1)?(y+p)>>1:y>>1;++work;}
  if(!u||!v||u==1||v==1)break;
  if(u>=v){u-=v;x=x>=y?x-y:p-(y-x);}
  else {v-=u;y=y>=x?y-x:p-(x-y);}
  ++work;
  if(work>2048){
   if(operations)*operations=work;if(fallback)*fallback=true;
   return riecoin_r168::inverse_mod(a,p);
  }
 }
 if(operations)*operations=work;
 return u==1?x:v==1?y:0;
}
R213_HD inline u64 multiply(u64 a,u64 b,u64 p){
 return riecoin_r168::product37(a,b,p,~u64(0)/p);
}
R213_HD inline u64 words_mod(const std::uint32_t* words,unsigned count,u64 p){
 return riecoin_r168::words_mod37(words,count,p,~u64(0)/p);
}
// Independent exact verifier, MSB-first bits grouped19 at a time. Proper
// divisor and member-offset carry checks stay separate from the producer.
R213_HD inline bool proper_member_divisor19(const std::uint32_t* n,unsigned words,
 unsigned offset,u64 divisor){
 if(!n||!words||divisor<3||divisor>maximum_divisor)return false;
 const u64 first=u64(n[0])+offset;unsigned stop=0;
 if(first>>32){stop=1;while(stop<words&&n[stop]==0xffffffffu)++stop;if(stop==words)return false;}
 u64 low=0;bool larger=false;
 const riecoin_r168_members_chunked::Adjusted adjusted{n,words,stop,first};
 for(unsigned j=words;j;--j){const unsigned i=j-1;std::uint32_t word=n[i];
  if(!i)word=std::uint32_t(first);else if(stop&&i<stop)word=0;else if(stop&&i==stop)++word;
  if(i>=2)larger=larger||word!=0;else low|=u64(word)<<(32*i);
 }
 const u64 reciprocal=~u64(0)/divisor;u64 r=0,top=u64(words)*32;
 while(top){const unsigned take=top>=19?19:unsigned(top);const u64 bit=top-take;
  const unsigned index=unsigned(bit/32),shift=unsigned(bit%32);
  u64 chunk=u64(adjusted.word(index))>>shift;
  if(shift+take>32)chunk|=u64(adjusted.word(index+1))<<(32-shift);
  chunk&=(u64(1)<<take)-1;
  r=riecoin_r168_members_chunked::reduce((r<<take)+chunk,divisor,reciprocal);top=bit;
 }
 return (larger||low>divisor)&&r==0;
}
#undef R213_HD
}
