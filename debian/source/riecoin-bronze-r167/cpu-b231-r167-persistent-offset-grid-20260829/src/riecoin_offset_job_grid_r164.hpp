#pragma once

#include <gmpxx.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "riecoin_prime_major_affine_work_batch_r157.hpp"

namespace riecoin_offset_job_grid_r164 {

namespace core = riecoin_prime_major_work_batch_r156;
namespace affine = riecoin_prime_major_affine_work_batch_r157;

constexpr std::size_t kMaxOffsets = 4U;
constexpr std::size_t kMaxJobsPerOffset = core::kMaxWorkLanes;
constexpr std::size_t kMaxGridLanes = kMaxOffsets * kMaxJobsPerOffset;

// Exact two-dimensional base law for the pinned multi-offset support:
//
//   B[offset, job] = B[0, 0] + q[job] * P + offset * D
//   q[job]          = job * step + residual[job]
//
// R157 already proves the job axis.  The offset axis is deliberately not
// required to be divisible by P: for each prime p its factor-space correction
// is (D mod p) * P^-1 mod p.  This lets one prime traversal serve every offset
// without falling back to one arbitrary-width base reduction per lane.
struct OffsetJobGridSchedule {
  affine::AffineDeltaSchedule job_axis;
  std::uint64_t offset_step = 0U;
  std::size_t offset_count = 0U;
  std::size_t jobs_per_offset = 0U;
};

struct CostLaw {
  std::uint64_t incumbent_plan_record_visits = 0U;
  std::uint64_t fused_plan_record_visits = 0U;
  std::uint64_t plan_record_visits_deleted = 0U;
  std::uint64_t incumbent_anchor_base_reductions = 0U;
  std::uint64_t fused_anchor_base_reductions = 0U;
  std::uint64_t anchor_base_reductions_deleted = 0U;
  std::uint64_t incumbent_job_step_wide_reductions = 0U;
  std::uint64_t fused_job_step_wide_reductions = 0U;
  std::uint64_t job_step_wide_reductions_deleted = 0U;
  std::uint64_t new_offset_step_u64_reductions = 0U;
  std::uint64_t incumbent_factor_origin_u64_reductions = 0U;
  std::uint64_t fused_factor_origin_u64_reductions = 0U;
  std::uint64_t factor_origin_u64_reductions_deleted = 0U;
  std::uint64_t hit_lane_tests_retained = 0U;
  std::uint64_t dense_progression_calls_retained = 0U;
  std::uint64_t incumbent_private_bitmap_peak_bytes = 0U;
  std::uint64_t fused_private_bitmap_peak_bytes = 0U;
  std::uint64_t private_bitmap_peak_bytes_added = 0U;
};

struct GridPrimeCounters {
  affine::AffinePrimeCounters affine{};
  std::uint64_t offset_step_u64_reductions = 0U;
  std::uint64_t unique_hit_certificates = 0U;
  std::uint64_t unique_hit_lane_tests = 0U;
  std::uint64_t unique_hits = 0U;
  std::uint64_t progression_calls_avoided = 0U;
  std::uint64_t dense_progression_calls = 0U;
};

inline std::uint64_t checked_add(std::uint64_t left, std::uint64_t right,
                                 const char* label) {
  if (right > std::numeric_limits<std::uint64_t>::max() - left)
    throw std::overflow_error(label);
  return left + right;
}

inline std::uint64_t checked_mul(std::uint64_t left, std::uint64_t right,
                                 const char* label) {
  if (left != 0U &&
      right > std::numeric_limits<std::uint64_t>::max() / left)
    throw std::overflow_error(label);
  return left * right;
}

inline mpz_class mpz_from_u64(std::uint64_t value) {
  mpz_class result;
  mpz_import(result.get_mpz_t(), 1U, 1, sizeof(value), 0, 0, &value);
  return result;
}

// Returns false only for a changed representation (non-arithmetic offsets or
// an R157 job axis outside its bounded residual contract).  Malformed geometry
// and violated exact base identities throw and must fail closed.
inline bool try_build_schedule(
    mpz_srcptr primorial, std::span<const std::uint64_t> offsets,
    std::span<const mpz_srcptr> bases_offset_major,
    std::size_t jobs_per_offset, std::int32_t residual_abs_limit,
    OffsetJobGridSchedule& output) {
  if (primorial == nullptr || mpz_sgn(primorial) <= 0 ||
      offsets.size() < 2U || offsets.size() > kMaxOffsets ||
      jobs_per_offset == 0U || jobs_per_offset > kMaxJobsPerOffset ||
      bases_offset_major.size() != offsets.size() * jobs_per_offset)
    throw std::invalid_argument("R164 invalid offset/job grid geometry");
  for (std::size_t index = 1U; index < offsets.size(); ++index)
    if (offsets[index] <= offsets[index - 1U])
      throw std::invalid_argument("R164 offsets must be strictly increasing");

  const std::uint64_t step = offsets[1U] - offsets[0U];
  if (step == 0U) throw std::invalid_argument("R164 zero offset step");
  for (std::size_t index = 2U; index < offsets.size(); ++index) {
    if (offsets[index] - offsets[index - 1U] != step) return false;
  }

  std::vector<mpz_srcptr> first_row(jobs_per_offset);
  for (std::size_t job = 0U; job < jobs_per_offset; ++job) {
    first_row[job] = bases_offset_major[job];
    if (first_row[job] == nullptr)
      throw std::invalid_argument("R164 null first-row base");
  }
  affine::AffineDeltaSchedule job_axis;
  if (!affine::try_build_affine_schedule(
          primorial, std::span<const mpz_srcptr>(first_row),
          residual_abs_limit, job_axis))
    return false;

  for (std::size_t offset_index = 1U; offset_index < offsets.size();
       ++offset_index) {
    const std::uint64_t delta_u64 = offsets[offset_index] - offsets[0U];
    const mpz_class expected_delta = mpz_from_u64(delta_u64);
    for (std::size_t job = 0U; job < jobs_per_offset; ++job) {
      const mpz_srcptr base =
          bases_offset_major[offset_index * jobs_per_offset + job];
      if (base == nullptr) throw std::invalid_argument("R164 null grid base");
      mpz_class observed_delta;
      mpz_sub(observed_delta.get_mpz_t(), base, first_row[job]);
      if (observed_delta != expected_delta)
        throw std::invalid_argument(
            "R164 base grid does not preserve the exact offset delta");
    }
  }

  output.job_axis = std::move(job_axis);
  output.offset_step = step;
  output.offset_count = offsets.size();
  output.jobs_per_offset = jobs_per_offset;
  return true;
}

inline std::vector<std::uint32_t> derive_member0_roots(
    std::uint32_t prime, std::uint32_t primorial_inverse,
    std::uint32_t anchor_base_mod, const OffsetJobGridSchedule& schedule,
    affine::AffinePrimeCounters* job_axis_counters = nullptr) {
  if (prime < 2U || primorial_inverse == 0U ||
      schedule.offset_count < 2U || schedule.offset_count > kMaxOffsets ||
      schedule.jobs_per_offset == 0U ||
      schedule.jobs_per_offset > kMaxJobsPerOffset ||
      schedule.job_axis.residuals.size() != schedule.jobs_per_offset)
    throw std::invalid_argument("R164 invalid root derivation geometry");
  const auto job_roots = affine::derive_roots(
      prime, primorial_inverse, anchor_base_mod, schedule.job_axis,
      job_axis_counters);
  const std::uint32_t offset_step_mod =
      core::reduce_u64_mod(schedule.offset_step, prime);
  const std::uint32_t root_offset_step =
      core::mul_mod(offset_step_mod, primorial_inverse, prime);

  std::vector<std::uint32_t> roots(
      schedule.offset_count * schedule.jobs_per_offset);
  std::uint32_t offset_delta = 0U;
  for (std::size_t offset_index = 0U;
       offset_index < schedule.offset_count; ++offset_index) {
    for (std::size_t job = 0U; job < schedule.jobs_per_offset; ++job)
      roots[offset_index * schedule.jobs_per_offset + job] =
          core::sub_mod(job_roots[job], offset_delta, prime);
    offset_delta = core::add_mod(offset_delta, root_offset_step, prime);
  }
  return roots;
}

inline void validate_schedule(
    const OffsetJobGridSchedule& schedule,
    std::span<const core::BitmapView> bitmaps) {
  if (schedule.offset_count < 2U || schedule.offset_count > kMaxOffsets ||
      schedule.jobs_per_offset == 0U ||
      schedule.jobs_per_offset > kMaxJobsPerOffset ||
      schedule.offset_count >
          std::numeric_limits<std::size_t>::max() /
              schedule.jobs_per_offset ||
      bitmaps.size() != schedule.offset_count * schedule.jobs_per_offset)
    throw std::invalid_argument("R164 grid schedule/bitmap mismatch");
  affine::validate_schedule(
      schedule.job_axis, bitmaps.first(schedule.jobs_per_offset));
  const std::uint64_t factor_origin = bitmaps.front().factor_origin;
  const std::uint64_t factor_count = bitmaps.front().factor_count;
  for (const core::BitmapView& bitmap : bitmaps) {
    if (bitmap.factor_origin != factor_origin ||
        bitmap.factor_count != factor_count)
      throw std::invalid_argument(
          "R164 grid lanes require identical finite factor support");
  }
}

inline bool unique_hit_geometry(
    std::uint32_t prime, std::span<const core::BitmapView> bitmaps) {
  for (const auto& bitmap : bitmaps) {
    if (bitmap.factor_count > std::numeric_limits<std::uint32_t>::max() ||
        bitmap.factor_count >= prime)
      return false;
  }
  return true;
}

inline void add_unique_certificate_counters(
    GridPrimeCounters* counters, std::size_t lanes, std::size_t hits) {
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
    const OffsetJobGridSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    GridPrimeCounters* counters = nullptr) {
  const auto job_roots = affine::derive_roots(
      prime, primorial_inverse, anchor_base_mod, schedule.job_axis,
      counters == nullptr ? nullptr : &counters->affine);
  const std::uint32_t offset_step_mod =
      core::reduce_u64_mod(schedule.offset_step, prime);
  const std::uint32_t root_offset_step =
      core::mul_mod(offset_step_mod, primorial_inverse, prime);
  if (counters != nullptr) ++counters->offset_step_u64_reductions;
  const auto member_deltas =
      core::member_deltas(primorial_inverse, prime, member_offsets);
  core::PrimeBatchCounters* marking = counters == nullptr
      ? nullptr
      : &counters->affine.marking;
  const bool unique = unique_hit_geometry(
      prime, std::span<const core::BitmapView>(bitmaps));
  const std::uint32_t origin_mod =
      core::reduce_u64_mod(bitmaps.front().factor_origin, prime);

  std::uint32_t offset_delta = 0U;
  for (std::size_t offset_index = 0U;
       offset_index < schedule.offset_count; ++offset_index) {
    std::array<std::uint32_t, core::kMaxWorkLanes> roots{};
    for (std::size_t job = 0U; job < schedule.jobs_per_offset; ++job)
      roots[job] = core::sub_mod(job_roots[job], offset_delta, prime);
    const std::size_t lane_begin =
        offset_index * schedule.jobs_per_offset;
    for (std::size_t member = 0U; member < member_offsets.size(); ++member) {
      std::size_t hits = 0U;
      for (std::size_t job = 0U; job < schedule.jobs_per_offset; ++job) {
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
          if (counters != nullptr) ++counters->dense_progression_calls;
        }
        if (member + 1U != member_offsets.size()) {
          roots[job] =
              core::add_mod(roots[job], member_deltas[member], prime);
          if (marking != nullptr) ++marking->member_scalar_steps;
        }
      }
      if (unique)
        add_unique_certificate_counters(
            counters, schedule.jobs_per_offset, hits);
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
    std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    const OffsetJobGridSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    GridPrimeCounters* counters = nullptr) {
  alignas(64) const auto job_roots = affine::derive_roots(
      prime, primorial_inverse, anchor_base_mod, schedule.job_axis,
      counters == nullptr ? nullptr : &counters->affine);
  const std::uint32_t offset_step_mod =
      core::reduce_u64_mod(schedule.offset_step, prime);
  const std::uint32_t root_offset_step =
      core::mul_mod(offset_step_mod, primorial_inverse, prime);
  if (counters != nullptr) ++counters->offset_step_u64_reductions;
  const auto member_deltas =
      core::member_deltas(primorial_inverse, prime, member_offsets);
  core::PrimeBatchCounters* marking = counters == nullptr
      ? nullptr
      : &counters->affine.marking;
  const bool unique = unique_hit_geometry(
      prime, std::span<const core::BitmapView>(bitmaps));
  const __mmask16 active_mask =
      schedule.jobs_per_offset == core::kMaxWorkLanes
          ? static_cast<__mmask16>(0xFFFFU)
          : static_cast<__mmask16>(
                (1U << schedule.jobs_per_offset) - 1U);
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
       offset_index < schedule.offset_count; ++offset_index) {
    alignas(64) std::array<std::uint32_t, core::kMaxWorkLanes> roots_array{};
    alignas(64) std::array<std::uint32_t, core::kMaxWorkLanes> local_array{};
    const std::size_t lane_begin =
        offset_index * schedule.jobs_per_offset;
    for (std::size_t job = 0U; job < schedule.jobs_per_offset; ++job) {
      roots_array[job] =
          core::sub_mod(job_roots[job], offset_delta, prime);
    }
    __m512i roots = _mm512_load_si512(roots_array.data());
    for (std::size_t member = 0U; member < member_offsets.size(); ++member) {
      const __m512i local = core::sub_mod_u32x16(roots, origins, modulus);
      if (unique) {
        __mmask16 hits = static_cast<__mmask16>(
            _mm512_cmp_epu32_mask(local, counts, _MM_CMPINT_LT) &
            active_mask);
        const std::size_t hit_count = static_cast<std::size_t>(
            std::popcount(static_cast<unsigned>(hits)));
        add_unique_certificate_counters(
            counters, schedule.jobs_per_offset, hit_count);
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
        for (std::size_t job = 0U; job < schedule.jobs_per_offset; ++job) {
          core::mark_progression(bitmaps[lane_begin + job], local_array[job],
                                 prime, marking);
          if (counters != nullptr) ++counters->dense_progression_calls;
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
    std::uint32_t primorial_inverse, std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    const OffsetJobGridSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    GridPrimeCounters* counters = nullptr) {
#if defined(__AVX512F__)
  if (use_avx512) {
    mark_prime_avx512_unchecked(
        prime, primorial_inverse, anchor_base_mod, member_offsets, schedule,
        bitmaps, counters);
    return;
  }
#else
  (void)use_avx512;
#endif
  mark_prime_scalar_unchecked(
      prime, primorial_inverse, anchor_base_mod, member_offsets, schedule,
      bitmaps, counters);
}

inline void mark_prime(
    bool use_avx512, std::uint32_t prime,
    std::uint32_t primorial_inverse, std::uint32_t anchor_base_mod,
    const std::array<std::uint32_t, 7>& member_offsets,
    const OffsetJobGridSchedule& schedule,
    std::span<core::BitmapView> bitmaps,
    GridPrimeCounters* counters = nullptr) {
  core::validate_pattern(member_offsets);
  for (const auto& bitmap : bitmaps) core::validate_bitmap(bitmap);
  validate_schedule(schedule,
                    std::span<const core::BitmapView>(bitmaps));
  core::validate_prime_geometry(prime, primorial_inverse, anchor_base_mod);
  mark_prime_unchecked(use_avx512, prime, primorial_inverse,
                       anchor_base_mod, member_offsets, schedule, bitmaps,
                       counters);
}

inline CostLaw p250_cost_law(
    std::uint64_t prime_records, std::uint64_t offset_count,
    std::uint64_t jobs_per_offset, std::uint64_t factor_count,
    std::uint64_t workers, std::uint64_t hit_lane_tests_per_offset,
    std::uint64_t dense_progression_calls_per_offset) {
  if (prime_records == 0U || offset_count < 2U ||
      offset_count > kMaxOffsets || jobs_per_offset == 0U ||
      jobs_per_offset > kMaxJobsPerOffset || factor_count == 0U ||
      workers == 0U)
    throw std::invalid_argument("R164 invalid cost-law geometry");
  CostLaw result;
  result.incumbent_plan_record_visits = checked_mul(
      prime_records, offset_count, "R164 plan visits overflow");
  result.fused_plan_record_visits = prime_records;
  result.plan_record_visits_deleted =
      result.incumbent_plan_record_visits - result.fused_plan_record_visits;
  result.incumbent_anchor_base_reductions =
      result.incumbent_plan_record_visits;
  result.fused_anchor_base_reductions = prime_records;
  result.anchor_base_reductions_deleted =
      result.incumbent_anchor_base_reductions -
      result.fused_anchor_base_reductions;
  result.incumbent_job_step_wide_reductions =
      result.incumbent_plan_record_visits;
  result.fused_job_step_wide_reductions = prime_records;
  result.job_step_wide_reductions_deleted =
      result.incumbent_job_step_wide_reductions -
      result.fused_job_step_wide_reductions;
  result.new_offset_step_u64_reductions = prime_records;
  result.incumbent_factor_origin_u64_reductions = checked_mul(
      result.incumbent_plan_record_visits, jobs_per_offset,
      "R164 incumbent factor-origin reductions overflow");
  result.fused_factor_origin_u64_reductions = prime_records;
  result.factor_origin_u64_reductions_deleted =
      result.incumbent_factor_origin_u64_reductions -
      result.fused_factor_origin_u64_reductions;
  result.hit_lane_tests_retained = checked_mul(
      hit_lane_tests_per_offset, offset_count,
      "R164 hit-lane test overflow");
  result.dense_progression_calls_retained = checked_mul(
      dense_progression_calls_per_offset, offset_count,
      "R164 dense-call overflow");
  const std::uint64_t words = checked_add(
      factor_count, 63U, "R164 bitmap rounding overflow") / 64U;
  const std::uint64_t bytes_per_lane = checked_mul(
      words, sizeof(std::uint64_t), "R164 lane bitmap bytes overflow");
  result.incumbent_private_bitmap_peak_bytes = checked_mul(
      checked_mul(bytes_per_lane, jobs_per_offset,
                  "R164 incumbent lane bytes overflow"),
      workers, "R164 incumbent worker bytes overflow");
  result.fused_private_bitmap_peak_bytes = checked_mul(
      result.incumbent_private_bitmap_peak_bytes, offset_count,
      "R164 fused worker bytes overflow");
  result.private_bitmap_peak_bytes_added =
      result.fused_private_bitmap_peak_bytes -
      result.incumbent_private_bitmap_peak_bytes;
  return result;
}

}  // namespace riecoin_offset_job_grid_r164
