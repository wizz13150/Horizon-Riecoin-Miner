#pragma once

#include <gmpxx.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "riecoin_prime_major_work_batch_r156.hpp"

namespace riecoin_prime_major_affine_work_batch_r157 {

namespace core = riecoin_prime_major_work_batch_r156;

// Exact compressed representation of nondecreasing work-base quotients:
//
//   (B_lane - B_0) / P = lane * step + residual[lane].
//
// Only `step` is arbitrarily wide.  A prime therefore pays one wide reduction
// for the complete work window instead of one for every non-anchor lane.
// Residuals are signed exact integers, not approximations.
struct AffineDeltaSchedule {
  std::vector<std::uint32_t> step_magnitude_words;
  std::vector<std::int32_t> residuals;
};

struct AffinePrimeCounters {
  core::PrimeBatchCounters marking{};
  std::uint64_t wide_step_reductions = 0U;
  std::uint64_t signed_residual_adjustments = 0U;
  std::uint64_t wide_lane_reductions_eliminated = 0U;
};

inline std::vector<std::uint32_t> export_magnitude_words(mpz_srcptr value) {
  if (value == nullptr || mpz_sgn(value) < 0)
    throw std::invalid_argument("R157 magnitude must be nonnegative");
  if (mpz_sgn(value) == 0) return {};
  const std::size_t capacity = (mpz_sizeinbase(value, 2U) + 31U) / 32U;
  std::vector<std::uint32_t> words(capacity);
  std::size_t written = 0U;
  mpz_export(words.data(), &written, -1, sizeof(std::uint32_t), 0, 0, value);
  words.resize(written);
  return words;
}

// Returns false only when the exact quotient sequence is not compressible
// under the caller's bounded-residual contract.  Divisibility and geometry
// violations throw because falling back would hide a semantic mismatch.
inline bool try_build_affine_schedule(
    mpz_srcptr primorial, std::span<const mpz_srcptr> bases,
    std::int32_t residual_abs_limit, AffineDeltaSchedule& output) {
  if (primorial == nullptr || mpz_sgn(primorial) <= 0 || bases.empty() ||
      bases.size() > core::kMaxWorkLanes || residual_abs_limit < 0)
    throw std::invalid_argument("R157 invalid affine schedule geometry");
  for (const mpz_srcptr base : bases) {
    if (base == nullptr)
      throw std::invalid_argument("R157 null work base");
  }

  std::vector<mpz_class> quotients(bases.size());
  for (std::size_t lane = 1U; lane < bases.size(); ++lane) {
    mpz_sub(quotients[lane].get_mpz_t(), bases[lane], bases.front());
    if (mpz_sgn(quotients[lane].get_mpz_t()) < 0) return false;
    if (mpz_divisible_p(quotients[lane].get_mpz_t(), primorial) == 0)
      throw std::invalid_argument(
          "R157 work-base delta is not primorial aligned");
    mpz_divexact(quotients[lane].get_mpz_t(),
                 quotients[lane].get_mpz_t(), primorial);
  }

  mpz_class step;
  if (bases.size() > 1U) {
    mpz_fdiv_q_ui(step.get_mpz_t(), quotients.back().get_mpz_t(),
                  static_cast<unsigned long>(bases.size() - 1U));
  }

  AffineDeltaSchedule candidate;
  candidate.step_magnitude_words = export_magnitude_words(step.get_mpz_t());
  candidate.residuals.resize(bases.size());
  const long positive_limit = static_cast<long>(residual_abs_limit);
  const long negative_limit = -positive_limit;
  for (std::size_t lane = 0U; lane < bases.size(); ++lane) {
    mpz_class reconstructed = step * static_cast<unsigned long>(lane);
    mpz_class residual = quotients[lane] - reconstructed;
    if (mpz_cmp_si(residual.get_mpz_t(), negative_limit) < 0 ||
        mpz_cmp_si(residual.get_mpz_t(), positive_limit) > 0)
      return false;
    candidate.residuals[lane] =
        static_cast<std::int32_t>(mpz_get_si(residual.get_mpz_t()));
    reconstructed += candidate.residuals[lane];
    if (reconstructed != quotients[lane])
      throw std::logic_error("R157 affine schedule reconstruction mismatch");
  }
  if (candidate.residuals.front() != 0)
    throw std::logic_error("R157 anchor residual must be zero");
  output = std::move(candidate);
  return true;
}

inline std::uint32_t signed_residual_mod(std::int32_t value,
                                         std::uint32_t prime) {
  const std::int64_t wide = value;
  const std::uint64_t magnitude = wide < 0
      ? static_cast<std::uint64_t>(-wide)
      : static_cast<std::uint64_t>(wide);
  const std::uint32_t reduced = core::reduce_u64_mod(magnitude, prime);
  return wide < 0 && reduced != 0U ? prime - reduced : reduced;
}

inline std::uint32_t lane_delta_mod(
    std::uint32_t step_mod, std::size_t lane, std::int32_t residual,
    std::uint32_t prime) {
  const std::uint32_t lane_mod = static_cast<std::uint32_t>(lane);
  const std::uint32_t linear = core::mul_mod(step_mod, lane_mod, prime);
  return core::add_mod(linear, signed_residual_mod(residual, prime), prime);
}

inline void validate_schedule(const AffineDeltaSchedule& schedule,
                              std::span<const core::BitmapView> bitmaps) {
  if (schedule.residuals.empty() ||
      schedule.residuals.size() != bitmaps.size() ||
      schedule.residuals.size() > core::kMaxWorkLanes ||
      schedule.residuals.front() != 0)
    throw std::invalid_argument("R157 affine schedule/bitmap mismatch");
}

inline std::array<std::uint32_t, core::kMaxWorkLanes> derive_roots(
    std::uint32_t prime, std::uint32_t primorial_inverse,
    std::uint32_t anchor_base_mod, const AffineDeltaSchedule& schedule,
    AffinePrimeCounters* counters) {
  std::array<std::uint32_t, core::kMaxWorkLanes> roots{};
  const std::uint32_t anchor =
      core::anchor_seed(anchor_base_mod, primorial_inverse, prime);
  const std::uint32_t step_mod = core::reduce_words_mod(
      std::span<const std::uint32_t>(schedule.step_magnitude_words), prime);
  if (counters != nullptr && !schedule.step_magnitude_words.empty()) {
    ++counters->wide_step_reductions;
    if (schedule.residuals.size() > 2U)
      counters->wide_lane_reductions_eliminated +=
          schedule.residuals.size() - 2U;
  }
  for (std::size_t lane = 0U; lane < schedule.residuals.size(); ++lane) {
    const std::int32_t residual = schedule.residuals[lane];
    roots[lane] = core::sub_mod(
        anchor, lane_delta_mod(step_mod, lane, residual, prime), prime);
    if (counters != nullptr && residual != 0)
      ++counters->signed_residual_adjustments;
  }
  return roots;
}

inline void mark_prime_scalar_unchecked(
    std::uint32_t prime, std::uint32_t primorial_inverse,
    std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    const AffineDeltaSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    AffinePrimeCounters* counters = nullptr) {
  auto roots = derive_roots(prime, primorial_inverse, anchor_base_mod,
                            schedule, counters);
  const auto deltas =
      core::member_deltas(primorial_inverse, prime, member_offsets);
  core::PrimeBatchCounters* marking =
      counters == nullptr ? nullptr : &counters->marking;
  for (std::size_t member = 0U; member < member_offsets.size(); ++member) {
    for (std::size_t lane = 0U; lane < bitmaps.size(); ++lane) {
      core::mark_progression(
          bitmaps[lane],
          core::local_root(roots[lane], bitmaps[lane].factor_origin, prime),
          prime, marking);
      if (member + 1U != member_offsets.size()) {
        roots[lane] = core::add_mod(roots[lane], deltas[member], prime);
        if (marking != nullptr) ++marking->member_scalar_steps;
      }
    }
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
    AffinePrimeCounters* counters = nullptr) {
  alignas(64) auto roots_array = derive_roots(
      prime, primorial_inverse, anchor_base_mod, schedule, counters);
  alignas(64) std::array<std::uint32_t, core::kMaxWorkLanes> origins_array{};
  alignas(64) std::array<std::uint32_t, core::kMaxWorkLanes> local_array{};
  for (std::size_t lane = 0U; lane < bitmaps.size(); ++lane)
    origins_array[lane] =
        core::reduce_u64_mod(bitmaps[lane].factor_origin, prime);

  __m512i roots = _mm512_load_si512(roots_array.data());
  const __m512i origins = _mm512_load_si512(origins_array.data());
  const __m512i modulus = _mm512_set1_epi32(static_cast<int>(prime));
  const auto deltas =
      core::member_deltas(primorial_inverse, prime, member_offsets);
  core::PrimeBatchCounters* marking =
      counters == nullptr ? nullptr : &counters->marking;
  for (std::size_t member = 0U; member < member_offsets.size(); ++member) {
    const __m512i local = core::sub_mod_u32x16(roots, origins, modulus);
    _mm512_store_si512(local_array.data(), local);
    for (std::size_t lane = 0U; lane < bitmaps.size(); ++lane)
      core::mark_progression(bitmaps[lane], local_array[lane], prime, marking);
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
    AffinePrimeCounters* counters = nullptr) {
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
    AffinePrimeCounters* counters = nullptr) {
  core::validate_pattern(member_offsets);
  for (const auto& bitmap : bitmaps) core::validate_bitmap(bitmap);
  validate_schedule(schedule, std::span<const core::BitmapView>(bitmaps));
  core::validate_prime_geometry(prime, primorial_inverse, anchor_base_mod);
  mark_prime_unchecked(use_avx512, prime, primorial_inverse, anchor_base_mod,
                       member_offsets, schedule, bitmaps, counters);
}

}  // namespace riecoin_prime_major_affine_work_batch_r157
