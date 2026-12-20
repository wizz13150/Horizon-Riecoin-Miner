#pragma once
#include "core.hpp"
#include <cuda_runtime.h>

namespace a19 {
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 800
__device__ __forceinline__ void mma(int* a,U x0,U x1,U x2,U x3,U b0,U b1) {
    asm volatile(
      "mma.sync.aligned.m16n8k32.row.col.s32.s8.s8.s32 "
      "{%0,%1,%2,%3}, {%4,%5,%6,%7}, {%8,%9}, {%0,%1,%2,%3};"
      : "+r"(a[0]), "+r"(a[1]), "+r"(a[2]), "+r"(a[3])
      : "r"(x0),"r"(x1),"r"(x2),"r"(x3),"r"(b0),"r"(b1));
}
#endif
template<int K> struct Tables {
    U reg[2][K?K:1][2][2];
    __device__ __forceinline__ void init(const Work& w,U warp,U lane) {
        if constexpr(K!=0) {
#pragma unroll
            for(int r=0;r<2;++r)
#pragma unroll
                for(int j=0;j<K;++j)
#pragma unroll
                    for(int t=0;t<2;++t)
#pragma unroll
                        for(int h=0;h<2;++h)
                            reg[r][j][t][h]=w.matrix[index_b(warp,K,r,j,t,h,lane)];
        }
    }
    template<int Reverse>
    __device__ __forceinline__ U read(const Work& w,U warp,U lane,U j,U t,U h) const {
        if constexpr(K) return reg[Reverse][j][t][h];
        else return w.matrix[index_b(warp,w.k,Reverse,j,t,h,lane)];
    }
};

template<int K,int Reverse>
__device__ __forceinline__ void extend(const Work& w,const Tables<K>& tab,const U* sm,
                                      U warp,U lane,U stride,I (&out)[2],int (&h)[2]) {
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 800
    int d0[4]={},d1[4]={};
    int a=0,b=0;
    const U row=lane>>2,sub=lane&3;
    const U* start=sm+row*stride+sub;
    // 16 candidates x 8 residues. Each lane loads A at rows r and r+8,
    // inner residue indices sub and sub+4, one word per residue.
    const U slices=K?U(K):w.k;
#pragma unroll
    for(U j=0;j<slices;++j) {
        const U* u=start+8*j;
        U x0=u[0],x1=u[8*stride],x2=u[4],x3=u[8*stride+4];
#if !defined(A19_LEGACY)
        if constexpr(Reverse) {
            a+=high(x0)+high(x2);
            b+=high(x1)+high(x3);
        }
#endif
        mma(d0,x0,x1,x2,x3,tab.template read<Reverse>(w,warp,lane,j,0,0),
                            tab.template read<Reverse>(w,warp,lane,j,0,1));
        mma(d1,x0,x1,x2,x3,tab.template read<Reverse>(w,warp,lane,j,1,0),
                            tab.template read<Reverse>(w,warp,lane,j,1,1));
    }
#if !defined(A19_LEGACY)
    if constexpr(Reverse) {
#pragma unroll
        for(int mask=1;mask<=2;mask*=2) {
            a+=__shfl_xor_sync(0xffffffffu,a,mask,4);
            b+=__shfl_xor_sync(0xffffffffu,b,mask,4);
        }
        h[0]=nearest(a); h[1]=nearest(b);
    }
#endif
    out[0]=combine(d0[0],d0[1],d1[0],d1[1]);
    out[1]=combine(d0[2],d0[3],d1[2],d1[3]);
#else
    (void)w;(void)tab;(void)sm;(void)warp;(void)lane;(void)stride;(void)out;(void)h;
#endif
}
// One CTA per 16 rows. The last rows are deterministic padding and never scored.
// There is one warp per 4 moduli. Two distinct scratch planes need two barriers
// per bit, with no cross-block dependency or divergent partial warp.
template<int K> __global__ void euler_tensor(Work w,U first,U endBit) {
#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 800
    extern __shared__ U pool[];
    const U lane=threadIdx.x&31,warp=threadIdx.x>>5;
    const U slices=K?U(K):w.k;
    const U j=warp*4+(lane&3),row=lane>>2,stride=8*slices+4;
    U* q=pool;
    U* y=pool+16*stride;
#if defined(A19_LEGACY)
    U* small=y+16*stride;
    U* low=small+16*stride;
    U* rank=low+16;
    const U* meta=w.matrix+8*w.p*w.p;
    U xr[2]={};
#endif
    U r0=blockIdx.x*16+row;
    const Fixed f=w.fixed[j];
    State st[2];
    Tables<K> tab;
    tab.init(w,warp,lane);
#pragma unroll
    for(int r=0;r<2;++r) {
        U index=(r0+8*r)*w.p+j;
        st[r]=w.start[index];
#if defined(A19_LEGACY)
        if(j==w.s) xr[r]=first==w.bits-2?meta[4+2*w.p+r0+8*r]:w.out[index];
#endif
        if(first!=w.bits-2) {
            st[r].x=w.out[index];
            st[r].y=w.out[w.count*w.p+index];
        }
    }
    U expo[2]={};
    for(U bit=first;bit>=endBit;--bit) {
        // Uniform stop at an exponent boundary. The owner never waits.
        if(w.shadow && !(bit&31) && __syncthreads_or(!threadIdx.x && atomicAdd(w.verdict+2*w.count,0u)))return;
        if(bit==first || (bit&31)==31) {
#pragma unroll
            for(int r=0;r<2;++r)
                expo[r]=w.exponent[(bit>>5)*w.count+r0+8*r];
        }
#pragma unroll
        for(int r=0;r<2;++r)
            q[(row+8*r)*stride+j]=j<w.s?qdigit(st[r],f):0;
        __syncthreads();
        I v[2]; int h[2]={};
        extend<K,0>(w,tab,q,warp,lane,stride,v,h);
#if defined(A19_LEGACY)
        // A18: D=2^32 is an extra output of the forward multiplication.
        // Compute T mod D as S low products while forming the reverse input.
#pragma unroll
        for(int r=0;r<2;++r) {
            const U a=row+8*r, at=a*stride+j;
            if(j==w.s) {
                U q0=U(v[r])+meta[2];
                xr[r]=(xr[r]*xr[r]+q0*w.exponent[r0+8*r])*meta[0];
                low[a]=xr[r];
            }
            y[at]=j<w.s?next_y(st[r],f,v[r]+meta[4+j],0):0;
            U mod=R-f.db, t=st[r].y;
            small[at]=(t>mod/2?t-mod:t)*meta[4+w.p+j];
        }
        __syncthreads();
        if(warp==0) {
#pragma unroll
            for(int r=0;r<2;++r) {
                U a=row+8*r, sum=0;
                for(U t=lane&3;t<w.p;t+=4) sum+=small[a*stride+t];
                sum+=__shfl_xor_sync(0xffffffffu,sum,1,4);
                sum+=__shfl_xor_sync(0xffffffffu,sum,2,4);
                if(!(lane&3)) rank[a]=(sum-low[a])*meta[1];
            }
        }
        extend<K,1>(w,tab,y,warp,lane,stride,v,h);
        __syncthreads();
#pragma unroll
        for(int r=0;r<2;++r) {
            U e=(expo[r]>>(bit&31))&1u;
            if(j<w.s) {
                next_x(st[r],f,v[r],int(rank[row+8*r]));
                st[r].x=twice(st[r].x,R-f.da,e);
                st[r].y=twice(st[r].y,R-f.db,e);
            } else if(j==w.s) xr[r]<<=e;
        }
#else
#pragma unroll
        for(int r=0;r<2;++r) {
            U e=(expo[r]>>(bit&31))&1u;
            y[(row+8*r)*stride+j]=next_y(st[r],f,v[r],e);
        }
        __syncthreads();
        extend<K,1>(w,tab,y,warp,lane,stride,v,h);
#pragma unroll
        for(int r=0;r<2;++r) next_x(st[r],f,v[r],h[r]);
#endif
    }
#pragma unroll
    for(int r=0;r<2;++r) {
        U index=(r0+8*r)*w.p+j;
        w.out[index]=st[r].x;
#if defined(A19_LEGACY)
        if(j==w.s) w.out[index]=xr[r];
#endif
        w.out[w.count*w.p+index]=st[r].y;
    }
    if(endBit!=1)return; // Saved x and y are intermediate states only.
    // Publish a verdict only after every output word of this tile is visible.
    // Invalid snapshot or non-unit: leave the ticket pending for scalar fallback.
    __syncthreads();
    if(threadIdx.x<16){
        U i=16*blockIdx.x+threadIdx.x;
        bool valid=(w.exponent[i]&1u)!=0;
        for(U j=0;j<w.s;++j)valid&=w.target[i*w.p+j].inv!=0;
        if(valid)atomicExch(w.verdict+i,1u+verdict(w,i));
    }
#else
    if(!threadIdx.x && !blockIdx.x) asm volatile("trap;");
#endif
}
__global__ void finish(Work w) {
    U i=blockDim.x*blockIdx.x+threadIdx.x;
    if(i<w.count) w.verdict[i]=verdict(w,i);
}
__global__ void portable(const U* n,U bits,U words,U count,U* x,U* tmp,U* result,U first,U endBit) {
    U i=blockDim.x*blockIdx.x+threadIdx.x;
    if(i<count) result[i]=whole(n+size_t(i)*words,bits,words,x+size_t(i)*words,
                               tmp+size_t(i)*(words+1),first,endBit);
}
template<int K> inline cudaError_t launch(Work w,U first,U endBit,cudaStream_t stream) {
    U size=32*(w.p+4);
#if defined(A19_LEGACY)
    size+=16*(w.p+4)+32;
#endif
    euler_tensor<K><<<w.count/16,32*(w.p/4),size*sizeof(U),stream>>>(w,first,endBit);
    return cudaGetLastError();
}
}

