#include "riecoin_prime_major_work_batch_r156.hpp"

#include <gmpxx.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace batch = riecoin_prime_major_work_batch_r156;

namespace {

constexpr std::array<std::uint32_t, 7> kPattern{
    {0U, 2U, 6U, 8U, 12U, 18U, 20U}};

struct WorkFixture {
  mpz_class base;
  std::uint64_t factor_origin = 0U;
  std::uint64_t factor_count = 0U;
};

struct DeltaFixture {
  batch::SeedDeltaKind kind = batch::SeedDeltaKind::anchor;
  bool negative = false;
  std::vector<std::uint32_t> magnitude_words;
  std::uint64_t offset_magnitude = 0U;
};

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

std::vector<std::uint32_t> export_u32_le(const mpz_class& value) {
  require(mpz_sgn(value.get_mpz_t()) >= 0, "negative magnitude export");
  const std::size_t capacity = mpz_sgn(value.get_mpz_t()) == 0
      ? 0U
      : (mpz_sizeinbase(value.get_mpz_t(), 2) + 31U) / 32U;
  std::vector<std::uint32_t> words(capacity);
  std::size_t written = 0U;
  if (capacity != 0U)
    mpz_export(words.data(), &written, -1, sizeof(std::uint32_t), 0, 0,
               value.get_mpz_t());
  words.resize(written);
  return words;
}

mpz_class mpz_from_u64(std::uint64_t value) {
  mpz_class result;
  mpz_import(result.get_mpz_t(), 1U, -1, sizeof(value), 0, 0, &value);
  return result;
}

std::uint32_t inverse_mod(std::uint32_t value, std::uint32_t prime) {
  mpz_class inverse;
  const mpz_class value_mpz(value);
  const mpz_class prime_mpz(prime);
  require(mpz_invert(inverse.get_mpz_t(), value_mpz.get_mpz_t(),
                     prime_mpz.get_mpz_t()) != 0,
          "missing modular inverse");
  return static_cast<std::uint32_t>(mpz_get_ui(inverse.get_mpz_t()));
}

void initialize_bitmap(std::vector<std::uint64_t>& words,
                       std::uint64_t factor_count) {
  words.assign(static_cast<std::size_t>((factor_count + 63U) / 64U), ~0ULL);
  const unsigned tail = static_cast<unsigned>(factor_count & 63U);
  if (tail != 0U) words.back() &= (1ULL << tail) - 1ULL;
}

std::vector<std::vector<std::uint64_t>> initialized_bitmaps(
    const std::vector<WorkFixture>& works) {
  std::vector<std::vector<std::uint64_t>> result(works.size());
  for (std::size_t index = 0U; index < works.size(); ++index)
    initialize_bitmap(result[index], works[index].factor_count);
  return result;
}

std::vector<batch::BitmapView> bitmap_views(
    const std::vector<WorkFixture>& works,
    std::vector<std::vector<std::uint64_t>>& buffers) {
  require(works.size() == buffers.size(), "bitmap fixture geometry");
  std::vector<batch::BitmapView> views;
  views.reserve(works.size());
  for (std::size_t index = 0U; index < works.size(); ++index)
    views.push_back(batch::BitmapView{works[index].factor_origin,
                                      works[index].factor_count,
                                      buffers[index]});
  return views;
}

std::vector<batch::SeedDeltaView> delta_views(
    const std::vector<DeltaFixture>& deltas) {
  std::vector<batch::SeedDeltaView> views;
  views.reserve(deltas.size());
  for (const auto& delta : deltas)
    views.push_back(batch::SeedDeltaView{
        delta.kind, delta.negative, delta.magnitude_words,
        delta.offset_magnitude});
  return views;
}

void apply_independent_oracle(
    const mpz_class& primorial, const std::vector<std::uint32_t>& primes,
    const std::vector<WorkFixture>& works,
    std::vector<std::vector<std::uint64_t>>& expected) {
  for (std::size_t work = 0U; work < works.size(); ++work) {
    for (std::uint64_t local = 0U; local < works[work].factor_count; ++local) {
      const std::uint64_t factor = works[work].factor_origin + local;
      const mpz_class factor_mpz = mpz_from_u64(factor);
      const mpz_class candidate0 = works[work].base + primorial * factor_mpz;
      bool survives = true;
      for (const std::uint32_t prime : primes) {
        for (const std::uint32_t member : kPattern) {
          mpz_class candidate = candidate0 + member;
          if (mpz_fdiv_ui(candidate.get_mpz_t(), prime) == 0U) {
            survives = false;
            break;
          }
        }
        if (!survives) break;
      }
      if (!survives)
        expected[work][static_cast<std::size_t>(local >> 6U)] &=
            ~(1ULL << (local & 63U));
    }
  }
}

void run_kernel(bool use_avx512, const mpz_class& primorial,
                const std::vector<std::uint32_t>& primes,
                const std::vector<WorkFixture>& works,
                const std::vector<DeltaFixture>& deltas,
                std::vector<std::vector<std::uint64_t>>& buffers,
                batch::PrimeBatchCounters& counters,
                std::size_t prime_limit =
                    std::numeric_limits<std::size_t>::max()) {
  auto bitmaps = bitmap_views(works, buffers);
  const auto seed_deltas = delta_views(deltas);
  batch::validate_batch_geometry(
      kPattern, seed_deltas,
      std::span<const batch::BitmapView>(bitmaps));
  const std::size_t end = (std::min)(prime_limit, primes.size());
  for (std::size_t index = 0U; index < end; ++index) {
    const std::uint32_t prime = primes[index];
    const std::uint32_t primorial_mod = static_cast<std::uint32_t>(
        mpz_fdiv_ui(primorial.get_mpz_t(), prime));
    const std::uint32_t inverse = inverse_mod(primorial_mod, prime);
    const std::uint32_t base_mod = static_cast<std::uint32_t>(
        mpz_fdiv_ui(works.front().base.get_mpz_t(), prime));
    batch::validate_prime_geometry(prime, inverse, base_mod);
    batch::mark_prime_unchecked(use_avx512, prime, inverse, base_mod, kPattern,
                                seed_deltas, bitmaps, &counters);
  }
}

#if defined(__AVX512F__)
bool runtime_avx512f() {
#if defined(__GNUC__) && (defined(__x86_64__) || defined(_M_X64))
  __builtin_cpu_init();
  return __builtin_cpu_supports("avx512f");
#else
  return false;
#endif
}
#endif

}  // namespace

int main() {
  try {
    const mpz_class primorial = 2U * 3U * 5U * 7U;
    const mpz_class anchor_k = (mpz_class(1U) << 320U) +
                               (mpz_class(1U) << 191U) + 0x12345U;
    constexpr std::uint64_t anchor_offset = 1'000'000'000'000'000ULL;
    const mpz_class anchor_base =
        anchor_k * primorial + mpz_from_u64(anchor_offset);

    const mpz_class positive_q =
        (mpz_class(1U) << 130U) + (mpz_class(1U) << 65U) + 0x89abcdefU;
    const mpz_class negative_q =
        (mpz_class(1U) << 129U) + (mpz_class(1U) << 33U) + 17U;
    constexpr std::uint64_t positive_offset_delta = 555'555'555'555ULL;
    constexpr std::uint64_t negative_offset_delta = 777'777'777'777ULL;

    const std::vector<WorkFixture> works{
        {anchor_base, 0U, 257U},
        {anchor_base + positive_q * primorial, 3U, 193U},
        {anchor_base - negative_q * primorial, 1027U, 129U},
        {anchor_base + mpz_from_u64(positive_offset_delta), 65'537U, 131U},
        {anchor_base - mpz_from_u64(negative_offset_delta), 9U, 67U},
    };
    const std::vector<DeltaFixture> deltas{
        {batch::SeedDeltaKind::anchor, false, {}, 0U},
        {batch::SeedDeltaKind::primorial_aligned, false,
         export_u32_le(positive_q), 0U},
        {batch::SeedDeltaKind::primorial_aligned, true,
         export_u32_le(negative_q), 0U},
        {batch::SeedDeltaKind::same_target_offset, false, {},
         positive_offset_delta},
        {batch::SeedDeltaKind::same_target_offset, true, {},
         negative_offset_delta},
    };
    const std::vector<std::uint32_t> primes{
        11U, 13U, 17U, 97U, 65'537U, 4'294'967'291U};

    auto expected = initialized_bitmaps(works);
    apply_independent_oracle(primorial, primes, works, expected);

    auto scalar = initialized_bitmaps(works);
    batch::PrimeBatchCounters scalar_counters;
    run_kernel(false, primorial, primes, works, deltas, scalar,
               scalar_counters);
    require(scalar == expected, "scalar prime-major/oracle bitmap mismatch");
    require(scalar_counters.primes == primes.size(),
            "scalar prime counter mismatch");
    require(scalar_counters.member_scalar_steps ==
                primes.size() * works.size() * 6U,
            "scalar member-step counter mismatch");

    bool avx512_tested = false;
#if defined(__AVX512F__)
    if (runtime_avx512f()) {
      auto vector = initialized_bitmaps(works);
      batch::PrimeBatchCounters vector_counters;
      run_kernel(true, primorial, primes, works, deltas, vector,
                 vector_counters);
      require(vector == expected, "AVX512 prime-major/oracle bitmap mismatch");
      require(vector_counters.member_vector_steps == primes.size() * 6U,
              "AVX512 member-step counter mismatch");
      avx512_tested = true;
    }
#endif

    // Exact P250 recurrence geometry: twelve ready work views and the observed
    // one-limb q deltas.  Candidate values are deliberately small here so the
    // independent GMP bitmap oracle remains a lightweight gate.
    const std::array<std::uint32_t, 16> lane_q{{
        0U, 1'151'384U, 2'302'768U, 3'454'152U, 4'605'535U, 5'756'919U,
        6'908'303U, 8'059'687U, 9'211'071U, 10'362'455U, 11'513'839U,
        12'665'222U, 13'816'606U, 14'967'990U, 16'119'374U,
        17'270'758U}};
    std::vector<WorkFixture> lane_works;
    std::vector<DeltaFixture> lane_deltas;
    lane_works.reserve(lane_q.size());
    lane_deltas.reserve(lane_q.size());
    for (std::size_t lane = 0U; lane < lane_q.size(); ++lane) {
      lane_works.push_back(WorkFixture{
          anchor_base + mpz_from_u64(lane_q[lane]) * primorial,
          static_cast<std::uint64_t>(lane * 17U),
          static_cast<std::uint64_t>(65U + lane)});
      if (lane == 0U) {
        lane_deltas.push_back(
            DeltaFixture{batch::SeedDeltaKind::anchor, false, {}, 0U});
      } else {
        lane_deltas.push_back(DeltaFixture{
            batch::SeedDeltaKind::primorial_aligned, false,
            std::vector<std::uint32_t>{lane_q[lane]}, 0U});
      }
    }
    for (const std::size_t lane_count :
         std::array<std::size_t, 6>{{1U, 2U, 4U, 8U, 12U, 16U}}) {
      const std::vector<WorkFixture> selected_works(
          lane_works.begin(),
          lane_works.begin() + static_cast<std::ptrdiff_t>(lane_count));
      const std::vector<DeltaFixture> selected_deltas(
          lane_deltas.begin(),
          lane_deltas.begin() + static_cast<std::ptrdiff_t>(lane_count));
      auto selected_expected = initialized_bitmaps(selected_works);
      apply_independent_oracle(primorial, primes, selected_works,
                               selected_expected);
      auto selected_scalar = initialized_bitmaps(selected_works);
      batch::PrimeBatchCounters selected_scalar_counters;
      run_kernel(false, primorial, primes, selected_works, selected_deltas,
                 selected_scalar, selected_scalar_counters);
      require(selected_scalar == selected_expected,
              "masked-width scalar/oracle bitmap mismatch");
#if defined(__AVX512F__)
      if (runtime_avx512f()) {
        auto selected_vector = initialized_bitmaps(selected_works);
        batch::PrimeBatchCounters selected_vector_counters;
        run_kernel(true, primorial, primes, selected_works, selected_deltas,
                   selected_vector, selected_vector_counters);
        require(selected_vector == selected_expected,
                "masked-width AVX512/oracle bitmap mismatch");
        require(selected_vector_counters.member_vector_steps ==
                    primes.size() * 6U,
                "masked-width AVX512 member-step counter mismatch");
      }
#endif
    }

    // Hostile cancellation/restart model: dirty a private arena with a
    // nonterminal prime prefix, discard it, then reconstruct into a fresh
    // generation and require the full immutable result.
    auto dirty = initialized_bitmaps(works);
    batch::PrimeBatchCounters dirty_counters;
    run_kernel(false, primorial, primes, works, deltas, dirty,
               dirty_counters, 2U);
    require(dirty != expected, "cancellation prefix did not discriminate");
    auto restarted = initialized_bitmaps(works);
    batch::PrimeBatchCounters restart_counters;
    run_kernel(false, primorial, primes, works, deltas, restarted,
               restart_counters);
    require(restarted == expected, "fresh-generation restart mismatch");

    std::cout
        << "{\"schema\":\"p37o-r156-prime-major-self-test-v1\","
        << "\"status\":\"PASS\","
        << "\"works\":" << works.size() << ','
        << "\"p250_work_lanes\":12,"
        << "\"max_work_lanes\":" << lane_works.size() << ','
        << "\"tested_lane_counts\":[1,2,4,8,12,16],"
        << "\"primes\":" << primes.size() << ','
        << "\"large_prime\":4294967291,"
        << "\"multi_limb_positive_q_bits\":"
        << mpz_sizeinbase(positive_q.get_mpz_t(), 2) << ','
        << "\"multi_limb_negative_q_bits\":"
        << mpz_sizeinbase(negative_q.get_mpz_t(), 2) << ','
        << "\"scalar_member_steps\":"
        << scalar_counters.member_scalar_steps << ','
        << "\"avx512_compiled\":"
#if defined(__AVX512F__)
        << "true,"
#else
        << "false,"
#endif
        << "\"avx512_tested\":" << (avx512_tested ? "true" : "false")
        << ",\"cancel_restart\":\"PASS\"}\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "{\"schema\":\"p37o-r156-prime-major-self-test-v1\","
              << "\"status\":\"FAIL\",\"error\":\""
              << error.what() << "\"}\n";
    return 1;
  }
}
