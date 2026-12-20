#include <gmpxx.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "riecoin_mapped_prime_plan_view_r162.hpp"
#include "riecoin_prime_major_affine_work_batch_r157_adapter.hpp"

namespace {

namespace plan = riecoin_mapped_prime_plan_view_r162;
namespace adapter = riecoin_prime_major_affine_work_batch_r157_adapter;

#if defined(__AVX512F__) && defined(__AVX512DQ__) && defined(__AVX512VL__)
constexpr bool kAvx512Compiled = true;
#else
constexpr bool kAvx512Compiled = false;
#endif

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

void store_le32(std::vector<std::uint8_t>& bytes, std::size_t offset,
                std::uint32_t value) {
  for (unsigned byte = 0U; byte < 4U; ++byte)
    bytes.at(offset + byte) =
        static_cast<std::uint8_t>(value >> (8U * byte));
}

void store_le64(std::vector<std::uint8_t>& bytes, std::size_t offset,
                std::uint64_t value) {
  for (unsigned byte = 0U; byte < 8U; ++byte)
    bytes.at(offset + byte) =
        static_cast<std::uint8_t>(value >> (8U * byte));
}

std::vector<std::uint8_t> interleaved_records(
    std::span<const std::uint32_t> primes,
    std::span<const std::uint32_t> inverses) {
  require(primes.size() == inverses.size(), "record input size mismatch");
  std::vector<std::uint8_t> bytes(8U * primes.size());
  for (std::size_t index = 0U; index < primes.size(); ++index) {
    store_le32(bytes, 8U * index, primes[index]);
    store_le32(bytes, 8U * index + 4U, inverses[index]);
  }
  return bytes;
}

std::uint32_t inverse_mod(mpz_srcptr primorial, std::uint32_t prime) {
  mpz_class modulus = prime;
  mpz_class residue;
  mpz_mod(residue.get_mpz_t(), primorial, modulus.get_mpz_t());
  mpz_class inverse;
  require(mpz_invert(inverse.get_mpz_t(), residue.get_mpz_t(),
                     modulus.get_mpz_t()) != 0,
          "inverse does not exist");
  require(mpz_fits_ulong_p(inverse.get_mpz_t()) != 0,
          "inverse does not fit unsigned long");
  return static_cast<std::uint32_t>(mpz_get_ui(inverse.get_mpz_t()));
}

void require_same_output(const adapter::BatchOutput& left,
                         const adapter::BatchOutput& right) {
  const auto& a = left.receipt;
  const auto& b = right.receipt;
  require(a.state == b.state, "owned/mapped state mismatch");
  require(a.work_lanes == b.work_lanes, "owned/mapped work_lanes mismatch");
  require(a.active_workers == b.active_workers,
          "owned/mapped active_workers mismatch");
  require(a.private_bitmap_bytes == b.private_bitmap_bytes,
          "owned/mapped private_bitmap_bytes mismatch");
  require(a.accepted_prime_lane_pairs == b.accepted_prime_lane_pairs,
          "owned/mapped accepted_prime_lane_pairs mismatch");
  require(a.attempted.primes == b.attempted.primes,
          "owned/mapped attempted.primes mismatch");
  require(a.attempted.active_work_lanes == b.attempted.active_work_lanes,
          "owned/mapped attempted.active_work_lanes mismatch");
  require(a.attempted.member_vector_steps == b.attempted.member_vector_steps,
          "owned/mapped attempted.member_vector_steps mismatch");
  require(a.attempted.member_scalar_steps == b.attempted.member_scalar_steps,
          "owned/mapped attempted.member_scalar_steps mismatch");
  require(a.attempted.bitmap_marks == b.attempted.bitmap_marks,
          "owned/mapped attempted.bitmap_marks mismatch");
  require(a.affine_schedule_used == b.affine_schedule_used,
          "owned/mapped affine_schedule_used mismatch");
  require(a.affine_schedule_bytes == b.affine_schedule_bytes,
          "owned/mapped affine_schedule_bytes mismatch");
  require(a.wide_step_reductions == b.wide_step_reductions,
          "owned/mapped wide_step_reductions mismatch");
  require(a.signed_residual_adjustments == b.signed_residual_adjustments,
          "owned/mapped signed_residual_adjustments mismatch");
  require(a.wide_lane_reductions_eliminated ==
              b.wide_lane_reductions_eliminated,
          "owned/mapped wide_lane_reductions_eliminated mismatch");
  require(a.unique_hit_certificates == b.unique_hit_certificates,
          "owned/mapped unique_hit_certificates mismatch");
  require(a.unique_hit_lane_tests == b.unique_hit_lane_tests,
          "owned/mapped unique_hit_lane_tests mismatch");
  require(a.unique_hits == b.unique_hits,
          "owned/mapped unique_hits mismatch");
  require(a.progression_calls_avoided == b.progression_calls_avoided,
          "owned/mapped progression_calls_avoided mismatch");
  require(a.dense_progression_calls == b.dense_progression_calls,
          "owned/mapped dense_progression_calls mismatch");
  require(left.work_bitmaps == right.work_bitmaps,
          "owned/mapped work_bitmaps mismatch");
}

adapter::BatchOutput run_batch(
    const auto& prime_plan, const mpz_class& primorial,
    std::span<const adapter::WorkView> work, bool cancel, bool use_avx512,
    std::int32_t residual_limit = 1 << 20) {
  constexpr std::array<std::uint32_t, 7> offsets{
      {0U, 2U, 6U, 8U, 12U, 18U, 20U}};
  auto dispatch = [](std::size_t workers,
                     std::function<void(std::size_t)> task) {
    for (std::size_t worker = 0U; worker < workers; ++worker) task(worker);
  };
  const auto cancelled = [cancel]() { return cancel; };
  return adapter::mark_complete_batch_view(
      use_avx512, prime_plan, primorial.get_mpz_t(), offsets, work, 3U,
      16U * 1024U * 1024U, dispatch, cancelled, residual_limit, 2U);
}

void test_layout_and_views() {
  constexpr std::array<std::uint32_t, 3> prefix{{2U, 3U, 5U}};
  constexpr std::array<std::uint32_t, 6> primes{
      {7U, 11U, 13U, 17U, 19U, 4294967291U}};
  constexpr std::array<std::uint32_t, 6> inverses{
      {4U, 7U, 10U, 4U, 7U, 2720145951U}};
  constexpr std::size_t prefix_bytes = 4U * prefix.size();
  constexpr std::size_t suffix_bytes = 8U * primes.size();
  std::vector<std::uint8_t> image(64U + prefix_bytes + suffix_bytes, 0U);
  const std::array<std::uint8_t, 8> magic{
      {'R', 'C', 'P', 'P', 'L', 'N', '1', 0U}};
  std::copy(magic.begin(), magic.end(), image.begin());
  store_le32(image, 8U, 1U);
  store_le32(image, 12U, 64U);
  store_le32(image, 16U, 4294967291U);
  store_le32(image, 20U, static_cast<std::uint32_t>(prefix.size()));
  store_le64(image, 24U, prefix.size() + primes.size());
  store_le64(image, 32U, primes.size());
  store_le64(image, 40U, prefix_bytes + suffix_bytes);
  store_le32(image, 48U, 0U);
  store_le32(image, 52U, 1U);
  for (std::size_t index = 0U; index < prefix.size(); ++index)
    store_le32(image, 64U + 4U * index, prefix[index]);
  const std::vector<std::uint8_t> records =
      interleaved_records(primes, inverses);
  std::copy(records.begin(), records.end(), image.begin() + 64U + prefix_bytes);

  const plan::CacheLayoutV1 layout = plan::parse_cache_layout_v1(image);
  require(layout.suffix_offset == 76U && (layout.suffix_offset & 7U) == 4U,
          "hostile 4-mod-8 suffix alignment was not preserved");
  require(layout.prime_count == 9U && layout.suffix_count == 6U &&
              layout.prefix_prime(2U) == 5U,
          "canonical cache layout mismatch");
  const plan::InterleavedLePrimePlanView mapped = layout.suffix_view();
  const plan::SplitPrimePlanView owned(primes, inverses);
  for (std::size_t index = 0U; index < primes.size(); ++index) {
    const auto a = owned.record(index);
    const auto b = mapped.record(index);
    require(a.prime == b.prime && a.inverse == b.inverse,
            "split/mapped record mismatch");
    require((static_cast<std::uint64_t>(30U % a.prime) * a.inverse) %
                    a.prime ==
                1U,
            "frozen inverse equation mismatch");
  }

  auto expect_layout_reject = [&](std::vector<std::uint8_t> hostile) {
    bool rejected = false;
    try {
      (void)plan::parse_cache_layout_v1(hostile);
    } catch (const std::exception&) {
      rejected = true;
    }
    require(rejected, "hostile cache layout was accepted");
  };
  auto hostile = image;
  hostile[0] ^= 1U;
  expect_layout_reject(std::move(hostile));
  hostile = image;
  store_le32(hostile, 48U, 1U);
  expect_layout_reject(std::move(hostile));
  hostile = image;
  store_le64(hostile, 32U, primes.size() - 1U);
  expect_layout_reject(std::move(hostile));
  hostile = image;
  hostile.pop_back();
  expect_layout_reject(std::move(hostile));

  bool range_rejected = false;
  try {
    (void)mapped.record(mapped.size());
  } catch (const std::out_of_range&) {
    range_rejected = true;
  }
  require(range_rejected, "mapped record bounds were not enforced");

#ifdef _WIN32
  const std::filesystem::path cache_path =
      std::filesystem::temp_directory_path() /
      ("riecoin-r162-map-" + std::to_string(GetCurrentProcessId()) + ".bin");
  {
    std::ofstream output(cache_path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(output), "unable to create mapped-view fixture");
    output.write(reinterpret_cast<const char*>(image.data()),
                 static_cast<std::streamsize>(image.size()));
    require(static_cast<bool>(output), "unable to write mapped-view fixture");
  }

  HANDLE writer = CreateFileW(
      cache_path.c_str(), GENERIC_READ | GENERIC_WRITE,
      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
      FILE_ATTRIBUTE_NORMAL, nullptr);
  require(writer != INVALID_HANDLE_VALUE, "hostile writer open failed");
  HANDLE writer_mapping =
      CreateFileMappingW(writer, nullptr, PAGE_READWRITE, 0U, 0U, nullptr);
  require(writer_mapping != nullptr, "hostile writable mapping failed");
  void* writer_view =
      MapViewOfFile(writer_mapping, FILE_MAP_WRITE, 0U, 0U, 0U);
  require(writer_view != nullptr, "hostile writable view failed");
  CloseHandle(writer);
  bool preexisting_writer_rejected = false;
  try {
    auto forbidden = plan::MappedFileLease::open_read_only(cache_path);
    (void)forbidden;
  } catch (const std::exception&) {
    preexisting_writer_rejected = true;
  }
  UnmapViewOfFile(writer_view);
  CloseHandle(writer_mapping);
  require(preexisting_writer_rejected,
          "pre-existing writable section survived mapped-plan acquisition");

  {
    plan::MappedFileLease lease =
        plan::MappedFileLease::open_read_only(cache_path);
    plan::MappedFileLease moved = std::move(lease);
    require(!lease.valid() && moved.valid() &&
                plan::parse_cache_layout_v1(moved.bytes()).suffix_count == 6U,
            "mapped lease move/lifetime mismatch");
    HANDLE late_writer = CreateFileW(
        cache_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(late_writer == INVALID_HANDLE_VALUE &&
                GetLastError() == ERROR_SHARING_VIOLATION,
            "late writer was not rejected by held mapped-plan lease");
  }
  require(std::filesystem::remove(cache_path),
          "mapped-view fixture cleanup failed");
#endif
}

void test_batch_parity() {
  const std::vector<std::uint32_t> primes{
      7U, 11U, 13U, 17U, 19U, 4294967291U};
  const mpz_class primorial = 30;
  std::vector<std::uint32_t> inverses;
  for (const std::uint32_t prime : primes)
    inverses.push_back(inverse_mod(primorial.get_mpz_t(), prime));
  const std::vector<std::uint8_t> bytes =
      interleaved_records(primes, inverses);
  const plan::SplitPrimePlanView owned(primes, inverses);
  const plan::InterleavedLePrimePlanView mapped(bytes);

  mpz_class base0 = 1000;
  mpz_class base1 = base0 + primorial * 3;
  const std::array<adapter::WorkView, 2> affine_work{{
      {base0.get_mpz_t(), 5U, 257U},
      {base1.get_mpz_t(), 17U, 193U},
  }};
  const adapter::BatchOutput affine_owned =
      run_batch(owned, primorial, affine_work, false, kAvx512Compiled);
  const adapter::BatchOutput affine_mapped =
      run_batch(mapped, primorial, affine_work, false, kAvx512Compiled);
  require_same_output(affine_owned, affine_mapped);
  if (kAvx512Compiled) {
    const adapter::BatchOutput scalar_owned =
        run_batch(owned, primorial, affine_work, false, false);
    const adapter::BatchOutput scalar_mapped =
        run_batch(mapped, primorial, affine_work, false, false);
    require_same_output(scalar_owned, affine_owned);
    require_same_output(scalar_mapped, affine_mapped);
  }
  require(affine_owned.receipt.affine_schedule_used,
          "affine plan did not use the R158 path");

  mpz_class reverse = base0 - primorial * 2;
  const std::array<adapter::WorkView, 2> fallback_work{{
      {base0.get_mpz_t(), 0U, 129U},
      {reverse.get_mpz_t(), 31U, 129U},
  }};
  const adapter::BatchOutput fallback_owned =
      run_batch(owned, primorial, fallback_work, false, kAvx512Compiled);
  const adapter::BatchOutput fallback_mapped =
      run_batch(mapped, primorial, fallback_work, false, kAvx512Compiled);
  require_same_output(fallback_owned, fallback_mapped);
  require(!fallback_owned.receipt.affine_schedule_used,
          "decreasing work bases did not use exact R156 fallback");

  const adapter::BatchOutput cancelled_owned =
      run_batch(owned, primorial, affine_work, true, kAvx512Compiled);
  const adapter::BatchOutput cancelled_mapped =
      run_batch(mapped, primorial, affine_work, true, kAvx512Compiled);
  require_same_output(cancelled_owned, cancelled_mapped);
  require(cancelled_owned.receipt.state == adapter::BatchState::cancelled &&
              cancelled_owned.work_bitmaps.empty(),
          "cancelled mapped batch published a bitmap");
}

void test_multilimb_parity() {
  mpz_class primorial = 1;
  primorial <<= 193U;
  primorial += 51U;
  const std::vector<std::uint32_t> primes{
      4294967197U, 4294967231U, 4294967279U, 4294967291U};
  std::vector<std::uint32_t> inverses;
  for (const std::uint32_t prime : primes)
    inverses.push_back(inverse_mod(primorial.get_mpz_t(), prime));
  const std::vector<std::uint8_t> bytes =
      interleaved_records(primes, inverses);
  const plan::SplitPrimePlanView owned(primes, inverses);
  const plan::InterleavedLePrimePlanView mapped(bytes);

  mpz_class base0 = 1;
  base0 <<= 420U;
  base0 += 12345U;
  mpz_class quotient = 1;
  quotient <<= 80U;
  quotient += 7U;
  mpz_class base1 = base0 + primorial * quotient;
  const std::array<adapter::WorkView, 2> work{{
      {base0.get_mpz_t(), 0U, 257U},
      {base1.get_mpz_t(), 13U, 257U},
  }};
  const adapter::BatchOutput owned_output =
      run_batch(owned, primorial, work, false, kAvx512Compiled);
  const adapter::BatchOutput mapped_output =
      run_batch(mapped, primorial, work, false, kAvx512Compiled);
  require_same_output(owned_output, mapped_output);
  require(owned_output.receipt.affine_schedule_used &&
              owned_output.receipt.wide_step_reductions != 0U,
          "multi-limb affine quotient path was not exercised");
}

}  // namespace

int main() {
  try {
    test_layout_and_views();
    test_batch_parity();
    test_multilimb_parity();
    std::cout
        << "{\"schema\":\"p37w-r162-mapped-prime-plan-hostile-v1\","
           "\"status\":\"PASS\",\"avx512_compiled\":"
        << (kAvx512Compiled ? "true" : "false")
        << ",\"owned_mapped_identity\":true,"
           "\"scalar_avx512_identity\":"
        << (kAvx512Compiled
                ? "true"
                : "\"N/M: AVX-512 not compiled in portable profile\"")
        << ",\"large_prime\":4294967291,\"multilimb_P_bits\":194,"
           "\"multilimb_B_bits\":421,\"terminal_status\":\"pass\"}\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "R162 mapped PrimePlanView hostile differential FAIL: "
              << error.what() << '\n';
    return 1;
  }
}
