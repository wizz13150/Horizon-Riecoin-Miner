// Exact 24-limb square/REDC, code-footprint experiment. Same 1776 IFMA
// operations per eight inputs as the unrolled symmetric kernel. The loop
// representation trades explicit L1 accumulator traffic for a small hot body.
// No arithmetic/coverage shortcut. Lazy preconditions belong to the dispatcher.
template<bool Lazy=false>
RI_IFMA __attribute__((noinline)) void square24_compact(
    __m512i* a, const __m512i* m, __m512i inverse) {
  constexpr int N=24;
  const auto z=_mm512_setzero_si512(), mask=_mm512_set1_epi64(mask52);
  __m512i p[2*N+1];
  for(int i=0;i<=2*N;++i)p[i]=z;
#if defined(__clang__)
#pragma clang loop unroll(disable)
#endif
  for(int i=0;i<N;++i) {
    const auto ai=a[i];
#if defined(__clang__)
#pragma clang loop unroll_count(4)
#endif
    for(int j=i+1;j<N;++j) {
      p[i+j]=_mm512_madd52lo_epu64(p[i+j],ai,a[j]);
      p[i+j+1]=_mm512_madd52hi_epu64(p[i+j+1],ai,a[j]);
    }
  }
  for(int i=0;i<=2*N;++i)p[i]=_mm512_slli_epi64(p[i],1);
#if defined(__clang__)
#pragma clang loop unroll(disable)
#endif
  for(int i=0;i<N;++i) {
    p[2*i]=_mm512_madd52lo_epu64(p[2*i],a[i],a[i]);
    p[2*i+1]=_mm512_madd52hi_epu64(p[2*i+1],a[i],a[i]);
  }
#if defined(__clang__)
#pragma clang loop unroll(disable)
#endif
  for(int i=0;i<N;++i) {
    const auto q=_mm512_and_si512(_mm512_madd52lo_epu64(z,p[i],inverse),mask);
#if defined(__clang__)
#pragma clang loop unroll_count(4)
#endif
    for(int j=0;j<N;++j) {
      p[i+j]=_mm512_madd52lo_epu64(p[i+j],q,m[j]);
      p[i+j+1]=_mm512_madd52hi_epu64(p[i+j+1],q,m[j]);
    }
    p[i+1]=_mm512_add_epi64(p[i+1],_mm512_srli_epi64(p[i],52));
  }
  // Fewer than 100 radix-52 contributions per coefficient; 64-bit accumulators
  // cannot overflow. Normalize the upper half before optional subtraction.
  for(int i=N;i<2*N;++i) {
    p[i+1]=_mm512_add_epi64(p[i+1],_mm512_srli_epi64(p[i],52));
    a[i-N]=_mm512_and_si512(p[i],mask);
  }
  if constexpr(!Lazy)reduce_once<N>(a,m,p[2*N]);
}
