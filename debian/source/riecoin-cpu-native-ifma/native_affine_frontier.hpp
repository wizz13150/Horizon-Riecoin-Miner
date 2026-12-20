#pragma once
// Vector operator copied from the independently qualified frontier-v1 body.
// This shipping-local include does not impose IFMA/CUDA; scalar fallback remains.
#include "native_affine_prime_axis.hpp"
#include <vector>
namespace affine_prime_axis_frontier_v1 {
namespace old=affine_prime_axis_v1;
using Strategy=old::Strategy;
using Counts=old::Counts;
struct Physical { uint64_t iterations=0,logical_hits=0,rows=0,callbacks=0,gathers=0; };
// packed_dead is immutable evidence of all-one words at prefix capture. The
// captured bits MUST survive final OR. Later monotone ORs into its owner plane
// are allowed; clearing/reusing that plane is not. Epoch/extent/owner are bound
// once before this synchronous operator; no lookup lock is added per hit.
inline bool admitted(uint32_t at,const uint32_t* packed_dead) {
    return !packed_dead || !(packed_dead[at>>11] & (uint32_t(1)<<((at>>6)&31)));
}
#if defined(__AVX2__)
inline unsigned pop(unsigned value) {
#if defined(_MSC_VER)
    return unsigned(__popcnt(value));
#else
    return unsigned(__builtin_popcount(value));
#endif
}
inline bool eligible8(__m256i p,uint32_t size) {
    if(size>=old::signed_domain_limit)return false;
    if(!_mm256_testz_si256(p,_mm256_set1_epi32(-1073741824)))return false;
    return _mm256_movemask_epi8(_mm256_cmpgt_epi32(_mm256_set1_epi32(2),p))==0;
}
inline __m256i admit8(__m256i positions,__m256i original_hit,const uint32_t* packed_dead) {
    if(!packed_dead)return original_hit;
    const __m256i index=_mm256_and_si256(_mm256_srli_epi32(positions,11),original_hit);
    const __m256i flags=_mm256_mask_i32gather_epi32(_mm256_set1_epi32(-1),
        reinterpret_cast<const int*>(packed_dead),index,original_hit,4);
    const __m256i bit=_mm256_and_si256(_mm256_srli_epi32(positions,6),_mm256_set1_epi32(31));
    const __m256i dead=_mm256_and_si256(_mm256_srlv_epi32(flags,bit),_mm256_set1_epi32(1));
    return _mm256_and_si256(original_hit,_mm256_cmpeq_epi32(dead,_mm256_setzero_si256()));
}
template<class Emit>
inline void sieve8(uint32_t* root0,const uint32_t* primes,const uint32_t* inverses,
    uint64_t begin,uint32_t size,__m256i p,Emit&& emit,const uint32_t* packed_dead,
    Counts* counts,Physical* physical) {
    const __m256i original=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(root0+begin));
    const __m256i inverse=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(inverses+begin));
    const __m256i bound=_mm256_set1_epi32(int32_t(size));
#ifndef NDEBUG
    for(unsigned lane=0;lane<8;++lane)
        assert(old::normalized(root0[begin+lane],primes[begin+lane],inverses[begin+lane]));
#else
    (void)primes;
#endif
    __m256i next=original;
    alignas(32) uint32_t row[8];
    old::visit_roots8(original,p,inverse,[&](const __m256i roots,unsigned member){
        __m256i positions=roots;
        for(;;){
            const __m256i hit=_mm256_cmpgt_epi32(bound,positions);
            const auto all=unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(hit)));
            if(!all)break;
            if(counts)counts->vector_hits+=pop(all);
            if(physical){++physical->iterations;physical->logical_hits+=pop(all);if(packed_dead)++physical->gathers;}
            const __m256i live=admit8(positions,hit,packed_dead);
            auto mask=unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(live)));
            if(mask){
                _mm256_store_si256(reinterpret_cast<__m256i*>(row),positions);
                if(physical)++physical->rows;
                while(mask){const auto lane=old::first_lane(mask);emit(row[lane],begin+lane,member);
                    if(physical)++physical->callbacks;mask&=mask-1;}
            }
            positions=_mm256_add_epi32(positions,_mm256_and_si256(hit,p));
        }
        if(!member)next=_mm256_sub_epi32(positions,bound);
    });
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(root0+begin),next);
    if(counts)++counts->vector_blocks;
}
#endif
template<class Emit>
inline void sieve(uint32_t* root0,const uint32_t* primes,const uint32_t* inverses,
    uint64_t begin,uint64_t end,uint64_t size,const std::array<uint32_t,7>& offsets,
    Strategy strategy,Emit&& emit,const uint32_t* packed_dead=nullptr,
    Counts* counts=nullptr,Physical* physical=nullptr) {
    if(begin>end || size>UINT32_MAX || offsets[0]!=0)
        throw std::invalid_argument("Frontier interval, extent or origin");
    if(packed_dead && (strategy!=Strategy::strict_seven || offsets!=old::supported_offsets))
        throw std::invalid_argument("Shared terminal prefix is qualified only for strict-seven OR");
    auto scalar_emit=[&](uint32_t at,uint64_t i,unsigned member){
        if(physical)++physical->logical_hits;
        if(admitted(at,packed_dead)){emit(at,i,member);if(physical)++physical->callbacks;}
    };
    uint64_t i=begin;
#if defined(__AVX2__)
    if(strategy==Strategy::strict_seven && offsets==old::supported_offsets && size<old::signed_domain_limit){
        for(;end-i>=8;i+=8){
            const auto p=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(primes+i));
            if(eligible8(p,uint32_t(size)))sieve8(root0,primes,inverses,i,uint32_t(size),p,emit,packed_dead,counts,physical);
            else for(unsigned lane=0;lane<8;++lane){const auto j=i+lane;
                root0[j]=old::scalar_sieve(root0[j],primes[j],inverses[j],size,j,offsets,scalar_emit,counts);
                if(counts)++counts->scalar_primes;}
        }
    }
#endif
    for(;i<end;++i){root0[i]=old::scalar_sieve(root0[i],primes[i],inverses[i],size,i,offsets,scalar_emit,counts);
        if(counts)++counts->scalar_primes;}
}
} // namespace affine_prime_axis_frontier_v1

// SOURCE-only engine integration until its whole-engine lifecycle oracle passes.
// One capture per segment, before tail publication; all tail owners retire
// before recapture. No repeated certificate scan at cooperative yields.
class NativeSharedTerminalPrefix7 {
    std::vector<uint32_t> _dead;
    const uint64_t* _plane=nullptr;
    uint64_t _words=0,_work=UINT64_MAX,_iteration=UINT64_MAX;
    uint32_t _job=0;
public:
    void capture(const uint64_t* plane,uint64_t words,uint64_t work,uint64_t iteration,uint32_t job) {
        if(!plane || !words || words>UINT32_MAX/64)
            throw std::invalid_argument("Terminal prefix extent refused");
        _dead.assign((words+31)/32,0);
        for(uint64_t w=0;w<words;++w)if(plane[w]==UINT64_MAX)
            _dead[w/32]|=uint32_t(1)<<(w&31);
        _plane=plane;_words=words;_work=work;_iteration=iteration;_job=job;
    }
    const uint32_t* checked(const uint64_t* plane,uint64_t words,uint64_t work,uint64_t iteration,uint32_t job) const {
        if(plane!=_plane || words!=_words || work!=_work || iteration!=_iteration || job!=_job || _dead.empty())
            throw std::invalid_argument("Stale terminal prefix owner/epoch refused");
        return _dead.data();
    }
    uint64_t bytes() const {return _dead.size()*sizeof(uint32_t);}
};
