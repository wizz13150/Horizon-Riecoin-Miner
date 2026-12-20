#pragma once

// Exact prime-axis capability atom. Native integration is opt-in; scalar fallback retained.
// Requests: R855/R921/R928/R930/R933/R934. Owner: affine_prime_axis.
// Compile as C++17. AVX2 is a compile-time gate, never an ISA detection claim.
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#if defined(__AVX2__)
#include <immintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#endif

namespace affine_prime_axis_v1 {

constexpr std::array<uint32_t, 7> supported_offsets{0, 2, 6, 8, 12, 18, 20};
constexpr uint32_t signed_domain_limit = uint32_t{1} << 30;
enum class Strategy { strict_seven, scalar_only };

struct Counts {
    uint64_t vector_blocks = 0;
    uint64_t scalar_primes = 0;
    uint64_t vector_hits = 0;
    uint64_t scalar_hits = 0;
};

inline uint32_t sub_mod(uint32_t a, uint32_t b, uint32_t p) {
    return a >= b ? a - b : p - (b - a);
}
inline uint32_t double_mod(uint32_t a, uint32_t p) {
    return a >= p - a ? a - (p - a) : a + a;
}

// These are preconditions, not primality/unit-inverse assertions. Inverse zero
// is algebraically supported for the conservation oracle, but is not evidence
// of a genuine inverse of a primorial in native work.
inline bool normalized(uint32_t r, uint32_t p, uint32_t inverse) {
    return p >= 2 && r < p && inverse < p;
}

inline std::array<uint32_t, 7> scalar_roots(
    uint32_t root0, uint32_t p, uint32_t inverse,
    const std::array<uint32_t, 7>& offsets) {
    assert(normalized(root0, p, inverse));
    std::array<uint32_t, 7> roots{};
    if (offsets == supported_offsets) {
        // Same already-division-free recurrence as nativeAffineRoots7.
        const uint32_t d2 = double_mod(inverse, p);
        const uint32_t d4 = double_mod(d2, p);
        const uint32_t d6 = p - d2 <= d4 ? d4 - (p - d2) : d4 + d2;
        roots[0] = root0;
        roots[1] = sub_mod(roots[0], d2, p);
        roots[2] = sub_mod(roots[1], d4, p);
        roots[3] = sub_mod(roots[2], d2, p);
        roots[4] = sub_mod(roots[3], d4, p);
        roots[5] = sub_mod(roots[4], d6, p);
        roots[6] = sub_mod(roots[5], d2, p);
    } else {
        // Generic fallback only. uint32 offset * uint32 inverse fits uint64.
        for (unsigned member = 0; member != 7; ++member)
            roots[member] = sub_mod(root0,
                uint32_t((uint64_t(offsets[member]) * inverse) % p), p);
    }
    return roots;
}

template<class Emit>
inline uint32_t scalar_sieve(uint32_t root0, uint32_t p, uint32_t inverse,
    uint64_t size, uint64_t prime_index,
    const std::array<uint32_t, 7>& offsets, Emit&& emit, Counts* counts = nullptr) {
    const auto roots = scalar_roots(root0, p, inverse, offsets);
    uint32_t next0 = root0;
    for (unsigned member = 0; member != 7; ++member) {
        uint64_t at = roots[member];
        while (at < size) {
            emit(uint32_t(at), prime_index, member);
            if (counts) ++counts->scalar_hits;
            at += p;
        }
        if (member == 0) next0 = uint32_t(at - size);
    }
    return next0;
}

#if defined(__AVX2__)

// All operands below are normalized modulo lane p, with 2 <= p < 2^30.
// add/double intermediate <= 2p-2 < 2^31, sub in (-2^30, 2^30).
// Therefore signed compares implement the required relations exactly.
// Intrinsic epi32 operations have defined machine wrapping; the proof also
// shows no wrap is used to encode a positive modular-add intermediate.
inline __m256i add_mod8(__m256i a, __m256i b, __m256i p) {
    const __m256i sum = _mm256_add_epi32(a, b);
    const __m256i below = _mm256_cmpgt_epi32(p, sum);
    return _mm256_sub_epi32(sum, _mm256_andnot_si256(below, p));
}
inline __m256i sub_mod8(__m256i a, __m256i b, __m256i p) {
    const __m256i difference = _mm256_sub_epi32(a, b);
    const __m256i negative = _mm256_cmpgt_epi32(_mm256_setzero_si256(), difference);
    return _mm256_add_epi32(difference, _mm256_and_si256(negative, p));
}

// Eligibility depends on moduli, not lane root randomness. In release builds
// normalized roots/inverses are a caller-owned invariant; validate once before
// entering a charged loop, not by a hidden full-table pass in every segment.
inline bool eligible8(__m256i p, uint32_t size) {
    if (size >= signed_domain_limit) return false;
    const __m256i high_bits = _mm256_set1_epi32(-1073741824); // bit pattern 0xc0000000
    if (!_mm256_testz_si256(p, high_bits)) return false;
    const __m256i too_small_modulus = _mm256_cmpgt_epi32(_mm256_set1_epi32(2), p);
    const __m256i multiple_hits = _mm256_cmpgt_epi32(_mm256_set1_epi32(int32_t(size)), p);
    return _mm256_movemask_epi8(_mm256_or_si256(too_small_modulus, multiple_hits)) == 0;
}

inline unsigned first_lane(unsigned mask) {
    assert(mask);
#if defined(_MSC_VER)
    unsigned long lane = 0;
    _BitScanForward(&lane, mask);
    return unsigned(lane);
#else
    return unsigned(__builtin_ctz(mask));
#endif
}

// Fusion boundary: immutable inverse -> three normalized gaps -> each member
// vector -> immediate hit emission. No seven-root resident table is introduced.
// Exactly one 32-byte scratch row is reused by the producer callback.
template<class Visit>
inline void visit_roots8(__m256i root0, __m256i p, __m256i inverse, Visit&& visit) {
    const __m256i d2 = add_mod8(inverse, inverse, p);
    const __m256i d4 = add_mod8(d2, d2, p);
    const __m256i d6 = add_mod8(d4, d2, p);
    __m256i root = root0;
    visit(root, 0);
    root = sub_mod8(root, d2, p); visit(root, 1);
    root = sub_mod8(root, d4, p); visit(root, 2);
    root = sub_mod8(root, d2, p); visit(root, 3);
    root = sub_mod8(root, d4, p); visit(root, 4);
    root = sub_mod8(root, d6, p); visit(root, 5);
    root = sub_mod8(root, d2, p); visit(root, 6);
}

inline __m256i next_root0_8(__m256i root0, __m256i p, __m256i size) {
    const __m256i hit = _mm256_cmpgt_epi32(size, root0);
    // If root0<S, advance once; otherwise advance zero times. p>=S is the
    // necessary condition. root0+p<2^31 and advanced-S is in [0,p).
    const __m256i advanced = _mm256_add_epi32(root0, _mm256_and_si256(hit, p));
    return _mm256_sub_epi32(advanced, size);
}

template<class Emit>
inline void sieve8(uint32_t* root0, const uint32_t* primes,
    const uint32_t* inverses, uint64_t begin, uint32_t size, __m256i p,
    Emit&& emit, Counts* counts) {
    const __m256i original = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(root0 + begin));
    const __m256i inverse = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(inverses + begin));
    const __m256i bound = _mm256_set1_epi32(int32_t(size));
#ifndef NDEBUG
    for (unsigned lane = 0; lane != 8; ++lane)
        assert(normalized(root0[begin + lane], primes[begin + lane], inverses[begin + lane]));
#else
    (void)primes;
#endif
    alignas(32) uint32_t row[8];
    visit_roots8(original, p, inverse, [&](const __m256i roots, unsigned member) {
        const __m256i hit = _mm256_cmpgt_epi32(bound, roots);
        unsigned mask = unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(hit)));
        if (!mask) return;
        _mm256_store_si256(reinterpret_cast<__m256i*>(row), roots);
        while (mask) {
            const unsigned lane = first_lane(mask);
            emit(row[lane], begin + lane, member);
            if (counts) ++counts->vector_hits;
            mask &= mask - 1;
        }
    });
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(root0 + begin), next_root0_8(original, p, bound));
    if (counts) ++counts->vector_blocks;
}

// Audit-only materialization of ALL roots, including members with no hit.
// This 224-byte result is not the producer's root representation or resident
// state. Caller must establish normalized lanes and 2<=p<2^30.
inline std::array<std::array<uint32_t, 8>, 7> roots8_for_audit(
    const uint32_t* root0, const uint32_t* primes, const uint32_t* inverses) {
    std::array<std::array<uint32_t, 8>, 7> result{};
    visit_roots8(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(root0)),
        _mm256_loadu_si256(reinterpret_cast<const __m256i*>(primes)),
        _mm256_loadu_si256(reinterpret_cast<const __m256i*>(inverses)),
        [&](const __m256i roots, unsigned member) {
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(result[member].data()), roots);
        });
    return result;
}
#endif

// Required base contract: non-overlapping arrays; [begin,end) valid; p>=2,
// root0<p and inverse<p; emit is synchronous and non-throwing for committed
// native use. size<=UINT32_MAX guarantees scalar walking cannot overflow64.
// Each call preserves [0,size), duplicates and root0'=(root0-size) mod p.
// Only strict-seven, supported-offset, complete all-eligible eight-prime blocks
// take the fast path. A mixed block falls back AS A BLOCK, then advances8;
// tails, unsupported patterns, other strategy, large size/domain use scalar.
// scalar_only is the explicit barrier for policy/word/periodic composition:
// no inference that a min5 or independently owned plane is a strict-seven OR.
// On a build without AVX2 this entire function is the exact scalar fallback.
template<class Emit>
inline void sieve(uint32_t* root0, const uint32_t* primes,
    const uint32_t* inverses, uint64_t begin, uint64_t end, uint64_t size,
    const std::array<uint32_t, 7>& offsets, Strategy strategy,
    Emit&& emit, Counts* counts = nullptr) {
    if (begin > end || size > UINT32_MAX || offsets[0] != 0)
        throw std::invalid_argument("Unsupported interval, size, or root0 origin");
    uint64_t i = begin;
#if defined(__AVX2__)
    const bool vector_allowed = strategy == Strategy::strict_seven &&
        offsets == supported_offsets && size < signed_domain_limit;
    if (vector_allowed) {
        for (; end - i >= 8; i += 8) {
            const __m256i p = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(primes + i));
            if (eligible8(p, uint32_t(size))) {
                sieve8(root0, primes, inverses, i, uint32_t(size), p, emit, counts);
            } else {
                for (unsigned lane = 0; lane != 8; ++lane) {
                    const uint64_t j = i + lane;
                    root0[j] = scalar_sieve(root0[j], primes[j], inverses[j], size, j, offsets, emit, counts);
                    if (counts) ++counts->scalar_primes;
                }
            }
        }
    }
#else
    (void)strategy;
#endif
    for (; i != end; ++i) {
        root0[i] = scalar_sieve(root0[i], primes[i], inverses[i], size, i, offsets, emit, counts);
        if (counts) ++counts->scalar_primes;
    }
}

} // namespace affine_prime_axis_v1
