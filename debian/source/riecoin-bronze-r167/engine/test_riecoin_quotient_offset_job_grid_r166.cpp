#include "riecoin_grid_engine_selector_r166.hpp"
#include "riecoin_quotient_offset_job_grid_r166.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <vector>

namespace qgrid = riecoin_quotient_offset_job_grid_r166;
namespace grid = riecoin_offset_job_grid_r164;
namespace core = riecoin_prime_major_work_batch_r156;
namespace selector = riecoin_grid_engine_selector_r166;
namespace plan_view = riecoin_mapped_prime_plan_view_r162;
namespace r157_adapter = riecoin_prime_major_affine_work_batch_r157_adapter;

namespace {

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

std::uint32_t inverse_mod(mpz_srcptr value, std::uint32_t prime) {
  mpz_class modulus = prime;
  mpz_class inverse;
  if (mpz_invert(inverse.get_mpz_t(), value, modulus.get_mpz_t()) == 0)
    throw std::runtime_error("hostile prime divides the test primorial");
  return static_cast<std::uint32_t>(mpz_get_ui(inverse.get_mpz_t()));
}

std::uint32_t direct_root(mpz_srcptr base, std::uint32_t member_offset,
                          std::uint32_t prime,
                          std::uint32_t primorial_inverse) {
  const std::uint32_t base_mod =
      static_cast<std::uint32_t>(mpz_fdiv_ui(base, prime));
  const std::uint32_t member_mod = member_offset < prime
      ? member_offset
      : static_cast<std::uint32_t>(member_offset % prime);
  const std::uint32_t candidate_mod =
      core::add_mod(base_mod, member_mod, prime);
  const std::uint32_t negative =
      candidate_mod == 0U ? 0U : prime - candidate_mod;
  return core::mul_mod(negative, primorial_inverse, prime);
}

std::vector<core::BitmapView> make_views(
    std::vector<std::vector<std::uint64_t>>& storage,
    std::uint64_t factor_origin, std::uint64_t factor_count) {
  std::vector<core::BitmapView> views;
  views.reserve(storage.size());
  for (auto& words : storage)
    views.push_back({factor_origin, factor_count,
                     std::span<std::uint64_t>(words)});
  return views;
}

}  // namespace

int main() {
  try {
    constexpr std::size_t jobs_per_offset = 12U;
    const std::array<std::uint64_t, 3> offsets{{
        114023297140211ULL,
        114189340938131ULL,
        114355384736051ULL,
    }};
    const std::array<std::int32_t, jobs_per_offset> residuals{{
        0, 1, -1, 2, -2, 3, -3, 4, -4, 5, -5, 6,
    }};
    const std::array<std::uint32_t, 7> members{{
        0U, 2U, 6U, 8U, 12U, 18U, 20U,
    }};
    const std::array<std::uint32_t, 4> hostile_primes{{
        17U, 65537U, 1000003U, 4294967291U,
    }};

    mpz_class primorial = (mpz_class(1) << 320U) + 1U;
    primorial *= 30030U;
    const mpz_class anchor_quotient =
        (mpz_class(1) << 130U) + 987654321U;
    const mpz_class quotient_step =
        (mpz_class(1) << 70U) + 12345U;

    std::vector<mpz_class> bases(offsets.size() * jobs_per_offset);
    for (std::size_t offset_index = 0U; offset_index < offsets.size();
         ++offset_index) {
      for (std::size_t job = 0U; job < jobs_per_offset; ++job) {
        const mpz_class quotient =
            anchor_quotient +
            quotient_step * static_cast<unsigned long>(job) +
            residuals[job];
        bases[offset_index * jobs_per_offset + job] =
            quotient * primorial + grid::mpz_from_u64(offsets[offset_index]);
      }
    }
    std::vector<mpz_srcptr> base_views;
    base_views.reserve(bases.size());
    for (const mpz_class& base : bases)
      base_views.push_back(base.get_mpz_t());

    qgrid::QuotientGridSchedule schedule;
    require(qgrid::try_build_schedule(
                primorial.get_mpz_t(), std::span(offsets),
                std::span<const mpz_srcptr>(base_views), jobs_per_offset,
                1 << 20, schedule),
            "exact quotient grid was not accepted");
    require(schedule.anchor_quotient_magnitude_words.size() == 5U &&
                schedule.anchor_base_magnitude_words >
                    schedule.anchor_quotient_magnitude_words.size(),
            "quotient/base input-width contract mismatch");

    std::uint64_t roots_checked = 0U;
    for (const std::uint32_t prime : hostile_primes) {
      const std::uint32_t inverse = inverse_mod(primorial.get_mpz_t(), prime);
      const auto anchor_roots = qgrid::derive_anchor_offset_job_roots(
          prime, inverse, schedule);
      const std::uint32_t offset_step_mod =
          core::reduce_u64_mod(schedule.grid.offset_step, prime);
      const std::uint32_t root_offset_step =
          core::mul_mod(offset_step_mod, inverse, prime);
      const auto member_deltas =
          core::member_deltas(inverse, prime, members);
      std::uint32_t offset_delta = 0U;
      for (std::size_t offset_index = 0U;
           offset_index < offsets.size(); ++offset_index) {
        for (std::size_t job = 0U; job < jobs_per_offset; ++job) {
          std::uint32_t root =
              core::sub_mod(anchor_roots[job], offset_delta, prime);
          for (std::size_t member = 0U; member < members.size(); ++member) {
            require(root == direct_root(
                                bases[offset_index * jobs_per_offset + job]
                                    .get_mpz_t(),
                                members[member], prime, inverse),
                    "quotient/direct root mismatch");
            ++roots_checked;
            if (member + 1U != members.size())
              root = core::add_mod(root, member_deltas[member], prime);
          }
        }
        offset_delta =
            core::add_mod(offset_delta, root_offset_step, prime);
      }
    }

    constexpr std::uint64_t factor_origin =
        0x0000000100001234ULL;
    constexpr std::uint64_t factor_count = 257U;
    const std::size_t word_count =
        static_cast<std::size_t>((factor_count + 63U) / 64U);
    const std::size_t lane_count = offsets.size() * jobs_per_offset;
    std::vector<std::vector<std::uint64_t>> direct_storage(
        lane_count, std::vector<std::uint64_t>(word_count, ~0ULL));
    if ((factor_count & 63U) != 0U)
      for (auto& words : direct_storage)
        words.back() = (1ULL << (factor_count & 63U)) - 1ULL;
    std::vector<std::vector<std::uint64_t>> quotient_scalar_storage =
        direct_storage;
#if defined(__AVX512F__)
    std::vector<std::vector<std::uint64_t>> quotient_avx512_storage =
        direct_storage;
#endif
    auto direct_bitmaps =
        make_views(direct_storage, factor_origin, factor_count);
    auto quotient_scalar_bitmaps =
        make_views(quotient_scalar_storage, factor_origin, factor_count);
#if defined(__AVX512F__)
    auto quotient_avx512_bitmaps =
        make_views(quotient_avx512_storage, factor_origin, factor_count);
#endif

    grid::GridPrimeCounters direct_counters;
    qgrid::QuotientPrimeCounters quotient_scalar_counters;
#if defined(__AVX512F__)
    qgrid::QuotientPrimeCounters quotient_avx512_counters;
#endif
    for (const std::uint32_t prime : hostile_primes) {
      const std::uint32_t inverse = inverse_mod(primorial.get_mpz_t(), prime);
      const std::uint32_t anchor_base_mod =
          static_cast<std::uint32_t>(mpz_fdiv_ui(bases.front().get_mpz_t(),
                                                prime));
      grid::mark_prime(false, prime, inverse, anchor_base_mod, members,
                       schedule.grid, std::span(direct_bitmaps),
                       &direct_counters);
      qgrid::mark_prime(false, prime, inverse, members, schedule,
                        std::span(quotient_scalar_bitmaps),
                        &quotient_scalar_counters);
#if defined(__AVX512F__)
      qgrid::mark_prime(true, prime, inverse, members, schedule,
                        std::span(quotient_avx512_bitmaps),
                        &quotient_avx512_counters);
#endif
    }
    require(quotient_scalar_storage == direct_storage,
            "portable quotient marking differs from direct-base marking");
#if defined(__AVX512F__)
    require(quotient_avx512_storage == direct_storage,
            "AVX-512 quotient marking differs from direct-base marking");
#endif
    require(quotient_scalar_counters.anchor_base_reductions_avoided ==
                    hostile_primes.size() &&
                quotient_scalar_counters.quotient_reductions ==
                    hostile_primes.size(),
            "quotient reduction conservation mismatch");
    require(quotient_scalar_counters.grid.unique_hit_lane_tests ==
                    direct_counters.unique_hit_lane_tests &&
                quotient_scalar_counters.grid.unique_hits ==
                    direct_counters.unique_hits &&
                quotient_scalar_counters.grid.dense_progression_calls ==
                    direct_counters.dense_progression_calls,
            "marking receipt parity mismatch");

    std::vector<std::uint32_t> plan_primes(
        hostile_primes.begin(), hostile_primes.end());
    std::vector<std::uint32_t> plan_inverses;
    plan_inverses.reserve(hostile_primes.size());
    for (const std::uint32_t prime : hostile_primes)
      plan_inverses.push_back(inverse_mod(primorial.get_mpz_t(), prime));
    const plan_view::SplitPrimePlanView plan{
        std::span<const std::uint32_t>(plan_primes),
        std::span<const std::uint32_t>(plan_inverses)};
    std::vector<selector::WorkView> selector_work;
    selector_work.reserve(bases.size());
    for (const mpz_class& base : bases)
      selector_work.push_back(
          {base.get_mpz_t(), factor_origin, factor_count});
    const auto dispatch = [](std::size_t active_workers, auto task) {
      for (std::size_t worker = 0U; worker < active_workers; ++worker)
        task(worker);
    };
    auto selected = selector::try_mark_complete_grid_view(
        true, false, plan, primorial.get_mpz_t(), members,
        std::span(offsets), std::span<const selector::WorkView>(selector_work),
        jobs_per_offset, 3U, 1ULL << 30U, dispatch,
        []() { return false; }, 1 << 20, 1U);
    require(selected.has_value() &&
                selected->batch.receipt.state ==
                    r157_adapter::BatchState::complete &&
                selected->batch.work_bitmaps == direct_storage,
            "compile/runtime selector bitmap parity mismatch");
    selector::SelectionReceipt drop_in_receipt;
    auto drop_in = selector::try_mark_complete_grid_batch(
        true, false, plan, primorial.get_mpz_t(), members,
        std::span(offsets), std::span<const selector::WorkView>(selector_work),
        jobs_per_offset, 3U, 1ULL << 30U, dispatch,
        []() { return false; }, &drop_in_receipt, 1 << 20, 1U);
    require(drop_in.has_value() &&
                drop_in->receipt.state == r157_adapter::BatchState::complete &&
                drop_in->work_bitmaps == direct_storage &&
                drop_in_receipt.quotient_grid_requested,
            "drop-in caller selector parity mismatch");
#if RIECOIN_ENABLE_EXPERIMENTAL_R166_QUOTIENT_GRID
    require(selected->selection.quotient_grid_compiled &&
                selected->selection.quotient_grid_requested &&
                selected->selection.quotient_grid_used &&
                !selected->selection.r164_fallback_used &&
                selected->selection.anchor_base_reductions_avoided ==
                    hostile_primes.size(),
            "enabled quotient selector receipt mismatch");
#else
    require(!selected->selection.quotient_grid_compiled &&
                selected->selection.quotient_grid_requested &&
                !selected->selection.quotient_grid_used &&
                selected->selection.r164_fallback_used &&
                selected->selection.anchor_base_reductions_avoided == 0U,
            "default-off quotient selector receipt mismatch");
#endif

    auto cancelled = selector::try_mark_complete_grid_view(
        true, false, plan, primorial.get_mpz_t(), members,
        std::span(offsets), std::span<const selector::WorkView>(selector_work),
        jobs_per_offset, 3U, 1ULL << 30U, dispatch,
        []() { return true; }, 1 << 20, 1U);
    require(cancelled.has_value() &&
                cancelled->batch.receipt.state !=
                    r157_adapter::BatchState::complete &&
                cancelled->batch.work_bitmaps.empty(),
            "cancelled selector published incomplete bitmaps");

    std::vector<mpz_class> shifted = bases;
    for (mpz_class& value : shifted) value += 1U;
    std::vector<mpz_srcptr> shifted_views;
    shifted_views.reserve(shifted.size());
    for (const mpz_class& value : shifted)
      shifted_views.push_back(value.get_mpz_t());
    qgrid::QuotientGridSchedule rejected;
    require(!qgrid::try_build_schedule(
                primorial.get_mpz_t(), std::span(offsets),
                std::span<const mpz_srcptr>(shifted_views), jobs_per_offset,
                1 << 20, rejected),
            "non-quotient anchor was not routed to exact R164 fallback");
#if RIECOIN_ENABLE_EXPERIMENTAL_R166_QUOTIENT_GRID
    std::vector<selector::WorkView> shifted_selector_work;
    shifted_selector_work.reserve(shifted.size());
    for (const mpz_class& base : shifted)
      shifted_selector_work.push_back(
          {base.get_mpz_t(), factor_origin, factor_count});
    auto selected_fallback = selector::try_mark_complete_grid_view(
        true, false, plan, primorial.get_mpz_t(), members,
        std::span(offsets),
        std::span<const selector::WorkView>(shifted_selector_work),
        jobs_per_offset, 3U, 1ULL << 30U, dispatch,
        []() { return false; }, 1 << 20, 1U);
    require(selected_fallback.has_value() &&
                selected_fallback->batch.receipt.state ==
                    r157_adapter::BatchState::complete &&
                selected_fallback->selection.quotient_grid_requested &&
                !selected_fallback->selection.quotient_grid_used &&
                selected_fallback->selection.r164_fallback_used &&
                selected_fallback->selection.quotient_reductions == 0U,
            "enabled non-quotient identity did not preserve R164 fallback");
#endif

    auto non_arithmetic_offsets = offsets;
    ++non_arithmetic_offsets.back();
    require(!qgrid::try_build_schedule(
                primorial.get_mpz_t(), std::span(non_arithmetic_offsets),
                std::span<const mpz_srcptr>(base_views), jobs_per_offset,
                1 << 20, rejected),
            "non-arithmetic offsets were not routed to exact R164 fallback");

    std::vector<mpz_class> corrupted = bases;
    corrupted[jobs_per_offset + 5U] += 1U;
    std::vector<mpz_srcptr> corrupted_views;
    corrupted_views.reserve(corrupted.size());
    for (const mpz_class& value : corrupted)
      corrupted_views.push_back(value.get_mpz_t());
    bool corruption_rejected = false;
    try {
      (void)qgrid::try_build_schedule(
          primorial.get_mpz_t(), std::span(offsets),
          std::span<const mpz_srcptr>(corrupted_views), jobs_per_offset,
          1 << 20, rejected);
    } catch (const std::invalid_argument&) {
      corruption_rejected = true;
    }
    require(corruption_rejected,
            "one-lane offset/base identity corruption was accepted");
    require(roots_checked == 1008U,
            "hostile root coverage count mismatch");

    const qgrid::ReductionCostLaw cost =
        qgrid::reduction_cost_law(13679197ULL, schedule);
    require(cost.incumbent_anchor_base_reductions == 13679197ULL &&
                cost.quotient_reductions == 13679197ULL &&
                cost.input_words_deleted ==
                    13679197ULL *
                        (schedule.anchor_base_magnitude_words -
                         schedule.anchor_quotient_magnitude_words.size()),
            "quotient reduction cost-law mismatch");

    std::cout
        << "{\"schema\":\"riecoin-r166-quotient-grid-hostile-v1\""
        << ",\"request_ids\":[\"R-20260827-002\",\"R-20260829-001\"]"
        << ",\"terminal_status\":\"pass\""
        << ",\"offsets\":3,\"jobs_per_offset\":12"
        << ",\"hostile_primes\":4"
        << ",\"roots_checked\":" << roots_checked
        << ",\"portable_bitmap_parity\":true"
#if defined(__AVX512F__)
        << ",\"avx512_bitmap_parity\":true"
#else
        << ",\"avx512_bitmap_parity\":false"
#endif
        << ",\"anchor_base_words\":"
        << schedule.anchor_base_magnitude_words
        << ",\"anchor_quotient_words\":"
        << schedule.anchor_quotient_magnitude_words.size()
        << ",\"anchor_base_reductions_avoided\":"
        << quotient_scalar_counters.anchor_base_reductions_avoided
        << ",\"quotient_reductions\":"
        << quotient_scalar_counters.quotient_reductions
        << ",\"quotient_compile_gate\":"
        << (selected->selection.quotient_grid_compiled ? "true" : "false")
        << ",\"quotient_runtime_requested\":true"
        << ",\"quotient_selector_used\":"
        << (selected->selection.quotient_grid_used ? "true" : "false")
        << ",\"cancellation_published_bitmaps\":false"
        << ",\"hostile_model_input_words_deleted\":"
        << cost.input_words_deleted
        << ",\"exact_r164_fallback\":true"
        << ",\"corruption_rejected\":true}" << std::endl;
    return 0;
  } catch (const std::exception& error) {
    std::cerr
        << "{\"schema\":\"riecoin-r166-quotient-grid-hostile-v1\""
        << ",\"terminal_status\":\"error\",\"message\":\""
        << error.what() << "\"}" << std::endl;
    return 1;
  }
}
