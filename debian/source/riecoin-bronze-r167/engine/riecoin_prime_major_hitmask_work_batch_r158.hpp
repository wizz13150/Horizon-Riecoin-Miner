#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>

#include "riecoin_prime_major_affine_work_batch_r157.hpp"

namespace riecoin_prime_major_hitmask_work_batch_r158 {

namespace core = riecoin_prime_major_work_batch_r156;
namespace affine = riecoin_prime_major_affine_work_batch_r157;

using AffineDeltaSchedule = affine::AffineDeltaSchedule;

struct HitMaskCounters {
  affine::AffinePrimeCounters affine{};
  std::uint64_t unique_hit_certificates = 0U;
  std::uint64_t unique_hit_lane_tests = 0U;
  std::uint64_t unique_hits = 0U;
  std::uint64_t progression_calls_avoided = 0U;
  std::uint64_t dense_progression_calls = 0U;
};

inline bool unique_hit_geometry(std::uint32_t prime,
                                std::span<const core::BitmapView> bitmaps) {
  for (const auto& bitmap : bitmaps) {
    if (bitmap.factor_count > std::numeric_limits<std::uint32_t>::max() ||
        bitmap.factor_count >= prime)
      return false;
  }
  return true;
}

inline void add_unique_certificate_counters(HitMaskCounters* counters,
                                            std::size_t lanes,
                                            std::size_t hits) {
  if (counters == nullptr) return;
  ++counters->unique_hit_certificates;
  counters->unique_hit_lane_tests += lanes;
  counters->unique_hits += hits;
  counters->progression_calls_avoided += lanes;
}

inline void mark_prime_scalar_unchecked(
    std::uint32_t prime, std::uint32_t primorial_inverse,
    std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    const AffineDeltaSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    HitMaskCounters* counters = nullptr) {
  auto roots = affine::derive_roots(
      prime, primorial_inverse, anchor_base_mod, schedule,
      counters == nullptr ? nullptr : &counters->affine);
  const auto deltas =
      core::member_deltas(primorial_inverse, prime, member_offsets);
  core::PrimeBatchCounters* marking = counters == nullptr
      ? nullptr
      : &counters->affine.marking;
  const bool unique = unique_hit_geometry(
      prime, std::span<const core::BitmapView>(bitmaps));
  for (std::size_t member = 0U; member < member_offsets.size(); ++member) {
    std::size_t hits = 0U;
    for (std::size_t lane = 0U; lane < bitmaps.size(); ++lane) {
      const std::uint32_t local = core::local_root(
          roots[lane], bitmaps[lane].factor_origin, prime);
      if (unique) {
        if (local < bitmaps[lane].factor_count) {
          core::clear_factor(bitmaps[lane], local, marking);
          ++hits;
        }
      } else {
        core::mark_progression(bitmaps[lane], local, prime, marking);
        if (counters != nullptr) ++counters->dense_progression_calls;
      }
      if (member + 1U != member_offsets.size()) {
        roots[lane] = core::add_mod(roots[lane], deltas[member], prime);
        if (marking != nullptr) ++marking->member_scalar_steps;
      }
    }
    if (unique)
      add_unique_certificate_counters(counters, bitmaps.size(), hits);
  }
  if (marking != nullptr) {
    ++marking->primes;
    marking->active_work_lanes += bitmaps.size();
  }
}

#if defined(__AVX512F__)

inline void mark_prime_avx512_unchecked(
    std::uint32_t prime, std::uint32_t primorial_inverse,
    std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    const AffineDeltaSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    HitMaskCounters* counters = nullptr) {
  alignas(64) auto roots_array = affine::derive_roots(
      prime, primorial_inverse, anchor_base_mod, schedule,
      counters == nullptr ? nullptr : &counters->affine);
  alignas(64) std::array<std::uint32_t, core::kMaxWorkLanes> origins_array{};
  alignas(64) std::array<std::uint32_t, core::kMaxWorkLanes> counts_array{};
  alignas(64) std::array<std::uint32_t, core::kMaxWorkLanes> local_array{};
  for (std::size_t lane = 0U; lane < bitmaps.size(); ++lane) {
    origins_array[lane] =
        core::reduce_u64_mod(bitmaps[lane].factor_origin, prime);
    if (bitmaps[lane].factor_count <=
        std::numeric_limits<std::uint32_t>::max())
      counts_array[lane] = static_cast<std::uint32_t>(
          bitmaps[lane].factor_count);
  }

  __m512i roots = _mm512_load_si512(roots_array.data());
  const __m512i origins = _mm512_load_si512(origins_array.data());
  const __m512i counts = _mm512_load_si512(counts_array.data());
  const __m512i modulus = _mm512_set1_epi32(static_cast<int>(prime));
  const auto deltas =
      core::member_deltas(primorial_inverse, prime, member_offsets);
  core::PrimeBatchCounters* marking = counters == nullptr
      ? nullptr
      : &counters->affine.marking;
  const bool unique = unique_hit_geometry(
      prime, std::span<const core::BitmapView>(bitmaps));
  const __mmask16 active_mask = bitmaps.size() == core::kMaxWorkLanes
      ? static_cast<__mmask16>(0xFFFFU)
      : static_cast<__mmask16>((1U << bitmaps.size()) - 1U);

  for (std::size_t member = 0U; member < member_offsets.size(); ++member) {
    const __m512i local = core::sub_mod_u32x16(roots, origins, modulus);
    if (unique) {
      __mmask16 hits = static_cast<__mmask16>(
          _mm512_cmp_epu32_mask(local, counts, _MM_CMPINT_LT) & active_mask);
      const std::size_t hit_count =
          static_cast<std::size_t>(std::popcount(static_cast<unsigned>(hits)));
      add_unique_certificate_counters(counters, bitmaps.size(), hit_count);
      if (hits != 0U) _mm512_store_si512(local_array.data(), local);
      while (hits != 0U) {
        const unsigned lane =
            std::countr_zero(static_cast<unsigned>(hits));
        core::clear_factor(bitmaps[lane], local_array[lane], marking);
        hits = static_cast<__mmask16>(
            static_cast<unsigned>(hits) &
            (static_cast<unsigned>(hits) - 1U));
      }
    } else {
      _mm512_store_si512(local_array.data(), local);
      for (std::size_t lane = 0U; lane < bitmaps.size(); ++lane) {
        core::mark_progression(bitmaps[lane], local_array[lane], prime,
                               marking);
        if (counters != nullptr) ++counters->dense_progression_calls;
      }
    }
    if (member + 1U != member_offsets.size()) {
      roots = core::add_mod_u32x16(
          roots, _mm512_set1_epi32(static_cast<int>(deltas[member])), modulus);
      if (marking != nullptr) ++marking->member_vector_steps;
    }
  }
  if (marking != nullptr) {
    ++marking->primes;
    marking->active_work_lanes += bitmaps.size();
  }
}

#endif

inline void mark_prime_unchecked(
    bool use_avx512, std::uint32_t prime,
    std::uint32_t primorial_inverse, std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    const AffineDeltaSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    HitMaskCounters* counters = nullptr) {
#if defined(__AVX512F__)
  if (use_avx512) {
    mark_prime_avx512_unchecked(prime, primorial_inverse, anchor_base_mod,
                                member_offsets, schedule, bitmaps, counters);
    return;
  }
#else
  (void)use_avx512;
#endif
  mark_prime_scalar_unchecked(prime, primorial_inverse, anchor_base_mod,
                              member_offsets, schedule, bitmaps, counters);
}

inline void mark_prime(
    bool use_avx512, std::uint32_t prime,
    std::uint32_t primorial_inverse, std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    const AffineDeltaSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    HitMaskCounters* counters = nullptr) {
  core::validate_pattern(member_offsets);
  for (const auto& bitmap : bitmaps) core::validate_bitmap(bitmap);
  affine::validate_schedule(schedule,
                            std::span<const core::BitmapView>(bitmaps));
  core::validate_prime_geometry(prime, primorial_inverse, anchor_base_mod);
  mark_prime_unchecked(use_avx512, prime, primorial_inverse, anchor_base_mod,
                       member_offsets, schedule, bitmaps, counters);
}

}  // namespace riecoin_prime_major_hitmask_work_batch_r158
