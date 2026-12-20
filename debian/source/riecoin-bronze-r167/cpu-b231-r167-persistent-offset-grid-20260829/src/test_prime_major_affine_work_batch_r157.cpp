#include <gmpxx.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "riecoin_prime_major_affine_work_batch_r157.hpp"

namespace r156 = riecoin_prime_major_work_batch_r156;
namespace r157 = riecoin_prime_major_affine_work_batch_r157;

namespace {

void require(bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

std::uint32_t pow_mod(std::uint32_t base, std::uint64_t exponent,
                      std::uint32_t modulus) {
  std::uint64_t result = 1U;
  std::uint64_t factor = base;
  while (exponent != 0U) {
    if ((exponent & 1U) != 0U) result = (result * factor) % modulus;
    factor = (factor * factor) % modulus;
    exponent >>= 1U;
  }
  return static_cast<std::uint32_t>(result);
}

std::uint32_t inverse_prime(std::uint32_t value, std::uint32_t prime) {
  if (value == 0U) throw std::invalid_argument("inverse of zero");
  return pow_mod(value, static_cast<std::uint64_t>(prime) - 2U, prime);
}

std::vector<std::uint64_t> full_bitmap(std::uint64_t factor_count) {
  std::vector<std::uint64_t> words(
      static_cast<std::size_t>((factor_count + 63U) / 64U), ~0ULL);
  if ((factor_count & 63U) != 0U)
    words.back() = (1ULL << (factor_count & 63U)) - 1ULL;
  return words;
}

std::vector<mpz_srcptr> base_views(const std::vector<mpz_class>& bases) {
  std::vector<mpz_srcptr> views;
  views.reserve(bases.size());
  for (const auto& base : bases) views.push_back(base.get_mpz_t());
  return views;
}

std::vector<r156::BitmapView> bitmap_views(
    std::vector<std::vector<std::uint64_t>>& storage,
    std::uint64_t factor_origin, std::uint64_t factor_count) {
  std::vector<r156::BitmapView> result(storage.size());
  for (std::size_t lane = 0U; lane < storage.size(); ++lane) {
    result[lane] = {factor_origin, factor_count,
                    std::span<std::uint64_t>(storage[lane])};
  }
  return result;
}

}  // namespace

int main() {
  try {
    constexpr std::int32_t kResidualLimit = 1 << 20;
    constexpr std::size_t kLanes = 12U;
    constexpr std::uint64_t kFactorOrigin = (1ULL << 32U) + 0x12345ULL;
    constexpr std::uint64_t kFactorCount = 8203U;
    constexpr std::array<std::uint32_t, 7> kOffsets{
        {0U, 2U, 6U, 8U, 12U, 18U, 20U}};
    constexpr std::array<std::int32_t, kLanes> kResiduals{
        {0, 3, -2, 7, -5, 1, 0, 4, -3, 2, -1, 0}};
    constexpr std::array<std::uint32_t, 3> kPrimes{
        {101U, 65537U, 4294967291U}};

    mpz_class primorial = 1;
    for (const std::uint32_t factor :
         std::array<std::uint32_t, 12>{
             {2U, 3U, 5U, 7U, 11U, 13U, 17U, 19U, 23U, 29U, 31U, 37U}})
      primorial *= factor;
    mpz_class anchor = 1;
    anchor <<= 300U;
    anchor += 0x5A17U;
    mpz_class exact_step = 1;
    exact_step <<= 130U;
    exact_step += 0x1234567U;

    std::vector<mpz_class> bases(kLanes);
    bases.front() = anchor;
    std::vector<mpz_class> exact_quotients(kLanes);
    for (std::size_t lane = 1U; lane < kLanes; ++lane) {
      exact_quotients[lane] = exact_step * static_cast<unsigned long>(lane);
      exact_quotients[lane] += kResiduals[lane];
      bases[lane] = anchor + primorial * exact_quotients[lane];
    }

    r157::AffineDeltaSchedule schedule;
    const auto views = base_views(bases);
    require(r157::try_build_affine_schedule(
                primorial.get_mpz_t(), std::span<const mpz_srcptr>(views),
                kResidualLimit, schedule),
            "multi-limb noncontiguous affine schedule rejected");
    require(schedule.residuals.size() == kLanes,
            "affine schedule lane count");
    for (std::size_t lane = 0U; lane < kLanes; ++lane)
      require(schedule.residuals[lane] == kResiduals[lane],
              "affine residual identity");
    require(schedule.step_magnitude_words ==
                r157::export_magnitude_words(exact_step.get_mpz_t()),
            "affine multi-limb step identity");

    std::vector<std::vector<std::uint64_t>> general_storage(
        kLanes, full_bitmap(kFactorCount));
    std::vector<std::vector<std::uint64_t>> affine_storage(
        kLanes, full_bitmap(kFactorCount));
    auto general_bitmaps =
        bitmap_views(general_storage, kFactorOrigin, kFactorCount);
    auto affine_bitmaps =
        bitmap_views(affine_storage, kFactorOrigin, kFactorCount);

    std::vector<std::vector<std::uint32_t>> quotient_words(kLanes);
    std::vector<r156::SeedDeltaView> general_deltas(kLanes);
    general_deltas.front().kind = r156::SeedDeltaKind::anchor;
    for (std::size_t lane = 1U; lane < kLanes; ++lane) {
      quotient_words[lane] =
          r157::export_magnitude_words(exact_quotients[lane].get_mpz_t());
      general_deltas[lane] = {
          r156::SeedDeltaKind::primorial_aligned, false,
          std::span<const std::uint32_t>(quotient_words[lane]), 0U};
    }

    r156::PrimeBatchCounters general_counters;
    r157::AffinePrimeCounters affine_counters;
    for (const std::uint32_t prime : kPrimes) {
      const auto primorial_mod =
          static_cast<std::uint32_t>(mpz_fdiv_ui(primorial.get_mpz_t(), prime));
      require(primorial_mod != 0U, "test prime divides primorial");
      const std::uint32_t inverse = inverse_prime(primorial_mod, prime);
      const auto anchor_mod =
          static_cast<std::uint32_t>(mpz_fdiv_ui(anchor.get_mpz_t(), prime));
      r156::mark_prime(false, prime, inverse, anchor_mod, kOffsets,
                       std::span<const r156::SeedDeltaView>(general_deltas),
                       std::span<r156::BitmapView>(general_bitmaps),
                       &general_counters);
      r157::mark_prime(false, prime, inverse, anchor_mod, kOffsets, schedule,
                       std::span<r156::BitmapView>(affine_bitmaps),
                       &affine_counters);
    }
    require(general_storage == affine_storage,
            "affine bitmap differs from independent general-delta path");
    require(affine_counters.marking.primes == kPrimes.size() &&
                affine_counters.marking.active_work_lanes ==
                    kPrimes.size() * kLanes &&
                affine_counters.wide_step_reductions == kPrimes.size() &&
                affine_counters.wide_lane_reductions_eliminated ==
                    kPrimes.size() * (kLanes - 2U),
            "affine reduction conservation counters");

    std::vector<mpz_class> identical(5U, anchor);
    const auto identical_views = base_views(identical);
    r157::AffineDeltaSchedule zero_schedule;
    require(r157::try_build_affine_schedule(
                primorial.get_mpz_t(),
                std::span<const mpz_srcptr>(identical_views), kResidualLimit,
                zero_schedule) &&
                zero_schedule.step_magnitude_words.empty(),
            "identical-base zero-step schedule");
    for (const std::int32_t residual : zero_schedule.residuals)
      require(residual == 0, "identical-base nonzero residual");

    std::vector<mpz_class> hostile(3U);
    hostile[0] = anchor;
    hostile[1] = anchor + primorial * exact_step;
    hostile[2] =
        anchor + primorial * (2U * exact_step + 4'194'308U);
    const auto hostile_views = base_views(hostile);
    r157::AffineDeltaSchedule rejected;
    require(!r157::try_build_affine_schedule(
                primorial.get_mpz_t(), std::span<const mpz_srcptr>(hostile_views),
                kResidualLimit, rejected),
            "out-of-contract residual accepted");

    std::vector<mpz_class> descending{anchor, anchor - primorial};
    const auto descending_views = base_views(descending);
    require(!r157::try_build_affine_schedule(
                primorial.get_mpz_t(),
                std::span<const mpz_srcptr>(descending_views), kResidualLimit,
                rejected),
            "descending work bases accepted");

    std::vector<mpz_class> misaligned{anchor, anchor + primorial + 1U};
    const auto misaligned_views = base_views(misaligned);
    bool rejected_misaligned = false;
    try {
      (void)r157::try_build_affine_schedule(
          primorial.get_mpz_t(),
          std::span<const mpz_srcptr>(misaligned_views), kResidualLimit,
          rejected);
    } catch (const std::invalid_argument&) {
      rejected_misaligned = true;
    }
    require(rejected_misaligned, "misaligned base delta did not fail closed");

    std::cout
        << "{\"schema\":\"p37p-r157-affine-work-batch-selftest-v1\","
           "\"status\":\"PASS\",\"prime_cases\":3,\"work_lanes\":12,"
           "\"includes_large_32bit_prime\":true,"
           "\"includes_multilimb_step\":true,"
           "\"general_wide_reductions_per_prime\":11,"
           "\"affine_wide_reductions_per_prime\":1,"
           "\"eliminated_fraction\":0.9090909090909091}\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "R157 affine self-test failure: " << error.what() << '\n';
    return 1;
  }
}
