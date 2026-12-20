#pragma once
// Experimental independent radix-2^52, eight-number Fermat base-2 engine.
// Exact verdict contract; no probabilistic admission or changed sieve population.
// Every vector lane has its own modulus, exponent and Montgomery constant.
#include <immintrin.h>
#include <gmpxx.h>
#include <cstdint>
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif

namespace riecoin_ifma52 {
#define RI_IFMA __attribute__((target("avx512f,avx512dq,avx512ifma")))
#define RI_IFMA_BASELINE __attribute__((target("no-avx,no-avx2,no-avx512f")))
constexpr bool available_from_registers(std::uint32_t leaf1,std::uint32_t leaf7,std::uint64_t xcr0) {
  constexpr std::uint32_t state=(1u<<26)|(1u<<27)|(1u<<28);
  constexpr std::uint32_t isa=(1u<<16)|(1u<<17)|(1u<<21);
  return (leaf1&state)==state&&(xcr0&0xe6u)==0xe6u&&(leaf7&isa)==isa;
}
RI_IFMA_BASELINE inline std::uint64_t read_xcr0() {
#if defined(__x86_64__) || defined(__i386__)
  std::uint32_t lo=0,hi=0;
  asm volatile("xgetbv" : "=a"(lo),"=d"(hi) : "c"(0));
  return std::uint64_t(lo)|(std::uint64_t(hi)<<32);
#else
  return 0;
#endif
}
RI_IFMA_BASELINE inline bool detect_available() {
#if defined(__x86_64__) || defined(__i386__)
  std::uint32_t a=0,b=0,c=0,d=0;const auto maximum=__get_cpuid_max(0,nullptr);
  if(maximum<1)return false;
  __cpuid_count(1,0,a,b,c,d);const auto leaf1=c;
  // XGETBV itself is permitted only after CPU XSAVE and OSXSAVE admission.
  if((leaf1&((1u<<26)|(1u<<27)))!=((1u<<26)|(1u<<27)))return false;
  const auto xcr0=read_xcr0();b=0;if(maximum>=7)__cpuid_count(7,0,a,b,c,d);
  return available_from_registers(leaf1,b,xcr0);
#else
  return false;
#endif
}
// A cached certificate is installed only after an immutable worker pin. A
// plain availability query never binds a migratable/nonworker thread.
inline thread_local int pinned_worker_available=-1;
RI_IFMA_BASELINE inline bool admit_pinned_worker() {
  pinned_worker_available=detect_available()?1:0;return pinned_worker_available==1;
}
RI_IFMA_BASELINE inline bool pinned_worker_admitted() { return pinned_worker_available==1; }
RI_IFMA_BASELINE inline bool available() {
  return pinned_worker_available<0?detect_available():pinned_worker_available==1;
}
constexpr std::uint64_t mask52 = (std::uint64_t(1) << 52) - 1;

template<int N> RI_IFMA inline void reduce_once(
    __m512i* a, const __m512i* modulus, __m512i high) {
  __m512i diff[N];
  const auto mask = _mm512_set1_epi64(mask52);
  __mmask8 borrow = 0;
  for (int j = 0; j < N; ++j) {
    const auto sub = _mm512_mask_add_epi64(modulus[j], borrow,
                                          modulus[j], _mm512_set1_epi64(1));
    diff[j] = _mm512_and_si512(_mm512_sub_epi64(a[j], sub), mask);
    borrow = _mm512_cmplt_epu64_mask(a[j], sub);
  }
  const __mmask8 take = static_cast<__mmask8>(~borrow) |
      _mm512_cmpneq_epi64_mask(high, _mm512_setzero_si512());
  for (int j = 0; j < N; ++j)
    a[j] = _mm512_mask_mov_epi64(a[j], take, diff[j]);
}

#include "riecoin_ifma52_square24.inc"
#include "riecoin_ifma52_square24_fused.inc"
#include "riecoin_ifma52_square24_sparse_fused.inc"
#include "riecoin_ifma52_square24_sparse_band17_fused.inc"
#include "riecoin_ifma52_square24_column.inc"
#include "riecoin_ifma52_square24_mem.inc"
#include "riecoin_ifma52_square24_registers.inc"
#include "riecoin_ifma52_square24_compact.inc"
#include "riecoin_ifma52_vertical24.inc"

// Independent low-live-state CIOS mapping. More products than a symmetric
// square, but only N+2 accumulators instead of a wide product. Experimental.
template<int N, bool Lazy=false> RI_IFMA inline void square_cios(
    __m512i* a,const __m512i* m,__m512i inverse) {
  const auto z=_mm512_setzero_si512(),mask=_mm512_set1_epi64(mask52);
  __m512i t[N+2];for(int j=0;j<N+2;++j)t[j]=z;
  for(int i=0;i<N;++i){
    for(int j=0;j<N;++j){
      t[j]=_mm512_madd52lo_epu64(t[j],a[i],a[j]);
      t[j+1]=_mm512_madd52hi_epu64(t[j+1],a[i],a[j]);
    }
    const auto q=_mm512_and_si512(_mm512_madd52lo_epu64(z,t[0],inverse),mask);
    for(int j=0;j<N;++j){
      t[j]=_mm512_madd52lo_epu64(t[j],q,m[j]);
      t[j+1]=_mm512_madd52hi_epu64(t[j+1],q,m[j]);
    }
    t[1]=_mm512_add_epi64(t[1],_mm512_srli_epi64(t[0],52));
    for(int j=0;j<=N;++j)t[j]=t[j+1];
    t[N+1]=z;
  }
  for(int j=0;j<N;++j){
    t[j+1]=_mm512_add_epi64(t[j+1],_mm512_srli_epi64(t[j],52));
    a[j]=_mm512_and_si512(t[j],mask);
  }
  if constexpr(!Lazy)reduce_once<N>(a,m,t[N]);
}

template<int N, bool Lazy=false> RI_IFMA inline void square(__m512i* a,
    const __m512i* modulus, __m512i inverse) {
  if constexpr(N==24) {
    static const bool compact=[] {const auto* v=std::getenv("HORIZON_IFMA_COMPACT_ARITH");return v && v[0]=='1' && v[1]=='\0';}();
    if(compact){square24_compact<Lazy>(a,modulus,inverse);return;}
    static const bool registers=[] {const auto* v=std::getenv("HORIZON_IFMA_REGISTERS");return v && v[0]=='1' && v[1]=='\0';}();
    if(registers){square24_registers<Lazy>(a,modulus,inverse);return;}
    static const bool memory=[] {const auto* v=std::getenv("HORIZON_IFMA_MEMORY");return v && v[0]=='1' && v[1]=='\0';}();
    if(memory){square24_mem<Lazy>(a,modulus,inverse);return;}
    static const bool column=[] {const auto* v=std::getenv("HORIZON_IFMA_COLUMN");return v && v[0]=='1' && v[1]=='\0';}();
    if(column){square24_column<Lazy>(a,modulus,inverse);return;}
    static const bool cios=[] {const auto* v=std::getenv("HORIZON_IFMA_CIOS");return v && v[0]=='1' && v[1]=='\0';}();
    if(cios)square_cios<N,Lazy>(a,modulus,inverse);
    else square24_fused<Lazy>(a,modulus,inverse);
    return;
  }
  __m512i p[2*N+1];
  const auto zero = _mm512_setzero_si512();
  const auto mask = _mm512_set1_epi64(mask52);
  for (int j = 0; j <= 2*N; ++j) p[j] = zero;
  // Symmetric square: each off-diagonal product is formed only once.
  for (int i = 0; i < N; ++i) {
    for (int j = i+1; j < N; ++j) {
      p[i+j] = _mm512_madd52lo_epu64(p[i+j], a[i], a[j]);
      p[i+j+1] = _mm512_madd52hi_epu64(p[i+j+1], a[i], a[j]);
    }
  }
  for (int j = 0; j <= 2*N; ++j) p[j] = _mm512_slli_epi64(p[j], 1);
  for (int i = 0; i < N; ++i) {
    p[2*i] = _mm512_madd52lo_epu64(p[2*i], a[i], a[i]);
    p[2*i+1] = _mm512_madd52hi_epu64(p[2*i+1], a[i], a[i]);
  }
  // Delayed carries are safe: N<=40, accumulators stay below 2^61.
  for (int i = 0; i < N; ++i) {
    const auto q = _mm512_and_si512(
        _mm512_madd52lo_epu64(zero, p[i], inverse), mask);
    for (int j = 0; j < N; ++j) {
      p[i+j] = _mm512_madd52lo_epu64(p[i+j], q, modulus[j]);
      p[i+j+1] = _mm512_madd52hi_epu64(p[i+j+1], q, modulus[j]);
    }
    p[i+1] = _mm512_add_epi64(p[i+1], _mm512_srli_epi64(p[i], 52));
  }
  for (int j = N; j < 2*N; ++j) {
    p[j+1] = _mm512_add_epi64(p[j+1], _mm512_srli_epi64(p[j], 52));
    a[j-N] = _mm512_and_si512(p[j], mask);
  }
  if constexpr(!Lazy) reduce_once<N>(a, modulus, p[2*N]);
}

template<int N, bool Lazy=false, int Kernel=0, bool Window=false> RI_IFMA void test8(int words, const std::uint32_t* input,
    std::uint32_t* output, int count) {
  alignas(64) std::uint64_t mod[N][8]{}, one[N][8]{}, inv[8]{};
  int exponent_bits = 0;
  for (int lane = 0; lane < 8; ++lane) {
    const int source = (std::min)(lane, count-1);
    mpz_class n, r;
    mpz_import(n.get_mpz_t(), words, -1, 4, 0, 0, input+source*words);
    exponent_bits = (std::max)(exponent_bits, int(mpz_sizeinbase(n.get_mpz_t(),2)));
    std::uint64_t n0 = input[source*words] |
        (std::uint64_t(input[source*words+1])<<32), u = 1;
    for(int k=0;k<6;++k) u *= 2 - n0*u;
    inv[lane] = (0-u)&mask52;
    mpz_setbit(r.get_mpz_t(), 52*N);
    mpz_mod(r.get_mpz_t(), r.get_mpz_t(), n.get_mpz_t());
    // Eight-byte words with twelve nail bits are radix 2^52, including LLP64.
    std::uint64_t digits[N]{}, residue[N]{};
    std::size_t written=0;
    mpz_export(digits,&written,-1,8,0,12,n.get_mpz_t());
    mpz_export(residue,&written,-1,8,0,12,r.get_mpz_t());
    for (int j=0;j<N;++j) {
      mod[j][lane]=digits[j];
      one[j][lane]=residue[j];
    }
  }
  __m512i m[N], a[N], unity[N];
  const auto inverse=_mm512_load_si512(inv);
  for(int j=0;j<N;++j) {
    m[j]=_mm512_load_si512(mod[j]);
    a[j]=unity[j]=_mm512_load_si512(one[j]);
  }
  const auto mask=_mm512_set1_epi64(mask52);
  __mmask8 sparseUnit4=0;
  if constexpr(N==24 && (Kernel==6 || Kernel==7)) {
    auto middle=_mm512_setzero_si512();
    for(int j=5;j<=(Kernel==7?16:17);++j)middle=_mm512_or_si512(middle,m[j]);
    const auto z=_mm512_setzero_si512();
    sparseUnit4=_mm512_cmpeq_epi64_mask(m[4],_mm512_set1_epi64(1));
    const auto unitValid=static_cast<__mmask8>(sparseUnit4|_mm512_cmpeq_epi64_mask(m[4],z));
    if(_mm512_cmpneq_epi64_mask(middle,z) || unitValid!=255) {
      if constexpr(Kernel==6) {
        static const bool band17=[] {
          const auto* v=std::getenv("HORIZON_IFMA_SPARSE_BAND17");
          return v && v[0]=='1' && v[1]=='\0';
        }();
        if(band17) {
          // Kernel7 validates its wider high band; arbitrary geometry falls
          // back exactly there. Original input stride is never padded.
          test8<N,Lazy,7,Window>(words,input,output,count);return;
        }
      }
      // Exact dense fallback: no rejected candidate or changed verdict.
      test8<N,Lazy,1,Window>(words,input,output,count);return;
    }
  }
  // Structural port of the GPU lazy-base2 operator. For h=log2(R)-bits(n),
  // choose k with h >= 2^(k+1). After REDC, x<2n; shifting by w<2^k
  // leaves x<2^(w+1)n, hence x*x<nR and the next REDC again gives <2n.
  // Compute 2^(n>>1), then square once: identical Fermat predicate n-1,
  // not a change to Euler/Jacobi, candidate coverage or the proof contract.
  unsigned window=0;
  if constexpr(Window && Lazy) {
    for(unsigned k=1;k<=4;++k)
      if(52*N-exponent_bits>=int(1U<<(k+1)))window=k;
  }
  if(window>=2) {
    int remaining=exponent_bits-1;
    bool first=true;
    while(remaining>0) {
      const unsigned take=(std::min)(window,unsigned(remaining));
      if(!first)for(unsigned j=0;j<take;++j) {
        if constexpr(N==24 && Kernel==6)
          square24_sparse_fused<true>(a,m,inverse,sparseUnit4);
        else if constexpr(N==24 && Kernel==7)
          square24_sparse_band17_fused<true>(a,m,inverse,sparseUnit4);
        else square<N,true>(a,m,inverse);
      }
      const unsigned low=unsigned(remaining)-take+1;
      alignas(64) std::uint64_t shifts[8];
      for(int lane=0;lane<8;++lane) {
        const int source=(std::min)(lane,count-1);
        unsigned value=0;
        for(unsigned j=0;j<take;++j)
          value|=((input[source*words+(low+j)/32]>>((low+j)%32))&1U)<<j;
        shifts[lane]=value;
      }
      const auto shift=_mm512_load_si512(shifts);
      const auto right=_mm512_sub_epi64(_mm512_set1_epi64(52),shift);
      auto carry=_mm512_setzero_si512();
      for(int j=0;j<N;++j) {
        const auto next=_mm512_srlv_epi64(a[j],right);
        a[j]=_mm512_or_si512(_mm512_and_si512(_mm512_sllv_epi64(a[j],shift),mask),carry);
        carry=next;
      }
      remaining-=take;
      first=false;
    }
    // Compose the selected representation, not the historical dense square.
    // Window headroom proves the same REDC input bound for the sparse operator.
    if constexpr(N==24 && Kernel==6)
      square24_sparse_fused<true>(a,m,inverse,sparseUnit4);
    else if constexpr(N==24 && Kernel==7)
      square24_sparse_band17_fused<true>(a,m,inverse,sparseUnit4);
    else square<N,true>(a,m,inverse); // final zero exponent bit; result <2n
  } else {
  for(int bit=exponent_bits-1;bit>=0;--bit) {
    // For Lazy, the dispatcher proves n < R/16. Starting a<n, retain a<4n:
    // REDC(a*a) < 16*n*n/R+n < 2n; conditional doubling then stays <4n<R.
    // Thus no high limb is discarded and all radix digits remain normalized.
    if constexpr(N==24 && Kernel==1) square24_fused<Lazy>(a,m,inverse);
    else if constexpr(N==24 && Kernel==6) square24_sparse_fused<Lazy>(a,m,inverse,sparseUnit4);
    else if constexpr(N==24 && Kernel==7) square24_sparse_band17_fused<Lazy>(a,m,inverse,sparseUnit4);
    else if constexpr(N==24 && Kernel==2) square24_registers<Lazy>(a,m,inverse);
    else if constexpr(N==24 && Kernel==4) square24_compact<Lazy>(a,m,inverse);
    else square<N,Lazy>(a,m,inverse);
    __mmask8 chosen=0;
    // n is odd, so n-1 differs only in bit zero.
    if(bit!=0) for(int lane=0;lane<8;++lane) {
      const int source=(std::min)(lane,count-1);
      if((input[source*words+bit/32]>>(bit%32))&1U) chosen|=1U<<lane;
    }
    if(chosen) {
      __m512i doubled[N];
      auto carry=_mm512_setzero_si512();
      for(int j=0;j<N;++j) {
        const auto v=_mm512_add_epi64(_mm512_slli_epi64(a[j],1),carry);
        carry=_mm512_srli_epi64(v,52);
        doubled[j]=_mm512_and_si512(v,mask);
      }
      if constexpr(!Lazy) reduce_once<N>(doubled,m,carry);
      for(int j=0;j<N;++j) a[j]=_mm512_mask_mov_epi64(a[j],chosen,doubled[j]);
    }
  }
  }
  // The exponent n-1 is even: its final iteration has no doubling, so a<2n.
  if constexpr(Lazy) reduce_once<N>(a,m,_mm512_setzero_si512());
  __mmask8 equal=255;
  for(int j=0;j<N;++j) equal&=_mm512_cmpeq_epi64_mask(a[j],unity[j]);
  for(int lane=0;lane<count;++lane) output[lane]=(equal>>lane)&1U;
}

// Returns false without touching verdicts when this geometry/ISA is unsupported.
inline bool test(int words,int count,const std::uint32_t* input,std::uint32_t* output) {
  if(!available() || words<=0 || count<=0) return false;
  static const bool request_sparse=[] {
    const auto* v=std::getenv("HORIZON_IFMA_SPARSE_REDC");
    return v && v[0]=='1' && v[1]=='\0';
  }();
  static const bool request_band17=[] {
    const auto* v=std::getenv("HORIZON_IFMA_SPARSE_BAND17");
    return v && v[0]=='1' && v[1]=='\0';
  }();
  int n=(words*32+51)/52;
  // Opt-in, exact arithmetic padding only. Keep the caller's uint32 stride;
  // the internal radix has room for every bit and better window headroom.
  if(n==23 && request_sparse && request_band17)n=24;
  if(n!=20 && n!=24 && n!=25 && n!=30 && n!=40) return false;
  for(int i=0;i<count;++i) if(!(input[i*words]&1U)) return false;
  static const bool request_lazy=[] {
    const auto* value=std::getenv("HORIZON_CPU_IFMA_LAZY");
    return value && value[0]=='1' && value[1]=='\0';
  }();
  bool lazy=request_lazy;
  static const bool request_window=[] {
    const auto* value=std::getenv("HORIZON_IFMA_WINDOW");
    return value && value[0]=='1' && value[1]=='\0';
  }();
  for(int i=0;lazy && i<count;++i) {
    int top=words-1;
    while(top>0 && input[i*words+top]==0U) --top;
    const int bits=32*top+32-__builtin_clz(input[i*words+top]);
    if(bits>52*n-4) lazy=false; // Exact canonical fallback at the radix boundary.
  }
  static const bool request_vertical=[] {
    const auto* v=std::getenv("HORIZON_IFMA_VERTICAL_ARITH");
    return v && v[0]=='1' && v[1]=='\0';
  }();
  // Explicit experimental profile; the pack guard in Kernel6 preserves
  // arbitrary-modulus semantics via the exact dense fallback.
  if(lazy && n==24 && request_vertical && !request_sparse) {
    for(int begin=0;begin<count;begin+=2)
      test2_vertical24(words,input+begin*words,output+begin,(std::min)(2,count-begin));
    return true;
  }
  for(int begin=0;begin<count;begin+=8) {
    const int lanes=(std::min)(8,count-begin);
    if(lazy) {
      switch(n) {
        case 20:test8<20,true>(words,input+begin*words,output+begin,lanes);break;
        case 24:
          if(request_sparse) {
            if(request_window)test8<24,true,6,true>(words,input+begin*words,output+begin,lanes);
            else test8<24,true,6>(words,input+begin*words,output+begin,lanes);
          }
          else if(request_window)test8<24,true,0,true>(words,input+begin*words,output+begin,lanes);
          else test8<24,true>(words,input+begin*words,output+begin,lanes);
          break;
        case 25:test8<25,true>(words,input+begin*words,output+begin,lanes);break;
        case 30:test8<30,true>(words,input+begin*words,output+begin,lanes);break;
        case 40:test8<40,true>(words,input+begin*words,output+begin,lanes);break;
      }
      continue;
    }
    switch(n) {
      case 20:test8<20>(words,input+begin*words,output+begin,lanes);break;
      case 24:test8<24>(words,input+begin*words,output+begin,lanes);break;
      case 25:test8<25>(words,input+begin*words,output+begin,lanes);break;
      case 30:test8<30>(words,input+begin*words,output+begin,lanes);break;
      case 40:test8<40>(words,input+begin*words,output+begin,lanes);break;
    }
  }
  return true;
}
#undef RI_IFMA
}
