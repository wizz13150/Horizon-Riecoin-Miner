#pragma once
// A21. The caller normally supplies odd primes from a checked catalogue.
// Returns true only for a proved failure of the original base-2 Euler test.
// Input m = B + P*f + h, unsigned little endian 32-bit limbs, no padding limit.
#ifdef __CUDACC__
#define A21_WIT_FN __host__ __device__ __forceinline__
#else
#define A21_WIT_FN inline
#endif
namespace a21_witness {
using U = unsigned int;
using L = unsigned long long;
static_assert(sizeof(U)==4 && sizeof(L)==8, "A21 witness integer sizes");

A21_WIT_FN L hi(L x,L y) {
#if defined(__CUDA_ARCH__)
    return __umul64hi(x,y);
#else
    // Portable high half. No compiler-specific 128-bit type on Windows.
    const L a=U(x), b=x>>32, c=U(y), d=y>>32;
    const L t=b*c+((a*c)>>32);
    return b*d+(t>>32)+((a*d+U(t))>>32);
#endif
}

struct Mod {
    L q,mu;
    A21_WIT_FN explicit Mod(L v):q(v),mu(~L(0)/v) {}
    A21_WIT_FN L fold(L z) const {
        // 0 < 2^64/q - mu <= 1, so at most one correction.
        const L r=z-hi(z,mu)*q;
        return r>=q?r-q:r;
    }
    A21_WIT_FN L mul(L x,L y) const {
        // x,y<q<2^35. Both fold inputs are strictly below 2^54.
        const L a=fold(x*(y>>18));
        return fold((a<<18)+x*(y&262143u));
    }
    A21_WIT_FN L value(const U* x,U n) const {
        L r=0;
        for(U j=n;j;--j) {
            const U w=x[j-1];
            r=fold((r<<16)+(w>>16));
            r=fold((r<<16)+(w&65535u));
        }
        return r;
    }
    A21_WIT_FN L affine(const U* B,U bw,const U* P,U pw,L f,U h) const {
        return fold(value(B,bw)+mul(value(P,pw),fold(f))+h);
    }
};

A21_WIT_FN bool a21_reject(const U* B,U bw,const U* P,U pw,L f,L p,U h) {
    if(!B || !P || !bw || !pw || p<3 || !(p&1ull) || p>=(1ull<<34)) return false;
    const U digit=(B[0]+P[0]*U(f)+h)&7u;
    if(!(digit&1u)) return false;
    const Mod field(p);
    if(field.affine(B,bw,P,pw,f,h)!=0) return false;
    // For odd m, e = floor((m mod (2*p-2))/2) is the reduced exponent.
    // Verify that p-1 is a period of 2 mod p with the *same* squares.
    // No false rejection even for an erroneous composite divisor.
    L e=Mod(2*p-2).affine(B,bw,P,pw,f,h)>>1, period=p-1;
    L y=1, x=2, proof=1;
    while(period) {
        if(e&1ull) y=field.mul(y,x);
        if(period&1ull) proof=field.mul(proof,x);
        e>>=1;
        period>>=1;
        if(period) x=field.mul(x,x);
    }
    return proof==1 && y!=((digit==1u || digit==7u)?1ull:p-1);
}
}
using a21_witness::a21_reject;
#undef A21_WIT_FN
