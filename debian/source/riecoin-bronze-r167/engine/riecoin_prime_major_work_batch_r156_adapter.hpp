#pragma once

#include <gmpxx.h>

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

#include "riecoin_prime_major_work_batch_r156.hpp"
#include "riecoin_mapped_prime_plan_view_r162.hpp"

namespace riecoin_prime_major_work_batch_r156_adapter {

namespace core = riecoin_prime_major_work_batch_r156;
namespace r162_plan = riecoin_mapped_prime_plan_view_r162;

enum class BatchState : std::uint8_t {
  complete,
  cancelled,
};

struct WorkView {
  mpz_srcptr base = nullptr;
  std::uint64_t factor_origin = 0U;
  std::uint64_t factor_count = 0U;
};

struct BatchReceipt {
  BatchState state = BatchState::cancelled;
  std::uint64_t work_lanes = 0U;
  std::uint64_t active_workers = 0U;
  std::uint64_t private_bitmap_bytes = 0U;
  std::uint64_t accepted_prime_lane_pairs = 0U;
  core::PrimeBatchCounters attempted{};
};

struct BatchOutput {
  BatchReceipt receipt{};
  // Empty unless receipt.state is complete.  Indexing is work-major; each
  // bitmap is private to this returned immutable batch until its caller moves
  // it into a later exact stage.
  std::vector<std::vector<std::uint64_t>> work_bitmaps;
};

inline std::uint64_t checked_add(std::uint64_t left, std::uint64_t right,
                                 const char* what) {
  if (right > std::numeric_limits<std::uint64_t>::max() - left)
    throw std::overflow_error(what);
  return left + right;
}

inline std::uint64_t checked_mul(std::uint64_t left, std::uint64_t right,
                                 const char* what) {
  if (left != 0U && right > std::numeric_limits<std::uint64_t>::max() / left)
    throw std::overflow_error(what);
  return left * right;
}

inline void add_counters(core::PrimeBatchCounters& total,
                         const core::PrimeBatchCounters& part) {
  total.primes = checked_add(total.primes, part.primes,
                             "R156 prime counter overflow");
  total.active_work_lanes = checked_add(
      total.active_work_lanes, part.active_work_lanes,
      "R156 work-lane counter overflow");
  total.member_vector_steps = checked_add(
      total.member_vector_steps, part.member_vector_steps,
      "R156 vector-step counter overflow");
  total.member_scalar_steps = checked_add(
      total.member_scalar_steps, part.member_scalar_steps,
      "R156 scalar-step counter overflow");
  total.bitmap_marks = checked_add(total.bitmap_marks, part.bitmap_marks,
                                   "R156 bitmap-mark counter overflow");
}

inline std::vector<std::uint32_t> export_magnitude_words(mpz_srcptr value) {
  if (value == nullptr || mpz_sgn(value) < 0)
    throw std::invalid_argument("R156 magnitude must be nonnegative");
  if (mpz_sgn(value) == 0) return {};
  const std::size_t capacity =
      (mpz_sizeinbase(value, 2U) + 31U) / 32U;
  std::vector<std::uint32_t> words(capacity);
  std::size_t written = 0U;
  mpz_export(words.data(), &written, -1, sizeof(std::uint32_t), 0, 0, value);
  words.resize(written);
  return words;
}

template <typename PrimePlan, typename Dispatch, typename CancelRequested>
BatchOutput mark_complete_batch_view(
    bool use_avx512, const PrimePlan& plan, mpz_srcptr primorial,
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const WorkView> work, std::size_t requested_workers,
    std::uint64_t private_bitmap_byte_cap, Dispatch&& dispatch,
    CancelRequested&& cancellation_requested,
    std::size_t cancellation_prime_interval = 4096U) {
  if (plan.empty() || primorial == nullptr || mpz_sgn(primorial) <= 0)
    throw std::invalid_argument("R156 invalid prime-plan geometry");
  if (work.empty() || work.size() > core::kMaxWorkLanes ||
      requested_workers == 0U || cancellation_prime_interval == 0U)
    throw std::invalid_argument("R156 invalid caller geometry");
  core::validate_pattern(member_offsets);

  const std::size_t active_workers =
      (std::min)(requested_workers, plan.size());
  std::vector<std::size_t> word_counts(work.size());
  std::uint64_t words_per_worker = 0U;
  for (std::size_t lane = 0U; lane < work.size(); ++lane) {
    if (work[lane].base == nullptr || work[lane].factor_count == 0U ||
        work[lane].factor_origin >
            std::numeric_limits<std::uint64_t>::max() -
                work[lane].factor_count)
      throw std::invalid_argument("R156 invalid work view");
    if (work[lane].factor_count >
        std::numeric_limits<std::uint64_t>::max() - 63U)
      throw std::length_error("R156 bitmap word count overflow");
    const std::uint64_t words64 = (work[lane].factor_count + 63U) / 64U;
    if (words64 > std::numeric_limits<std::size_t>::max())
      throw std::length_error("R156 bitmap exceeds size_t");
    word_counts[lane] = static_cast<std::size_t>(words64);
    words_per_worker = checked_add(words_per_worker, words64,
                                   "R156 worker bitmap word count overflow");
  }
  const std::uint64_t private_words = checked_mul(
      words_per_worker, active_workers, "R156 private bitmap count overflow");
  const std::uint64_t private_bytes = checked_mul(
      private_words, sizeof(std::uint64_t), "R156 private bitmap byte overflow");
  if (private_bytes > private_bitmap_byte_cap)
    throw std::length_error("R156 private bitmap cap exceeded");

  std::vector<std::vector<std::uint32_t>> magnitude_words(work.size());
  std::vector<core::SeedDeltaView> seed_deltas(work.size());
  seed_deltas[0].kind = core::SeedDeltaKind::anchor;
  for (std::size_t lane = 1U; lane < work.size(); ++lane) {
    mpz_class delta;
    mpz_sub(delta.get_mpz_t(), work[lane].base, work.front().base);
    const bool negative = mpz_sgn(delta.get_mpz_t()) < 0;
    if (negative) mpz_neg(delta.get_mpz_t(), delta.get_mpz_t());
    if (mpz_divisible_p(delta.get_mpz_t(), primorial) == 0)
      throw std::invalid_argument(
          "R156 work bases must have a primorial-aligned delta");
    mpz_divexact(delta.get_mpz_t(), delta.get_mpz_t(), primorial);
    magnitude_words[lane] = export_magnitude_words(delta.get_mpz_t());
    seed_deltas[lane] = {
        core::SeedDeltaKind::primorial_aligned,
        negative,
        std::span<const std::uint32_t>(magnitude_words[lane]),
        0U};
  }

  // Physical ownership is [worker][work].  No element aliases another worker
  // or work lane, so the prime-shard workers perform only private RMWs.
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
  std::vector<core::PrimeBatchCounters> worker_counters(active_workers);
  const auto run_shard = [&](std::size_t worker) {
    const std::size_t begin = plan.size() * worker / active_workers;
    const std::size_t end = plan.size() * (worker + 1U) / active_workers;
    std::vector<core::BitmapView> bitmaps(work.size());
    for (std::size_t lane = 0U; lane < work.size(); ++lane) {
      auto& words = partial[worker * work.size() + lane];
      bitmaps[lane] = {work[lane].factor_origin, work[lane].factor_count,
                       std::span<std::uint64_t>(words)};
    }
    core::validate_batch_geometry(member_offsets, seed_deltas,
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
      core::mark_prime_unchecked(
          use_avx512, prime, inverse, anchor_base_mod, member_offsets,
          seed_deltas, bitmaps, &worker_counters[worker]);
    }
  };

  // Dispatch is synchronous by contract: it returns only after every active
  // shard has joined or rethrows one shard failure.  Because `partial` is local,
  // either outcome publishes no bitmap to the caller.
  dispatch(active_workers, run_shard);

  BatchOutput result;
  result.receipt.work_lanes = work.size();
  result.receipt.active_workers = active_workers;
  result.receipt.private_bitmap_bytes = private_bytes;
  for (const auto& counters : worker_counters)
    add_counters(result.receipt.attempted, counters);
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

  // The final cancellation check is the publication fence.  A cancelled batch
  // returns no partial/merged payload; complete output is moved exactly once.
  if (cancellation_requested()) return result;
  result.receipt.state = BatchState::complete;
  result.receipt.accepted_prime_lane_pairs = checked_mul(
      plan.size(), work.size(), "R156 accepted prime-lane count overflow");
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
    std::size_t cancellation_prime_interval = 4096U) {
  const r162_plan::SplitPrimePlanView plan(primes, primorial_inverses);
  return mark_complete_batch_view(
      use_avx512, plan, primorial, member_offsets, work, requested_workers,
      private_bitmap_byte_cap, std::forward<Dispatch>(dispatch),
      std::forward<CancelRequested>(cancellation_requested),
      cancellation_prime_interval);
}

}  // namespace riecoin_prime_major_work_batch_r156_adapter
