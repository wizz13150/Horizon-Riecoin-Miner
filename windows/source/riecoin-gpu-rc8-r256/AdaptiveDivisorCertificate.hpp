#pragma once
#include "WideDivisorEnvelope.hpp"
// Independent countermeasure candidate; NOT activated in the native miner.
// Reuse the already-tested reciprocal reducer and actual member carry logic.
namespace riecoin_r222 {
using u64=std::uint64_t;
#ifdef __CUDACC__
#define R222_HD __host__ __device__
#else
#define R222_HD
#endif
R222_HD constexpr unsigned bit_width(u64 x){
 if(!x)return 0;unsigned n=1;
 if(x>>32){x>>=32;n+=32;}if(x>>16){x>>=16;n+=16;}
 if(x>>8){x>>=8;n+=8;}if(x>>4){x>>=4;n+=4;}
 if(x>>2){x>>=2;n+=2;}if(x>>1)++n;return n;
}
R222_HD constexpr unsigned safe_chunk(u64 divisor){
 const unsigned bits=bit_width(divisor);
 // At most32 input bits keeps extraction within two original32-bit words.
 return bits<32?32:64-bits;
}
R222_HD inline bool proper_member_divisor(const std::uint32_t* n,unsigned words,
 unsigned offset,u64 divisor,unsigned* reductions=nullptr){
 if(reductions)*reductions=0;
 if(!n||!words||divisor<3||divisor>riecoin_r213::maximum_divisor)return false;
 const u64 first=u64(n[0])+offset;unsigned stop=0;
 if(first>>32){stop=1;while(stop<words&&n[stop]==0xffffffffu)++stop;
  if(stop==words)return false;}
 const riecoin_r168_members_chunked::Adjusted adjusted{n,words,stop,first};
 u64 low=0,top=0;bool larger=false;
 for(unsigned j=words;j;--j){const unsigned i=j-1;const auto word=adjusted.word(i);
  if(!top&&word)top=u64(i)*32+bit_width(word);
  if(i>=2)larger=larger||word!=0;else low|=u64(word)<<(32*i);
 }
 if(!larger&&low<=divisor)return false;
 const unsigned chunk_bits=safe_chunk(divisor);
 const u64 reciprocal=~u64(0)/divisor;u64 remainder=0;
 // remainder<divisor and divisor*2^chunk_bits<=2^64, so the composed
 // word cannot overflow. Leading zero padding has no mathematical effect.
 while(top){
  const unsigned take=top>=chunk_bits?chunk_bits:unsigned(top);
  const u64 bit=top-take;const unsigned index=unsigned(bit/32),shift=unsigned(bit%32);
  u64 chunk=u64(adjusted.word(index))>>shift;
  if(shift+take>32)chunk|=u64(adjusted.word(index+1))<<(32-shift);
  chunk&=(u64(1)<<take)-1;
  remainder=riecoin_r168_members_chunked::reduce((remainder<<take)|chunk,divisor,reciprocal);
  if(reductions)++*reductions;top=bit;
 }
 return remainder==0;
}
#undef R222_HD
}
