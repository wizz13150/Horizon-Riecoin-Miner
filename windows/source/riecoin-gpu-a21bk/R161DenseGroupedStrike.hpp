#pragma once
#include <cstdint>
// Transfer of PGN p0_walk_kern.cuh PGN_MARK_FULL_FAST admission+ordered tail.
// Source F78A7ADEF75C9A1BF0D46EEC75FAA0B65C3CAF99BB9560E173338531009BD307,
// lines433..469. Riecoin uses the affine factor progression h+k*p, NOT PGN's
// modulo30 wheel steps. No PGN wheel constants or optional-member veto added.
#if defined(__CUDACC__)
#define R161_HD __host__ __device__ __forceinline__
#else
#define R161_HD inline
#endif
namespace riecoin_r161 {
// Caller certifies p>=2 exactly as the original root_planes kernel does.
// The largest possible hit+7*p is <2^36 for the uint32 input domain.
// A full group is admitted iff h+7*p<L. Its eight marks are all in [0,L).
// Only the residual ordered tail retains a per-mark bounds test.
template<class Emit> R161_HD void strike_group8(std::uint64_t&hit,
    std::uint32_t p,std::uint32_t positions,Emit emit){
    const std::uint64_t stride=std::uint64_t(p)*8u;
    const std::uint64_t last_delta=std::uint64_t(p)*7u;
    for(;hit+last_delta<positions;hit+=stride){
        std::uint32_t mark=static_cast<std::uint32_t>(hit);
#if defined(__CUDACC__)
#pragma unroll
#endif
        for(unsigned i=0;i<8u;++i){
            emit(mark);
            if(i!=7u)mark+=p; // No unused post-last uint32 overflow.
        }
    }
    for(;hit<positions;hit+=p)emit(static_cast<std::uint32_t>(hit));
}
#if defined(__CUDACC__)
struct SharedAtomicOr {
    std::uint32_t*words;
    __device__ __forceinline__ void operator()(std::uint32_t mark)const{
        atomicOr(words+(mark>>5u),1u<<(mark&31u));
    }
};
#endif
} // namespace riecoin_r161
#undef R161_HD
