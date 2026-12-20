#pragma once
#include <cstdint>
#if defined(__CUDACC__)
#define A19_HD __host__ __device__ __forceinline__
#else
#define A19_HD inline
#endif
namespace a19 {
using U=unsigned;
using L=unsigned long long;
using I=long long;
static_assert(sizeof(U)==4 && sizeof(L)==8,"32/64 bits");
constexpr U R=0x80000000u;
struct State { U x,y,c,b; };  // X mod a, X/V mod b, -1/(nU), n/(MV)
struct Fixed { U da,db,a,z; }; // small deficits, V/M mod b and N mod a
struct Target { U inv,goal; };
struct Work {
    U count,bits,s,p,k,words;  // p columns after padding, k inner slices of 8
    const Fixed* fixed;
    const State* start;
    const Target* target;
    const U *exponent,*matrix;
    U *out,*verdict; bool shadow;
};
static_assert(sizeof(State)==16 && sizeof(Fixed)==16 && sizeof(Target)==8,"wire");
A19_HD U twice(U x,U m,U bit) {
    U t=x<<bit;
    return t>=m?t-m:t;
}
A19_HD U reduce(L x,U d) {
    // x < 2^63, m = 2^31-d with 0<d<2^14.
    L u=(U(x)&(R-1))+L(U(x>>31))*d;
    U v=(U(u)&(R-1))+U(u>>31)*d;
    U m=R-d;
    return v>=m?v-m:v;
}
A19_HD U canonical(I x,U d) {
    // |x| < 2^48. Fold signed high part. |high*d| <= 2^31-2^17.
    // The precise input bound in this kernel is below 2^48.
    I t=I(U(x)&(R-1))+(x>>31)*d;
    I m=R-d;
    if(t<0) t+=m;
    return U(t>=m?t-m:t);
}
A19_HD U centered(U x,U m) {
    // carry between signed digits is paid here, before MMA
    U z=x>m/2 ? x-m:x;
    return (z+0x80808080u)^0x80808080u;
}
A19_HD int high(U z) {
    return int((z^0x80808080u)>>16)-0x8080;
}
A19_HD int nearest(int sum) {
    return (sum+16384)>>15;
}
A19_HD U qdigit(const State& st,const Fixed& f) {
    U sq=reduce(L(st.x)*st.x,f.da);
    return centered(reduce(L(sq)*st.c,f.da),R-f.da);
}
A19_HD U next_y(State& st,const Fixed& f,I v,U bit) {
    U q=canonical(v,f.db);
    U sq=reduce(L(st.y)*st.y,f.db);
    U y=reduce(L(sq)*f.a+L(q)*st.b,f.db);
    st.y=twice(y,R-f.db,bit);
    return centered(st.y,R-f.db);
}
A19_HD void next_x(State& st,const Fixed& f,I v,int carry) {
#if defined(A19_COMPACT)
    st.x=canonical(v-carry,f.da);
#else
    st.x=canonical(v-I(carry)*f.z,f.da);
#endif
}
A19_HD I combine(int a,int b,int c,int d) {
    return I(a)+I(b)*256+I(c)*65536+I(d)*16777216;
}
A19_HD U index_b(U warp,U k,U rev,U j,U plane,U side,U lane) {
    // warp owns 4 output moduli. One register has four signed bytes.
    return (((((warp*2+rev)*k+j)*2+plane)*2+side)*32+lane);
}
A19_HD int delta(U x,const Target& t,U d) {
    U m=R-d;
    U c=x>=t.goal?x-t.goal:x+m-t.goal;
    U h=reduce(L(c)*t.inv,d);
    return h>m/2?int(h)-int(m):int(h);
}
A19_HD U verdict(const Work& w,U row) {
    U i=row*w.p;
    int a=delta(w.out[i],w.target[i],w.fixed[0].da);
    constexpr int margin =
#if defined(A19_LEGACY)
        5;
#else
        1;
#endif
    if(a>int(2*w.s+margin)||a < -int(2*w.s+margin)) return 0;
    for(U j=1;j<w.s;++j)
        if(delta(w.out[i+j],w.target[i+j],w.fixed[j].da)!=a) return 0;
    return 1;
}
}
#undef A19_HD
