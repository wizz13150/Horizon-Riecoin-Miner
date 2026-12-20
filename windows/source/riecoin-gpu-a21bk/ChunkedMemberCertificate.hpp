#pragma once
#include "MemberCertificate.hpp"

// Separate successor, NOT wired into the frozen54C0 qualification image.
// Independently compute floor((2^64-1)/d) from the actual witness divisor.
// For x<2^64, q=high64(x*mu) <= floor(x/d) and differs by at most one.
// Thus x-q*d lies in [0,2d); a single subtraction gives EXACT x mod d.
namespace riecoin_r168_members_chunked {
using riecoin_r168_members::u64;
#ifdef __CUDACC__
#define R168C_HD __host__ __device__
#else
#define R168C_HD
#endif
R168C_HD inline u64 high_product(u64 a,u64 b) {
#ifdef __CUDA_ARCH__
 return __umul64hi(a,b);
#else
 // Portable32-bit decomposition, independently tested against __uint128_t.
 const u64 a0=std::uint32_t(a),a1=a>>32,b0=std::uint32_t(b),b1=b>>32;
 const u64 lo=a0*b0;
 const u64 mid=a1*b0+(lo>>32);
 const u64 next=a0*b1+std::uint32_t(mid);
 return a1*b1+(mid>>32)+(next>>32);
#endif
}
R168C_HD inline u64 reduce(u64 x,u64 divisor,u64 reciprocal) {
 const u64 q=high_product(x,reciprocal);
 const u64 r=x-q*divisor;
 return r>=divisor?r-divisor:r;
}
struct Adjusted {
 const std::uint32_t* n;
 unsigned words,stop;
 u64 first;
 R168C_HD std::uint32_t word(unsigned i)const {
  if(i>=words)return 0;
  if(i==0)return std::uint32_t(first);
  if(stop&&i<stop)return 0;
  if(stop&&i==stop)return n[i]+1u;
  return n[i];
 }
};
R168C_HD inline bool proper_member_divisor(const std::uint32_t* n,unsigned words,
 unsigned offset,u64 divisor) {
 // Bound is part of the proof that remainder<<27 cannot overflow u64.
 if(!n||!words||divisor<2||divisor>128000000000ull)return false;
 Adjusted a{n,words,0,u64(n[0])+offset};
 if(a.first>>32){a.stop=1;while(a.stop<words&&n[a.stop]==0xffffffffu)++a.stop;
  if(a.stop==words)return false;}
 bool larger=false;u64 low=0;
 for(unsigned i=0;i<words;++i){const auto w=a.word(i);if(i>=2)larger=larger||w!=0;else low|=u64(w)<<(32*i);}
 if(!larger&&low<=divisor)return false;
 const u64 reciprocal=~u64(0)/divisor;
 u64 remainder=0;
 // 37-bit divisor and <=27 input bits imply x<2^64, including d=128B.
 u64 top=u64(words)*32;
 while(top){
  const unsigned take=top>=27?27:unsigned(top);
  const u64 bit=top-take;const unsigned index=unsigned(bit/32),shift=unsigned(bit%32);
  u64 chunk=u64(a.word(index))>>shift;
  if(shift+take>32)chunk|=u64(a.word(index+1))<<(32-shift);
  chunk&=(u64(1)<<take)-1;
  remainder=reduce((remainder<<take)|chunk,divisor,reciprocal);
  top-=take;
 }
 return remainder==0;
}
#undef R168C_HD
} // namespace riecoin_r168_members_chunked
