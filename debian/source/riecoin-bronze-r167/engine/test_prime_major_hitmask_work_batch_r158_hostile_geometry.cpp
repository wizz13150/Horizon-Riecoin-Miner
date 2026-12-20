#include <gmpxx.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "riecoin_prime_major_hitmask_work_batch_r158.hpp"

namespace core = riecoin_prime_major_work_batch_r156;
namespace affine = riecoin_prime_major_affine_work_batch_r157;
namespace hitmask = riecoin_prime_major_hitmask_work_batch_r158;

namespace {

void require(bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

mpz_class mpz_from_u64(std::uint64_t value) {
  mpz_class result;
  mpz_import(result.get_mpz_t(), 1U, -1, sizeof(value), 0, 0, &value);
  return result;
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

std::vector<std::vector<std::uint64_t>> full_storage(
    std::span<const std::uint64_t> counts) {
  std::vector<std::vector<std::uint64_t>> storage(counts.size());
  for (std::size_t lane = 0U; lane < counts.size(); ++lane) {
    const std::uint64_t count = counts[lane];
    auto& words = storage[lane];
    words.assign(static_cast<std::size_t>((count + 63U) / 64U), ~0ULL);
    if ((count & 63U) != 0U)
      words.back() = (1ULL << (count & 63U)) - 1ULL;
  }
  return storage;
}

std::vector<core::BitmapView> bitmap_views(
    std::vector<std::vector<std::uint64_t>>& storage,
    std::span<const std::uint64_t> origins,
    std::span<const std::uint64_t> counts) {
  require(storage.size() == origins.size() && storage.size() == counts.size(),
          "hostile bitmap geometry mismatch");
  std::vector<core::BitmapView> result(storage.size());
  for (std::size_t lane = 0U; lane < storage.size(); ++lane) {
    result[lane] = {origins[lane], counts[lane],
                    std::span<std::uint64_t>(storage[lane])};
  }
  return result;
}

void apply_independent_gmp_oracle(
    const mpz_class& primorial,
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const std::uint32_t> primes,
    std::span<const mpz_class> bases,
    std::span<const std::uint64_t> origins,
    std::span<const std::uint64_t> counts,
    std::vector<std::vector<std::uint64_t>>& storage) {
  for (const std::uint32_t prime : primes) {
    for (std::size_t lane = 0U; lane < bases.size(); ++lane) {
      for (std::uint64_t local = 0U; local < counts[lane]; ++local) {
        const std::uint64_t factor = origins[lane] + local;
        mpz_class candidate = bases[lane] + primorial * mpz_from_u64(factor);
        for (const std::uint32_t offset : member_offsets) {
          const mpz_class member = candidate + offset;
          if (mpz_divisible_ui_p(member.get_mpz_t(), prime) != 0) {
            storage[lane][static_cast<std::size_t>(local >> 6U)] &=
                ~(1ULL << (local & 63U));
          }
        }
      }
    }
  }
}

}  // namespace

int main() {
  try {
    constexpr std::size_t kLanes = 16U;
    constexpr std::array<std::uint32_t, 7> kOffsets{
        {0U, 2U, 6U, 8U, 12U, 18U, 20U}};
    constexpr std::array<std::uint32_t, 5> kPrimes{
        {101U, 257U, 263U, 65537U, 4294967291U}};
    constexpr std::array<std::uint64_t, kLanes> kCounts{{
        1U, 2U, 63U, 64U, 65U, 97U, 100U, 101U,
        127U, 128U, 129U, 191U, 193U, 255U, 256U, 257U}};
    constexpr std::array<std::uint64_t, kLanes> kOrigins{{
        0U, 1U, 63U, 64U, 65U, 1009U, 65537U, (1ULL << 32U) + 17U,
        (1ULL << 33U) + 3U, (1ULL << 34U) + 257U,
        10'000'019U, 20'000'033U, 30'000'047U, 40'000'063U,
        50'000'069U, 60'000'077U}};
    constexpr std::array<std::int32_t, kLanes> kResiduals{{
        0, 3, -2, 7, -5, 1, 0, 4, -3, 2, -1, 9, -7, 5, -4, 6}};

    // Product of all primes through 97 is wider than one 64-bit limb and is
    // coprime to every hostile marking prime below.
    mpz_class primorial = 1;
    for (const std::uint32_t value :
         std::array<std::uint32_t, 25>{{
             2U, 3U, 5U, 7U, 11U, 13U, 17U, 19U, 23U, 29U, 31U, 37U,
             41U, 43U, 47U, 53U, 59U, 61U, 67U, 71U, 73U, 79U, 83U,
             89U, 97U}})
      primorial *= value;
    require(mpz_sizeinbase(primorial.get_mpz_t(), 2) > 64U,
            "hostile primorial is not multi-limb");

    mpz_class anchor = 1;
    anchor <<= 420U;
    anchor += (mpz_class(1U) << 211U) + 0x12345U;
    mpz_class step = 1;
    step <<= 150U;
    step += (mpz_class(1U) << 79U) + 0x76543U;

    std::vector<mpz_class> bases(kLanes);
    std::vector<mpz_srcptr> base_pointers(kLanes);
    for (std::size_t lane = 0U; lane < kLanes; ++lane) {
      mpz_class quotient = step * static_cast<unsigned long>(lane);
      quotient += kResiduals[lane];
      bases[lane] = anchor + primorial * quotient;
      base_pointers[lane] = bases[lane].get_mpz_t();
    }
    affine::AffineDeltaSchedule schedule;
    require(affine::try_build_affine_schedule(
                primorial.get_mpz_t(),
                std::span<const mpz_srcptr>(base_pointers), 1 << 20,
                schedule),
            "hostile multi-limb affine schedule rejected");

    auto expected = full_storage(kCounts);
    apply_independent_gmp_oracle(
        primorial, kOffsets, kPrimes, bases, kOrigins, kCounts, expected);

    auto scalar = full_storage(kCounts);
    auto scalar_views = bitmap_views(scalar, kOrigins, kCounts);
    hitmask::HitMaskCounters scalar_counters;
    for (const std::uint32_t prime : kPrimes) {
      const auto primorial_mod = static_cast<std::uint32_t>(
          mpz_fdiv_ui(primorial.get_mpz_t(), prime));
      require(primorial_mod != 0U, "hostile prime divides primorial");
      const std::uint32_t inverse = pow_mod(
          primorial_mod, static_cast<std::uint64_t>(prime) - 2U, prime);
      const auto anchor_mod = static_cast<std::uint32_t>(
          mpz_fdiv_ui(anchor.get_mpz_t(), prime));
      hitmask::mark_prime(false, prime, inverse, anchor_mod, kOffsets,
                          schedule, scalar_views, &scalar_counters);
    }
    require(scalar == expected,
            "scalar R158 differs from independent GMP candidate oracle");
    require(scalar_counters.unique_hit_certificates == 21U &&
                scalar_counters.unique_hit_lane_tests == 336U &&
                scalar_counters.progression_calls_avoided == 336U &&
                scalar_counters.dense_progression_calls == 224U &&
                scalar_counters.affine.marking.primes == kPrimes.size() &&
                scalar_counters.affine.marking.active_work_lanes ==
                    kPrimes.size() * kLanes &&
                scalar_counters.unique_hits <=
                    scalar_counters.unique_hit_lane_tests,
            "scalar hostile R158 conservation counters");

#if defined(__AVX512F__)
    auto vector = full_storage(kCounts);
    auto vector_views = bitmap_views(vector, kOrigins, kCounts);
    hitmask::HitMaskCounters vector_counters;
    for (const std::uint32_t prime : kPrimes) {
      const auto primorial_mod = static_cast<std::uint32_t>(
          mpz_fdiv_ui(primorial.get_mpz_t(), prime));
      const std::uint32_t inverse = pow_mod(
          primorial_mod, static_cast<std::uint64_t>(prime) - 2U, prime);
      const auto anchor_mod = static_cast<std::uint32_t>(
          mpz_fdiv_ui(anchor.get_mpz_t(), prime));
      hitmask::mark_prime(true, prime, inverse, anchor_mod, kOffsets, schedule,
                          vector_views, &vector_counters);
    }
    require(vector == expected &&
                vector_counters.unique_hit_certificates == 21U &&
                vector_counters.unique_hit_lane_tests == 336U &&
                vector_counters.progression_calls_avoided == 336U &&
                vector_counters.dense_progression_calls == 224U &&
                vector_counters.unique_hits == scalar_counters.unique_hits &&
                vector_counters.affine.marking.bitmap_marks ==
                    scalar_counters.affine.marking.bitmap_marks,
            "AVX-512 hostile R158 exactness/conservation");
#endif

    std::cout
        << "{\"schema\":\"p37q-r158-hostile-geometry-selftest-v2\"," 
           "\"status\":\"PASS\",\"lanes\":16,\"prime_cases\":5,"
           "\"dense_prime_cases\":2,\"unique_prime_cases\":3,"
           "\"multi_limb_primorial\":true,\"variable_origins\":true,"
           "\"variable_counts\":true,\"count_equals_prime\":true,"
           "\"large_32bit_prime\":true,\"independent_gmp_oracle\":true,"
           "\"unique_hit_certificates\":21,"
           "\"progression_calls_avoided\":336,\"avx512_compiled\":"
#if defined(__AVX512F__)
        << "true"
#else
        << "false"
#endif
        << "}\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "R158 hostile geometry self-test failure: " << error.what()
              << '\n';
    return 1;
  }
}
