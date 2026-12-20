#pragma once
#include "BatchedBinaryInverse.hpp"

// Independent R227 table-free candidate. Known REDC capability, not a claim
// of a new arithmetic algorithm: https://arxiv.org/abs/1303.0328
// Keep the canonical inverse interface: all member shifts need it. The scale
// normalization is INCLUDED, not hidden behind the proposed C cancellation.
namespace riecoin_r227_scaled {
using u64=std::uint64_t;using u32=std::uint32_t;
#if defined(__CUDACC__)
#define R227S_HD __host__ __device__ __forceinline__
#else
#define R227S_HD inline
#endif
struct Modulus {u64 p,negative_inverse;};
R227S_HD Modulus modulus(u64 p){
 if(p<3||p>riecoin_r213::maximum_divisor||!(p&1))return {0,0};
 u64 x=(3*p)^2;
 for(unsigned i=0;i<4;++i)x*=2-p*x;
 return {p,0-x};
}
// t=hi*2^64+lo, 0<=hi<p. Exact 128->44-bit Montgomery reduction.
R227S_HD u64 reduce(u64 lo,u64 hi,Modulus m){
 const u64 q=lo*m.negative_inverse;
 u64 y=hi+riecoin_r168::high_product(q,m.p)+(lo!=0);
 if(y>=m.p)y-=m.p;return y;
}
R227S_HD u64 words_scaled(const u32* words,unsigned count,Modulus m){
 u64 r=0;
 for(unsigned i=0;i<count;i+=2){
  const u64 digit=u64(words[i])|(i+1<count?u64(words[i+1])<<32:0);
  const u64 x=digit+r;r=reduce(x,x<digit,m);
 }
 return r;
}
R227S_HD u64 canonical_inverse(const u32* P,unsigned words,u64 d){
 if(!P||!words||words>40)return 0;
 while(words&&!P[words-1])--words;
 if(!words)return 0;
 const auto m=modulus(d);if(!m.p)return 0;
 const auto transformed=words_scaled(P,words,m);
 u64 iv=riecoin_r223_batched_inverse::inverse<1>(transformed,d);
 if(!iv)return 0;
 for(unsigned i=0;i<(words+1)/2;++i)iv=reduce(iv,0,m);
 return iv;
}
#undef R227S_HD
} // namespace riecoin_r227_scaled
