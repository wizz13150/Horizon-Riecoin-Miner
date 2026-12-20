#pragma once
#include "WideDivisorEnvelope.hpp"
#include <cstdint>

// Private candidate: identical inverse semantics, no native activation.
// Low-bit exact division uses an inverse modulo a power of two, as in
// https://gmplib.org/manual/Exact-Division . The 5-bit seed and Newton lifting
// are established techniques, not a claim of a new inversion algorithm.
namespace riecoin_r223_batched_inverse {
using u64=std::uint64_t;
#ifdef __CUDACC__
#define R223_INV_HD __host__ __device__
#else
#define R223_INV_HD
#endif
R223_INV_HD inline unsigned trailing_zeros(u64 x) {
#ifdef __CUDA_ARCH__
  return unsigned(__ffsll(x)-1);
#elif defined(__GNUC__)
  return unsigned(__builtin_ctzll(x));
#else
  unsigned k=0;while(!(x&1)){x>>=1;++k;}return k;
#endif
}
R223_INV_HD inline std::uint32_t inverse_low20(u64 p) {
  const std::uint32_t a=std::uint32_t(p);
  std::uint32_t x=(3u*a)^2u; // a*x == 1 mod 32 for odd a.
  x*=2u-a*x;               // 10 correct low bits.
  x*=2u-a*x;               // 20 correct low bits.
  return x&((1u<<20)-1);
}
R223_INV_HD inline u64 half_many(u64 x,u64 p,std::uint32_t pinv,unsigned bits) {
  // q=-x/p mod 2^k makes x+p*q exactly divisible by 2^k.
  // 0<=x<p<=16T<2^44 and k<=20 imply x+p*q<p*2^20<2^64.
  while(bits) {
    const unsigned k=bits>20?20:bits;
    const std::uint32_t mask=(1u<<k)-1;
    const std::uint32_t q=(0u-std::uint32_t(x)*pinv)&mask;
    x=(x+p*u64(q))>>k;bits-=k;
  }
  return x;
}
template<unsigned MinimumBatch=1>
R223_INV_HD inline u64 inverse(u64 a,u64 p,unsigned* operations=nullptr,
                              bool* fallback=nullptr,unsigned* chunks=nullptr) {
  static_assert(MinimumBatch>=1&&MinimumBatch<=20,"bounded hybrid threshold");
  if(operations)*operations=0;if(fallback)*fallback=false;if(chunks)*chunks=0;
  if(p<3||p>riecoin_r213::maximum_divisor||!(p&1)||!a||a>=p)return 0;
  const auto pinv=inverse_low20(p);
  u64 u=a,v=p,x=1,y=0;unsigned work=0,groups=0;
  while(u&&v&&u!=1&&v!=1) {
    const unsigned ku=trailing_zeros(u),kv=trailing_zeros(v);
    if(ku>=MinimumBatch){u>>=ku;x=half_many(x,p,pinv,ku);groups+=(ku+19)/20;}
    else for(unsigned k=0;k<ku;++k){u>>=1;x=(x&1)?(x+p)>>1:x>>1;++groups;}
    if(kv>=MinimumBatch){v>>=kv;y=half_many(y,p,pinv,kv);groups+=(kv+19)/20;}
    else for(unsigned k=0;k<kv;++k){v>>=1;y=(y&1)?(y+p)>>1:y>>1;++groups;}
    work+=ku+kv; // Preserve the old fallback accounting, not one per chunk.
    if(!u||!v||u==1||v==1)break;
    if(u>=v){u-=v;x=x>=y?x-y:p-(y-x);}
    else {v-=u;y=y>=x?y-x:p-(x-y);}
    ++work;
    if(work>2048){
      if(operations)*operations=work;if(fallback)*fallback=true;if(chunks)*chunks=groups;
      return riecoin_r168::inverse_mod(a,p);
    }
  }
  if(operations)*operations=work;if(chunks)*chunks=groups;
  return u==1?x:v==1?y:0;
}
#undef R223_INV_HD
}
