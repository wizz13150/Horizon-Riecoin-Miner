#pragma once
#include <cstdint>

// Shared bounded primitive for the existing Q0 filter's two acceptance paths.
// Derived from the already tested ChunkedMemberCertificate.hpp recurrence.
// It does not change prime generation, membership, or the admitted job domain.
namespace riecoin_exact_chunk27 {
using u64 = std::uint64_t;
#ifdef __CUDACC__
#define R168Q_HD __host__ __device__
#else
#define R168Q_HD
#endif
R168Q_HD inline bool supported(u64 d) { return d >= 2 && d <= 128000000000ull; }
R168Q_HD inline u64 high_product(u64 a, u64 b) {
#ifdef __CUDA_ARCH__
    return __umul64hi(a, b);
#else
    const u64 a0 = std::uint32_t(a), a1 = a >> 32;
    const u64 b0 = std::uint32_t(b), b1 = b >> 32;
    const u64 lo = a0 * b0, mid = a1 * b0 + (lo >> 32);
    const u64 next = a0 * b1 + std::uint32_t(mid);
    return a1 * b1 + (mid >> 32) + (next >> 32);
#endif
}
R168Q_HD inline u64 reduce(u64 x, u64 d, u64 mu) {
    const u64 r = x - high_product(x, mu) * d;
    return r >= d ? r - d : r;
}
// Caller proves supported(d), n!=nullptr for words>0. No unchecked fast
// path for a larger divisor: the source adapter preserves the old fallback.
R168Q_HD inline u64 words_mod(const std::uint32_t* n, unsigned words, u64 d) {
    const u64 mu = ~u64(0) / d;
    u64 remainder = 0, top = u64(words) * 32;
    while (top) {
        const unsigned take = top >= 27 ? 27 : unsigned(top);
        const u64 bit = top - take;
        const unsigned index = unsigned(bit / 32), shift = unsigned(bit % 32);
        u64 chunk = u64(n[index]) >> shift;
        if (shift + take > 32) chunk |= u64(n[index + 1]) << (32 - shift);
        chunk &= (u64(1) << take) - 1;
        remainder = reduce((remainder << take) | chunk, d, mu);
        top -= take;
    }
    return remainder;
}
#undef R168Q_HD
}
