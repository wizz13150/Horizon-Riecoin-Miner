#pragma once

#include <gmpxx.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "riecoin_offset_job_grid_r164.hpp"

namespace riecoin_quotient_offset_job_grid_r166 {

namespace grid = riecoin_offset_job_grid_r164;
namespace core = riecoin_prime_major_work_batch_r156;
namespace affine = riecoin_prime_major_affine_work_batch_r157;

// Candidate bases created by candidate_base() have the exact form
//
//   B[offset, job] = Q[job] * P + offset.
//
// R164 already proves the complete two-dimensional delta geometry.  Therefore
// one exact division of B[0,0] - offset[0] by P is sufficient to prove the
// absolute quotient identity for every lane.  At P250 the quotient is much
// narrower than B.  Reducing Q directly per prime preserves the exact factor
// root while removing the historical wide B mod p input.
struct QuotientGridSchedule {
  grid::OffsetJobGridSchedule grid{};
  std::vector<std::uint32_t> anchor_quotient_magnitude_words;
  std::uint64_t first_offset = 0U;
  std::size_t anchor_base_magnitude_words = 0U;
};

struct QuotientPrimeCounters {
  grid::GridPrimeCounters grid{};
  std::uint64_t anchor_base_reductions_avoided = 0U;
  std::uint64_t quotient_reductions = 0U;
  std::uint64_t anchor_base_input_words_avoided = 0U;
  std::uint64_t quotient_input_words = 0U;
};

struct ReductionCostLaw {
  std::uint64_t prime_records = 0U;
  std::uint64_t incumbent_anchor_base_reductions = 0U;
  std::uint64_t quotient_reductions = 0U;
  std::uint64_t incumbent_anchor_input_words = 0U;
  std::uint64_t quotient_input_words = 0U;
  std::uint64_t input_words_deleted = 0U;
};

inline bool try_build_schedule(
    mpz_srcptr primorial, std::span<const std::uint64_t> offsets,
    std::span<const mpz_srcptr> bases_offset_major,
    std::size_t jobs_per_offset, std::int32_t residual_abs_limit,
    QuotientGridSchedule& output) {
  grid::OffsetJobGridSchedule grid_schedule;
  if (!grid::try_build_schedule(
          primorial, offsets, bases_offset_major, jobs_per_offset,
          residual_abs_limit, grid_schedule))
    return false;

  mpz_class normalized_anchor;
  const mpz_class first_offset = grid::mpz_from_u64(offsets.front());
  mpz_sub(normalized_anchor.get_mpz_t(), bases_offset_major.front(),
          first_offset.get_mpz_t());
  if (mpz_sgn(normalized_anchor.get_mpz_t()) < 0 ||
      mpz_divisible_p(normalized_anchor.get_mpz_t(), primorial) == 0)
    return false;

  mpz_class quotient;
  mpz_divexact(quotient.get_mpz_t(), normalized_anchor.get_mpz_t(),
               primorial);
  mpz_class reconstructed;
  mpz_mul(reconstructed.get_mpz_t(), quotient.get_mpz_t(), primorial);
  mpz_add(reconstructed.get_mpz_t(), reconstructed.get_mpz_t(),
          first_offset.get_mpz_t());
  if (mpz_cmp(reconstructed.get_mpz_t(),
              bases_offset_major.front()) != 0)
    throw std::logic_error("R166 anchor quotient reconstruction mismatch");

  QuotientGridSchedule candidate;
  candidate.grid = std::move(grid_schedule);
  candidate.anchor_quotient_magnitude_words =
      affine::export_magnitude_words(quotient.get_mpz_t());
  candidate.first_offset = offsets.front();
  candidate.anchor_base_magnitude_words =
      (mpz_sizeinbase(bases_offset_major.front(), 2U) + 31U) / 32U;
  if (candidate.anchor_base_magnitude_words <
      candidate.anchor_quotient_magnitude_words.size())
    throw std::logic_error("R166 quotient wider than source base");
  output = std::move(candidate);
  return true;
}

inline std::array<std::uint32_t, core::kMaxWorkLanes>
derive_anchor_offset_job_roots(
    std::uint32_t prime, std::uint32_t primorial_inverse,
    const QuotientGridSchedule& schedule,
    QuotientPrimeCounters* counters = nullptr) {
  if (prime < 2U || primorial_inverse == 0U ||
      primorial_inverse >= prime || schedule.grid.offset_count < 2U ||
      schedule.grid.offset_count > grid::kMaxOffsets ||
      schedule.grid.jobs_per_offset == 0U ||
      schedule.grid.jobs_per_offset > grid::kMaxJobsPerOffset ||
      schedule.grid.job_axis.residuals.size() !=
          schedule.grid.jobs_per_offset)
    throw std::invalid_argument("R166 invalid quotient-root geometry");

  const std::uint32_t quotient_mod = core::reduce_words_mod(
      std::span<const std::uint32_t>(
          schedule.anchor_quotient_magnitude_words),
      prime);
  const std::uint32_t negative_quotient =
      quotient_mod == 0U ? 0U : prime - quotient_mod;
  const std::uint32_t first_offset_mod =
      core::reduce_u64_mod(schedule.first_offset, prime);
  const std::uint32_t offset_term =
      core::mul_mod(first_offset_mod, primorial_inverse, prime);
  const std::uint32_t anchor_root =
      core::sub_mod(negative_quotient, offset_term, prime);

  const std::uint32_t job_step_mod = core::reduce_words_mod(
      std::span<const std::uint32_t>(
          schedule.grid.job_axis.step_magnitude_words),
      prime);
  std::array<std::uint32_t, core::kMaxWorkLanes> roots{};
  for (std::size_t job = 0U; job < schedule.grid.jobs_per_offset; ++job) {
    roots[job] = core::sub_mod(
        anchor_root,
        affine::lane_delta_mod(
            job_step_mod, job, schedule.grid.job_axis.residuals[job], prime),
        prime);
  }

  if (counters != nullptr) {
    ++counters->anchor_base_reductions_avoided;
    ++counters->quotient_reductions;
    counters->quotient_input_words +=
        schedule.anchor_quotient_magnitude_words.size();
    counters->anchor_base_input_words_avoided +=
        schedule.anchor_base_magnitude_words -
        schedule.anchor_quotient_magnitude_words.size();
    if (!schedule.grid.job_axis.step_magnitude_words.empty()) {
      ++counters->grid.affine.wide_step_reductions;
      if (schedule.grid.jobs_per_offset > 2U)
        counters->grid.affine.wide_lane_reductions_eliminated +=
            schedule.grid.jobs_per_offset - 2U;
    }
    for (const std::int32_t residual :
         schedule.grid.job_axis.residuals)
      if (residual != 0)
        ++counters->grid.affine.signed_residual_adjustments;
  }
  return roots;
}

inline void mark_prime_scalar_unchecked(
    std::uint32_t prime, std::uint32_t primorial_inverse,
    const std::array<std::uint32_t, 7>& member_offsets,
    const QuotientGridSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    QuotientPrimeCounters* counters = nullptr) {
  const auto job_roots = derive_anchor_offset_job_roots(
      prime, primorial_inverse, schedule, counters);
  const std::uint32_t offset_step_mod =
      core::reduce_u64_mod(schedule.grid.offset_step, prime);
  const std::uint32_t root_offset_step =
      core::mul_mod(offset_step_mod, primorial_inverse, prime);
  if (counters != nullptr) ++counters->grid.offset_step_u64_reductions;
  const auto member_deltas =
      core::member_deltas(primorial_inverse, prime, member_offsets);
  core::PrimeBatchCounters* marking = counters == nullptr
      ? nullptr
      : &counters->grid.affine.marking;
  const bool unique = grid::unique_hit_geometry(
      prime, std::span<const core::BitmapView>(bitmaps));
  const std::uint32_t origin_mod =
      core::reduce_u64_mod(bitmaps.front().factor_origin, prime);

  std::uint32_t offset_delta = 0U;
  for (std::size_t offset_index = 0U;
       offset_index < schedule.grid.offset_count; ++offset_index) {
    std::array<std::uint32_t, core::kMaxWorkLanes> roots{};
    for (std::size_t job = 0U; job < schedule.grid.jobs_per_offset; ++job)
      roots[job] = core::sub_mod(job_roots[job], offset_delta, prime);
    const std::size_t lane_begin =
        offset_index * schedule.grid.jobs_per_offset;
    for (std::size_t member = 0U; member < member_offsets.size(); ++member) {
      std::size_t hits = 0U;
      for (std::size_t job = 0U; job < schedule.grid.jobs_per_offset; ++job) {
        core::BitmapView& bitmap = bitmaps[lane_begin + job];
        const std::uint32_t local =
            core::sub_mod(roots[job], origin_mod, prime);
        if (unique) {
          if (local < bitmap.factor_count) {
            core::clear_factor(bitmap, local, marking);
            ++hits;
          }
        } else {
          core::mark_progression(bitmap, local, prime, marking);
          if (counters != nullptr)
            ++counters->grid.dense_progression_calls;
        }
        if (member + 1U != member_offsets.size()) {
          roots[job] =
              core::add_mod(roots[job], member_deltas[member], prime);
          if (marking != nullptr) ++marking->member_scalar_steps;
        }
      }
      if (unique)
        grid::add_unique_certificate_counters(
            counters == nullptr ? nullptr : &counters->grid,
            schedule.grid.jobs_per_offset, hits);
    }
    offset_delta = core::add_mod(offset_delta, root_offset_step, prime);
  }
  if (marking != nullptr) {
    ++marking->primes;
    marking->active_work_lanes += bitmaps.size();
  }
}

#if defined(__AVX512F__)

inline void mark_prime_avx512_unchecked(
    std::uint32_t prime, std::uint32_t primorial_inverse,
    const std::array<std::uint32_t, 7>& member_offsets,
    const QuotientGridSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    QuotientPrimeCounters* counters = nullptr) {
  alignas(64) const auto job_roots = derive_anchor_offset_job_roots(
      prime, primorial_inverse, schedule, counters);
  const std::uint32_t offset_step_mod =
      core::reduce_u64_mod(schedule.grid.offset_step, prime);
  const std::uint32_t root_offset_step =
      core::mul_mod(offset_step_mod, primorial_inverse, prime);
  if (counters != nullptr) ++counters->grid.offset_step_u64_reductions;
  const auto member_deltas =
      core::member_deltas(primorial_inverse, prime, member_offsets);
  core::PrimeBatchCounters* marking = counters == nullptr
      ? nullptr
      : &counters->grid.affine.marking;
  const bool unique = grid::unique_hit_geometry(
      prime, std::span<const core::BitmapView>(bitmaps));
  const __mmask16 active_mask =
      schedule.grid.jobs_per_offset == core::kMaxWorkLanes
          ? static_cast<__mmask16>(0xFFFFU)
          : static_cast<__mmask16>(
                (1U << schedule.grid.jobs_per_offset) - 1U);
  const __m512i modulus =
      _mm512_set1_epi32(static_cast<int>(prime));
  const std::uint32_t origin_mod =
      core::reduce_u64_mod(bitmaps.front().factor_origin, prime);
  const __m512i origins =
      _mm512_set1_epi32(static_cast<int>(origin_mod));
  const __m512i counts = _mm512_set1_epi32(
      static_cast<int>(static_cast<std::uint32_t>(
          bitmaps.front().factor_count)));

  std::uint32_t offset_delta = 0U;
  for (std::size_t offset_index = 0U;
       offset_index < schedule.grid.offset_count; ++offset_index) {
    alignas(64) std::array<std::uint32_t, core::kMaxWorkLanes> roots_array{};
    alignas(64) std::array<std::uint32_t, core::kMaxWorkLanes> local_array{};
    const std::size_t lane_begin =
        offset_index * schedule.grid.jobs_per_offset;
    for (std::size_t job = 0U; job < schedule.grid.jobs_per_offset; ++job)
      roots_array[job] =
          core::sub_mod(job_roots[job], offset_delta, prime);
    __m512i roots = _mm512_load_si512(roots_array.data());
    for (std::size_t member = 0U; member < member_offsets.size(); ++member) {
      const __m512i local = core::sub_mod_u32x16(roots, origins, modulus);
      if (unique) {
        __mmask16 hits = static_cast<__mmask16>(
            _mm512_cmp_epu32_mask(local, counts, _MM_CMPINT_LT) &
            active_mask);
        const std::size_t hit_count = static_cast<std::size_t>(
            std::popcount(static_cast<unsigned>(hits)));
        grid::add_unique_certificate_counters(
            counters == nullptr ? nullptr : &counters->grid,
            schedule.grid.jobs_per_offset, hit_count);
        if (hits != 0U) _mm512_store_si512(local_array.data(), local);
        while (hits != 0U) {
          const unsigned job =
              std::countr_zero(static_cast<unsigned>(hits));
          core::clear_factor(bitmaps[lane_begin + job], local_array[job],
                             marking);
          hits = static_cast<__mmask16>(
              static_cast<unsigned>(hits) &
              (static_cast<unsigned>(hits) - 1U));
        }
      } else {
        _mm512_store_si512(local_array.data(), local);
        for (std::size_t job = 0U; job < schedule.grid.jobs_per_offset; ++job) {
          core::mark_progression(bitmaps[lane_begin + job], local_array[job],
                                 prime, marking);
          if (counters != nullptr)
            ++counters->grid.dense_progression_calls;
        }
      }
      if (member + 1U != member_offsets.size()) {
        roots = core::add_mod_u32x16(
            roots,
            _mm512_set1_epi32(
                static_cast<int>(member_deltas[member])),
            modulus);
        if (marking != nullptr) ++marking->member_vector_steps;
      }
    }
    offset_delta = core::add_mod(offset_delta, root_offset_step, prime);
  }
  if (marking != nullptr) {
    ++marking->primes;
    marking->active_work_lanes += bitmaps.size();
  }
}

#endif

inline void mark_prime_unchecked(
    bool use_avx512, std::uint32_t prime,
    std::uint32_t primorial_inverse,
    const std::array<std::uint32_t, 7>& member_offsets,
    const QuotientGridSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    QuotientPrimeCounters* counters = nullptr) {
#if defined(__AVX512F__)
  if (use_avx512) {
    mark_prime_avx512_unchecked(prime, primorial_inverse, member_offsets,
                                schedule, bitmaps, counters);
    return;
  }
#else
  (void)use_avx512;
#endif
  mark_prime_scalar_unchecked(prime, primorial_inverse, member_offsets,
                              schedule, bitmaps, counters);
}

inline void mark_prime(
    bool use_avx512, std::uint32_t prime,
    std::uint32_t primorial_inverse,
    const std::array<std::uint32_t, 7>& member_offsets,
    const QuotientGridSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    QuotientPrimeCounters* counters = nullptr) {
  core::validate_pattern(member_offsets);
  for (const auto& bitmap : bitmaps) core::validate_bitmap(bitmap);
  grid::validate_schedule(
      schedule.grid, std::span<const core::BitmapView>(bitmaps));
  core::validate_prime_geometry(prime, primorial_inverse, 0U);
  if (primorial_inverse == 0U)
    throw std::invalid_argument("R166 zero primorial inverse");
  mark_prime_unchecked(use_avx512, prime, primorial_inverse, member_offsets,
                       schedule, bitmaps, counters);
}

inline ReductionCostLaw reduction_cost_law(
    std::uint64_t prime_records, const QuotientGridSchedule& schedule) {
  if (prime_records == 0U || schedule.anchor_base_magnitude_words == 0U ||
      schedule.anchor_base_magnitude_words <
          schedule.anchor_quotient_magnitude_words.size())
    throw std::invalid_argument("R166 invalid reduction cost geometry");
  ReductionCostLaw result;
  result.prime_records = prime_records;
  result.incumbent_anchor_base_reductions = prime_records;
  result.quotient_reductions = prime_records;
  result.incumbent_anchor_input_words = grid::checked_mul(
      prime_records, schedule.anchor_base_magnitude_words,
      "R166 incumbent input-word count overflow");
  result.quotient_input_words = grid::checked_mul(
      prime_records, schedule.anchor_quotient_magnitude_words.size(),
      "R166 quotient input-word count overflow");
  result.input_words_deleted = result.incumbent_anchor_input_words -
      result.quotient_input_words;
  return result;
}

}  // namespace riecoin_quotient_offset_job_grid_r166
