#pragma once
#include <cstdint>
#ifdef __CUDACC__
#include <iostream>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>
#define C8_HD __host__ __device__ __forceinline__
#define C8_D __device__ __forceinline__
#else
#define C8_HD inline
#define C8_D inline
#endif
namespace astra8j {
using U=std::uint32_t;
using L=std::uint64_t;
constexpr U words=1u<<23, segments=512, threads=1024, frame=words*32u;
struct Shape {U width,blocks,anchors;};
struct Store {
    U* remainders;
    U* planes;
    C8_HD U* row(U j,U count) const {
        return j<64?remainders+j*count:planes+(j-64)*count;
    }
};
inline Shape shape(U sm,U shared_bytes) {
    if(!sm||shared_bytes<65536)return {};
    const U capacity=sm<=segments?(segments/sm)*sm:segments;
    U stride=((words+32*capacity-1)/(32*capacity))*32;
    if(stride>shared_bytes/4)stride=16384;
    const U n=(words+stride-1)/stride;
    return {stride,n,(n+1)/2};
}
inline bool fits(Shape g,U count) {
    return count>0&&count<=524288&&g.width>=16384&&g.width<=32768&&!(g.width&31u)
        &&g.blocks&&g.blocks<=segments&&g.blocks==(words+g.width-1)/g.width
        &&g.anchors==(g.blocks+1)/2&&(g.anchors+1u-64u)*L(count)<=words;
}
C8_HD U active(Shape g,U s) {
    const U left=words-s*g.width;
    return left<g.width?left:g.width;
}
C8_HD U addmod(U a,U b,U p) { U v=a+b;return v>=p?v-p:v; }
C8_HD void column(Store table,U count,U i,U p,L origin,Shape g) {
    const U step=(32*g.width)%p;
    const U twice=addmod(step,step,p);
    U r=U(origin%p);
    table.row(g.anchors,count)[i]=step;
    for(U j=0;j<g.anchors;++j){
        table.row(j,count)[i]=r;
        r=addmod(r,twice,p);
    }
}
C8_HD U offset(Store table,U count,U i,U p,U segment,Shape g) {
    U r=table.row(segment/2,count)[i];
    if(segment&1u)r=addmod(r,table.row(g.anchors,count)[i],p);
    return r;
}
C8_HD U first(U root,U om,U p){return root>=om?root-om:root+p-om;}
C8_HD bool uses(U p,U member) {
#ifdef RIECOIN_A54_OPTIONAL_PRIME_LIMIT
    return member<2||p<=RIECOIN_A54_OPTIONAL_PRIME_LIMIT;
#else
    (void)p;(void)member;return true;
#endif
}
C8_D U read_root(const U* roots,U i,U m) {
#ifdef RIECOIN_RLOW_COMPRESSED_ROOTS
    return riecoin_compressed_root_storage::dense_root_at(roots,i,m);
#else
    return roots[7*i+m];
#endif
}
#ifdef __CUDACC__
__device__ __forceinline__ bool header(const U* roots,U dense,U count) {
#ifdef RIECOIN_RLOW_COMPRESSED_ROOTS
    return riecoin_compressed_root_storage::dense_count(roots)==dense &&
           riecoin_compressed_root_storage::total_count(roots)==count;
#else
    return count>=dense;
#endif
}
__global__ void columns(Store table,U dense,U count,const U* primes,const U* roots,L origin,Shape g,U* error) {
    const U i=blockDim.x*blockIdx.x+threadIdx.x;
    if(i>=dense)return;
    if(!header(roots,dense,count)){if(!i)atomicOr(error,8u);return;}
    const U p=primes[i];
    if(p<2||p>524288u){atomicOr(error,1u);return;}
    column(table,dense,i,p,origin,g);
}
__global__ void __launch_bounds__(threads) final_map(U* dst,const U* primes,const U* roots,
    Store table,U dense,U count,Shape g,U* error) {
    // All threads agree on the header. No divergent return before either barrier.
    if(!header(roots,dense,count))return;
    extern __shared__ U mask[];
    const U lane=threadIdx.x,s=blockIdx.x,n=active(g,s);
    for(U w=lane;w<n;w+=threads)mask[w]=0;
    __syncthreads();
    for(U pair=lane;pair<7*dense;pair+=threads){
        const U i=pair/7,p=primes[i],m=pair%7;
        if(p<2||p>524288u||!uses(p,m))continue;
        const U root=read_root(roots,i,m);
        if(root>=p){atomicOr(error,128u);continue;}
        const U om=offset(table,dense,i,p,s,g);
        for(U x=first(root,om,p);x<32*n;x+=p)
            atomicOr(mask+(x>>5),1u<<(x&31));
    }
    __syncthreads();
    for(U w=lane;w<n;w+=threads)dst[s*g.width+w]=~mask[w];
}
struct Run {
    Shape g{};
    bool on=false,log=false,contiguous=true;
    L start=0,full=0,applied=0,partial=0;
    U dense=0;
};
static Run data;
inline void check(cudaError_t v,const char* msg) {
    if(v!=cudaSuccess)throw std::runtime_error(msg);
}
#include "C8Time.cuh"
inline void start(const cudaDeviceProp& p,bool compatible){
    data=Run{};
    const char* env=std::getenv("ASTRA_C8_J");
    if(!env||!*env)return;
    if(std::strcmp(env,"0")&&std::strcmp(env,"1")&&std::strcmp(env,"2"))throw std::runtime_error("ASTRA_C8_J expects 0, 1 or 2");
    data.log=true;
    timed=env[0]=='2';
    data.g=shape(U(p.multiProcessorCount),U(p.sharedMemPerBlockOptin));
    data.on=env[0]!='0'&&compatible&&data.g.width&&p.warpSize==32&&p.maxThreadsPerBlock>=int(threads);
    if(data.on){
        cudaFuncAttributes attr{};
        check(cudaFuncGetAttributes(&attr,final_map),"C8J attributes");
        if(attr.maxThreadsPerBlock<int(threads)||attr.sharedSizeBytes+4*data.g.width>p.sharedMemPerBlockOptin)
            data.on=false;
        if(data.on)check(cudaFuncSetAttribute(final_map,cudaFuncAttributeMaxDynamicSharedMemorySize,
            int(4*data.g.width)),"C8J shared opt-in");
    }
    std::cout<<"phase=c8_j active="<<int(data.on)<<" blocks="<<data.g.blocks<<" width="<<data.g.width<<std::endl;
}
inline bool run(U* dst,const U* primes,const U* roots,U dense,U count,L origin,U* error,
                Store scratch,U capacity,bool complete,cudaStream_t stream) {
    if(!data.log)return false;
    if(!complete){++data.partial;return false;}
    if(!data.full){data.start=origin;data.dense=dense;}
    if(data.partial||origin<data.start||data.full>UINT64_MAX/frame||
       origin-data.start!=data.full*frame||data.dense!=dense)data.contiguous=false;
    ++data.full;
    if(!begin(data.full-1,stream)||!data.on||capacity!=dense||!scratch.remainders||!scratch.planes||!fits(data.g,dense)||
       origin>UINT64_MAX-(frame-1u))return false;
    columns<<<(dense+255u)/256u,256u,0,stream>>>(scratch,dense,count,primes,roots,origin,data.g,error);
    check(cudaGetLastError(),"C8J columns");
    final_map<<<data.g.blocks,threads,data.g.width*4u,stream>>>(dst,primes,roots,scratch,dense,count,data.g,error);
    check(cudaGetLastError(),"C8J final map");
    ++data.applied;
    if(current)current->j=true;
    return true;
}
inline void finish(){
    if(!data.log)return;
    drain();
#ifdef RIECOIN_A54_OPTIONAL_PRIME_LIMIT
    // Reserve printed zero for no cap. A cap of one is equivalent to zero for all primes.
    constexpr U limit=RIECOIN_A54_OPTIONAL_PRIME_LIMIT?RIECOIN_A54_OPTIONAL_PRIME_LIMIT:1u;
#else
    constexpr U limit=0;
#endif
    std::cout<<"phase=c8_j_complete full="<<data.full<<" applied="<<data.applied
             <<" partial="<<data.partial<<" dense="<<data.dense<<" start="<<data.start
             <<" contiguous="<<int(data.contiguous)<<" limit="<<limit<<std::endl;
    data=Run{};
}
#endif
}
#undef C8_HD
#undef C8_D

