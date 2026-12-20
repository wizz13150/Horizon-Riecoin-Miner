#pragma once
#include "core.hpp"
#if defined(__CUDACC__)
#define I19 __host__ __device__ __forceinline__
#else
#define I19 inline
#endif
namespace a19 {
// Variable storage, one thread per odd candidate. Kept for resource fallback
// and as an independent CPU check, not a surrogate for the tuned A13 kernel.
I19 void normalize(U* x,const U* n,U len,U extra) {
    bool ge=true;
    if(!extra) for(U j=len;j;) {
        --j;
        if(x[j]!=n[j]) { ge=x[j]>n[j]; break; }
    }
    if(!ge) return;
    U borrow=0;
    for(U j=0;j<len;++j) {
        L v=L(x[j])-n[j]-borrow;
        x[j]=U(v); borrow=U(v>>63);
    }
}
I19 void dbl(U* x,const U* n,U len) {
    U c=0;
    for(U j=0;j<len;++j) {
        U a=x[j]; x[j]=a*2+c; c=a>>31;
    }
    normalize(x,n,len,c);
}
I19 void mul(U* x,U* d,const U* n,U len,U inv,bool normal) {
    for(U j=0;j<=len;++j) d[j]=0;
    for(U i=0;i<len;++i) {
        U b=normal?U(i==0):x[i],carry=0;
        for(U j=0;j<len;++j) {
            L v=L(b)*x[j]+d[j]+carry;
            d[j]=U(v); carry=U(v>>32);
        }
        L top=L(d[len])+carry;
        U q=inv*d[0]; carry=0;
        for(U j=0;j<len;++j) {
            L v=L(q)*n[j]+d[j]+carry;
            if(j) d[j-1]=U(v);
            carry=U(v>>32);
        }
        top+=carry;
        d[len-1]=U(top); d[len]=U(top>>32);
    }
    normalize(d,n,len,d[len]);
    for(U j=0;j<len;++j) x[j]=d[j];
}
I19 U whole(const U* n,U bits,U len,U* x,U* d,U first,U endBit) {
    U inv=n[0];
    for(int i=0;i<4;++i) inv*=2-n[0]*inv;
    inv=0-inv;
    if(first==bits-2) {
        for(U j=0;j<len;++j) x[j]=0;
        x[(bits-1)>>5]=1u<<((bits-1)&31);
        for(L j=bits-1;j<=32ull*len;++j) dbl(x,n,len);
    }
    for(U bit=first;bit>=endBit;--bit) {
        mul(x,d,n,len,inv,false);
        if(n[bit>>5]&(1u<<(bit&31))) dbl(x,n,len);
    }
    if(endBit!=1) return 0;
    mul(x,d,n,len,inv,true);
    bool minus=(n[0]&7u)==3u||(n[0]&7u)==5u;
    U diff=0;
    for(U j=0;j<len;++j) diff|=x[j]^(minus?n[j]-U(j==0):U(j==0));
    return U(diff==0);
}
}
#undef I19
