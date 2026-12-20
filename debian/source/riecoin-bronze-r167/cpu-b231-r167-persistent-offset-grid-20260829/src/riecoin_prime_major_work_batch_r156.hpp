#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>

#if defined(__AVX512F__)
#include <immintrin.h>
#endif

namespace riecoin_prime_major_work_batch_r156 {

constexpr std::size_t kMaxWorkLanes = 16U;

enum class SeedDeltaKind : std::uint8_t {
  anchor,
  primorial_aligned,
  same_target_offset,
};

// A signed base delta from the anchor work.  For primorial_aligned, magnitude
// is q where B_v - B_0 = +/-q*P.  The little-endian words may be arbitrarily
// wide.  For same_target_offset, offset_magnitude is |O_v-O_0|.
struct SeedDeltaView {
  SeedDeltaKind kind = SeedDeltaKind::anchor;
  bool negative = false;
  std::span<const std::uint32_t> magnitude_words{};
  std::uint64_t offset_magnitude = 0U;
};

struct BitmapView {
  std::uint64_t factor_origin = 0U;
  std::uint64_t factor_count = 0U;
  std::span<std::uint64_t> words{};
};

struct PrimeBatchCounters {
  std::uint64_t primes = 0U;
  std::uint64_t active_work_lanes = 0U;
  std::uint64_t member_vector_steps = 0U;
  std::uint64_t member_scalar_steps = 0U;
  std::uint64_t bitmap_marks = 0U;
};

inline std::uint32_t add_mod(std::uint32_t left, std::uint32_t right,
                             std::uint32_t modulus) {
  const std::uint64_t sum = static_cast<std::uint64_t>(left) + right;
  return static_cast<std::uint32_t>(
      sum >= modulus ? sum - modulus : sum);
}

inline std::uint32_t sub_mod(std::uint32_t left, std::uint32_t right,
                             std::uint32_t modulus) {
  return left >= right
      ? left - right
      : static_cast<std::uint32_t>(
            static_cast<std::uint64_t>(left) + modulus - right);
}

inline std::uint32_t reduce_words_mod(
    std::span<const std::uint32_t> little_endian_words,
    std::uint32_t modulus) {
  if (little_endian_words.empty()) return 0U;
  if (little_endian_words.size() == 1U) {
    const std::uint32_t value = little_endian_words.front();
    return value < modulus ? value
                           : static_cast<std::uint32_t>(value % modulus);
  }
  std::uint64_t residue = 0U;
  for (std::size_t word = little_endian_words.size(); word != 0U; --word)
    residue = ((residue << 32U) + little_endian_words[word - 1U]) % modulus;
  return static_cast<std::uint32_t>(residue);
}

inline std::uint32_t mul_mod(std::uint32_t left, std::uint32_t right,
                             std::uint32_t modulus) {
  return static_cast<std::uint32_t>(
      (static_cast<std::uint64_t>(left) * right) % modulus);
}

inline std::uint32_t anchor_seed(std::uint32_t base_mod,
                                 std::uint32_t primorial_inverse,
                                 std::uint32_t prime) {
  const std::uint32_t negative = base_mod == 0U ? 0U : prime - base_mod;
  return mul_mod(negative, primorial_inverse, prime);
}

inline std::uint32_t derive_seed(std::uint32_t anchor,
                                 std::uint32_t primorial_inverse,
                                 std::uint32_t prime,
                                 const SeedDeltaView& delta) {
  if (delta.kind == SeedDeltaKind::anchor) return anchor;

  std::uint32_t shift = 0U;
  if (delta.kind == SeedDeltaKind::primorial_aligned) {
    shift = reduce_words_mod(delta.magnitude_words, prime);
  } else {
    const std::uint32_t offset_mod = delta.offset_magnitude < prime
        ? static_cast<std::uint32_t>(delta.offset_magnitude)
        : static_cast<std::uint32_t>(delta.offset_magnitude % prime);
    shift = mul_mod(offset_mod, primorial_inverse, prime);
  }
  // B_v = B_0 + d implies R_v = R_0 - d/P for a primorial-aligned
  // delta, or R_v = R_0 - d*P^-1 for a same-target offset delta.
  return delta.negative ? add_mod(anchor, shift, prime)
                        : sub_mod(anchor, shift, prime);
}

inline void validate_pattern(
    const std::array<std::uint32_t, 7>& member_offsets) {
  if (member_offsets.front() != 0U)
    throw std::invalid_argument("prime-major batch requires member offset zero");
  for (std::size_t member = 1U; member < member_offsets.size(); ++member) {
    if (member_offsets[member] < member_offsets[member - 1U])
      throw std::invalid_argument("prime-major batch member offsets unordered");
    const std::uint32_t gap =
        member_offsets[member] - member_offsets[member - 1U];
    if (gap != 2U && gap != 4U && gap != 6U)
      throw std::invalid_argument("prime-major batch unsupported member gap");
  }
}

inline void validate_bitmap(const BitmapView& bitmap) {
  if (bitmap.factor_count >
      std::numeric_limits<std::uint64_t>::max() - 63U)
    throw std::length_error("prime-major batch bitmap length overflow");
  const std::uint64_t required_words = (bitmap.factor_count + 63U) / 64U;
  if (required_words > bitmap.words.size())
    throw std::invalid_argument("prime-major batch bitmap too short");
}

inline void validate_batch_geometry(
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const SeedDeltaView> seed_deltas,
    std::span<const BitmapView> bitmaps) {
  if (seed_deltas.empty() || seed_deltas.size() != bitmaps.size() ||
      seed_deltas.size() > kMaxWorkLanes)
    throw std::invalid_argument("prime-major batch invalid work geometry");
  validate_pattern(member_offsets);
  for (const auto& bitmap : bitmaps) validate_bitmap(bitmap);
}

inline void validate_prime_geometry(std::uint32_t prime,
                                    std::uint32_t primorial_inverse,
                                    std::uint32_t anchor_base_mod) {
  if (prime < 2U || primorial_inverse >= prime || anchor_base_mod >= prime)
    throw std::invalid_argument("prime-major batch invalid prime geometry");
}

inline void clear_factor(BitmapView& bitmap, std::uint64_t factor,
                         PrimeBatchCounters* counters) {
  bitmap.words[static_cast<std::size_t>(factor >> 6U)] &=
      ~(1ULL << (factor & 63U));
  if (counters != nullptr) ++counters->bitmap_marks;
}

inline void mark_progression(BitmapView& bitmap, std::uint32_t first,
                             std::uint32_t prime,
                             PrimeBatchCounters* counters) {
  std::uint64_t factor = first;
  while (factor < bitmap.factor_count) {
    clear_factor(bitmap, factor, counters);
    if (bitmap.factor_count - factor <= prime) break;
    factor += prime;
  }
}

inline std::uint32_t reduce_u64_mod(std::uint64_t value,
                                    std::uint32_t prime) {
  return value < prime ? static_cast<std::uint32_t>(value)
                       : static_cast<std::uint32_t>(value % prime);
}

inline std::uint32_t local_root(std::uint32_t root,
                                std::uint64_t factor_origin,
                                std::uint32_t prime) {
  const std::uint32_t origin_mod = reduce_u64_mod(factor_origin, prime);
  return sub_mod(root, origin_mod, prime);
}

inline std::array<std::uint32_t, 6> member_deltas(
    std::uint32_t primorial_inverse, std::uint32_t prime,
    const std::array<std::uint32_t, 7>& member_offsets) {
  const std::uint32_t twice_inverse =
      add_mod(primorial_inverse, primorial_inverse, prime);
  const std::uint32_t step2 =
      twice_inverse == 0U ? 0U : prime - twice_inverse;
  const std::uint32_t step4 = add_mod(step2, step2, prime);
  const std::uint32_t step6 = add_mod(step2, step4, prime);
  std::array<std::uint32_t, 6> deltas{};
  for (std::size_t member = 1U; member < member_offsets.size(); ++member) {
    const std::uint32_t gap =
        member_offsets[member] - member_offsets[member - 1U];
    deltas[member - 1U] = gap == 2U ? step2 : (gap == 4U ? step4 : step6);
  }
  return deltas;
}

inline void mark_prime_scalar_unchecked(
    std::uint32_t prime, std::uint32_t primorial_inverse,
    std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const SeedDeltaView> seed_deltas,
    std::span<BitmapView> bitmaps, PrimeBatchCounters* counters = nullptr) {
  const std::uint32_t seed0 =
      anchor_seed(anchor_base_mod, primorial_inverse, prime);
  const auto deltas =
      member_deltas(primorial_inverse, prime, member_offsets);
  std::array<std::uint32_t, kMaxWorkLanes> roots{};
  for (std::size_t lane = 0U; lane < bitmaps.size(); ++lane)
    roots[lane] = derive_seed(seed0, primorial_inverse, prime,
                              seed_deltas[lane]);

  for (std::size_t member = 0U; member < member_offsets.size(); ++member) {
    for (std::size_t lane = 0U; lane < bitmaps.size(); ++lane) {
      mark_progression(bitmaps[lane],
                       local_root(roots[lane], bitmaps[lane].factor_origin,
                                  prime),
                       prime, counters);
      if (member + 1U != member_offsets.size()) {
        roots[lane] = add_mod(roots[lane], deltas[member], prime);
        if (counters != nullptr) ++counters->member_scalar_steps;
      }
    }
  }
  if (counters != nullptr) {
    ++counters->primes;
    counters->active_work_lanes += bitmaps.size();
  }
}

#if defined(__AVX512F__)

inline __m512i add_mod_u32x16(__m512i left, __m512i right,
                              __m512i modulus) {
  const __m512i sum = _mm512_add_epi32(left, right);
  const __mmask16 carry =
      _mm512_cmp_epu32_mask(sum, left, _MM_CMPINT_LT);
  const __mmask16 ge =
      _mm512_cmp_epu32_mask(sum, modulus, _MM_CMPINT_NLT);
  return _mm512_mask_sub_epi32(sum, static_cast<__mmask16>(carry | ge), sum,
                               modulus);
}

inline __m512i sub_mod_u32x16(__m512i left, __m512i right,
                              __m512i modulus) {
  const __mmask16 borrow =
      _mm512_cmp_epu32_mask(left, right, _MM_CMPINT_LT);
  const __m512i difference = _mm512_sub_epi32(left, right);
  return _mm512_mask_add_epi32(difference, borrow, difference, modulus);
}

inline void mark_prime_avx512_unchecked(
    std::uint32_t prime, std::uint32_t primorial_inverse,
    std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const SeedDeltaView> seed_deltas,
    std::span<BitmapView> bitmaps, PrimeBatchCounters* counters = nullptr) {
  alignas(64) std::array<std::uint32_t, kMaxWorkLanes> roots_array{};
  alignas(64) std::array<std::uint32_t, kMaxWorkLanes> origins_array{};
  alignas(64) std::array<std::uint32_t, kMaxWorkLanes> local_array{};
  const std::uint32_t seed0 =
      anchor_seed(anchor_base_mod, primorial_inverse, prime);
  for (std::size_t lane = 0U; lane < bitmaps.size(); ++lane) {
    roots_array[lane] = derive_seed(seed0, primorial_inverse, prime,
                                    seed_deltas[lane]);
    origins_array[lane] =
        reduce_u64_mod(bitmaps[lane].factor_origin, prime);
  }

  __m512i roots = _mm512_load_si512(roots_array.data());
  const __m512i origins = _mm512_load_si512(origins_array.data());
  const __m512i modulus = _mm512_set1_epi32(static_cast<int>(prime));
  const auto deltas =
      member_deltas(primorial_inverse, prime, member_offsets);

  for (std::size_t member = 0U; member < member_offsets.size(); ++member) {
    const __m512i local = sub_mod_u32x16(roots, origins, modulus);
    _mm512_store_si512(local_array.data(), local);
    for (std::size_t lane = 0U; lane < bitmaps.size(); ++lane)
      mark_progression(bitmaps[lane], local_array[lane], prime, counters);

    if (member + 1U != member_offsets.size()) {
      roots = add_mod_u32x16(
          roots, _mm512_set1_epi32(static_cast<int>(deltas[member])),
          modulus);
      if (counters != nullptr) ++counters->member_vector_steps;
    }
  }
  if (counters != nullptr) {
    ++counters->primes;
    counters->active_work_lanes += bitmaps.size();
  }
}

#endif

inline void mark_prime_unchecked(
    bool use_avx512, std::uint32_t prime,
    std::uint32_t primorial_inverse, std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const SeedDeltaView> seed_deltas,
    std::span<BitmapView> bitmaps, PrimeBatchCounters* counters = nullptr) {
#if defined(__AVX512F__)
  if (use_avx512) {
    mark_prime_avx512_unchecked(prime, primorial_inverse, anchor_base_mod,
                                member_offsets, seed_deltas, bitmaps,
                                counters);
    return;
  }
#else
  (void)use_avx512;
#endif
  mark_prime_scalar_unchecked(prime, primorial_inverse, anchor_base_mod,
                              member_offsets, seed_deltas, bitmaps, counters);
}

inline void mark_prime(
    bool use_avx512, std::uint32_t prime,
    std::uint32_t primorial_inverse, std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const SeedDeltaView> seed_deltas,
    std::span<BitmapView> bitmaps, PrimeBatchCounters* counters = nullptr) {
  validate_batch_geometry(member_offsets, seed_deltas,
                          std::span<const BitmapView>(bitmaps));
  validate_prime_geometry(prime, primorial_inverse, anchor_base_mod);
  mark_prime_unchecked(use_avx512, prime, primorial_inverse, anchor_base_mod,
                       member_offsets, seed_deltas, bitmaps, counters);
}

}  // namespace riecoin_prime_major_work_batch_r156
