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

std::vector<std::uint64_t> full_bitmap(std::uint64_t count) {
  std::vector<std::uint64_t> words(
      static_cast<std::size_t>((count + 63U) / 64U), ~0ULL);
  if ((count & 63U) != 0U)
    words.back() = (1ULL << (count & 63U)) - 1ULL;
  return words;
}

std::vector<core::BitmapView> views(
    std::vector<std::vector<std::uint64_t>>& storage,
    std::uint64_t origin, std::uint64_t count) {
  std::vector<core::BitmapView> result(storage.size());
  for (std::size_t lane = 0U; lane < storage.size(); ++lane)
    result[lane] = {origin, count, std::span<std::uint64_t>(storage[lane])};
  return result;
}

}  // namespace

int main() {
  try {
    constexpr std::size_t kLanes = 12U;
    constexpr std::uint64_t kCount = 8203U;
    constexpr std::uint64_t kOrigin = (1ULL << 33U) + 0x5A17ULL;
    constexpr std::array<std::uint32_t, 7> kOffsets{
        {0U, 2U, 6U, 8U, 12U, 18U, 20U}};
    constexpr std::array<std::uint32_t, 5> kPrimes{
        {101U, 8191U, 8209U, 65537U, 4294967291U}};

    mpz_class primorial = 1;
    for (const std::uint32_t value :
         std::array<std::uint32_t, 12>{
             {2U, 3U, 5U, 7U, 11U, 13U, 17U, 19U, 23U, 29U, 31U, 37U}})
      primorial *= value;
    mpz_class anchor = 1;
    anchor <<= 310U;
    anchor += 0x12345U;
    mpz_class step = 1;
    step <<= 130U;
    step += 0x76543U;
    constexpr std::array<std::int32_t, kLanes> kResiduals{
        {0, 2, -1, 5, -3, 1, 0, 3, -2, 4, -1, 0}};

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
            "R158 affine prerequisite rejected");

    std::vector<std::vector<std::uint64_t>> baseline_storage(
        kLanes, full_bitmap(kCount));
    std::vector<std::vector<std::uint64_t>> scalar_storage(
        kLanes, full_bitmap(kCount));
    auto baseline_views = views(baseline_storage, kOrigin, kCount);
    auto scalar_views = views(scalar_storage, kOrigin, kCount);
    affine::AffinePrimeCounters baseline_counters;
    hitmask::HitMaskCounters scalar_counters;

    for (const std::uint32_t prime : kPrimes) {
      const auto primorial_mod = static_cast<std::uint32_t>(
          mpz_fdiv_ui(primorial.get_mpz_t(), prime));
      require(primorial_mod != 0U, "test prime divides primorial");
      const std::uint32_t inverse = pow_mod(
          primorial_mod, static_cast<std::uint64_t>(prime) - 2U, prime);
      const auto anchor_mod = static_cast<std::uint32_t>(
          mpz_fdiv_ui(anchor.get_mpz_t(), prime));
      affine::mark_prime(false, prime, inverse, anchor_mod, kOffsets, schedule,
                         std::span<core::BitmapView>(baseline_views),
                         &baseline_counters);
      hitmask::mark_prime(false, prime, inverse, anchor_mod, kOffsets, schedule,
                          std::span<core::BitmapView>(scalar_views),
                          &scalar_counters);
    }
    require(scalar_storage == baseline_storage,
            "scalar hit-mask differs from affine progression oracle");
    require(scalar_counters.unique_hit_certificates == 21U &&
                scalar_counters.unique_hit_lane_tests == 252U &&
                scalar_counters.progression_calls_avoided == 252U &&
                scalar_counters.dense_progression_calls == 168U,
            "scalar hit-mask conservation counters");
    require(scalar_counters.unique_hits <=
                scalar_counters.unique_hit_lane_tests &&
                scalar_counters.affine.marking.bitmap_marks ==
                    baseline_counters.marking.bitmap_marks,
            "scalar hit-mask mark conservation");

#if defined(__AVX512F__)
    std::vector<std::vector<std::uint64_t>> avx512_storage(
        kLanes, full_bitmap(kCount));
    auto avx512_views = views(avx512_storage, kOrigin, kCount);
    hitmask::HitMaskCounters avx512_counters;
    for (const std::uint32_t prime : kPrimes) {
      const auto primorial_mod = static_cast<std::uint32_t>(
          mpz_fdiv_ui(primorial.get_mpz_t(), prime));
      const std::uint32_t inverse = pow_mod(
          primorial_mod, static_cast<std::uint64_t>(prime) - 2U, prime);
      const auto anchor_mod = static_cast<std::uint32_t>(
          mpz_fdiv_ui(anchor.get_mpz_t(), prime));
      hitmask::mark_prime(true, prime, inverse, anchor_mod, kOffsets, schedule,
                          std::span<core::BitmapView>(avx512_views),
                          &avx512_counters);
    }
    require(avx512_storage == baseline_storage &&
                avx512_counters.unique_hit_certificates == 21U &&
                avx512_counters.progression_calls_avoided == 252U &&
                avx512_counters.affine.marking.bitmap_marks ==
                    baseline_counters.marking.bitmap_marks,
            "AVX-512 hit-mask exactness/conservation");
#endif

    std::cout
        << "{\"schema\":\"p37q-r158-hitmask-selftest-v1\","
           "\"status\":\"PASS\",\"prime_cases\":5,\"lanes\":12,"
           "\"dense_prime_cases\":2,\"unique_prime_cases\":3,"
           "\"unique_hit_certificates\":21,"
           "\"progression_calls_avoided\":252,"
           "\"large_32bit_prime\":true,\"avx512_compiled\":"
#if defined(__AVX512F__)
        << "true"
#else
        << "false"
#endif
        << "}\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "R158 hit-mask self-test failure: " << error.what() << '\n';
    return 1;
  }
}
