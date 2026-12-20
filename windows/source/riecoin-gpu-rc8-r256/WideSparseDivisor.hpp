#pragma once
#include <cstdint>
#include <limits>

// Exact sparse affine-divisor filter, NOT a primality test. A licensed row is
// N(F)=B+P*F, with N(F)>divisor throughout the admitted interval. Neither a
// probable-prime verdict nor an Euler invocation can issue a certificate.
#ifdef __CUDACC__
#define R168_HD __host__ __device__
#else
#define R168_HD
#endif
namespace riecoin_r168 {
using u64=std::uint64_t;
struct Domain {u64 job,epoch,begin,end;};
struct Phase {u64 divisor,root;};
struct Witness {u64 factor,divisor;};
R168_HD inline bool same(Domain a,Domain b){
 return a.job==b.job&&a.epoch==b.epoch&&a.begin==b.begin&&a.end==b.end;
}
R168_HD inline u64 addmod(u64 a,u64 b,u64 p){
 // a,b<p. Subtraction form also handles divisors above 2^63.
 return a>=p-b?a-(p-b):a+b;
}
R168_HD inline u64 mulmod(u64 a,u64 b,u64 p){
 u64 out=0;a%=p;
 while(b){if(b&1)out=addmod(out,a,p);b>>=1;if(b)a=addmod(a,a,p);}
 return out;
}
R168_HD inline u64 inverse_mod(u64 a,u64 p){
 if(p<2||!a||a>=p)return 0;
 u64 r0=p,r1=a,t0=0,t1=1;
 while(r1){
  const u64 q=r0/r1,r2=r0%r1,product=mulmod(t1,q%p,p);
  const u64 t2=t0>=product?t0-product:p-(product-t0);
  r0=r1;r1=r2;t0=t1;t1=t2;
 }
 return r0==1?t0:0;
}
R168_HD inline u64 high_product(u64 a,u64 b){
#ifdef __CUDA_ARCH__
 return __umul64hi(a,b);
#else
 const u64 a0=std::uint32_t(a),a1=a>>32,b0=std::uint32_t(b),b1=b>>32;
 const u64 w0=a0*b0,t=a1*b0+(w0>>32);
 const u64 w1=u64(std::uint32_t(t))+a0*b1;
 return a1*b1+(t>>32)+(w1>>32);
#endif
}
// Reciprocal reduction, licensed ONLY for 2<=p<=128B and x<2^54.
// mu=floor((2^64-1)/p). The quotient estimate is never too high and is
// at most one low here; two corrections conservatively cover endpoints.
R168_HD inline u64 reduce37(u64 x,u64 p,u64 mu){
 u64 r=x-high_product(x,mu)*p;
 if(r>=p)r-=p;if(r>=p)r-=p;return r;
}
R168_HD inline u64 product37(u64 a,u64 b,u64 p,u64 mu){
 u64 r=reduce37(a*(b>>32),p,mu);
 r=reduce37((r<<16)+a*((b>>16)&65535),p,mu);
 return reduce37((r<<16)+a*(b&65535),p,mu);
}
R168_HD inline u64 words_mod37(const std::uint32_t* words,unsigned count,u64 p,u64 mu){
 u64 r=0;for(unsigned i=count;i;--i){
  r=reduce37((r<<16)+(words[i-1]>>16),p,mu);
  r=reduce37((r<<16)+(words[i-1]&65535),p,mu);
 }return r;
}
// Binding B/P residues and the strict lower bound to the real immutable job
// remains the caller's obligation; this function verifies the modular licence.
// Composite divisors are valid too, provided they are proper divisors.
R168_HD inline bool license(u64 p,u64 bmod,u64 pmod,u64 inverse,
                           u64 strict_candidate_lower_bound,Phase& out){
 if(p<2||strict_candidate_lower_bound<=p||bmod>=p||!pmod||pmod>=p||
    !inverse||inverse>=p||mulmod(pmod,inverse,p)!=1)return false;
 Phase v{p,mulmod(bmod?p-bmod:0,inverse,p)};out=v;return true;
}
R168_HD inline bool first_hit(Phase phase,u64 begin,u64 end,u64& hit){
 if(phase.divisor<2||phase.root>=phase.divisor||begin>=end)return false;
 const auto rem=begin%phase.divisor;
 const auto delta=phase.root>=rem?phase.root-rem:phase.divisor-(rem-phase.root);
 // The half-open interval check precedes addition: no UINT64 wraparound.
 if(delta>=end-begin)return false;
 hit=begin+delta;return true;
}
R168_HD inline bool next_hit(Phase phase,u64 end,u64& hit){
 if(hit>=end||phase.divisor>=end-hit)return false;
 hit+=phase.divisor;return true;
}
R168_HD inline bool verify(Phase phase,Witness w,Domain domain){
 return phase.divisor>=2&&phase.root<phase.divisor&&
   w.divisor==phase.divisor&&w.factor>=domain.begin&&w.factor<domain.end&&
   w.factor%phase.divisor==phase.root;
}
R168_HD inline u64 lower_bound(const u64* factors,u64 count,u64 wanted){
 u64 lo=0,hi=count;while(lo<hi){const auto mid=lo+(hi-lo)/2;
  if(factors[mid]<wanted)lo=mid+1;else hi=mid;}return lo;
}
// Deliberately independent of affine phases: check the REAL candidate limbs.
// Binary Horner avoids 96/64 overflow for arbitrary 64-bit divisors.
R168_HD inline u64 words_mod(const std::uint32_t* words,unsigned count,u64 p){
 u64 r=0;
 for(unsigned i=count;i;--i)for(unsigned bit=32;bit;--bit){
  r=addmod(r,r,p);
  if((words[i-1]>>(bit-1))&1u)r=addmod(r,1,p);
 }
 return r;
}
R168_HD inline bool proper_divisor(const std::uint32_t* words,unsigned count,u64 p){
 if(p<2||!words||!count)return false;
 bool larger=false;for(unsigned i=2;i<count;++i)larger=larger||words[i]!=0;
 const u64 low=u64(words[0])|(count>1?u64(words[1])<<32:0);
 if(!larger&&low<=p)return false;
 return words_mod(words,count,p)==0;
}
// Exact factor-only acceptance for a pooled row. Uses the independent BINARY
// limb reduction, not the reciprocal phase producer or its modular inverse.
// The caller binds these immutable words to the licensed GLOBAL affine job.
// This path is intentionally conservative when B alone is not already >p.
R168_HD inline bool affine_divisor(const std::uint32_t* base,unsigned bw,
 const std::uint32_t* primorial,unsigned pw,u64 factor,u64 p){
 if(!base||!primorial||!bw||!pw||p<2)return false;
 bool larger=false;for(unsigned i=2;i<bw;++i)larger=larger||base[i]!=0;
 const u64 low=u64(base[0])|(bw>1?u64(base[1])<<32:0);
 if(!larger&&low<=p)return false;
 const u64 bm=words_mod(base,bw,p),pm=words_mod(primorial,pw,p);
 return addmod(bm,mulmod(pm,factor%p,p),p)==0;
}
struct MembershipKey {u64 block;unsigned a,b;};
R168_HD inline MembershipKey membership_key(u64 factor,u64 seed,u64 block_mask){
 // Public-domain SplitMix64 output mixer, Sebastiano Vigna2015:
 // https://prng.di.unimi.it/splitmix64.c . NOT a rejection certificate.
 u64 z=factor+seed+0x9e3779b97f4a7c15ull;
 z=(z^(z>>30))*0xbf58476d1ce4e5b9ull;
 z=(z^(z>>27))*0x94d049bb133111ebull;z^=z>>31;
 return {(z>>32)&block_mask,unsigned(z&511),unsigned((z>>9)&511)};
}
R168_HD inline bool possible_member(const std::uint32_t* bits,MembershipKey key){
 const auto first=bits[key.block*16+(key.a>>5)];
 const auto second=bits[key.block*16+(key.b>>5)];
 return (first&(1u<<(key.a&31)))&&(second&(1u<<(key.b&31)));
}
} // namespace riecoin_r168
#undef R168_HD
