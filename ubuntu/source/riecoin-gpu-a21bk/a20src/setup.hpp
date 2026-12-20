#pragma once
#include "core.hpp"
#if defined(__CUDACC__)
#define FN19 __host__ __device__ __forceinline__
#else
#define FN19 inline
#endif
namespace a19 {
// Fixed once per pair of bases. q=floor(M/n), r=floor(2M/n).
// A20 signed coordinates. iN=1, target inverse is 1/n.
struct Coeff { U iN, factorC, factorB, iv, twoMiv; };
struct Quot { L q,r; };
static_assert(sizeof(Coeff)==20 && sizeof(Quot)==16,"compact format");
FN19 U negative(U x,U mod) { return x?mod-x:0; }
FN19 U inverse_prime(U x,U d) {
    // All a_i in this variant are prime, with nonzero n mod a_i.
    U e=R-d-2, y=x;
    for(int bit=29;bit>=0;--bit) {
        y=reduce(L(y)*y,d);
        if(e>>bit&1u) y=reduce(L(y)*x,d);
    }
    return y;
}
FN19 void setup_one(U idx,U s,U p,U count,U words,const Fixed* f,const U* exponent,
                   const Coeff* c,const Quot* qr,State* st,Target* target) {
    U row=idx/p,j=idx%p;
    if(j>=s) { st[idx]={}; target[idx]={}; return; }
    const Fixed z=f[j]; const Coeff v=c[j]; const Quot k=qr[row];
    U a=R-z.da,b=R-z.db,na=0,nb=0;
    for(U h=words;h;) {
        U limb=exponent[(--h)*count+row];
        na=reduce((L(na)<<32)+limb,z.da);
        nb=reduce((L(nb)<<32)+limb,z.db);
    }
    U inv=inverse_prime(na,z.da);
    U x=negative(reduce(L(reduce(k.r,z.da))*na,z.da),a);
    U y=reduce(L(reduce(k.r,z.db))*nb,z.db);
    y=reduce(L(y)*v.iv,z.db);
    y=v.twoMiv>=y?v.twoMiv-y:v.twoMiv+b-y;
    st[idx]={reduce(L(x)*v.iN,z.da),y,reduce(L(inv)*v.factorC,z.da),
             reduce(L(nb)*v.factorB,z.db)};
    U digit=exponent[row]&7u;
    bool minus=digit==3u||digit==5u;
    U goal=reduce(L(reduce(k.q+U(minus),z.da))*na,z.da);
    if(!minus) goal=negative(goal,a);
    target[idx]={inv,reduce(L(goal)*v.iN,z.da)};
}
#if defined(__CUDACC__)
__global__ void setup_grid(U s,U p,U count,U words,const Fixed* f,const U* exponent,
                           const Coeff* c,const Quot* qr,State* st,Target* target) {
    U i=blockDim.x*blockIdx.x+threadIdx.x;
    if(i<count*p) setup_one(i,s,p,count,words,f,exponent,c,qr,st,target);
}
#endif
}
#undef FN19
