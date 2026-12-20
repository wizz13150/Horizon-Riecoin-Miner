// Opt-in exact layout probe; fallback remains the original fused kernel.
// Two independent integers, eight adjacent radix52 digits per ZMM.
// Capability under test: keep modulus, input and redundant CIOS state in
// registers, at the cost of general (not symmetric) multiplication.
// Related primary implementation: Intel cryptography-primitives,
// sources/ippcp/ifma_amm52x30_dual.c. This implementation derives the
// redundant digit recurrence directly; it does not import the Intel library.
// Preconditions: odd n<R/16; input a<4n; R=2^1248. Output a*a/R mod n,
// in [0,2n); true return means an unexpected high carry (fail closed).
RI_IFMA __attribute__((noinline)) inline bool square24_vertical2(
    __m512i a[2][3], const __m512i m[2][3], const std::uint64_t inv[2]) {
  const auto z=_mm512_setzero_si512();
  const auto idx=_mm512_setr_epi64(1,2,3,4,5,6,7,8);
  const auto a00=a[0][0],a01=a[0][1],a02=a[0][2];
  const auto a10=a[1][0],a11=a[1][1],a12=a[1][2];
  const auto m00=m[0][0],m01=m[0][1],m02=m[0][2];
  const auto m10=m[1][0],m11=m[1][1],m12=m[1][2];
  auto t00=z,t01=z,t02=z,t10=z,t11=z,t12=z;
  const auto* d0=reinterpret_cast<const std::uint64_t*>(a[0]);
  const auto* d1=reinterpret_cast<const std::uint64_t*>(a[1]);
  const std::uint64_t low0=d0[0],low1=d1[0];
#if defined(__clang__)
#pragma clang loop unroll(disable)
#endif
  for(int i=0;i<24;++i) {
    const std::uint64_t b0=d0[i],b1=d1[i];
    // Low64 wrap is exact modulo2^52; no full scalar product is needed.
    const std::uint64_t q0=(std::uint64_t(_mm_cvtsi128_si64(_mm512_castsi512_si128(t00)))+low0*b0)*inv[0]&mask52;
    const std::uint64_t q1=(std::uint64_t(_mm_cvtsi128_si64(_mm512_castsi512_si128(t10)))+low1*b1)*inv[1]&mask52;
    const auto bv0=_mm512_set1_epi64(b0),bv1=_mm512_set1_epi64(b1);
    const auto qv0=_mm512_set1_epi64(q0),qv1=_mm512_set1_epi64(q1);
    auto h00=_mm512_madd52hi_epu64(z,a00,bv0);
    auto h10=_mm512_madd52hi_epu64(z,a10,bv1);
    auto h01=_mm512_madd52hi_epu64(z,a01,bv0);
    auto h11=_mm512_madd52hi_epu64(z,a11,bv1);
    auto h02=_mm512_madd52hi_epu64(z,a02,bv0);
    auto h12=_mm512_madd52hi_epu64(z,a12,bv1);
    h00=_mm512_madd52hi_epu64(h00,m00,qv0);
    h10=_mm512_madd52hi_epu64(h10,m10,qv1);
    h01=_mm512_madd52hi_epu64(h01,m01,qv0);
    h11=_mm512_madd52hi_epu64(h11,m11,qv1);
    h02=_mm512_madd52hi_epu64(h02,m02,qv0);
    h12=_mm512_madd52hi_epu64(h12,m12,qv1);
    t00=_mm512_madd52lo_epu64(t00,a00,bv0);
    t10=_mm512_madd52lo_epu64(t10,a10,bv1);
    t01=_mm512_madd52lo_epu64(t01,a01,bv0);
    t11=_mm512_madd52lo_epu64(t11,a11,bv1);
    t02=_mm512_madd52lo_epu64(t02,a02,bv0);
    t12=_mm512_madd52lo_epu64(t12,a12,bv1);
    t00=_mm512_madd52lo_epu64(t00,m00,qv0);
    t10=_mm512_madd52lo_epu64(t10,m10,qv1);
    t01=_mm512_madd52lo_epu64(t01,m01,qv0);
    t11=_mm512_madd52lo_epu64(t11,m11,qv1);
    t02=_mm512_madd52lo_epu64(t02,m02,qv0);
    t12=_mm512_madd52lo_epu64(t12,m12,qv1);
    const auto c0=_mm512_srli_epi64(t00,52),c1=_mm512_srli_epi64(t10,52);
    // Cancel digit0, shift one radix digit, add high product limbs.
    t00=_mm512_add_epi64(_mm512_permutex2var_epi64(t00,idx,t01),h00);
    t10=_mm512_add_epi64(_mm512_permutex2var_epi64(t10,idx,t11),h10);
    t00=_mm512_mask_add_epi64(t00,1,t00,c0);
    t10=_mm512_mask_add_epi64(t10,1,t10,c1);
    t01=_mm512_add_epi64(_mm512_permutex2var_epi64(t01,idx,t02),h01);
    t11=_mm512_add_epi64(_mm512_permutex2var_epi64(t11,idx,t12),h11);
    t02=_mm512_add_epi64(_mm512_permutex2var_epi64(t02,idx,z),h02);
    t12=_mm512_add_epi64(_mm512_permutex2var_epi64(t12,idx,z),h12);
  }
  alignas(64) std::uint64_t digits[2][24];
  _mm512_store_si512(digits[0],t00);_mm512_store_si512(digits[0]+8,t01);_mm512_store_si512(digits[0]+16,t02);
  _mm512_store_si512(digits[1],t10);_mm512_store_si512(digits[1]+8,t11);_mm512_store_si512(digits[1]+16,t12);
  std::uint64_t overflow=0;
  for(int lane=0;lane<2;++lane) {
    std::uint64_t carry=0;
    for(int j=0;j<24;++j) {
      const auto value=digits[lane][j]+carry;
      digits[lane][j]=value&mask52;carry=value>>52;
    }
    overflow|=carry;
    for(int j=0;j<3;++j)a[lane][j]=_mm512_load_si512(digits[lane]+8*j);
  }
  return overflow!=0;
}

RI_IFMA inline void test2_vertical24(int words,const std::uint32_t* input,
    std::uint32_t* output,int count) {
  alignas(64) __m512i a[2][3],m[2][3];std::uint64_t inv[2];
  mpz_class moduli[2],unity[2];int bits=0;
  for(int lane=0;lane<2;++lane) {
    const int source=(std::min)(lane,count-1);
    mpz_import(moduli[lane].get_mpz_t(),words,-1,4,0,0,input+source*words);
    bits=(std::max)(bits,int(mpz_sizeinbase(moduli[lane].get_mpz_t(),2)));
    mpz_setbit(unity[lane].get_mpz_t(),1248);
    unity[lane]%=moduli[lane];
    alignas(64) std::uint64_t nd[24]{},rd[24]{};std::size_t used=0;
    mpz_export(nd,&used,-1,8,0,12,moduli[lane].get_mpz_t());
    mpz_export(rd,&used,-1,8,0,12,unity[lane].get_mpz_t());
    std::uint64_t u=1;for(int j=0;j<6;++j)u*=2-nd[0]*u;
    inv[lane]=(0-u)&mask52;
    for(int j=0;j<3;++j){m[lane][j]=_mm512_load_si512(nd+8*j);a[lane][j]=_mm512_load_si512(rd+8*j);}
  }
  const auto mask=_mm512_set1_epi64(mask52);
  const auto right=_mm512_setr_epi64(7,8,9,10,11,12,13,14);
  for(int bit=bits-1;bit>=0;--bit) {
    if(square24_vertical2(a,m,inv))throw std::runtime_error("Vertical Montgomery range violation");
    if(!bit)continue; // n is odd: bit zero of n-1 is zero.
    for(int lane=0;lane<2;++lane) {
      const int source=(std::min)(lane,count-1);
      if(!((input[source*words+bit/32]>>(bit%32))&1U))continue;
      auto previous=_mm512_setzero_si512();
      for(int j=0;j<3;++j) {
        const auto carry=_mm512_srli_epi64(a[lane][j],51);
        const auto incoming=_mm512_permutex2var_epi64(previous,right,carry);
        a[lane][j]=_mm512_or_si512(_mm512_and_si512(_mm512_slli_epi64(a[lane][j],1),mask),incoming);
        previous=carry;
      }
    }
  }
  for(int lane=0;lane<count;++lane) {
    alignas(64) std::uint64_t digits[24];
    for(int j=0;j<3;++j)_mm512_store_si512(digits+8*j,a[lane][j]);
    mpz_class value;mpz_import(value.get_mpz_t(),24,-1,8,0,12,digits);
    // Last exponent bit zero ensures value<2n: one subtraction is canonical.
    if(value>=moduli[lane])value-=moduli[lane];
    output[lane]=value==unity[lane];
  }
}
