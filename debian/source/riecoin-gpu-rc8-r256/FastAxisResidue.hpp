#pragma once
#include "WideDivisorEnvelope.hpp"
#include <cstdint>

// Private R223 successor, not native-active. The original proper-divisor
// verifier remains independent. This optimizes only proposal preparation.
namespace riecoin_r223_fast_axis {
using u64=std::uint64_t;
#ifdef __CUDACC__
#define R223_FAST_HD __host__ __device__
#else
#define R223_FAST_HD
#endif

struct Modulus {
  u64 p,reciprocal;
  unsigned chunk_bits;
};

R223_FAST_HD inline unsigned width(u64 x) {
#ifdef __CUDA_ARCH__
  return x?64-unsigned(__clzll(x)):0;
#else
  unsigned bits=0;
  for(;x;x>>=1)++bits;
  return bits;
#endif
}

// For r<p and k<=64-bit_width(p-1), (r<<k)+chunk fits uint64 exactly.
// Cap k at32 so extraction spans at most two input uint32 words.
R223_FAST_HD inline Modulus modulus(u64 p) {
  if(p<3||p>riecoin_r213::maximum_divisor)return {0,0,0};
  const unsigned safe=64-width(p-1);
  return {p,~u64(0)/p,safe<32?safe:32};
}

R223_FAST_HD inline u64 reduce(u64 x,const Modulus& m) {
  // floor((2^64-1)/p) yields an underestimate by at most one for x<2^64.
  // Keep the original conservative second correction.
  return riecoin_r168::reduce37(x,m.p,m.reciprocal);
}

R223_FAST_HD inline u64 words_mod(const std::uint32_t* words,unsigned count,
                                const Modulus& m) {
  if(!words||!m.p)return 0;
  while(count&&!words[count-1])--count;
  u64 remaining=u64(count)*32,r=0;
  while(remaining) {
    const unsigned take=remaining<m.chunk_bits?unsigned(remaining):m.chunk_bits;
    const u64 bit=remaining-take;
    const unsigned index=unsigned(bit/32),shift=unsigned(bit%32);
    u64 chunk=u64(words[index])>>shift;
    if(shift+take>32)chunk|=u64(words[index+1])<<(32-shift);
    chunk&=(u64(1)<<take)-1;
    r=reduce((r<<take)+chunk,m);
    remaining=bit;
  }
  return r;
}

R223_FAST_HD inline u64 offset_product(unsigned offset,u64 inverse,
                                     const Modulus& m) {
  const u64 a=offset<m.p?u64(offset):u64(offset)%m.p;
  // a<=floor((2^64-1)/p), inverse<p => a*inverse cannot overflow.
  // Actual small constellation offsets take this one-reduction branch.
  if(a<=m.reciprocal)return reduce(a*inverse,m);
  return riecoin_r168::product37(a,inverse,m.p,m.reciprocal);
}

#undef R223_FAST_HD
} // namespace riecoin_r223_fast_axis
