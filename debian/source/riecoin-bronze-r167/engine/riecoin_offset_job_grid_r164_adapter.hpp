#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "riecoin_offset_job_grid_r164.hpp"
#include "riecoin_prime_major_affine_work_batch_r157_adapter.hpp"

namespace riecoin_offset_job_grid_r164_adapter {

namespace grid = riecoin_offset_job_grid_r164;
namespace core = riecoin_prime_major_work_batch_r156;
namespace r156_adapter = riecoin_prime_major_work_batch_r156_adapter;
namespace r157_adapter = riecoin_prime_major_affine_work_batch_r157_adapter;
namespace r162_plan = riecoin_mapped_prime_plan_view_r162;

using BatchOutput = r157_adapter::BatchOutput;
using BatchState = r157_adapter::BatchState;
using WorkView = r157_adapter::WorkView;

// Returns nullopt before allocating or publishing any bitmap when the exact
// two-dimensional representation does not apply.  The caller can then use the
// unchanged offset-major R157 path without duplicating finite support.
template <typename PrimePlan, typename Dispatch, typename CancelRequested>
std::optional<BatchOutput> try_mark_complete_grid_view(
    bool use_avx512, const PrimePlan& plan, mpz_srcptr primorial,
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const std::uint64_t> offsets,
    std::span<const WorkView> offset_major_work,
    std::size_t jobs_per_offset, std::size_t requested_workers,
    std::uint64_t private_bitmap_byte_cap, Dispatch&& dispatch,
    CancelRequested&& cancellation_requested,
    std::int32_t residual_abs_limit = 1 << 20,
    std::size_t cancellation_prime_interval = 4096U) {
  if (plan.empty() || primorial == nullptr || mpz_sgn(primorial) <= 0)
    throw std::invalid_argument("R164 invalid prime-plan geometry");
  if (offsets.size() < 2U || offsets.size() > grid::kMaxOffsets ||
      jobs_per_offset == 0U ||
      jobs_per_offset > grid::kMaxJobsPerOffset ||
      offsets.size() >
          std::numeric_limits<std::size_t>::max() / jobs_per_offset ||
      offset_major_work.size() != offsets.size() * jobs_per_offset ||
      requested_workers == 0U || cancellation_prime_interval == 0U)
    throw std::invalid_argument("R164 invalid caller geometry");
  core::validate_pattern(member_offsets);

  std::vector<mpz_srcptr> bases;
  bases.reserve(offset_major_work.size());
  for (const WorkView& view : offset_major_work) {
    if (view.base == nullptr) throw std::invalid_argument("R164 null work base");
    bases.push_back(view.base);
  }
  grid::OffsetJobGridSchedule schedule;
  if (!grid::try_build_schedule(
          primorial, offsets, std::span<const mpz_srcptr>(bases),
          jobs_per_offset, residual_abs_limit, schedule))
    return std::nullopt;

  const std::size_t active_workers =
      (std::min)(requested_workers, plan.size());
  std::vector<std::size_t> word_counts(offset_major_work.size());
  std::uint64_t words_per_worker = 0U;
  for (std::size_t lane = 0U; lane < offset_major_work.size(); ++lane) {
    const WorkView& view = offset_major_work[lane];
    if (view.factor_count == 0U ||
        view.factor_origin >
            std::numeric_limits<std::uint64_t>::max() - view.factor_count ||
        view.factor_count > std::numeric_limits<std::uint64_t>::max() - 63U)
      throw std::invalid_argument("R164 invalid work view");
    const std::uint64_t words64 = (view.factor_count + 63U) / 64U;
    if (words64 > std::numeric_limits<std::size_t>::max())
      throw std::length_error("R164 bitmap exceeds size_t");
    word_counts[lane] = static_cast<std::size_t>(words64);
    words_per_worker = r156_adapter::checked_add(
        words_per_worker, words64, "R164 worker bitmap word count overflow");
  }
  const std::uint64_t private_words = r156_adapter::checked_mul(
      words_per_worker, active_workers, "R164 private bitmap count overflow");
  const std::uint64_t private_bytes = r156_adapter::checked_mul(
      private_words, sizeof(std::uint64_t),
      "R164 private bitmap byte overflow");
  if (private_bytes > private_bitmap_byte_cap)
    throw std::length_error("R164 private bitmap cap exceeded");
  if (active_workers >
      std::numeric_limits<std::size_t>::max() / offset_major_work.size())
    throw std::length_error("R164 partial bitmap matrix exceeds size_t");

  std::vector<std::vector<std::uint64_t>> partial(
      active_workers * offset_major_work.size());
  for (std::size_t worker = 0U; worker < active_workers; ++worker) {
    for (std::size_t lane = 0U; lane < offset_major_work.size(); ++lane) {
      auto& words = partial[worker * offset_major_work.size() + lane];
      words.assign(word_counts[lane], ~0ULL);
      if ((offset_major_work[lane].factor_count & 63U) != 0U)
        words.back() =
            (1ULL << (offset_major_work[lane].factor_count & 63U)) - 1ULL;
    }
  }

  std::atomic<bool> cancelled{false};
  std::vector<grid::GridPrimeCounters> worker_counters(active_workers);
  const auto run_shard = [&](std::size_t worker) {
    const std::size_t begin = plan.size() * worker / active_workers;
    const std::size_t end = plan.size() * (worker + 1U) / active_workers;
    std::vector<core::BitmapView> bitmaps(offset_major_work.size());
    for (std::size_t lane = 0U; lane < offset_major_work.size(); ++lane) {
      auto& words = partial[worker * offset_major_work.size() + lane];
      bitmaps[lane] = {offset_major_work[lane].factor_origin,
                       offset_major_work[lane].factor_count,
                       std::span<std::uint64_t>(words)};
    }
    grid::validate_schedule(schedule,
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
      const std::uint32_t anchor_base_mod = static_cast<std::uint32_t>(
          mpz_fdiv_ui(offset_major_work.front().base, record.prime));
      core::validate_prime_geometry(record.prime, record.inverse,
                                    anchor_base_mod);
      grid::mark_prime_unchecked(
          use_avx512, record.prime, record.inverse, anchor_base_mod,
          member_offsets, schedule, bitmaps, &worker_counters[worker]);
    }
  };

  dispatch(active_workers, run_shard);

  BatchOutput result;
  result.receipt.work_lanes = offset_major_work.size();
  result.receipt.active_workers = active_workers;
  result.receipt.private_bitmap_bytes = private_bytes;
  result.receipt.affine_schedule_used = true;
  result.receipt.affine_schedule_bytes = r156_adapter::checked_add(
      r156_adapter::checked_add(
          r156_adapter::checked_mul(
              schedule.job_axis.step_magnitude_words.size(),
              sizeof(std::uint32_t), "R164 affine step byte overflow"),
          r156_adapter::checked_mul(
              schedule.job_axis.residuals.size(), sizeof(std::int32_t),
              "R164 affine residual byte overflow"),
          "R164 affine schedule byte overflow"),
      r156_adapter::checked_add(
          sizeof(schedule.offset_step),
          r156_adapter::checked_mul(offsets.size(), sizeof(std::uint64_t),
                                    "R164 offset vector byte overflow"),
          "R164 offset schedule byte overflow"),
      "R164 complete schedule byte overflow");
  std::uint64_t offset_step_u64_reductions = 0U;
  for (const auto& counters : worker_counters) {
    r156_adapter::add_counters(result.receipt.attempted,
                               counters.affine.marking);
    result.receipt.wide_step_reductions = r156_adapter::checked_add(
        result.receipt.wide_step_reductions,
        counters.affine.wide_step_reductions,
        "R164 wide step reduction counter overflow");
    result.receipt.signed_residual_adjustments = r156_adapter::checked_add(
        result.receipt.signed_residual_adjustments,
        counters.affine.signed_residual_adjustments,
        "R164 residual counter overflow");
    result.receipt.wide_lane_reductions_eliminated =
        r156_adapter::checked_add(
            result.receipt.wide_lane_reductions_eliminated,
            counters.affine.wide_lane_reductions_eliminated,
            "R164 eliminated reduction counter overflow");
    result.receipt.unique_hit_certificates = r156_adapter::checked_add(
        result.receipt.unique_hit_certificates,
        counters.unique_hit_certificates,
        "R164 hit-certificate counter overflow");
    result.receipt.unique_hit_lane_tests = r156_adapter::checked_add(
        result.receipt.unique_hit_lane_tests,
        counters.unique_hit_lane_tests,
        "R164 hit-lane counter overflow");
    result.receipt.unique_hits = r156_adapter::checked_add(
        result.receipt.unique_hits, counters.unique_hits,
        "R164 unique-hit counter overflow");
    result.receipt.progression_calls_avoided = r156_adapter::checked_add(
        result.receipt.progression_calls_avoided,
        counters.progression_calls_avoided,
        "R164 avoided-call counter overflow");
    result.receipt.dense_progression_calls = r156_adapter::checked_add(
        result.receipt.dense_progression_calls,
        counters.dense_progression_calls,
        "R164 dense-call counter overflow");
    offset_step_u64_reductions = r156_adapter::checked_add(
        offset_step_u64_reductions, counters.offset_step_u64_reductions,
        "R164 offset-step reduction counter overflow");
  }
  if (offset_step_u64_reductions != result.receipt.attempted.primes)
    throw std::logic_error("R164 offset-step reduction conservation mismatch");
  if (cancelled.load(std::memory_order_acquire) || cancellation_requested())
    return result;

  std::vector<std::vector<std::uint64_t>> completed(
      offset_major_work.size());
  for (std::size_t lane = 0U; lane < offset_major_work.size(); ++lane) {
    completed[lane] = std::move(partial[lane]);
    for (std::size_t worker = 1U; worker < active_workers; ++worker) {
      const auto& shard = partial[worker * offset_major_work.size() + lane];
      for (std::size_t word = 0U; word < completed[lane].size(); ++word)
        completed[lane][word] &= shard[word];
    }
  }
  if (cancellation_requested()) return result;
  result.receipt.state = BatchState::complete;
  result.receipt.accepted_prime_lane_pairs = r156_adapter::checked_mul(
      plan.size(), offset_major_work.size(),
      "R164 accepted prime-lane count overflow");
  result.work_bitmaps = std::move(completed);
  return result;
}

}  // namespace riecoin_offset_job_grid_r164_adapter
