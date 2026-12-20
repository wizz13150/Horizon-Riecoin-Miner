#pragma once
#include "FastAxisResidue.hpp"

// Private exact truncated-reciprocal candidate; not native-active.
namespace riecoin_r223_high32_axis {
using u64=std::uint64_t;
using Modulus=riecoin_r223_fast_axis::Modulus;
#ifdef __CUDACC__
#define R223_H32_HD __host__ __device__
#else
#define R223_H32_HD
#endif
R223_H32_HD inline Modulus modulus(u64 p){return riecoin_r223_fast_axis::modulus(p);}
R223_H32_HD inline u64 reduce(u64 x,const Modulus& m) {
  if(m.p>0xffffffffull) {
    // mu=floor((2^64-1)/p)<2^32. Ignoring the low32 bits of x
    // contributes <1 quotient unit; reciprocal truncation contributes <1.
    // Hence q<=floor(x/p)<=q+2, so exactly the existing two corrections suffice.
    const auto hi=std::uint32_t(x>>32),mu=std::uint32_t(m.reciprocal);
#ifdef __CUDA_ARCH__
    const std::uint32_t q=__umulhi(hi,mu);
#else
    const std::uint32_t q=std::uint32_t((u64(hi)*mu)>>32);
#endif
    // q*p<=x, thus the subtraction/product cannot overflow; r<3p<2^46.
    u64 r=x-u64(q)*m.p;
    if(r>=m.p)r-=m.p;
    if(r>=m.p)r-=m.p;
    return r;
  }
  return riecoin_r223_fast_axis::reduce(x,m);
}
R223_H32_HD inline u64 words_mod(const std::uint32_t* words,unsigned count,const Modulus& m) {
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
    r=riecoin_r223_high32_axis::reduce((r<<take)+chunk,m);remaining=bit;
  }
  return r;
}
R223_H32_HD inline u64 offset_product(unsigned offset,u64 inverse,const Modulus& m) {
  const u64 a=offset<m.p?u64(offset):u64(offset)%m.p;
  if(a<=m.reciprocal)return riecoin_r223_high32_axis::reduce(a*inverse,m);
  return riecoin_r168::product37(a,inverse,m.p,m.reciprocal);
}
#undef R223_H32_HD
}
