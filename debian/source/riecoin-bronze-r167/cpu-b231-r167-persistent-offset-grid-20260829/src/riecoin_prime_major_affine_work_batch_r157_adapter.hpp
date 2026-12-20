#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "riecoin_prime_major_affine_work_batch_r157.hpp"
#include "riecoin_prime_major_hitmask_work_batch_r158.hpp"
#include "riecoin_prime_major_work_batch_r156_adapter.hpp"
#include "riecoin_mapped_prime_plan_view_r162.hpp"

namespace riecoin_prime_major_affine_work_batch_r157_adapter {

namespace r156_adapter = riecoin_prime_major_work_batch_r156_adapter;
namespace r157 = riecoin_prime_major_affine_work_batch_r157;
namespace r158 = riecoin_prime_major_hitmask_work_batch_r158;
namespace core = riecoin_prime_major_work_batch_r156;
namespace r162_plan = riecoin_mapped_prime_plan_view_r162;

using r156_adapter::checked_mul;
using BatchState = r156_adapter::BatchState;
using WorkView = r156_adapter::WorkView;

struct BatchReceipt {
  BatchState state = BatchState::cancelled;
  std::uint64_t work_lanes = 0U;
  std::uint64_t active_workers = 0U;
  std::uint64_t private_bitmap_bytes = 0U;
  std::uint64_t accepted_prime_lane_pairs = 0U;
  core::PrimeBatchCounters attempted{};
  bool affine_schedule_used = false;
  std::uint64_t affine_schedule_bytes = 0U;
  std::uint64_t wide_step_reductions = 0U;
  std::uint64_t signed_residual_adjustments = 0U;
  std::uint64_t wide_lane_reductions_eliminated = 0U;
  std::uint64_t unique_hit_certificates = 0U;
  std::uint64_t unique_hit_lane_tests = 0U;
  std::uint64_t unique_hits = 0U;
  std::uint64_t progression_calls_avoided = 0U;
  std::uint64_t dense_progression_calls = 0U;
};

struct BatchOutput {
  BatchReceipt receipt{};
  std::vector<std::vector<std::uint64_t>> work_bitmaps;
};

inline BatchOutput convert_general_output(r156_adapter::BatchOutput input) {
  BatchOutput result;
  result.receipt.state = input.receipt.state;
  result.receipt.work_lanes = input.receipt.work_lanes;
  result.receipt.active_workers = input.receipt.active_workers;
  result.receipt.private_bitmap_bytes = input.receipt.private_bitmap_bytes;
  result.receipt.accepted_prime_lane_pairs =
      input.receipt.accepted_prime_lane_pairs;
  result.receipt.attempted = input.receipt.attempted;
  result.work_bitmaps = std::move(input.work_bitmaps);
  return result;
}

template <typename PrimePlan, typename Dispatch, typename CancelRequested>
BatchOutput mark_complete_batch_view(
    bool use_avx512, const PrimePlan& plan, mpz_srcptr primorial,
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const WorkView> work, std::size_t requested_workers,
    std::uint64_t private_bitmap_byte_cap, Dispatch&& dispatch,
    CancelRequested&& cancellation_requested,
    std::int32_t residual_abs_limit = 1 << 20,
    std::size_t cancellation_prime_interval = 4096U) {
  if (plan.empty() || primorial == nullptr || mpz_sgn(primorial) <= 0)
    throw std::invalid_argument("R157 invalid prime-plan geometry");
  if (work.empty() || work.size() > core::kMaxWorkLanes ||
      requested_workers == 0U || cancellation_prime_interval == 0U)
    throw std::invalid_argument("R157 invalid caller geometry");
  core::validate_pattern(member_offsets);

  std::vector<mpz_srcptr> bases;
  bases.reserve(work.size());
  for (const WorkView& view : work) {
    if (view.base == nullptr) throw std::invalid_argument("R157 null work base");
    bases.push_back(view.base);
  }
  r157::AffineDeltaSchedule schedule;
  if (!r157::try_build_affine_schedule(
          primorial, std::span<const mpz_srcptr>(bases), residual_abs_limit,
          schedule)) {
    // Exact general-delta R156 is the fail-closed fallback.  A rejected affine
    // representation changes only cost, never coverage or publication.
    return convert_general_output(r156_adapter::mark_complete_batch_view(
        use_avx512, plan, primorial, member_offsets, work,
        requested_workers, private_bitmap_byte_cap, dispatch,
        cancellation_requested, cancellation_prime_interval));
  }

  const std::size_t active_workers =
      (std::min)(requested_workers, plan.size());
  std::vector<std::size_t> word_counts(work.size());
  std::uint64_t words_per_worker = 0U;
  for (std::size_t lane = 0U; lane < work.size(); ++lane) {
    if (work[lane].factor_count == 0U ||
        work[lane].factor_origin >
            std::numeric_limits<std::uint64_t>::max() -
                work[lane].factor_count ||
        work[lane].factor_count >
            std::numeric_limits<std::uint64_t>::max() - 63U)
      throw std::invalid_argument("R157 invalid work view");
    const std::uint64_t words64 = (work[lane].factor_count + 63U) / 64U;
    if (words64 > std::numeric_limits<std::size_t>::max())
      throw std::length_error("R157 bitmap exceeds size_t");
    word_counts[lane] = static_cast<std::size_t>(words64);
    words_per_worker = r156_adapter::checked_add(
        words_per_worker, words64, "R157 worker bitmap word count overflow");
  }
  const std::uint64_t private_words = r156_adapter::checked_mul(
      words_per_worker, active_workers, "R157 private bitmap count overflow");
  const std::uint64_t private_bytes = r156_adapter::checked_mul(
      private_words, sizeof(std::uint64_t),
      "R157 private bitmap byte overflow");
  if (private_bytes > private_bitmap_byte_cap)
    throw std::length_error("R157 private bitmap cap exceeded");

  std::vector<std::vector<std::uint64_t>> partial(active_workers * work.size());
  for (std::size_t worker = 0U; worker < active_workers; ++worker) {
    for (std::size_t lane = 0U; lane < work.size(); ++lane) {
      auto& words = partial[worker * work.size() + lane];
      words.assign(word_counts[lane], ~0ULL);
      if ((work[lane].factor_count & 63U) != 0U)
        words.back() = (1ULL << (work[lane].factor_count & 63U)) - 1ULL;
    }
  }

  std::atomic<bool> cancelled{false};
  std::vector<r158::HitMaskCounters> worker_counters(active_workers);
  const auto run_shard = [&](std::size_t worker) {
    const std::size_t begin = plan.size() * worker / active_workers;
    const std::size_t end = plan.size() * (worker + 1U) / active_workers;
    std::vector<core::BitmapView> bitmaps(work.size());
    for (std::size_t lane = 0U; lane < work.size(); ++lane) {
      auto& words = partial[worker * work.size() + lane];
      bitmaps[lane] = {work[lane].factor_origin, work[lane].factor_count,
                       std::span<std::uint64_t>(words)};
    }
    r157::validate_schedule(schedule,
                            std::span<const core::BitmapView>(bitmaps));
    for (std::size_t prime_index = begin; prime_index < end; ++prime_index) {
      if ((prime_index - begin) % cancellation_prime_interval == 0U &&
          (cancelled.load(std::memory_order_acquire) ||
           cancellation_requested())) {
        cancelled.store(true, std::memory_order_release);
        return;
      }
      const r162_plan::PrimeInverseRecord record =
          plan.record_unchecked(prime_index);
      const std::uint32_t prime = record.prime;
      const std::uint32_t inverse = record.inverse;
      const std::uint32_t anchor_base_mod =
          static_cast<std::uint32_t>(mpz_fdiv_ui(work.front().base, prime));
      core::validate_prime_geometry(prime, inverse, anchor_base_mod);
      r158::mark_prime_unchecked(use_avx512, prime, inverse, anchor_base_mod,
                                 member_offsets, schedule, bitmaps,
                                 &worker_counters[worker]);
    }
  };

  dispatch(active_workers, run_shard);

  BatchOutput result;
  result.receipt.work_lanes = work.size();
  result.receipt.active_workers = active_workers;
  result.receipt.private_bitmap_bytes = private_bytes;
  result.receipt.affine_schedule_used = true;
  result.receipt.affine_schedule_bytes = r156_adapter::checked_add(
      r156_adapter::checked_mul(schedule.step_magnitude_words.size(),
                                sizeof(std::uint32_t),
                                "R157 affine step byte overflow"),
      r156_adapter::checked_mul(schedule.residuals.size(),
                                sizeof(std::int32_t),
                                "R157 affine residual byte overflow"),
      "R157 affine schedule byte overflow");
  for (const auto& counters : worker_counters) {
    r156_adapter::add_counters(result.receipt.attempted,
                               counters.affine.marking);
    result.receipt.wide_step_reductions = r156_adapter::checked_add(
        result.receipt.wide_step_reductions,
        counters.affine.wide_step_reductions,
        "R157 wide step reduction counter overflow");
    result.receipt.signed_residual_adjustments = r156_adapter::checked_add(
        result.receipt.signed_residual_adjustments,
        counters.affine.signed_residual_adjustments,
        "R157 residual counter overflow");
    result.receipt.wide_lane_reductions_eliminated = r156_adapter::checked_add(
        result.receipt.wide_lane_reductions_eliminated,
        counters.affine.wide_lane_reductions_eliminated,
        "R157 eliminated reduction counter overflow");
    result.receipt.unique_hit_certificates = r156_adapter::checked_add(
        result.receipt.unique_hit_certificates,
        counters.unique_hit_certificates,
        "R158 hit-certificate counter overflow");
    result.receipt.unique_hit_lane_tests = r156_adapter::checked_add(
        result.receipt.unique_hit_lane_tests, counters.unique_hit_lane_tests,
        "R158 hit-lane counter overflow");
    result.receipt.unique_hits = r156_adapter::checked_add(
        result.receipt.unique_hits, counters.unique_hits,
        "R158 unique-hit counter overflow");
    result.receipt.progression_calls_avoided = r156_adapter::checked_add(
        result.receipt.progression_calls_avoided,
        counters.progression_calls_avoided,
        "R158 avoided-call counter overflow");
    result.receipt.dense_progression_calls = r156_adapter::checked_add(
        result.receipt.dense_progression_calls,
        counters.dense_progression_calls,
        "R158 dense-call counter overflow");
  }
  if (cancelled.load(std::memory_order_acquire) || cancellation_requested())
    return result;

  std::vector<std::vector<std::uint64_t>> completed(work.size());
  for (std::size_t lane = 0U; lane < work.size(); ++lane) {
    completed[lane] = std::move(partial[lane]);
    for (std::size_t worker = 1U; worker < active_workers; ++worker) {
      const auto& shard = partial[worker * work.size() + lane];
      for (std::size_t word = 0U; word < completed[lane].size(); ++word)
        completed[lane][word] &= shard[word];
    }
  }
  if (cancellation_requested()) return result;
  result.receipt.state = BatchState::complete;
  result.receipt.accepted_prime_lane_pairs = r156_adapter::checked_mul(
      plan.size(), work.size(), "R157 accepted prime-lane count overflow");
  result.work_bitmaps = std::move(completed);
  return result;
}

template <typename Dispatch, typename CancelRequested>
BatchOutput mark_complete_batch(
    bool use_avx512, std::span<const std::uint32_t> primes,
    std::span<const std::uint32_t> primorial_inverses, mpz_srcptr primorial,
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const WorkView> work, std::size_t requested_workers,
    std::uint64_t private_bitmap_byte_cap, Dispatch&& dispatch,
    CancelRequested&& cancellation_requested,
    std::int32_t residual_abs_limit = 1 << 20,
    std::size_t cancellation_prime_interval = 4096U) {
  const r162_plan::SplitPrimePlanView plan(primes, primorial_inverses);
  return mark_complete_batch_view(
      use_avx512, plan, primorial, member_offsets, work, requested_workers,
      private_bitmap_byte_cap, std::forward<Dispatch>(dispatch),
      std::forward<CancelRequested>(cancellation_requested), residual_abs_limit,
      cancellation_prime_interval);
}

}  // namespace riecoin_prime_major_affine_work_batch_r157_adapter
