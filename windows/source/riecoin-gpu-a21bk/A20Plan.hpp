#pragma once
#include "a20src/setup.hpp"
#include <vector>
#include <algorithm>
#include <stdexcept>
namespace a20 {
using namespace a19;
using V=std::vector<U>;
// Unsigned little-endian integer. Only used once per real job.
inline void mul(V& x,U f) {
    L c=0;
    for(U& v:x){c+=L(v)*f;v=U(c);c>>=32;}
    if(c)x.push_back(U(c));
}
inline int cmp(const V& a,const V& b) {
    if(a.size()!=b.size())return a.size()>b.size()?1:-1;
    for(size_t j=a.size();j--;)if(a[j]!=b[j])return a[j]>b[j]?1:-1;
    return 0;
}
inline void trim(V& x){while(!x.empty()&&!x.back())x.pop_back();}
inline L divide(V x,const V& y){
    L k=0;
    for(int i=62;i>=0;--i){
        V t=y;
        if(i>=32)t.insert(t.begin(),0);
        mul(t,1u<<(i%32));
        if(cmp(x,t)<0)continue;
        k|=1ull<<i;
        L borrow=0;
        for(size_t j=0;j<x.size();++j){
            L next=L(x[j])-(j<t.size()?t[j]:0)-borrow;
            x[j]=U(next);borrow=next>>63;
        }
        trim(x);
    }
    if(cmp(x,y)>=0)throw std::range_error("A20 quotient");
    return k;
}
inline U residue(const V& x,U m) {
    L r=0;
    for(size_t j=x.size();j--;)r=((r<<32)+x[j])%m;
    return U(r);
}
inline U inv(U x,U m) {
    U v=1;
    for(U k=m-2;k;k>>=1) {
        if(k&1)v=U(L(v)*x%m);
        x=U(L(x)*x%m);
    }
    if(!v)throw std::logic_error("A20 inverse");
    return v;
}
inline U next_prime(U& x){
    while(x>R-16384) {
        const U z=x;x-=2;
        bool prime=true;
        for(U d=3;d*d<=z;d+=2)if(!(z%d)){prime=false;break;}
        if(prime)return z;
    }
    throw std::range_error("A20 basis");
}
struct Plan {
    U bits=0,s=0,p=0,words=0,lower=0;
    V reference,matrix;
    std::vector<Fixed> fixed;
    std::vector<Coeff> coeff;
    Quot qr{};
    bool build(const U* base,U stride){
        V lo(base,base+stride);
        trim(lo);
        if(lo.empty())return false;
        words=U(lo.size());
        for(U x=lo.back();x;x>>=1)++bits;
        bits+=32*(words-1);
        if(bits<3)return false;
        lower=words>5?words-5:0;
        V hi=lo;
        for(U i=0;i<lower;++i){lo[i]=0;hi[i]=~0u;}
        // Every offered candidate must match these top limbs AND all
        // leading zero limbs. A change of width invalidates just that row.
        reference.assign(base,base+stride);
        V a,b,M{1},N{1},limit(bits/32+1,0);
        limit.back()=1u<<(bits%32);
        U x=R-1;
        do{
            a.push_back(next_prime(x));b.push_back(next_prime(x));
            mul(M,a.back());mul(N,b.back());++s;
            V test=limit;mul(test,8*s);
            if(cmp(M,test)>0 && cmp(N,test)>0)break;
            if(s==128)return false;
        }while(true);
        p=(s+7)/8*8;
        V twiceM=M;mul(twiceM,2);
        qr={divide(M,lo),divide(twiceM,lo)};
        if(qr.q!=divide(M,hi)||qr.r!=divide(twiceM,hi))return false;
        matrix.assign(8*p*p,0);
        fixed.assign(p,Fixed{1,1,0,0});coeff.resize(p);
        for(U j=0;j<s;++j){
            U aj=a[j],bj=b[j],uj=1,vj=1;
            for(U i=0;i<s;++i)if(i!=j){
                uj=U(L(uj)*a[i]%aj);vj=U(L(vj)*b[i]%bj);
            }
            U im=inv(residue(M,bj),bj),iv=inv(vj,bj);
            fixed[j]={R-aj,R-bj,U(L(vj)*im%bj),residue(N,aj)};
            // Signed A19, with no division by N in the backward extension.
            coeff[j]={1,aj-inv(uj,aj),U(L(iv)*im%bj),iv,U(L(residue(twiceM,bj))*iv%bj)};
            for(U rev=0;rev<2;++rev){
                U mod=rev?aj:bj;
                const V& src=rev?b:a;
                U product=residue(rev?N:M,mod);
                for(U i=0;i<s;++i){
                    U z=U(L(product)*inv(src[i]%mod,mod)%mod);
                    for(U h=0;h<4;++h){
                        U w=centered(z,mod);
                        for(U digit=0;digit<4;++digit){
                            U lane=4*(2*(j%4)+digit%2)+i%4;
                            matrix[index_b(j/4,p/8,rev,i/8,digit/2,i%8/4,lane)]|=
                                ((w>>(8*digit))&255)<<(8*h);
                        }
                        z=U((L(z)<<8)%mod);
                    }
                }
            }
        }
        return true;
    }
};
}
