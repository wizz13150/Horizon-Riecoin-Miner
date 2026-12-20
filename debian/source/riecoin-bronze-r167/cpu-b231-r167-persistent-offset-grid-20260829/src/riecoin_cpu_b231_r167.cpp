#include <gmpxx.h>
#include "riecoin_ifma52_fermat.hpp"
#ifndef _WIN32
#include <openssl/evp.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <list>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

#include "../../src/experimental/riecoin_prime_root_precompute.hpp"
#include "cpu_exact_result.hpp"

#ifndef RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH
#define RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH 0
#endif

#ifndef RIECOIN_ENABLE_EXPERIMENTAL_R167_OFFSET_GRID
#define RIECOIN_ENABLE_EXPERIMENTAL_R167_OFFSET_GRID 0
#endif

#if RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH
#include "riecoin_prime_major_affine_work_batch_r157_adapter.hpp"
#if RIECOIN_ENABLE_EXPERIMENTAL_R167_OFFSET_GRID
#include "riecoin_grid_engine_selector_r166.hpp"
#endif
#endif

void fermatTest(int n_size, int list_size, std::uint32_t* values,
                std::uint32_t* is_prime, bool use_avx512);

bool horizon_ifma52_enabled() {
  static const bool enabled=[](){const char* e=std::getenv("HORIZON_CPU_IFMA52");
    return e && std::string(e)=="1" && riecoin_ifma52::available();}();
  return enabled;
}
void horizon_fermat_test(int words,int count,std::uint32_t* values,
                        std::uint32_t* verdicts,bool avx512) {
  if(horizon_ifma52_enabled() && riecoin_ifma52::test(words,count,values,verdicts)) return;
  fermatTest(words,count,values,verdicts,avx512);
}

namespace {

using Clock = std::chrono::steady_clock;

constexpr const char* kRequestId = "R-20260827-002";
constexpr const char* kB231Sha =
    "B2314C36F17F35C5A824FF423B1B1072F2260BFA0A0BB54519200B88AB9270DA";
constexpr const char* kR154Sha =
    "18B7744CC50D1543A36FBB086A1FAB6A7408F80CE0B08E83C2BCBEC21EAFDB30";
constexpr const char* kR154SourceSha =
    "11C592D7F0E3006AD1AD9F30BC21DEF91DA48326225B04547A2FC739184DA5B6";
constexpr const char* kQueuedCoreSha =
    "70A340CCF54FA1B8024317850271F1B08C3DB3AF57E64A566E503CF8A099FBAD";
constexpr const char* kPrimeRootSha =
    "9D26A146B433300447B7A9C53E05B7667C84484562160A6343472A085B2B5DB5";
constexpr const char* kOfficialCommit =
    "6f20343f7e0ed58c548af614bf1eb45f570a89ee";
constexpr const char* kOfficialBinarySha =
    "AA2E9E4F1657E417A66FD3908AD3CFC84DA539BAF012D10C2CA10FE6E920B9E9";
constexpr const char* kOfficialFermatSourceSha =
    "654A7A5A2102DDBCFE7060AC9F4CBA8879026FB7DC2E67861D0FD64B33E7C033";
constexpr const char* kOfficialFermatAvx2Sha =
    "42C28F9753B71B3B1013318BF6C6C851625BC06B8BD3AC75B44758B4EA21AC2E";
constexpr const char* kOfficialFermatAvx512Sha =
    "4A6CA06FE175AB3D2153B0916762FBE06B5875F260F63224AD1064386348C587";
constexpr std::uint32_t kMaxSieveMacroSegments = 64U;
constexpr std::uint64_t kMaxSieveMacroScratchBytes = 512ULL * 1024ULL * 1024ULL;

constexpr std::array<std::array<std::uint32_t, 7>, 2> kPatterns{{
    {{0U, 2U, 6U, 8U, 12U, 18U, 20U}},
    {{0U, 2U, 8U, 12U, 14U, 18U, 20U}},
}};
constexpr std::array<std::uint64_t, 2> kDefaultPrimorialOffsets{{
    114023297140211ULL, 226193845148639ULL}};

enum class Engine { reference, partitioned };
enum class Prp { fermat2, euler_jacobi2 };
enum class TuplePolicy { strict_prefix, riecoin_v1_min5 };
enum class WorkerRuntime { ephemeral, persistent };
enum class PrpScratchMode { fresh, persistent };
enum class RootFillMode { scalar, pooled };
enum class RootTransition { recompute, recurrence };
enum class RootRepresentation { dense7, seed_inverse };
enum class RootMarkMode { batched, fused };
enum class RootWorkBatchMode { off, r156_prime_major };
enum class SieveRuntime { ephemeral, persistent };
enum class PipelineMode { bulk, slot1, slot2 };
enum class PrimePlanCacheMode { generate, read, build };
enum class PrimePlanReadStorage { copy, mapped };
enum class FermatBackend {
  gmp_scalar,
  rieminer2507_batch,
  rieminer2507_global_batch,
  rieminer2507_direct_batch,
  rieminer2507_auto_batch,
  rieminer2507_stream_batch,
  rieminer2507_stream_rebalance
};

using VerifiedResultIdentity = riecoin::cpu::ExactResult;
using ExactResultSink =
    std::function<void(const VerifiedResultIdentity&)>;

struct Config {
  bool self_test = false;
  bool prp_phase_timing = false;
  bool dynamic_q0_queue = false;
  bool batch_q1 = false;
  bool normal_priority = false;
  Engine engine = Engine::partitioned;
  Prp prp = Prp::euler_jacobi2;
  TuplePolicy tuple_policy = TuplePolicy::riecoin_v1_min5;
  // Explicit partial-coverage opt-in: sieve remains the historical all-seven sieve.
  bool min5_tail_current_population = false;
  WorkerRuntime worker_runtime = WorkerRuntime::ephemeral;
  PrpScratchMode prp_scratch = PrpScratchMode::fresh;
  RootFillMode root_fill = RootFillMode::scalar;
  RootTransition root_transition = RootTransition::recompute;
  RootRepresentation root_representation = RootRepresentation::dense7;
  RootMarkMode root_mark_mode = RootMarkMode::batched;
  RootWorkBatchMode root_work_batch = RootWorkBatchMode::off;
  SieveRuntime sieve_runtime = SieveRuntime::ephemeral;
  PipelineMode pipeline = PipelineMode::bulk;
  PrimePlanCacheMode prime_plan_cache_mode = PrimePlanCacheMode::generate;
  PrimePlanReadStorage prime_plan_read_storage = PrimePlanReadStorage::copy;
  FermatBackend fermat_backend = FermatBackend::gmp_scalar;
  double difficulty = 512.0;
  std::uint32_t pattern = 0U;
  std::uint32_t prime_limit = 1'000'000U;
  std::uint32_t sieve_bits = 18U;
  std::uint32_t sieve_iterations = 1U;
  std::uint32_t sieve_macro_segments = 1U;
  std::uint32_t threads = 2U;
  std::uint32_t pipeline_producer_threads = 1U;
  std::uint32_t height = 1U;
  std::uint32_t request_start = 0U;
  std::uint32_t max_jobs = 1U;
  std::uint32_t exact_rounds = 32U;
  std::uint32_t oracle_samples = 32U;
  std::uint32_t strict_extension_offset = 0U;
  std::uint32_t duration_seconds = 0U;
  std::uint32_t initial_target_bits = 0U;
  std::uint32_t forced_primorial_number = 0U;
  std::uint64_t factor_origin = 0U;
  std::uint64_t factor_count = 0U;
  std::uint64_t primorial_factor_max = 0U;
  std::uint64_t primorial_offset = 114023297140211ULL;
  std::vector<std::uint64_t> primorial_offsets;
  std::uint64_t pipeline_fail_after_roots_ticket =
      std::numeric_limits<std::uint64_t>::max();
  std::uint64_t pipeline_fail_after_sieve_ticket =
      std::numeric_limits<std::uint64_t>::max();
  std::uint64_t pipeline_fail_prp_ticket =
      std::numeric_limits<std::uint64_t>::max();
  bool primorial_offset_explicit = false;
  std::uint64_t affinity_mask = 0U;
  std::string target_hex;
  std::string output_json;
  std::string prime_plan_cache_file;
  std::string prime_plan_cache_sha256;
  // Optional in-process delivery boundary. The CLI leaves this empty, so
  // offline benchmark output and its hot arithmetic remain unchanged.
  ExactResultSink exact_result_sink;
  // Owned by the caller and valid for the complete execute() call. A set flag
  // cancels at the next bounded work boundary; the CLI leaves it null.
  const std::atomic<bool>* cancel_flag = nullptr;
};

struct SieveMacroGeometry {
  std::uint64_t position_capacity = 0U;
  std::uint64_t word_capacity_per_worker = 0U;
  std::uint64_t scratch_bytes = 0U;
};

SieveMacroGeometry sieve_macro_geometry(const Config& config) {
  if (config.sieve_macro_segments == 0U ||
      config.sieve_macro_segments > kMaxSieveMacroSegments)
    throw std::runtime_error("sieve macro segments must be in [1, 64]");
  if (config.sieve_bits > 30U)
    throw std::runtime_error("sieve macro geometry exceeds CPU bit bound");
  const std::uint64_t segment_capacity = 1ULL << config.sieve_bits;
  if (segment_capacity > std::numeric_limits<std::uint64_t>::max() /
          config.sieve_macro_segments)
    throw std::overflow_error("sieve macro position capacity overflow");
  const std::uint64_t full_capacity =
      segment_capacity * config.sieve_macro_segments;
  const std::uint64_t position_capacity =
      (std::min)(config.factor_count, full_capacity);
  const std::uint64_t word_capacity =
      (position_capacity + 63ULL) / 64ULL;
  if (word_capacity > std::numeric_limits<std::uint64_t>::max() /
          sizeof(std::uint64_t) ||
      word_capacity * sizeof(std::uint64_t) >
          std::numeric_limits<std::uint64_t>::max() / config.threads)
    throw std::overflow_error("sieve macro scratch byte count overflow");
  return {position_capacity, word_capacity,
          word_capacity * sizeof(std::uint64_t) * config.threads};
}

struct ReceiptStats {
  std::uint64_t per_append_receipts = 0U;
  std::uint64_t q1_flush_receipts = 0U;
  std::uint64_t q0_entered = 0U;
  std::uint64_t q0_passed = 0U;
  std::uint64_t exact_results = 0U;
};

struct Timings {
  double prime_table_ms = 0.0;
  double root_plan_ms = 0.0;
  double prime_plan_cache_read_ms = 0.0;
  double prime_plan_cache_write_verify_ms = 0.0;
  double roots_ms = 0.0;
  double sieve_ms = 0.0;
  double audit_ms = 0.0;
  double compact_ms = 0.0;
  double prp_ms = 0.0;
  double worker_pool_setup_ms = 0.0;
  double worker_pool_teardown_ms = 0.0;
  double prp_scratch_setup_ms = 0.0;
  double prp_scratch_teardown_ms = 0.0;
  double sieve_scratch_setup_ms = 0.0;
  double sieve_scratch_teardown_ms = 0.0;
  double pipeline_thread_setup_ms = 0.0;
  double pipeline_thread_teardown_ms = 0.0;
  double pipeline_producer_blocked_ms = 0.0;
  double pipeline_consumer_blocked_ms = 0.0;
  double metric_wall_ms = 0.0;
  double process_wall_ms = 0.0;
  double process_cpu_ms = 0.0;
};

struct RuntimeStats {
  std::uint64_t prp_pool_dispatches = 0U;
  std::uint64_t prp_pool_worker_wakeups = 0U;
  std::uint64_t prp_pool_inactive_wakeups = 0U;
  std::uint64_t prp_ephemeral_teams = 0U;
  std::uint64_t prp_ephemeral_workers_created = 0U;
  std::uint64_t persistent_workers_created = 0U;
  std::uint64_t persistent_prp_scratch_workers = 0U;
  std::uint64_t root_pool_dispatches = 0U;
  std::uint64_t root_pool_worker_wakeups = 0U;
  std::uint64_t root_recurrence_updates = 0U;
  std::uint64_t root_recurrence_limb_words = 0U;
  std::uint64_t root_recurrence_factor_words_updated = 0U;
  std::uint64_t root_identity_reuses = 0U;
  std::uint64_t root_identity_rebuilds = 0U;
  std::uint64_t root_identity_transitions = 0U;
  std::uint64_t prime_table_capacity_bytes = 0U;
  std::uint64_t root_plan_prime_capacity_bytes = 0U;
  std::uint64_t root_plan_inverse_capacity_bytes = 0U;
  std::uint64_t root_factor_capacity_bytes = 0U;
  std::uint64_t root_factor_dense_equivalent_bytes = 0U;
  std::uint64_t root_state_capacity_bytes = 0U;
  std::uint64_t root_state_dense_equivalent_bytes = 0U;
  std::uint64_t root_storage_capacity_bytes = 0U;
  std::uint64_t root_storage_dense_equivalent_bytes = 0U;
  std::uint64_t root_storage_saved_vs_dense_bytes = 0U;
  std::uint64_t root_factor_reallocations = 0U;
  std::uint64_t root_reconstruction_primes = 0U;
  std::uint64_t root_reconstruction_members = 0U;
  std::uint64_t root_reconstruction_batches = 0U;
  double root_reconstruction_worker_ms = 0.0;
  double sieve_mark_worker_ms = 0.0;
  std::uint64_t root_fused_mark_batches = 0U;
  double root_fused_mark_worker_ms = 0.0;
  std::uint64_t root_timing_scratch_capacity_entries = 0U;
  std::uint64_t root_timing_scratch_reallocations = 0U;
  std::uint64_t audit_reconstruction_primes = 0U;
  std::uint64_t audit_reconstruction_members = 0U;
  double audit_reconstruction_ms = 0.0;
  std::uint64_t sieve_pool_dispatches = 0U;
  std::uint64_t sieve_pool_worker_wakeups = 0U;
  std::uint64_t sieve_ephemeral_teams = 0U;
  std::uint64_t sieve_ephemeral_workers_created = 0U;
  std::uint64_t persistent_sieve_scratch_workers = 0U;
  std::uint64_t sieve_macro_volumes = 0U;
  std::uint64_t sieve_micro_segments = 0U;
  std::uint64_t sieve_macro_positions = 0U;
  std::uint64_t sieve_micro_positions_committed = 0U;
  std::uint64_t sieve_macro_positions_discarded = 0U;
  std::uint64_t sieve_bitmap_capacity_words = 0U;
  std::uint64_t sieve_bitmap_reallocations = 0U;
  std::uint64_t sieve_bitmap_clear_words = 0U;
  std::uint64_t sieve_bitmap_merge_words = 0U;
  std::uint64_t sieve_origin_rebases = 0U;
  std::uint64_t pipeline_units_prepared = 0U;
  std::uint64_t pipeline_units_committed = 0U;
  std::uint64_t pipeline_max_ready = 0U;
  std::uint64_t pipeline_coordinator_threads_created = 0U;
  std::uint64_t q0_stream_lanes_enqueued = 0U;
  std::uint64_t q0_stream_lanes_committed = 0U;
  std::uint64_t q0_stream_padding_lanes = 0U;
  std::uint64_t q0_stream_flushes = 0U;
  std::uint64_t q0_stream_contexts = 0U;
  std::uint64_t q0_stream_contexts_retired = 0U;
  std::uint64_t q0_stream_max_live_contexts = 0U;
  std::uint64_t q0_stream_kernel_calls = 0U;
  std::uint64_t q0_stream_kernel_lanes = 0U;
  std::uint64_t q0_stream_scalar_lanes = 0U;
  std::uint64_t q0_stream_max_pending = 0U;
  std::uint64_t q0_stream_capacity_flushes = 0U;
  std::uint64_t q0_stream_terminal_flushes = 0U;
  std::uint64_t q0_stream_cross_segment_flushes = 0U;
  std::uint64_t q0_stream_cross_job_flushes = 0U;
  std::uint64_t q0_stream_lanes_cancelled = 0U;
  std::uint64_t q1_rebalance_dispatches = 0U;
  std::uint64_t q1_rebalance_candidates = 0U;
  std::uint64_t r156_batch_dispatches = 0U;
  std::uint64_t r156_rootless_work_identities = 0U;
  std::uint64_t r156_attempted_primes = 0U;
  std::uint64_t r156_attempted_prime_lanes = 0U;
  std::uint64_t r156_accepted_prime_lanes = 0U;
  std::uint64_t r156_member_vector_steps = 0U;
  std::uint64_t r156_member_scalar_steps = 0U;
  std::uint64_t r156_bitmap_marks = 0U;
  std::uint64_t r156_private_bitmap_peak_bytes = 0U;
  std::uint64_t r156_cancelled_work_lanes = 0U;
  std::uint64_t r158_affine_batches = 0U;
  std::uint64_t r158_general_fallback_batches = 0U;
  std::uint64_t r158_affine_schedule_peak_bytes = 0U;
  std::uint64_t r158_wide_step_reductions = 0U;
  std::uint64_t r158_signed_residual_adjustments = 0U;
  std::uint64_t r158_wide_lane_reductions_eliminated = 0U;
  std::uint64_t r158_unique_hit_certificates = 0U;
  std::uint64_t r158_unique_hit_lane_tests = 0U;
  std::uint64_t r158_unique_hits = 0U;
  std::uint64_t r158_progression_calls_avoided = 0U;
  std::uint64_t r158_dense_progression_calls = 0U;
  std::uint64_t r158_historical_progression_calls = 0U;
  std::uint64_t r158_general_fallback_historical_calls = 0U;
  std::uint64_t r167_grid_dispatches = 0U;
  std::uint64_t r167_offset_lanes = 0U;
  std::uint64_t r167_jobs_per_offset = 0U;
  std::uint64_t r167_total_work_lanes = 0U;
  std::uint64_t r167_quotient_grid_batches = 0U;
  std::uint64_t r167_r164_fallback_batches = 0U;
  std::uint64_t r167_r157_fallback_batches = 0U;
  std::uint64_t r167_anchor_base_reductions_avoided = 0U;
  std::uint64_t r167_quotient_reductions = 0U;
  std::uint64_t r167_anchor_base_input_words_avoided = 0U;
  std::uint64_t r167_quotient_input_words = 0U;
  std::uint64_t r167_schedule_quotient_words = 0U;
  std::uint64_t r167_schedule_anchor_base_words = 0U;
  std::uint64_t q1_rebalance_worker_wakeups = 0U;
  std::uint64_t q1_rebalance_inactive_wakeups = 0U;
};

void discard_sieve_macro_tail(RuntimeStats& stats,
                              std::uint64_t macro_count,
                              std::uint64_t committed_in_macro) {
  if (committed_in_macro > macro_count)
    throw std::logic_error("sieve macro discard exceeds prepared volume");
  stats.sieve_macro_positions_discarded +=
      macro_count - committed_in_macro;
}

struct PrpPhaseDiagnostics {
  double q0_batch_prepare_worker_ms = 0.0;
  double q0_batch_fermat_worker_ms = 0.0;
  double q1plus_worker_ms = 0.0;
  double exact_worker_ms = 0.0;
  double strict_extension_prp_worker_ms = 0.0;
  double strict_extension_exact_worker_ms = 0.0;
  double scalar_tail_worker_ms = 0.0;
  double worker_total_sum_ms = 0.0;
  double worker_critical_sum_ms = 0.0;
  std::uint64_t q0_batch_calls = 0U;
  std::uint64_t q1plus_candidates = 0U;
  std::uint64_t scalar_tail_candidates = 0U;
};

struct Counts {
  std::uint64_t positions = 0U;
  std::array<std::uint64_t, 8> strict_prefix{};
  std::array<std::uint64_t, 8> prime_count_histogram{};
  std::array<std::uint64_t, 7> member_tested{};
  std::array<std::uint64_t, 7> member_passed{};
  std::uint64_t prp_qualified = 0U;
  std::uint64_t exact_qualified = 0U;
  std::uint64_t exact_rejected = 0U;
  std::uint64_t strict_extension_tested = 0U;
  std::uint64_t strict_extension_prp_qualified = 0U;
  std::uint64_t strict_extension_exact_tested = 0U;
  std::uint64_t strict_extension_exact_qualified = 0U;
  std::uint64_t strict_extension_exact_rejected = 0U;
  std::uint64_t batch_q0_lanes = 0U;
  std::uint64_t batch_q0_passes = 0U;
  std::uint64_t scalar_q0_lanes = 0U;
  std::uint64_t gmp_candidate_materializations = 0U;
  std::uint64_t result_hash = 1469598103934665603ULL;
  std::uint64_t strict_extension_result_hash = 1469598103934665603ULL;
  std::vector<std::uint64_t> first_exact_factors;
  std::vector<VerifiedResultIdentity> first_exact_results;
  std::vector<std::uint64_t> strict_extension_exact_factors;
  std::vector<VerifiedResultIdentity> strict_extension_exact_results;
  PrpPhaseDiagnostics prp_diagnostics;
};

void emit_exact_results(const Config& config, const Counts& counts) {
  if (!config.exact_result_sink) return;
  for (const auto& result : counts.first_exact_results)
    config.exact_result_sink(result);
}

struct Exactness {
  std::uint64_t survivor_samples = 0U;
  std::uint64_t survivor_divisibility_mismatches = 0U;
  std::uint64_t rejected_samples = 0U;
  std::uint64_t rejected_without_divisor = 0U;
  std::uint64_t nonce_roundtrip_mismatches = 0U;
};

struct NonceV1 {
  std::array<std::uint8_t, 32> bytes{};
};

std::string json_escape(const std::string& value) {
  std::ostringstream out;
  for (const unsigned char c : value) {
    switch (c) {
      case '"': out << "\\\""; break;
      case '\\': out << "\\\\"; break;
      case '\n': out << "\\n"; break;
      case '\r': out << "\\r"; break;
      case '\t': out << "\\t"; break;
      default:
        if (c < 0x20U) {
          out << "\\u" << std::hex << std::setw(4) << std::setfill('0')
              << static_cast<unsigned int>(c) << std::dec;
        } else {
          out << static_cast<char>(c);
        }
    }
  }
  return out.str();
}

double elapsed_ms(const Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

std::uint32_t parse_u32(const char* text, const char* name) {
  char* end = nullptr;
  const auto value = std::strtoull(text, &end, 0);
  if (end == text || *end != '\0' ||
      value > std::numeric_limits<std::uint32_t>::max())
    throw std::runtime_error(std::string("invalid ") + name);
  return static_cast<std::uint32_t>(value);
}

std::uint64_t parse_u64(const char* text, const char* name) {
  char* end = nullptr;
  const auto value = std::strtoull(text, &end, 0);
  if (end == text || *end != '\0')
    throw std::runtime_error(std::string("invalid ") + name);
  return static_cast<std::uint64_t>(value);
}

std::vector<std::uint64_t> parse_u64_list(const char* text,
                                          const char* name) {
  std::vector<std::uint64_t> values;
  std::string input(text);
  std::size_t begin = 0U;
  while (begin <= input.size()) {
    const std::size_t end = input.find(',', begin);
    const std::string token = input.substr(
        begin, end == std::string::npos ? std::string::npos : end - begin);
    if (token.empty())
      throw std::runtime_error(std::string("invalid ") + name);
    values.push_back(parse_u64(token.c_str(), name));
    if (end == std::string::npos) break;
    begin = end + 1U;
  }
  return values;
}

double parse_double(const char* text, const char* name) {
  char* end = nullptr;
  const double value = std::strtod(text, &end);
  if (end == text || *end != '\0' || !std::isfinite(value))
    throw std::runtime_error(std::string("invalid ") + name);
  return value;
}

Config parse_config(int argc, char** argv) {
  Config config;
  for (int i = 1; i < argc; ++i) {
    const std::string arg(argv[i]);
    const auto need = [&](const char* name) -> const char* {
      if (++i >= argc) throw std::runtime_error(std::string("missing value for ") + name);
      return argv[i];
    };
    if (arg == "--self-test") config.self_test = true;
    else if (arg == "--prp-phase-timing") config.prp_phase_timing = true;
    else if (arg == "--engine") {
      const std::string value(need("--engine"));
      if (value == "reference") config.engine = Engine::reference;
      else if (value == "partitioned") config.engine = Engine::partitioned;
      else throw std::runtime_error("engine must be reference or partitioned");
    } else if (arg == "--prp") {
      const std::string value(need("--prp"));
      if (value == "fermat2") config.prp = Prp::fermat2;
      else if (value == "euler-jacobi2") config.prp = Prp::euler_jacobi2;
      else throw std::runtime_error("prp must be fermat2 or euler-jacobi2");
    } else if (arg == "--tuple-policy") {
      const std::string value(need("--tuple-policy"));
      if (value == "strict") config.tuple_policy = TuplePolicy::strict_prefix;
      else if (value == "min5") config.tuple_policy = TuplePolicy::riecoin_v1_min5;
      else throw std::runtime_error("tuple policy must be strict or min5");
    } else if (arg == "--worker-runtime") {
      const std::string value(need("--worker-runtime"));
      if (value == "ephemeral")
        config.worker_runtime = WorkerRuntime::ephemeral;
      else if (value == "persistent")
        config.worker_runtime = WorkerRuntime::persistent;
      else
        throw std::runtime_error(
            "worker runtime must be ephemeral or persistent");
    } else if (arg == "--prp-scratch") {
      const std::string value(need("--prp-scratch"));
      if (value == "fresh")
        config.prp_scratch = PrpScratchMode::fresh;
      else if (value == "persistent")
        config.prp_scratch = PrpScratchMode::persistent;
      else
        throw std::runtime_error("PRP scratch must be fresh or persistent");
    } else if (arg == "--root-fill") {
      const std::string value(need("--root-fill"));
      if (value == "scalar")
        config.root_fill = RootFillMode::scalar;
      else if (value == "pooled")
        config.root_fill = RootFillMode::pooled;
      else
        throw std::runtime_error("root fill must be scalar or pooled");
    } else if (arg == "--root-transition") {
      const std::string value(need("--root-transition"));
      if (value == "recompute")
        config.root_transition = RootTransition::recompute;
      else if (value == "recurrence")
        config.root_transition = RootTransition::recurrence;
      else
          throw std::runtime_error(
            "root transition must be recompute or recurrence");
    } else if (arg == "--root-representation") {
      const std::string value(need("--root-representation"));
      if (value == "dense7")
        config.root_representation = RootRepresentation::dense7;
      else if (value == "seed-inverse")
        config.root_representation = RootRepresentation::seed_inverse;
      else
        throw std::runtime_error(
            "root representation must be dense7 or seed-inverse");
    } else if (arg == "--root-mark-mode") {
      const std::string value(need("--root-mark-mode"));
      if (value == "batched")
        config.root_mark_mode = RootMarkMode::batched;
      else if (value == "fused")
        config.root_mark_mode = RootMarkMode::fused;
      else
        throw std::runtime_error(
            "root mark mode must be batched or fused");
    } else if (arg == "--root-work-batch") {
      const std::string value(need("--root-work-batch"));
      if (value == "off")
        config.root_work_batch = RootWorkBatchMode::off;
      else if (value == "r156-prime-major")
        config.root_work_batch = RootWorkBatchMode::r156_prime_major;
      else
        throw std::runtime_error(
            "root work batch must be off or r156-prime-major");
    } else if (arg == "--sieve-runtime") {
      const std::string value(need("--sieve-runtime"));
      if (value == "ephemeral")
        config.sieve_runtime = SieveRuntime::ephemeral;
      else if (value == "persistent")
        config.sieve_runtime = SieveRuntime::persistent;
      else
        throw std::runtime_error(
            "sieve runtime must be ephemeral or persistent");
    } else if (arg == "--pipeline") {
      const std::string value(need("--pipeline"));
      if (value == "bulk") config.pipeline = PipelineMode::bulk;
      else if (value == "slot1") config.pipeline = PipelineMode::slot1;
      else if (value == "slot2") config.pipeline = PipelineMode::slot2;
      else throw std::runtime_error("pipeline must be bulk, slot1, or slot2");
    } else if (arg == "--fermat-backend") {
      const std::string value(need("--fermat-backend"));
      if (value == "scalar") config.fermat_backend = FermatBackend::gmp_scalar;
      else if (value == "rieminer2507-batch")
        config.fermat_backend = FermatBackend::rieminer2507_batch;
      else if (value == "rieminer2507-global-batch")
        config.fermat_backend = FermatBackend::rieminer2507_global_batch;
      else if (value == "rieminer2507-direct-batch")
        config.fermat_backend = FermatBackend::rieminer2507_direct_batch;
      else if (value == "rieminer2507-auto-batch")
        config.fermat_backend = FermatBackend::rieminer2507_auto_batch;
      else if (value == "rieminer2507-stream-batch")
        config.fermat_backend = FermatBackend::rieminer2507_stream_batch;
      else if (value == "rieminer2507-stream-rebalance")
        config.fermat_backend = FermatBackend::rieminer2507_stream_rebalance;
      else throw std::runtime_error(
          "fermat backend must be scalar, rieminer2507-batch, or "
          "rieminer2507-global-batch, rieminer2507-direct-batch, "
          "rieminer2507-auto-batch, or "
          "rieminer2507-stream-batch, or rieminer2507-stream-rebalance");
    } else if (arg == "--prime-plan-cache-mode") {
      const std::string value(need("--prime-plan-cache-mode"));
      if (value == "generate")
        config.prime_plan_cache_mode = PrimePlanCacheMode::generate;
      else if (value == "read")
        config.prime_plan_cache_mode = PrimePlanCacheMode::read;
      else if (value == "build")
        config.prime_plan_cache_mode = PrimePlanCacheMode::build;
      else
        throw std::runtime_error(
            "prime plan cache mode must be generate, read, or build");
    } else if (arg == "--prime-plan-cache-read-storage") {
      const std::string value(need("--prime-plan-cache-read-storage"));
      if (value == "copy")
        config.prime_plan_read_storage = PrimePlanReadStorage::copy;
      else if (value == "mapped")
        config.prime_plan_read_storage = PrimePlanReadStorage::mapped;
      else
        throw std::runtime_error(
            "prime plan read storage must be copy or mapped");
    } else if (arg == "--difficulty") config.difficulty = parse_double(need("--difficulty"), "difficulty");
    else if (arg == "--pattern") config.pattern = parse_u32(need("--pattern"), "pattern");
    else if (arg == "--prime-limit") config.prime_limit = parse_u32(need("--prime-limit"), "prime limit");
    else if (arg == "--sieve-bits") config.sieve_bits = parse_u32(need("--sieve-bits"), "sieve bits");
    else if (arg == "--sieve-iterations") config.sieve_iterations = parse_u32(need("--sieve-iterations"), "sieve iterations");
    else if (arg == "--sieve-macro-segments")
      config.sieve_macro_segments = parse_u32(
          need("--sieve-macro-segments"), "sieve macro segments");
    else if (arg == "--threads") config.threads = parse_u32(need("--threads"), "threads");
    else if (arg == "--pipeline-producer-threads")
      config.pipeline_producer_threads = parse_u32(
          need("--pipeline-producer-threads"), "pipeline producer threads");
    else if (arg == "--height") config.height = parse_u32(need("--height"), "height");
    else if (arg == "--request-start") config.request_start = parse_u32(need("--request-start"), "request start");
    else if (arg == "--max-jobs") config.max_jobs = parse_u32(need("--max-jobs"), "max jobs");
    else if (arg == "--exact-rounds") config.exact_rounds = parse_u32(need("--exact-rounds"), "exact rounds");
    else if (arg == "--oracle-samples") config.oracle_samples = parse_u32(need("--oracle-samples"), "oracle samples");
    else if (arg == "--strict-extension-offset")
      config.strict_extension_offset = parse_u32(
          need("--strict-extension-offset"), "strict extension offset");
    else if (arg == "--duration-seconds") config.duration_seconds = parse_u32(need("--duration-seconds"), "duration");
    else if (arg == "--initial-target-bits") config.initial_target_bits = parse_u32(need("--initial-target-bits"), "initial target bits");
    else if (arg == "--factor-origin") config.factor_origin = parse_u64(need("--factor-origin"), "factor origin");
    else if (arg == "--factor-count") config.factor_count = parse_u64(need("--factor-count"), "factor count");
    else if (arg == "--primorial-factor-max")
      config.primorial_factor_max = parse_u64(
          need("--primorial-factor-max"), "primorial factor max");
    else if (arg == "--primorial-offset") {
      config.primorial_offset = parse_u64(need("--primorial-offset"), "primorial offset");
      config.primorial_offset_explicit = true;
    }
    else if (arg == "--primorial-offsets") {
      config.primorial_offsets = parse_u64_list(
          need("--primorial-offsets"), "primorial offset list");
      if (config.primorial_offsets.empty())
        throw std::runtime_error("empty primorial offset list");
      config.primorial_offset = config.primorial_offsets.front();
      config.primorial_offset_explicit = true;
    }
    else if (arg == "--affinity-mask") config.affinity_mask = parse_u64(need("--affinity-mask"), "affinity mask");
    else if (arg == "--target-hex") config.target_hex = need("--target-hex");
    else if (arg == "--output-json") config.output_json = need("--output-json");
    else if (arg == "--prime-plan-cache-file")
      config.prime_plan_cache_file = need("--prime-plan-cache-file");
    else if (arg == "--prime-plan-cache-sha256")
      config.prime_plan_cache_sha256 = need("--prime-plan-cache-sha256");
    else if (arg == "--help") {
      std::cout
          << "riecoin-cpu-b231-r155 [--engine reference|partitioned] "
             "[--prp fermat2|euler-jacobi2] [--tuple-policy strict|min5] "
             "[--worker-runtime ephemeral|persistent] "
             "[--prp-scratch fresh|persistent] "
              "[--root-fill scalar|pooled] "
              "[--root-transition recompute|recurrence] "
              "[--root-representation dense7|seed-inverse] "
              "[--root-work-batch off|r156-prime-major] "
              "[--sieve-runtime ephemeral|persistent] "
              "[--pipeline bulk|slot1|slot2] "
              "[--pipeline-producer-threads N] "
             "[--fermat-backend scalar|rieminer2507-batch|"
             "rieminer2507-global-batch|"
             "rieminer2507-direct-batch|rieminer2507-auto-batch|"
             "rieminer2507-stream-batch|"
             "rieminer2507-stream-rebalance] "
             "[--difficulty D] [--prime-limit P] [--sieve-bits B] "
             "[--sieve-iterations I] [--sieve-macro-segments M] "
             "[--threads N] [--duration-seconds S] "
               "[--max-jobs N] [--factor-count N] [--affinity-mask MASK] "
               "[--primorial-factor-max N] "
               "[--primorial-offset N|--primorial-offsets A,B,C] "
              "[--strict-extension-offset N] "
              "[--prime-plan-cache-mode generate|read|build] "
              "[--prime-plan-cache-read-storage copy|mapped] "
              "[--prime-plan-cache-file PATH] "
              "[--prime-plan-cache-sha256 HEX] "
              "[--output-json PATH] [--prp-phase-timing] [--self-test]\n";
      std::exit(0);
    } else {
      throw std::runtime_error("unknown option: " + arg);
    }
  }
  if (config.difficulty < 128.0 || config.pattern > 1U ||
      config.prime_limit < 23U || config.sieve_bits < 5U ||
      config.sieve_bits > 30U || config.sieve_iterations == 0U ||
      config.threads == 0U || config.threads > 64U || config.max_jobs == 0U ||
      config.exact_rounds == 0U || config.exact_rounds > 128U)
    throw std::runtime_error("invalid bounded CPU geometry");
  if (config.fermat_backend != FermatBackend::gmp_scalar &&
      config.prp != Prp::fermat2)
    throw std::runtime_error("rieMiner batch backend requires fermat2 PRP");
  if (config.strict_extension_offset != 0U &&
      (config.tuple_policy != TuplePolicy::strict_prefix ||
       config.prp != Prp::fermat2 ||
       config.strict_extension_offset <= kPatterns[config.pattern].back() ||
       (config.strict_extension_offset & 1U) != 0U))
    throw std::runtime_error(
        "strict extension requires strict Fermat and an even offset beyond "
        "the seven-member pattern");
  if ((config.fermat_backend == FermatBackend::rieminer2507_auto_batch ||
       config.fermat_backend == FermatBackend::rieminer2507_stream_batch ||
       config.fermat_backend ==
           FermatBackend::rieminer2507_stream_rebalance) &&
      (config.pipeline != PipelineMode::bulk ||
       config.worker_runtime != WorkerRuntime::persistent ||
       config.prp_scratch != PrpScratchMode::persistent ||
       (config.tuple_policy != TuplePolicy::strict_prefix &&
        !(config.min5_tail_current_population &&
          config.tuple_policy == TuplePolicy::riecoin_v1_min5))))
    throw std::runtime_error(
        "stream batch requires bulk, persistent workers/scratch, and strict "
        "tuple policy");
  if (config.root_fill == RootFillMode::pooled &&
      config.worker_runtime != WorkerRuntime::persistent)
    throw std::runtime_error("pooled root fill requires persistent worker runtime");
  if (config.root_representation == RootRepresentation::seed_inverse) {
    const auto& offsets = kPatterns[config.pattern];
    if (offsets.front() != 0U)
      throw std::runtime_error(
          "seed-inverse requires a zero first pattern offset");
    for (std::size_t member = 1U; member < offsets.size(); ++member) {
      const std::uint32_t gap = offsets[member] - offsets[member - 1U];
      if (offsets[member] < offsets[member - 1U] ||
          (gap != 2U && gap != 4U && gap != 6U))
        throw std::runtime_error(
            "seed-inverse requires ordered pattern gaps 2, 4, or 6");
    }
  }
  if (config.root_mark_mode == RootMarkMode::fused &&
      config.root_representation != RootRepresentation::seed_inverse)
    throw std::runtime_error(
        "fused root marking requires seed-inverse representation");
  if (config.sieve_runtime == SieveRuntime::persistent &&
      (config.worker_runtime != WorkerRuntime::persistent ||
       config.engine != Engine::partitioned))
    throw std::runtime_error(
         "persistent sieve requires persistent worker runtime and partitioned engine");
  if (config.sieve_macro_segments > 1U &&
      (config.pipeline != PipelineMode::bulk ||
       config.worker_runtime != WorkerRuntime::persistent ||
       config.sieve_runtime != SieveRuntime::persistent ||
       config.engine != Engine::partitioned))
    throw std::runtime_error(
        "sieve macro segments above one require bulk, persistent pooled "
        "partitioned sieve runtime");
  if (config.pipeline != PipelineMode::bulk) {
    if (config.worker_runtime != WorkerRuntime::persistent ||
        config.prp_scratch != PrpScratchMode::persistent ||
        config.root_fill != RootFillMode::pooled ||
        config.sieve_runtime != SieveRuntime::persistent ||
        config.engine != Engine::partitioned)
      throw std::runtime_error(
          "slot pipeline requires persistent runtime/scratch/sieve, pooled "
          "roots, and partitioned engine");
    if (config.duration_seconds != 0U)
      throw std::runtime_error(
          "slot pipeline is fixed-volume only; duration must be zero");
    if (config.threads < 2U || config.pipeline_producer_threads == 0U ||
        config.pipeline_producer_threads >= config.threads)
      throw std::runtime_error(
          "slot pipeline requires 1 <= producer threads < total threads");
  }
  const std::uint64_t segment = 1ULL << config.sieve_bits;
  const std::uint64_t default_count = segment * config.sieve_iterations;
  if (config.factor_count == 0U) config.factor_count = default_count;
  if (config.factor_count == 0U || config.factor_count > (1ULL << 36U) ||
      config.factor_origin > std::numeric_limits<std::uint64_t>::max() - config.factor_count)
    throw std::runtime_error("invalid factor reservation");
  if (config.primorial_factor_max == 0U)
    config.primorial_factor_max = config.factor_count;
  if (config.primorial_factor_max > (1ULL << 36U))
    throw std::runtime_error("invalid primorial factor maximum");
  const SieveMacroGeometry macro_geometry = sieve_macro_geometry(config);
  if (config.root_work_batch == RootWorkBatchMode::r156_prime_major) {
#if !RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH
    throw std::runtime_error(
        "r156-prime-major was not enabled in this experimental build");
#else
    if (config.pipeline != PipelineMode::bulk ||
        config.engine != Engine::partitioned ||
        config.worker_runtime != WorkerRuntime::persistent ||
        config.sieve_runtime != SieveRuntime::persistent ||
        (config.tuple_policy != TuplePolicy::strict_prefix &&
         !(config.min5_tail_current_population &&
           config.tuple_policy == TuplePolicy::riecoin_v1_min5)) ||
        config.root_representation != RootRepresentation::seed_inverse ||
        config.root_mark_mode != RootMarkMode::fused ||
        config.duration_seconds != 0U)
      throw std::runtime_error(
          "r156-prime-major requires fixed-volume strict bulk, persistent "
          "partitioned runtime, seed-inverse, and fused marking");
    if (config.factor_count > macro_geometry.position_capacity)
      throw std::runtime_error(
          "r156-prime-major requires one macro volume per work");
    const std::uint64_t word_count =
        (config.factor_count + 63U) / 64U;
    const std::uint64_t maximum_private_bytes =
        word_count * sizeof(std::uint64_t) * config.threads *
        riecoin_prime_major_work_batch_r156::kMaxWorkLanes;
    if (maximum_private_bytes > kMaxSieveMacroScratchBytes)
      throw std::runtime_error(
          "r156-prime-major private bitmap cap exceeded");
#endif
  }
  if (config.sieve_macro_segments > 1U &&
      macro_geometry.scratch_bytes > kMaxSieveMacroScratchBytes)
    throw std::runtime_error(
        "sieve macro scratch exceeds the 512 MiB checked cap");
  if (!config.primorial_offset_explicit)
    config.primorial_offset = kDefaultPrimorialOffsets[config.pattern];
  if (config.primorial_offsets.empty())
    config.primorial_offsets.push_back(config.primorial_offset);
  if (config.primorial_offsets.front() != config.primorial_offset)
    throw std::runtime_error("primorial offset scalar/list mismatch");
  if (config.primorial_offsets.size() > 1U) {
#if !RIECOIN_ENABLE_EXPERIMENTAL_R167_OFFSET_GRID
    throw std::runtime_error(
        "multi-offset grid was not enabled in this experimental build");
#else
    if (config.primorial_offsets.size() < 2U ||
        config.primorial_offsets.size() > 4U || config.max_jobs > 12U ||
        config.root_work_batch != RootWorkBatchMode::r156_prime_major ||
        config.pipeline != PipelineMode::bulk ||
        config.worker_runtime != WorkerRuntime::persistent ||
        config.sieve_runtime != SieveRuntime::persistent ||
        config.prp_scratch != PrpScratchMode::persistent ||
        config.prime_plan_cache_mode != PrimePlanCacheMode::read ||
        config.prime_plan_read_storage != PrimePlanReadStorage::mapped ||
        config.duration_seconds != 0U)
      throw std::runtime_error(
          "multi-offset grid requires 2..4 offsets, <=12 jobs/offset, "
          "mapped fixed-volume persistent R156 runtime");
    for (std::size_t index = 0U;
         index < config.primorial_offsets.size(); ++index) {
      if (config.primorial_offsets[index] == 0U ||
          (index != 0U && config.primorial_offsets[index] <=
                              config.primorial_offsets[index - 1U]))
        throw std::runtime_error(
            "multi-offset grid offsets must be nonzero and strictly ordered");
    }
#endif
  }
  if (config.initial_target_bits == 0U) {
    const auto scaled = static_cast<std::uint64_t>(
        std::llround(65536.0 * config.difficulty));
    const auto whole = scaled / 65536ULL;
    if (whole <= 80U) throw std::runtime_error("difficulty too low for benchmark target");
    config.initial_target_bits = static_cast<std::uint32_t>(whole - 80U);
  }
  const bool cache_sha_is_hex =
      config.prime_plan_cache_sha256.size() == 64U &&
      std::all_of(config.prime_plan_cache_sha256.begin(),
                  config.prime_plan_cache_sha256.end(), [](unsigned char c) {
                    return std::isxdigit(c) != 0;
                  });
  if (config.prime_plan_cache_mode == PrimePlanCacheMode::generate) {
    if (!config.prime_plan_cache_file.empty() ||
        !config.prime_plan_cache_sha256.empty())
      throw std::runtime_error(
          "generate prime plan mode does not accept a cache path or digest");
  } else if (config.prime_plan_cache_file.empty()) {
    throw std::runtime_error("prime plan cache mode requires a cache path");
  } else if (config.prime_plan_cache_mode == PrimePlanCacheMode::read &&
             !cache_sha_is_hex) {
    throw std::runtime_error(
        "read prime plan cache mode requires an exact SHA-256 digest");
  } else if (config.prime_plan_cache_mode == PrimePlanCacheMode::build &&
             !config.prime_plan_cache_sha256.empty()) {
    throw std::runtime_error(
        "build prime plan cache mode publishes a new digest; do not supply one");
  }
  if (config.prime_plan_read_storage == PrimePlanReadStorage::mapped) {
    if (config.prime_plan_cache_mode != PrimePlanCacheMode::read)
      throw std::runtime_error("mapped prime plan storage requires read mode");
#if !RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH
    throw std::runtime_error("mapped prime plan storage is not compiled");
#else
    if (config.root_work_batch != RootWorkBatchMode::r156_prime_major)
      throw std::runtime_error(
          "mapped prime plan storage requires r156-prime-major");
#endif
  }
  return config;
}

std::string engine_name(Engine engine) {
  return engine == Engine::reference ? "reference" : "partitioned";
}

std::string prp_name(Prp prp) {
  return prp == Prp::fermat2 ? "fermat2" : "euler_jacobi2";
}

std::string tuple_policy_name(TuplePolicy policy) {
  return policy == TuplePolicy::strict_prefix ? "strict" : "min5";
}

std::string worker_runtime_name(WorkerRuntime runtime) {
  return runtime == WorkerRuntime::ephemeral ? "ephemeral" : "persistent";
}

std::string prp_scratch_name(PrpScratchMode mode) {
  return mode == PrpScratchMode::fresh ? "fresh" : "persistent";
}

std::string root_fill_name(RootFillMode mode) {
  return mode == RootFillMode::scalar ? "scalar" : "pooled";
}

std::string root_transition_name(RootTransition transition) {
  return transition == RootTransition::recompute ? "recompute" : "recurrence";
}

std::string root_representation_name(RootRepresentation representation) {
  return representation == RootRepresentation::dense7
      ? "dense7" : "seed-inverse";
}

std::string root_mark_mode_name(RootMarkMode mode) {
  return mode == RootMarkMode::batched ? "batched" : "fused";
}

std::string root_work_batch_name(RootWorkBatchMode mode) {
  return mode == RootWorkBatchMode::off ? "off" : "r156-prime-major";
}

std::string sieve_runtime_name(SieveRuntime runtime) {
  return runtime == SieveRuntime::ephemeral ? "ephemeral" : "persistent";
}

std::string pipeline_name(PipelineMode mode) {
  switch (mode) {
    case PipelineMode::bulk: return "bulk";
    case PipelineMode::slot1: return "slot1";
    case PipelineMode::slot2: return "slot2";
  }
  throw std::runtime_error("unknown pipeline mode");
}

std::string prime_plan_cache_mode_name(PrimePlanCacheMode mode) {
  switch (mode) {
    case PrimePlanCacheMode::generate: return "generate";
    case PrimePlanCacheMode::read: return "read";
    case PrimePlanCacheMode::build: return "build";
  }
  throw std::logic_error("unknown prime plan cache mode");
}

std::string prime_plan_read_storage_name(PrimePlanReadStorage storage) {
  return storage == PrimePlanReadStorage::copy ? "copy" : "mapped";
}

std::string fermat_backend_name(FermatBackend backend) {
  switch (backend) {
    case FermatBackend::gmp_scalar: return "scalar";
    case FermatBackend::rieminer2507_batch: return "rieminer2507-batch";
    case FermatBackend::rieminer2507_global_batch:
      return "rieminer2507-global-batch";
    case FermatBackend::rieminer2507_direct_batch:
      return "rieminer2507-direct-batch";
    case FermatBackend::rieminer2507_auto_batch:
      return "rieminer2507-auto-batch";
    case FermatBackend::rieminer2507_stream_batch:
      return "rieminer2507-stream-batch";
    case FermatBackend::rieminer2507_stream_rebalance:
      return "rieminer2507-stream-rebalance";
  }
  throw std::runtime_error("unknown Fermat backend");
}

bool cpu_has_avx2() {
#if defined(RIECOIN_TEST_FORCE_NO_AVX2)
  return false;  // Closed CPU-only test build; never enables an absent ISA.
#elif defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
  static const bool available = []() {
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx2") != 0;
  }();
  return available;
#else
  return false;
#endif
}

bool cpu_has_avx512() {
  if (!cpu_has_avx2()) return false;
#if defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
  static const bool available = []() {
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx512f") != 0;
  }();
  return available;
#else
  return false;
#endif
}

const char* cpu_fermat_isa() {
  if(horizon_ifma52_enabled()) return "avx512_ifma52_with_legacy_fallback";
  return !cpu_has_avx2() ? "gmp_scalar" :
      (cpu_has_avx512() ? "avx512" : "avx2");
}

void apply_local_process_policy(const Config& config) {
#ifdef _WIN32
  if (SetPriorityClass(GetCurrentProcess(),
      config.normal_priority ? NORMAL_PRIORITY_CLASS : BELOW_NORMAL_PRIORITY_CLASS) == 0)
    throw std::runtime_error("unable to set requested process priority");
  if (config.affinity_mask != 0U &&
      SetProcessAffinityMask(GetCurrentProcess(),
                             static_cast<DWORD_PTR>(config.affinity_mask)) == 0)
    throw std::runtime_error("unable to set local process affinity");
#else
  (void)config;
#endif
}

double process_cpu_ms() {
#ifdef _WIN32
  FILETIME creation{}, exit{}, kernel{}, user{};
  if (GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user) == 0)
    return 0.0;
  ULARGE_INTEGER k{}, u{};
  k.LowPart = kernel.dwLowDateTime;
  k.HighPart = kernel.dwHighDateTime;
  u.LowPart = user.dwLowDateTime;
  u.HighPart = user.dwHighDateTime;
  return static_cast<double>(k.QuadPart + u.QuadPart) / 10000.0;
#else
  return 0.0;
#endif
}

class CpuWorkerPool {
 public:
  explicit CpuWorkerPool(std::size_t worker_count) {
    if (worker_count == 0U) throw std::invalid_argument("empty CPU worker pool");
    workers_.reserve(worker_count);
    for (std::size_t worker = 0U; worker < worker_count; ++worker)
      workers_.emplace_back([this, worker]() { worker_loop(worker); });
    std::unique_lock<std::mutex> lock(mutex_);
    ready_cv_.wait(lock, [&]() { return ready_workers_ == workers_.size(); });
  }

  CpuWorkerPool(const CpuWorkerPool&) = delete;
  CpuWorkerPool& operator=(const CpuWorkerPool&) = delete;

  ~CpuWorkerPool() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
      ++generation_;
    }
    work_cv_.notify_all();
    for (auto& worker : workers_)
      if (worker.joinable()) worker.join();
  }

  std::size_t size() const noexcept { return workers_.size(); }

  void dispatch(std::size_t active_workers,
                std::function<void(std::size_t)> task) {
    if (active_workers == 0U || active_workers > workers_.size())
      throw std::invalid_argument("invalid CPU worker pool dispatch width");
    std::unique_lock<std::mutex> lock(mutex_);
    if (dispatch_in_flight_)
      throw std::logic_error("overlapping CPU worker pool dispatch");
    dispatch_in_flight_ = true;
    active_workers_ = active_workers;
    completed_workers_ = 0U;
    failure_ = nullptr;
    task_ = std::move(task);
    ++generation_;
    work_cv_.notify_all();
    done_cv_.wait(lock,
                  [&]() { return completed_workers_ == workers_.size(); });
    task_ = {};
    dispatch_in_flight_ = false;
    const std::exception_ptr failure = failure_;
    lock.unlock();
    if (failure) std::rethrow_exception(failure);
  }

 private:
  void worker_loop(std::size_t worker_index) {
    std::uint64_t observed_generation = 0U;
    std::unique_lock<std::mutex> lock(mutex_);
    ++ready_workers_;
    ready_cv_.notify_one();
    while (true) {
      work_cv_.wait(lock, [&]() {
        return stopping_ || generation_ != observed_generation;
      });
      if (stopping_) return;
      observed_generation = generation_;
      const bool active = worker_index < active_workers_;
      lock.unlock();
      if (active) {
        try {
          task_(worker_index);
        } catch (...) {
          std::lock_guard<std::mutex> failure_lock(mutex_);
          if (!failure_) failure_ = std::current_exception();
        }
      }
      lock.lock();
      ++completed_workers_;
      if (completed_workers_ == workers_.size()) done_cv_.notify_one();
    }
  }

  std::mutex mutex_;
  std::condition_variable work_cv_;
  std::condition_variable done_cv_;
  std::condition_variable ready_cv_;
  std::vector<std::thread> workers_;
  std::function<void(std::size_t)> task_;
  std::exception_ptr failure_;
  std::uint64_t generation_ = 0U;
  std::size_t ready_workers_ = 0U;
  std::size_t active_workers_ = 0U;
  std::size_t completed_workers_ = 0U;
  bool dispatch_in_flight_ = false;
  bool stopping_ = false;
};

mpz_class mpz_from_u64(std::uint64_t value) {
  mpz_class result;
  mpz_import(result.get_mpz_t(), 1U, -1, sizeof(value), 0, 0, &value);
  return result;
}

constexpr std::size_t kFermatBatchSize = 64U;
std::size_t q0_queue_capacity(const Config& config, std::size_t workers) {
  const auto wave = workers * kFermatBatchSize;
  return config.dynamic_q0_queue ? (std::max)(std::size_t(16384), wave) : wave;
}
constexpr std::size_t kFermatMaxWords = 64U;
constexpr std::size_t kFermatMinBits = 5U * 32U + 1U;
constexpr std::size_t kFermatMaxBits = kFermatMaxWords * 32U;
using FermatWords = std::array<std::uint32_t, kFermatMaxWords>;

class DirectCandidateBuilder {
 public:
  DirectCandidateBuilder(const mpz_class& base, const mpz_class& primorial) {
    base_size_ = import(base, base_words_);
    primorial_size_ = import(primorial, primorial_words_);
    supported_ = base_size_ != 0U && primorial_size_ != 0U;
  }

  bool supported() const { return supported_; }

  std::size_t build(std::uint64_t factor, std::uint32_t member_offset,
                    FermatWords& output) const {
    if (!supported_) return 0U;
    output.fill(0U);
    const std::uint64_t factor_low = factor & 0xffffffffULL;
    const std::uint64_t factor_high = factor >> 32U;
    unsigned __int128 carry = 0U;
    for (std::size_t word = 0U; word < kFermatMaxWords; ++word) {
      unsigned __int128 accumulator = carry;
      if (word < base_size_) accumulator += base_words_[word];
      if (word < primorial_size_)
        accumulator += static_cast<unsigned __int128>(primorial_words_[word]) *
                       factor_low;
      if (word != 0U && word - 1U < primorial_size_)
        accumulator += static_cast<unsigned __int128>(
                           primorial_words_[word - 1U]) * factor_high;
      output[word] = static_cast<std::uint32_t>(accumulator);
      carry = accumulator >> 32U;
    }
    unsigned __int128 overflow = carry;
    if (primorial_size_ == kFermatMaxWords)
      overflow += static_cast<unsigned __int128>(primorial_words_.back()) *
                  factor_high;
    if (overflow != 0U) return 0U;

    std::uint64_t offset_carry = member_offset;
    for (std::size_t word = 0U;
         word < kFermatMaxWords && offset_carry != 0U; ++word) {
      const std::uint64_t sum = output[word] + offset_carry;
      output[word] = static_cast<std::uint32_t>(sum);
      offset_carry = sum >> 32U;
    }
    if (offset_carry != 0U) return 0U;
    std::size_t size = kFermatMaxWords;
    while (size != 0U && output[size - 1U] == 0U) --size;
    return size;
  }

  std::size_t advance(std::uint32_t factor_delta,
                      FermatWords& in_out) const {
    if (!supported_) return 0U;
    std::uint64_t carry = 0U;
    for (std::size_t word = 0U; word < kFermatMaxWords; ++word) {
      const std::uint64_t product = word < primorial_size_
          ? static_cast<std::uint64_t>(primorial_words_[word]) * factor_delta
          : 0U;
      const std::uint64_t low_sum = (product & 0xffffffffULL) +
          static_cast<std::uint64_t>(in_out[word]) + carry;
      in_out[word] = static_cast<std::uint32_t>(low_sum);
      carry = (product >> 32U) + (low_sum >> 32U);
    }
    if (carry != 0U) return 0U;
    std::size_t size = kFermatMaxWords;
    while (size != 0U && in_out[size - 1U] == 0U) --size;
    return size;
  }

 private:
  static std::size_t import(const mpz_class& value, FermatWords& output) {
    output.fill(0U);
    if (value <= 0) return 0U;
    const std::size_t required =
        (mpz_sizeinbase(value.get_mpz_t(), 2) + 31U) / 32U;
    if (required > output.size()) return 0U;
    std::size_t written = 0U;
    mpz_export(output.data(), &written, -1, sizeof(std::uint32_t), 0, 0,
               value.get_mpz_t());
    return written;
  }

  FermatWords base_words_{};
  FermatWords primorial_words_{};
  std::size_t base_size_ = 0U;
  std::size_t primorial_size_ = 0U;
  bool supported_ = false;
};

struct CpuRootPlan {
  std::vector<std::uint32_t> primes;
  std::vector<std::uint32_t> primorial_inverses;
};

constexpr std::size_t root_words_per_prime(
    RootRepresentation representation) noexcept {
  return representation == RootRepresentation::dense7
      ? kPatterns.front().size() : 1U;
}

template <typename T>
std::uint64_t vector_capacity_bytes(const std::vector<T>& values) {
  if (values.capacity() >
      std::numeric_limits<std::uint64_t>::max() / sizeof(T))
    throw std::overflow_error("vector capacity byte count overflow");
  return static_cast<std::uint64_t>(values.capacity()) * sizeof(T);
}

std::uint64_t checked_add_bytes(std::uint64_t left, std::uint64_t right) {
  if (right > std::numeric_limits<std::uint64_t>::max() - left)
    throw std::overflow_error("root storage byte count overflow");
  return left + right;
}

CpuRootPlan build_cpu_root_plan(const std::vector<std::uint32_t>& all_primes,
                                std::size_t first_prime,
                                mpz_srcptr primorial) {
  if (first_prime > all_primes.size() || mpz_sgn(primorial) <= 0)
    throw std::invalid_argument("invalid CPU root plan geometry");
  CpuRootPlan plan;
  plan.primes.assign(all_primes.begin() +
                         static_cast<std::ptrdiff_t>(first_prime),
                     all_primes.end());
  plan.primorial_inverses.resize(plan.primes.size());
  for (std::size_t index = 0U; index < plan.primes.size(); ++index) {
    const std::uint32_t prime = plan.primes[index];
    plan.primorial_inverses[index] =
        riecoin_prime_root_precompute::inverse_mod(
            static_cast<std::uint32_t>(mpz_fdiv_ui(primorial, prime)), prime);
  }
  return plan;
}

struct PrimePlanReceipt {
  std::string source = "generated";
  std::string read_storage = "owned_split_vectors";
  std::string cache_sha256;
  std::uint64_t cache_file_bytes = 0U;
  std::uint64_t cache_payload_bytes = 0U;
  std::uint64_t prime_records = 0U;
  std::uint64_t root_plan_records = 0U;
  std::uint64_t inverse_equations_checked = 0U;
  std::uint64_t generated_prime_table_peak_bytes = 0U;
  std::uint64_t primorial_prefix_bytes = 0U;
  std::uint64_t root_plan_private_bytes = 0U;
  std::uint64_t steady_private_plan_bytes = 0U;
  std::uint64_t acquisition_peak_private_bytes = 0U;
  std::uint64_t mapped_file_bytes = 0U;
  std::uint64_t mapped_suffix_bytes = 0U;
  std::uint64_t decoded_private_bytes_avoided = 0U;
  std::uint64_t zero_decode_write_bytes_avoided = 0U;
  bool cache_hit = false;
  bool cache_published = false;
  bool deep_inverse_verification = false;
  bool fallback_used = false;
  bool mapping_sha_verified = false;
  bool mapping_post_use_sha_verified = false;
};

struct PrimePlanBundle {
  CpuRootPlan root_plan;
  std::uint32_t primorial_number = 0U;
  mpz_class primorial;
  PrimePlanReceipt receipt;
};

void fill_cpu_roots(const CpuRootPlan& plan, mpz_srcptr base,
                    const std::array<std::uint32_t, 7>& offsets,
                    std::vector<std::uint32_t>& first_factors,
                    CpuWorkerPool* worker_pool = nullptr,
                    RuntimeStats* runtime_stats = nullptr,
                    RootRepresentation representation =
                        RootRepresentation::dense7) {
  const std::size_t words_per_prime =
      root_words_per_prime(representation);
  if (plan.primes.size() > first_factors.max_size() / words_per_prime)
    throw std::length_error("CPU root table size overflow");
  const std::size_t required_words = plan.primes.size() * words_per_prime;
  if (runtime_stats != nullptr &&
      first_factors.capacity() < required_words)
    ++runtime_stats->root_factor_reallocations;
  first_factors.resize(required_words);
  std::array<std::uint32_t, 6> steps{};
  bool small_even_gaps = offsets.front() == 0U;
  for (std::size_t member = 1U; member < offsets.size(); ++member) {
    const std::uint32_t gap = offsets[member] - offsets[member - 1U];
    const bool supported = offsets[member] >= offsets[member - 1U] &&
                           (gap == 2U || gap == 4U || gap == 6U);
    small_even_gaps = small_even_gaps && supported;
    if (supported) steps[member - 1U] = gap / 2U - 1U;
  }
  const std::size_t active_workers = worker_pool == nullptr
      ? 1U : (std::min)(worker_pool->size(), plan.primes.size());
  const auto fill_shard = [&](std::size_t worker) {
    const std::size_t begin = plan.primes.size() * worker / active_workers;
    const std::size_t end =
        plan.primes.size() * (worker + 1U) / active_workers;
    for (std::size_t index = begin; index < end; ++index) {
    const std::uint32_t prime = plan.primes[index];
    const std::uint32_t inverse = plan.primorial_inverses[index];
    const std::uint32_t base_mod =
        static_cast<std::uint32_t>(mpz_fdiv_ui(base, prime));
    const std::uint32_t negative = base_mod == 0U ? 0U : prime - base_mod;
    const std::uint32_t seed = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(negative) * inverse) % prime);
    if (representation == RootRepresentation::seed_inverse) {
      first_factors[index] = seed;
      continue;
    }
    std::uint32_t* roots =
        first_factors.data() + index * offsets.size();
    if (!small_even_gaps) {
      for (std::size_t member = 0U; member < offsets.size(); ++member) {
        const std::uint32_t residue = static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(base_mod) + offsets[member]) % prime);
        const std::uint32_t member_negative =
            residue == 0U ? 0U : prime - residue;
        roots[member] = static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(member_negative) * inverse) % prime);
      }
      continue;
    }
    std::uint32_t current = seed;
    const std::uint32_t twice_inverse =
        riecoin_prime_root_precompute::add_mod(inverse, inverse, prime);
    const std::uint32_t step2 =
        twice_inverse == 0U ? 0U : prime - twice_inverse;
    const std::uint32_t step4 =
        riecoin_prime_root_precompute::add_mod(step2, step2, prime);
    const std::array<std::uint32_t, 3> delta{{
        step2, step4,
        riecoin_prime_root_precompute::add_mod(step2, step4, prime)}};
    roots[0] = current;
    for (std::size_t member = 1U; member < offsets.size(); ++member) {
      current = riecoin_prime_root_precompute::add_mod(
          current, delta[steps[member - 1U]], prime);
      roots[member] = current;
    }
    }
  };
  if (worker_pool == nullptr) {
    fill_shard(0U);
  } else {
    if (runtime_stats != nullptr) {
      ++runtime_stats->root_pool_dispatches;
      runtime_stats->root_pool_worker_wakeups += worker_pool->size();
    }
    worker_pool->dispatch(active_workers, fill_shard);
  }
}

void advance_cpu_roots(const CpuRootPlan& plan, mpz_srcptr previous_base,
                       mpz_srcptr next_base, mpz_srcptr primorial,
                       std::vector<std::uint32_t>& first_factors,
                       CpuWorkerPool* worker_pool = nullptr,
                       RuntimeStats* runtime_stats = nullptr,
                       RootRepresentation representation =
                           RootRepresentation::dense7) {
  const std::size_t words_per_prime =
      root_words_per_prime(representation);
  if (first_factors.size() != plan.primes.size() * words_per_prime)
    throw std::invalid_argument("CPU root recurrence geometry mismatch");
  mpz_class delta;
  mpz_sub(delta.get_mpz_t(), next_base, previous_base);
  if (mpz_divisible_p(delta.get_mpz_t(), primorial) == 0)
    throw std::runtime_error(
        "CPU root recurrence requires primorial-aligned base delta");
  mpz_class factor_delta;
  mpz_divexact(factor_delta.get_mpz_t(), delta.get_mpz_t(), primorial);
  const bool negative = mpz_sgn(factor_delta.get_mpz_t()) < 0;
  if (negative) mpz_neg(factor_delta.get_mpz_t(), factor_delta.get_mpz_t());
  const std::size_t capacity = mpz_sgn(factor_delta.get_mpz_t()) == 0
      ? 0U
      : (mpz_sizeinbase(factor_delta.get_mpz_t(), 2) + 31U) / 32U;
  std::vector<std::uint32_t> words(capacity);
  std::size_t word_count = 0U;
  if (capacity != 0U)
    mpz_export(words.data(), &word_count, -1, sizeof(std::uint32_t), 0, 0,
               factor_delta.get_mpz_t());
  words.resize(word_count);

  const std::size_t active_workers = worker_pool == nullptr
      ? 1U : (std::min)(worker_pool->size(), plan.primes.size());
  const auto update_shard = [&](std::size_t worker) {
    const std::size_t begin = plan.primes.size() * worker / active_workers;
    const std::size_t end =
        plan.primes.size() * (worker + 1U) / active_workers;
    for (std::size_t index = begin; index < end; ++index) {
      const std::uint32_t prime = plan.primes[index];
      std::uint64_t residue = 0U;
      for (std::size_t word = words.size(); word != 0U; --word)
        residue = ((residue << 32U) + words[word - 1U]) % prime;
      const std::uint32_t shift = static_cast<std::uint32_t>(residue);
      std::uint32_t* roots =
          first_factors.data() + index * words_per_prime;
      for (std::size_t member = 0U; member < words_per_prime;
           ++member) {
        if (negative) {
          const std::uint64_t sum =
              static_cast<std::uint64_t>(roots[member]) + shift;
          roots[member] = static_cast<std::uint32_t>(
              sum >= prime ? sum - prime : sum);
        } else {
          roots[member] = roots[member] >= shift
              ? roots[member] - shift
              : static_cast<std::uint32_t>(
                    static_cast<std::uint64_t>(roots[member]) + prime - shift);
        }
      }
    }
  };
  if (runtime_stats != nullptr) {
    ++runtime_stats->root_recurrence_updates;
    runtime_stats->root_recurrence_limb_words += words.size();
    if (plan.primes.size() >
        std::numeric_limits<std::uint64_t>::max() / words_per_prime)
      throw std::overflow_error("root recurrence word count overflow");
    runtime_stats->root_recurrence_factor_words_updated +=
        static_cast<std::uint64_t>(plan.primes.size()) * words_per_prime;
  }
  if (worker_pool == nullptr) {
    update_shard(0U);
  } else {
    if (runtime_stats != nullptr) {
      ++runtime_stats->root_pool_dispatches;
      runtime_stats->root_pool_worker_wakeups += worker_pool->size();
    }
    worker_pool->dispatch(active_workers, update_shard);
  }
}

std::string mpz_hex(const mpz_class& value) {
  return value.get_str(16);
}

mpz_class benchmark_target(double difficulty, std::uint32_t height,
                           std::uint32_t request) {
  const auto scaled = static_cast<std::uint64_t>(std::llround(65536.0 * difficulty));
  const auto whole = scaled / 65536ULL;
  if (whole < 80ULL) throw std::runtime_error("benchmark target difficulty underflow");
  const double fraction = static_cast<double>(scaled % 65536ULL) / 65536.0;
  const auto leading_wide = static_cast<std::uint64_t>(
      std::llround(std::pow(2.0, 16.0 + fraction)) - 65536LL);
  const auto leading = static_cast<std::uint16_t>(leading_wide);
  mpz_class target = 1;
  target <<= 16U;
  target += leading;
  target <<= 32U;
  target += height;
  target <<= 32U;
  target += request;
  target <<= static_cast<mp_bitcnt_t>(whole - 80ULL);
  return target;
}

std::uint32_t derive_primorial_number(
    const std::vector<std::uint32_t>& primes, std::uint32_t initial_target_bits,
    std::uint64_t factor_max) {
  mpz_class limit = 1;
  limit <<= initial_target_bits;
  limit -= 1;
  limit /= mpz_from_u64(factor_max);
  mpz_class primorial = 1;
  for (std::size_t i = 0U; i < primes.size(); ++i) {
    const mpz_class next = primorial * primes[i];
    if (next >= limit) {
      if (i == 0U) throw std::runtime_error("empty derived primorial");
      return static_cast<std::uint32_t>(i);
    }
    primorial = next;
  }
  throw std::runtime_error("prime table does not cover derived primorial");
}

mpz_class primorial_for(const std::vector<std::uint32_t>& primes,
                        std::uint32_t number) {
  if (number > primes.size()) throw std::runtime_error("primorial beyond prime table");
  mpz_class result = 1;
  for (std::uint32_t i = 0U; i < number; ++i) result *= primes[i];
  return result;
}

#ifdef _WIN32
void require_bcrypt(NTSTATUS status, const char* operation) {
  if (!BCRYPT_SUCCESS(status))
    throw std::runtime_error(std::string("SHA-256 ") + operation + " failed");
}
#endif

class Sha256Stream {
 public:
  Sha256Stream() {
#ifdef _WIN32
    require_bcrypt(BCryptOpenAlgorithmProvider(
                       &algorithm_, BCRYPT_SHA256_ALGORITHM, nullptr, 0U),
                   "provider open");
    ULONG copied = 0U;
    ULONG object_bytes = 0U;
    ULONG digest_bytes = 0U;
    try {
      require_bcrypt(BCryptGetProperty(
                         algorithm_, BCRYPT_OBJECT_LENGTH,
                         reinterpret_cast<PUCHAR>(&object_bytes),
                         sizeof(object_bytes), &copied, 0U),
                     "object length query");
      if (copied != sizeof(object_bytes) || object_bytes == 0U)
        throw std::runtime_error("invalid SHA-256 object length");
      require_bcrypt(BCryptGetProperty(
                         algorithm_, BCRYPT_HASH_LENGTH,
                         reinterpret_cast<PUCHAR>(&digest_bytes),
                         sizeof(digest_bytes), &copied, 0U),
                     "digest length query");
      if (copied != sizeof(digest_bytes) || digest_bytes != 32U)
        throw std::runtime_error("invalid SHA-256 digest length");
      object_.resize(object_bytes);
      require_bcrypt(BCryptCreateHash(algorithm_, &hash_, object_.data(),
                                      object_bytes, nullptr, 0U, 0U),
                     "hash create");
    } catch (...) {
      BCryptCloseAlgorithmProvider(algorithm_, 0U);
      algorithm_ = nullptr;
      throw;
    }
#else
    context_ = EVP_MD_CTX_new();
    if (context_ == nullptr) throw std::runtime_error("SHA-256 allocation failed");
    if (EVP_DigestInit_ex(context_, EVP_sha256(), nullptr) != 1) {
      EVP_MD_CTX_free(context_);
      context_ = nullptr;
      throw std::runtime_error("SHA-256 initialization failed");
    }
#endif
  }

  Sha256Stream(const Sha256Stream&) = delete;
  Sha256Stream& operator=(const Sha256Stream&) = delete;

  ~Sha256Stream() {
#ifdef _WIN32
    if (hash_ != nullptr) BCryptDestroyHash(hash_);
    if (algorithm_ != nullptr) BCryptCloseAlgorithmProvider(algorithm_, 0U);
#else
    EVP_MD_CTX_free(context_);
#endif
  }

  void update(const std::uint8_t* data, std::size_t size) {
    if (finished_) throw std::logic_error("SHA-256 update after finish");
#ifdef _WIN32
    while (size != 0U) {
      const ULONG chunk = static_cast<ULONG>((std::min<std::size_t>)(
          size, std::numeric_limits<ULONG>::max()));
      require_bcrypt(BCryptHashData(
                         hash_, const_cast<std::uint8_t*>(data), chunk, 0U),
                     "update");
      data += chunk;
      size -= chunk;
    }
#else
    if (EVP_DigestUpdate(context_, data, size) != 1)
      throw std::runtime_error("SHA-256 update failed");
#endif
  }

  std::array<std::uint8_t, 32> finish() {
    if (finished_) throw std::logic_error("SHA-256 finished twice");
    std::array<std::uint8_t, 32> digest{};
#ifdef _WIN32
    require_bcrypt(BCryptFinishHash(hash_, digest.data(),
                                    static_cast<ULONG>(digest.size()), 0U),
                   "finish");
#else
    unsigned int digest_size = 0;
    if (EVP_DigestFinal_ex(context_, digest.data(), &digest_size) != 1 ||
        digest_size != digest.size())
      throw std::runtime_error("SHA-256 finish failed");
#endif
    finished_ = true;
    return digest;
  }

 private:
#ifdef _WIN32
  BCRYPT_ALG_HANDLE algorithm_ = nullptr;
  BCRYPT_HASH_HANDLE hash_ = nullptr;
  std::vector<std::uint8_t> object_;
#else
  EVP_MD_CTX* context_ = nullptr;
#endif
  bool finished_ = false;
};

std::string sha256_hex(const std::array<std::uint8_t, 32>& digest) {
  std::ostringstream out;
  out << std::hex << std::setfill('0');
  for (const auto byte : digest)
    out << std::setw(2) << static_cast<unsigned int>(byte);
  return out.str();
}

std::string lowercase_hex(std::string value) {
  for (char& c : value)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return value;
}

constexpr std::size_t kPrimePlanCacheHeaderBytes = 64U;
constexpr std::size_t kPrimePlanCacheScratchBytes = 1U << 20U;
constexpr std::array<std::uint8_t, 8> kPrimePlanCacheMagic{
    {'R', 'C', 'P', 'P', 'L', 'N', '1', 0U}};

void store_le32(std::uint8_t* output, std::uint32_t value) {
  for (unsigned byte = 0U; byte < 4U; ++byte)
    output[byte] = static_cast<std::uint8_t>(value >> (8U * byte));
}

void store_le64(std::uint8_t* output, std::uint64_t value) {
  for (unsigned byte = 0U; byte < 8U; ++byte)
    output[byte] = static_cast<std::uint8_t>(value >> (8U * byte));
}

std::uint32_t load_le32(const std::uint8_t* input) {
  std::uint32_t value = 0U;
  for (unsigned byte = 0U; byte < 4U; ++byte)
    value |= static_cast<std::uint32_t>(input[byte]) << (8U * byte);
  return value;
}

std::uint64_t load_le64(const std::uint8_t* input) {
  std::uint64_t value = 0U;
  for (unsigned byte = 0U; byte < 8U; ++byte)
    value |= static_cast<std::uint64_t>(input[byte]) << (8U * byte);
  return value;
}

std::uint64_t prime_plan_payload_bytes(std::uint64_t prefix_count,
                                       std::uint64_t suffix_count) {
  if (suffix_count > std::numeric_limits<std::uint64_t>::max() / 8U)
    throw std::overflow_error("prime plan suffix byte count overflow");
  const std::uint64_t suffix_bytes = 8U * suffix_count;
  if (prefix_count > (std::numeric_limits<std::uint64_t>::max() -
                      suffix_bytes) /
                         4U)
    throw std::overflow_error("prime plan payload byte count overflow");
  return 4U * prefix_count + suffix_bytes;
}

bool small_prime_exact(std::uint32_t value) {
  if (value < 2U) return false;
  if ((value & 1U) == 0U) return value == 2U;
  for (std::uint32_t divisor = 3U;
       static_cast<std::uint64_t>(divisor) * divisor <= value;
       divisor += 2U)
    if (value % divisor == 0U) return false;
  return true;
}

bool exact_raw_divisor_hit(const mpz_class& base, const mpz_class& primorial,
                           std::uint64_t factor, std::uint32_t member_offset,
                           std::uint32_t prime,
                           std::uint32_t inclusive_prime_limit) {
  if (prime > inclusive_prime_limit || !small_prime_exact(prime))
    throw std::invalid_argument("raw divisor witness prime/range mismatch");
  const std::uint64_t primorial_residue =
      mpz_fdiv_ui(primorial.get_mpz_t(), prime);
  if (primorial_residue == 0U)
    throw std::invalid_argument("raw divisor witness belongs to primorial");
  const std::uint64_t base_residue = mpz_fdiv_ui(base.get_mpz_t(), prime);
  const std::uint64_t factor_residue = factor % prime;
  const std::uint64_t value_residue =
      (base_residue + (primorial_residue * factor_residue) % prime) % prime;
  return (value_residue + member_offset % prime) % prime == 0U;
}

void read_hashed(std::ifstream& file, std::uint8_t* data, std::size_t size,
                 Sha256Stream& hash) {
  if (size > static_cast<std::size_t>(
                 std::numeric_limits<std::streamsize>::max()))
    throw std::overflow_error("prime plan read exceeds streamsize");
  file.read(reinterpret_cast<char*>(data), static_cast<std::streamsize>(size));
  if (!file) throw std::runtime_error("truncated prime plan cache");
  hash.update(data, size);
}

void write_hashed(std::ofstream& file, const std::uint8_t* data,
                  std::size_t size, Sha256Stream& hash) {
  if (size > static_cast<std::size_t>(
                 std::numeric_limits<std::streamsize>::max()))
    throw std::overflow_error("prime plan write exceeds streamsize");
  file.write(reinterpret_cast<const char*>(data),
             static_cast<std::streamsize>(size));
  if (!file) throw std::runtime_error("prime plan cache write failed");
  hash.update(data, size);
}

PrimePlanBundle load_prime_plan_cache(const Config& config,
                                      const std::string& expected_sha256,
                                      bool deep_verify_inverses) {
  const std::filesystem::path path(config.prime_plan_cache_file);
  std::error_code file_error;
  const std::uintmax_t file_bytes_wide = std::filesystem::file_size(path,
                                                                    file_error);
  if (file_error)
    throw std::runtime_error("unable to stat required prime plan cache: " +
                             file_error.message());
  if (file_bytes_wide > std::numeric_limits<std::uint64_t>::max())
    throw std::overflow_error("prime plan cache file is too large");
  const std::uint64_t file_bytes = static_cast<std::uint64_t>(file_bytes_wide);
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("unable to open required prime plan cache");
  Sha256Stream hash;
  std::array<std::uint8_t, kPrimePlanCacheHeaderBytes> header{};
  read_hashed(file, header.data(), header.size(), hash);
  if (!std::equal(kPrimePlanCacheMagic.begin(), kPrimePlanCacheMagic.end(),
                  header.begin()) ||
      load_le32(header.data() + 8U) != 1U ||
      load_le32(header.data() + 12U) != kPrimePlanCacheHeaderBytes)
    throw std::runtime_error("invalid prime plan cache header");
  const std::uint32_t prime_limit = load_le32(header.data() + 16U);
  const std::uint32_t primorial_number = load_le32(header.data() + 20U);
  const std::uint64_t prime_count = load_le64(header.data() + 24U);
  const std::uint64_t suffix_count = load_le64(header.data() + 32U);
  const std::uint64_t payload_bytes = load_le64(header.data() + 40U);
  const std::uint32_t flags = load_le32(header.data() + 48U);
  const std::uint32_t encoding = load_le32(header.data() + 52U);
  if (prime_limit != config.prime_limit || flags != 0U || encoding != 1U ||
      std::any_of(header.begin() + 56, header.end(),
                  [](std::uint8_t value) { return value != 0U; }))
    throw std::runtime_error("prime plan cache binding mismatch");
  if (primorial_number > std::numeric_limits<std::uint16_t>::max() ||
      prime_count < primorial_number ||
      suffix_count != prime_count - primorial_number ||
      prime_count > prime_limit)
    throw std::runtime_error("invalid prime plan cache counts");
  const std::uint64_t expected_payload = prime_plan_payload_bytes(
      primorial_number, suffix_count);
  if (payload_bytes != expected_payload ||
      payload_bytes > std::numeric_limits<std::uint64_t>::max() -
                          kPrimePlanCacheHeaderBytes ||
      file_bytes != kPrimePlanCacheHeaderBytes + payload_bytes)
    throw std::runtime_error("prime plan cache length mismatch");
  if (prime_count > std::numeric_limits<std::size_t>::max())
    throw std::overflow_error("prime plan cache count exceeds size_t");

  PrimePlanBundle bundle;
  bundle.primorial_number = primorial_number;
  bundle.root_plan.primes.resize(static_cast<std::size_t>(suffix_count));
  bundle.root_plan.primorial_inverses.resize(
      static_cast<std::size_t>(suffix_count));
  std::vector<std::uint8_t> scratch(kPrimePlanCacheScratchBytes);
  std::uint32_t previous_prime = 0U;
  bundle.primorial = 1;
  std::size_t prefix_index = 0U;
  while (prefix_index < bundle.primorial_number) {
    const std::size_t words = (std::min)(
        scratch.size() / 4U,
        static_cast<std::size_t>(bundle.primorial_number) - prefix_index);
    read_hashed(file, scratch.data(), 4U * words, hash);
    for (std::size_t word = 0U; word < words; ++word) {
      const std::uint32_t prime = load_le32(scratch.data() + 4U * word);
      if (!small_prime_exact(prime) || prime <= previous_prime ||
          prime > prime_limit)
        throw std::runtime_error("invalid primorial prefix in prime plan cache");
      bundle.primorial *= prime;
      ++prefix_index;
      previous_prime = prime;
    }
  }
  std::size_t suffix_index = 0U;
  while (suffix_index < bundle.root_plan.primes.size()) {
    const std::size_t records = (std::min)(
        scratch.size() / 8U,
        bundle.root_plan.primes.size() - suffix_index);
    read_hashed(file, scratch.data(), 8U * records, hash);
    for (std::size_t record = 0U; record < records; ++record) {
      const std::uint32_t prime = load_le32(scratch.data() + 8U * record);
      const std::uint32_t inverse =
          load_le32(scratch.data() + 8U * record + 4U);
      if (prime <= previous_prime || prime > prime_limit || inverse == 0U ||
          inverse >= prime)
        throw std::runtime_error("invalid suffix record in prime plan cache");
      if (deep_verify_inverses) {
        const std::uint64_t residue = mpz_fdiv_ui(
            bundle.primorial.get_mpz_t(), prime);
        if ((residue * inverse) % prime != 1U)
          throw std::runtime_error("prime plan inverse equation mismatch");
      }
      bundle.root_plan.primes[suffix_index] = prime;
      bundle.root_plan.primorial_inverses[suffix_index] = inverse;
      ++suffix_index;
      previous_prime = prime;
    }
  }
  if (file.peek() != std::ifstream::traits_type::eof())
    throw std::runtime_error("prime plan cache has trailing bytes");
  const std::string observed_sha256 = sha256_hex(hash.finish());
  if (observed_sha256 != lowercase_hex(expected_sha256))
    throw std::runtime_error("prime plan cache SHA-256 mismatch");

  if (config.forced_primorial_number != 0U) {
    if (bundle.primorial_number != config.forced_primorial_number)
      throw std::runtime_error("prime plan cache forced-N mismatch");
  } else {
    if (bundle.root_plan.primes.empty())
      throw std::runtime_error("prime plan cache cannot prove derived N");
    mpz_class selection_limit = 1;
    selection_limit <<= config.initial_target_bits;
    selection_limit -= 1;
    selection_limit /= mpz_from_u64(config.primorial_factor_max);
    if (bundle.primorial >= selection_limit ||
        bundle.primorial * bundle.root_plan.primes.front() < selection_limit)
      throw std::runtime_error("prime plan cache derived-N boundary mismatch");
  }
  bundle.receipt.source = "content_addressed_cache";
  bundle.receipt.cache_sha256 = observed_sha256;
  bundle.receipt.cache_file_bytes = file_bytes;
  bundle.receipt.cache_payload_bytes = payload_bytes;
  bundle.receipt.prime_records = prime_count;
  bundle.receipt.root_plan_records = suffix_count;
  bundle.receipt.inverse_equations_checked =
      deep_verify_inverses ? suffix_count : 0U;
  bundle.receipt.cache_hit = true;
  bundle.receipt.deep_inverse_verification = deep_verify_inverses;
  bundle.receipt.primorial_prefix_bytes = 0U;
  bundle.receipt.root_plan_private_bytes = checked_add_bytes(
      vector_capacity_bytes(bundle.root_plan.primes),
      vector_capacity_bytes(bundle.root_plan.primorial_inverses));
  bundle.receipt.steady_private_plan_bytes =
      bundle.receipt.root_plan_private_bytes;
  bundle.receipt.acquisition_peak_private_bytes = checked_add_bytes(
      checked_add_bytes(bundle.receipt.primorial_prefix_bytes,
                        bundle.receipt.root_plan_private_bytes),
      static_cast<std::uint64_t>(scratch.capacity()));
  return bundle;
}

std::string write_prime_plan_cache_atomic(
    const Config& config, const std::vector<std::uint32_t>& all_primes,
    const PrimePlanBundle& bundle) {
  const std::filesystem::path path(config.prime_plan_cache_file);
  if (std::filesystem::exists(path))
    throw std::runtime_error("immutable prime plan cache target already exists");
  if (path.has_parent_path() && !std::filesystem::exists(path.parent_path()))
    throw std::runtime_error("prime plan cache parent directory does not exist");
  if (all_primes.size() < bundle.primorial_number ||
      primorial_for(all_primes, bundle.primorial_number) != bundle.primorial ||
      all_primes.size() - bundle.primorial_number !=
          bundle.root_plan.primes.size() ||
      bundle.root_plan.primes.size() !=
          bundle.root_plan.primorial_inverses.size() ||
      !std::equal(bundle.root_plan.primes.begin(), bundle.root_plan.primes.end(),
                  all_primes.begin() + bundle.primorial_number))
    throw std::logic_error("prime plan cache writer geometry mismatch");
  const std::uint64_t prefix_count = bundle.primorial_number;
  const std::uint64_t suffix_count = bundle.root_plan.primes.size();
  const std::uint64_t prime_count = prefix_count + suffix_count;
  const std::uint64_t payload_bytes = prime_plan_payload_bytes(prefix_count,
                                                               suffix_count);
  std::array<std::uint8_t, kPrimePlanCacheHeaderBytes> header{};
  std::copy(kPrimePlanCacheMagic.begin(), kPrimePlanCacheMagic.end(),
            header.begin());
  store_le32(header.data() + 8U, 1U);
  store_le32(header.data() + 12U,
             static_cast<std::uint32_t>(kPrimePlanCacheHeaderBytes));
  store_le32(header.data() + 16U, config.prime_limit);
  store_le32(header.data() + 20U, bundle.primorial_number);
  store_le64(header.data() + 24U, prime_count);
  store_le64(header.data() + 32U, suffix_count);
  store_le64(header.data() + 40U, payload_bytes);
  store_le32(header.data() + 48U, 0U);
  store_le32(header.data() + 52U, 1U);
#ifdef _WIN32
  const std::string writer_suffix = std::to_string(GetCurrentProcessId());
#else
  const std::string writer_suffix = "writer";
#endif
  const std::filesystem::path temporary =
      path.string() + ".tmp." + writer_suffix;
  if (std::filesystem::exists(temporary))
    throw std::runtime_error("prime plan cache temporary already exists");
  try {
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    if (!file) throw std::runtime_error("unable to open prime plan cache temporary");
    Sha256Stream hash;
    write_hashed(file, header.data(), header.size(), hash);
    std::vector<std::uint8_t> scratch(kPrimePlanCacheScratchBytes);
    std::size_t prefix_index = 0U;
    while (prefix_index < bundle.primorial_number) {
      const std::size_t words = (std::min)(
          scratch.size() / 4U,
          static_cast<std::size_t>(bundle.primorial_number) - prefix_index);
      for (std::size_t word = 0U; word < words; ++word)
        store_le32(scratch.data() + 4U * word,
                   all_primes[prefix_index + word]);
      write_hashed(file, scratch.data(), 4U * words, hash);
      prefix_index += words;
    }
    std::size_t suffix_index = 0U;
    while (suffix_index < bundle.root_plan.primes.size()) {
      const std::size_t records = (std::min)(
          scratch.size() / 8U,
          bundle.root_plan.primes.size() - suffix_index);
      for (std::size_t record = 0U; record < records; ++record) {
        store_le32(scratch.data() + 8U * record,
                   bundle.root_plan.primes[suffix_index + record]);
        store_le32(scratch.data() + 8U * record + 4U,
                   bundle.root_plan.primorial_inverses[
                       suffix_index + record]);
      }
      write_hashed(file, scratch.data(), 8U * records, hash);
      suffix_index += records;
    }
    file.flush();
    if (!file) throw std::runtime_error("prime plan cache flush failed");
    file.close();
    if (!file) throw std::runtime_error("prime plan cache close failed");
    const std::string digest = sha256_hex(hash.finish());
    std::error_code error;
    const std::uintmax_t observed_bytes = std::filesystem::file_size(temporary,
                                                                     error);
    if (error || observed_bytes !=
                     kPrimePlanCacheHeaderBytes + payload_bytes)
      throw std::runtime_error("prime plan cache temporary length mismatch");
    std::filesystem::rename(temporary, path, error);
    if (error)
      throw std::runtime_error("prime plan cache publish failed: " +
                               error.message());
    return digest;
  } catch (...) {
    std::error_code ignored;
    std::filesystem::remove(temporary, ignored);
    throw;
  }
}

PrimePlanBundle acquire_prime_plan(const Config& config, Timings& timings) {
  if (config.prime_plan_cache_mode == PrimePlanCacheMode::read) {
    const auto begin = Clock::now();
    PrimePlanBundle bundle = load_prime_plan_cache(
        config, config.prime_plan_cache_sha256, false);
    timings.prime_plan_cache_read_ms = elapsed_ms(begin);
    timings.root_plan_ms = timings.prime_plan_cache_read_ms;
    return bundle;
  }

  const auto prime_begin = Clock::now();
  std::vector<std::uint32_t> all_primes =
      riecoin_prime_root_precompute::primes_to(config.prime_limit);
  timings.prime_table_ms = elapsed_ms(prime_begin);
  const auto root_plan_begin = Clock::now();
  PrimePlanBundle bundle;
  bundle.primorial_number = config.forced_primorial_number != 0U
      ? config.forced_primorial_number
      : derive_primorial_number(all_primes, config.initial_target_bits,
                                config.primorial_factor_max);
  if (bundle.primorial_number > all_primes.size() ||
      bundle.primorial_number > std::numeric_limits<std::uint16_t>::max())
    throw std::runtime_error("primorial number exceeds exact plan bounds");
  bundle.primorial = primorial_for(all_primes, bundle.primorial_number);
  bundle.root_plan = build_cpu_root_plan(
      all_primes, bundle.primorial_number, bundle.primorial.get_mpz_t());
  bundle.receipt.source = "generated_exact";
  bundle.receipt.prime_records = all_primes.size();
  bundle.receipt.root_plan_records = bundle.root_plan.primes.size();
  bundle.receipt.generated_prime_table_peak_bytes =
      vector_capacity_bytes(all_primes);
  bundle.receipt.primorial_prefix_bytes = 0U;
  bundle.receipt.root_plan_private_bytes = checked_add_bytes(
      vector_capacity_bytes(bundle.root_plan.primes),
      vector_capacity_bytes(bundle.root_plan.primorial_inverses));
  bundle.receipt.steady_private_plan_bytes =
      bundle.receipt.root_plan_private_bytes;
  bundle.receipt.acquisition_peak_private_bytes = checked_add_bytes(
      checked_add_bytes(bundle.receipt.generated_prime_table_peak_bytes,
                        bundle.receipt.primorial_prefix_bytes),
      bundle.receipt.root_plan_private_bytes);
  if (config.prime_plan_cache_mode == PrimePlanCacheMode::build) {
    const auto cache_begin = Clock::now();
    const std::string digest = write_prime_plan_cache_atomic(
        config, all_primes, bundle);
    const std::uint32_t generated_primorial_number = bundle.primorial_number;
    const mpz_class generated_primorial = bundle.primorial;
    const std::uint64_t generated_prime_table_peak_bytes =
        bundle.receipt.generated_prime_table_peak_bytes;
    const std::uint64_t generated_write_peak_bytes = checked_add_bytes(
        bundle.receipt.acquisition_peak_private_bytes,
        static_cast<std::uint64_t>(kPrimePlanCacheScratchBytes));
    std::vector<std::uint32_t>().swap(all_primes);
    std::vector<std::uint32_t>().swap(bundle.root_plan.primes);
    std::vector<std::uint32_t>().swap(
        bundle.root_plan.primorial_inverses);
    PrimePlanBundle verified = load_prime_plan_cache(config, digest, true);
    if (verified.primorial_number != generated_primorial_number ||
        verified.primorial != generated_primorial)
      throw std::runtime_error("published prime plan cache parity mismatch");
    verified.receipt.source = "cache_build_verified";
    verified.receipt.cache_published = true;
    verified.receipt.generated_prime_table_peak_bytes =
        generated_prime_table_peak_bytes;
    verified.receipt.acquisition_peak_private_bytes = (std::max)(
        generated_write_peak_bytes,
        verified.receipt.acquisition_peak_private_bytes);
    bundle = std::move(verified);
    timings.prime_plan_cache_write_verify_ms = elapsed_ms(cache_begin);
  }
  timings.root_plan_ms = elapsed_ms(root_plan_begin);
  return bundle;
}

#if RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH
#include "riecoin_mapped_prime_plan_integration_r162.inc"
#endif

mpz_class candidate_base(const mpz_class& target, const mpz_class& primorial,
                         std::uint64_t offset) {
  mpz_class target_mod;
  mpz_mod(target_mod.get_mpz_t(), target.get_mpz_t(), primorial.get_mpz_t());
  return target + primorial - target_mod + mpz_from_u64(offset);
}

void set_tail_mask(std::vector<std::uint64_t>& words, std::uint64_t count) {
  if (!words.empty() && (count & 63ULL) != 0ULL)
    words.back() = (1ULL << (count & 63ULL)) - 1ULL;
}

void mark_prime_range(
    std::vector<std::uint64_t>& words, std::uint64_t count,
    const std::vector<std::uint32_t>& primes,
    const std::vector<std::uint32_t>& roots, std::uint64_t factor_origin,
    std::size_t begin, std::size_t end) {
  for (std::size_t pi = begin; pi < end; ++pi) {
    const std::uint32_t p = primes[pi];
    const std::uint32_t origin_mod =
        static_cast<std::uint32_t>(factor_origin % p);
    for (std::size_t member = 0U; member < 7U; ++member) {
      const std::uint32_t first = roots[pi * 7U + member];
      std::uint64_t local = first >= origin_mod
          ? static_cast<std::uint64_t>(first - origin_mod)
          : static_cast<std::uint64_t>(first) + p - origin_mod;
      for (; local < count; local += p)
        words[static_cast<std::size_t>(local >> 6U)] &=
            ~(1ULL << (local & 63ULL));
    }
  }
}

struct RootMarkTiming {
  double reconstruction_ms = 0.0;
  double marking_ms = 0.0;
  double fused_ms = 0.0;
  std::uint64_t reconstructed_primes = 0U;
  std::uint64_t reconstructed_members = 0U;
  std::uint64_t reconstruction_batches = 0U;
  std::uint64_t fused_batches = 0U;
};

void add_root_mark_timing(RuntimeStats* stats,
                          const RootMarkTiming& timing) {
  if (stats == nullptr) return;
  stats->root_reconstruction_worker_ms += timing.reconstruction_ms;
  stats->sieve_mark_worker_ms += timing.marking_ms;
  stats->root_fused_mark_worker_ms += timing.fused_ms;
  stats->root_reconstruction_primes += timing.reconstructed_primes;
  stats->root_reconstruction_members += timing.reconstructed_members;
  stats->root_reconstruction_batches += timing.reconstruction_batches;
  stats->root_fused_mark_batches += timing.fused_batches;
}

std::array<std::uint8_t, 6> root_gap_codes(
    const std::array<std::uint32_t, 7>& offsets) {
  if (offsets.front() != 0U)
    throw std::invalid_argument("root gap reconstruction requires offset zero");
  std::array<std::uint8_t, 6> codes{};
  for (std::size_t member = 1U; member < offsets.size(); ++member) {
    if (offsets[member] < offsets[member - 1U])
      throw std::invalid_argument("root offsets must be ordered");
    const std::uint32_t gap = offsets[member] - offsets[member - 1U];
    if (gap != 2U && gap != 4U && gap != 6U)
      throw std::invalid_argument(
          "seed-inverse root gaps must be 2, 4, or 6");
    codes[member - 1U] = static_cast<std::uint8_t>(gap / 2U - 1U);
  }
  return codes;
}

std::array<std::uint32_t, 7> reconstruct_prime_roots(
    const CpuRootPlan& plan, const std::vector<std::uint32_t>& root_seeds,
    const std::array<std::uint8_t, 6>& gap_codes, std::size_t prime_index) {
  if (prime_index >= plan.primes.size() ||
      plan.primorial_inverses.size() != plan.primes.size() ||
      root_seeds.size() != plan.primes.size())
    throw std::invalid_argument("root seed reconstruction geometry mismatch");
  const std::uint32_t prime = plan.primes[prime_index];
  const std::uint32_t inverse = plan.primorial_inverses[prime_index];
  const std::uint32_t twice_inverse =
      riecoin_prime_root_precompute::add_mod(inverse, inverse, prime);
  const std::uint32_t step2 =
      twice_inverse == 0U ? 0U : prime - twice_inverse;
  const std::uint32_t step4 =
      riecoin_prime_root_precompute::add_mod(step2, step2, prime);
  const std::array<std::uint32_t, 3> delta{{
      step2, step4,
      riecoin_prime_root_precompute::add_mod(step2, step4, prime)}};
  std::array<std::uint32_t, 7> roots{};
  std::uint32_t current = root_seeds[prime_index];
  roots[0] = current;
  for (std::size_t member = 1U; member < roots.size(); ++member) {
    current = riecoin_prime_root_precompute::add_mod(
        current, delta[gap_codes[member - 1U]], prime);
    roots[member] = current;
  }
  return roots;
}

std::vector<std::uint32_t> expand_root_seeds(
    const CpuRootPlan& plan, const std::vector<std::uint32_t>& root_seeds,
    const std::array<std::uint32_t, 7>& offsets) {
  if (plan.primes.size() >
      std::numeric_limits<std::size_t>::max() / offsets.size())
    throw std::length_error("expanded root table size overflow");
  const auto gap_codes = root_gap_codes(offsets);
  std::vector<std::uint32_t> expanded(plan.primes.size() * offsets.size());
  for (std::size_t pi = 0U; pi < plan.primes.size(); ++pi) {
    const auto roots = reconstruct_prime_roots(
        plan, root_seeds, gap_codes, pi);
    std::copy(roots.begin(), roots.end(),
              expanded.begin() +
                  static_cast<std::ptrdiff_t>(pi * offsets.size()));
  }
  return expanded;
}

RootMarkTiming mark_prime_range(
    std::vector<std::uint64_t>& words, std::uint64_t count,
    const CpuRootPlan& plan, const std::vector<std::uint32_t>& root_factors,
    const std::array<std::uint32_t, 7>& offsets,
    RootRepresentation representation, RootMarkMode mark_mode,
    std::uint64_t factor_origin,
    std::size_t begin, std::size_t end) {
  if (end > plan.primes.size() || begin > end ||
      plan.primorial_inverses.size() != plan.primes.size())
    throw std::invalid_argument("root mark plan geometry mismatch");
  const std::size_t words_per_prime =
      root_words_per_prime(representation);
  if (root_factors.size() != plan.primes.size() * words_per_prime)
    throw std::invalid_argument("root mark factor geometry mismatch");
  RootMarkTiming timing;
  if (representation == RootRepresentation::dense7) {
    if (mark_mode != RootMarkMode::batched)
      throw std::invalid_argument(
          "fused root marking requires seed-inverse representation");
    const auto mark_begin = Clock::now();
    mark_prime_range(words, count, plan.primes, root_factors, factor_origin,
                     begin, end);
    timing.marking_ms = elapsed_ms(mark_begin);
    return timing;
  }

  constexpr std::size_t kReconstructionBatch = 256U;
  const auto gap_codes = root_gap_codes(offsets);
  if (mark_mode == RootMarkMode::fused) {
    for (std::size_t batch_begin = begin; batch_begin < end;
         batch_begin += kReconstructionBatch) {
      const std::size_t batch_end = (std::min)(
          end, batch_begin + kReconstructionBatch);
      const auto fused_begin = Clock::now();
      for (std::size_t pi = batch_begin; pi < batch_end; ++pi) {
        const std::uint32_t prime = plan.primes[pi];
        const std::uint32_t origin_mod =
            static_cast<std::uint32_t>(factor_origin % prime);
        const auto roots = reconstruct_prime_roots(
            plan, root_factors, gap_codes, pi);
        for (const std::uint32_t first : roots) {
          std::uint64_t local = first >= origin_mod
              ? static_cast<std::uint64_t>(first - origin_mod)
              : static_cast<std::uint64_t>(first) + prime - origin_mod;
          for (; local < count; local += prime)
            words[static_cast<std::size_t>(local >> 6U)] &=
                ~(1ULL << (local & 63ULL));
        }
      }
      timing.fused_ms += elapsed_ms(fused_begin);
      ++timing.reconstruction_batches;
      ++timing.fused_batches;
      timing.reconstructed_primes += batch_end - batch_begin;
      timing.reconstructed_members +=
          (batch_end - batch_begin) * (offsets.size() - 1U);
    }
    return timing;
  }
  std::array<std::array<std::uint32_t, 7>, kReconstructionBatch>
      reconstructed;
  for (std::size_t batch_begin = begin; batch_begin < end;
       batch_begin += kReconstructionBatch) {
    const std::size_t batch_end = (std::min)(
        end, batch_begin + kReconstructionBatch);
    const auto reconstruction_begin = Clock::now();
    for (std::size_t pi = batch_begin; pi < batch_end; ++pi) {
      const std::size_t local_index = pi - batch_begin;
      reconstructed[local_index] = reconstruct_prime_roots(
          plan, root_factors, gap_codes, pi);
    }
    timing.reconstruction_ms += elapsed_ms(reconstruction_begin);
    ++timing.reconstruction_batches;
    timing.reconstructed_primes += batch_end - batch_begin;
    timing.reconstructed_members +=
        (batch_end - batch_begin) * (offsets.size() - 1U);

    const auto marking_begin = Clock::now();
    for (std::size_t pi = batch_begin; pi < batch_end; ++pi) {
      const std::uint32_t prime = plan.primes[pi];
      const std::uint32_t origin_mod =
          static_cast<std::uint32_t>(factor_origin % prime);
      const auto& roots = reconstructed[pi - batch_begin];
      for (const std::uint32_t first : roots) {
        std::uint64_t local = first >= origin_mod
            ? static_cast<std::uint64_t>(first - origin_mod)
            : static_cast<std::uint64_t>(first) + prime - origin_mod;
        for (; local < count; local += prime)
          words[static_cast<std::size_t>(local >> 6U)] &=
              ~(1ULL << (local & 63ULL));
      }
    }
    timing.marking_ms += elapsed_ms(marking_begin);
  }
  return timing;
}

std::vector<std::uint64_t> sieve_reference(
    std::uint64_t count, const std::vector<std::uint32_t>& primes,
    const std::vector<std::uint32_t>& roots, std::uint64_t factor_origin) {
  std::vector<std::uint64_t> words(static_cast<std::size_t>((count + 63ULL) / 64ULL),
                                   ~0ULL);
  set_tail_mask(words, count);
  mark_prime_range(words, count, primes, roots, factor_origin, 0U, primes.size());
  return words;
}

std::vector<std::uint64_t> sieve_partitioned(
    std::uint64_t count, const std::vector<std::uint32_t>& primes,
    const std::vector<std::uint32_t>& roots, std::uint64_t factor_origin,
    std::uint32_t requested_threads) {
  const std::size_t shards = (std::max<std::size_t>)(
      1U, (std::min<std::size_t>)(requested_threads, primes.size()));
  const std::size_t word_count = static_cast<std::size_t>((count + 63ULL) / 64ULL);
  std::vector<std::vector<std::uint64_t>> partial(
      shards, std::vector<std::uint64_t>(word_count, ~0ULL));
  for (auto& words : partial) set_tail_mask(words, count);
  std::vector<std::thread> workers;
  workers.reserve(shards);
  for (std::size_t shard = 0U; shard < shards; ++shard) {
    const std::size_t begin = primes.size() * shard / shards;
    const std::size_t end = primes.size() * (shard + 1U) / shards;
    workers.emplace_back([&, shard, begin, end]() {
      mark_prime_range(partial[shard], count, primes, roots, factor_origin,
                       begin, end);
    });
  }
  for (auto& worker : workers) worker.join();
  std::vector<std::uint64_t> result = std::move(partial.front());
  for (std::size_t shard = 1U; shard < shards; ++shard)
    for (std::size_t word = 0U; word < word_count; ++word)
      result[word] &= partial[shard][word];
  return result;
}

std::vector<std::uint64_t> sieve_reference(
    std::uint64_t count, const CpuRootPlan& plan,
    const std::vector<std::uint32_t>& root_factors,
    const std::array<std::uint32_t, 7>& offsets,
    RootRepresentation representation, std::uint64_t factor_origin,
    RuntimeStats* runtime_stats = nullptr,
    RootMarkMode mark_mode = RootMarkMode::batched) {
  std::vector<std::uint64_t> words(
      static_cast<std::size_t>((count + 63ULL) / 64ULL), ~0ULL);
  set_tail_mask(words, count);
  const RootMarkTiming timing = mark_prime_range(
      words, count, plan, root_factors, offsets, representation, mark_mode,
      factor_origin, 0U, plan.primes.size());
  if (runtime_stats != nullptr) {
    runtime_stats->sieve_bitmap_clear_words += words.size();
    runtime_stats->sieve_bitmap_capacity_words = (std::max)(
        runtime_stats->sieve_bitmap_capacity_words,
        static_cast<std::uint64_t>(words.capacity()));
    runtime_stats->sieve_origin_rebases += plan.primes.size();
    add_root_mark_timing(runtime_stats, timing);
  }
  return words;
}

std::vector<std::uint64_t> sieve_partitioned(
    std::uint64_t count, const CpuRootPlan& plan,
    const std::vector<std::uint32_t>& root_factors,
    const std::array<std::uint32_t, 7>& offsets,
    RootRepresentation representation, std::uint64_t factor_origin,
    std::uint32_t requested_threads, RuntimeStats* runtime_stats = nullptr,
    RootMarkMode mark_mode = RootMarkMode::batched) {
  const std::size_t shards = (std::max<std::size_t>)(
      1U, (std::min<std::size_t>)(requested_threads, plan.primes.size()));
  const std::size_t word_count =
      static_cast<std::size_t>((count + 63ULL) / 64ULL);
  std::vector<std::vector<std::uint64_t>> partial(
      shards, std::vector<std::uint64_t>(word_count, ~0ULL));
  for (auto& words : partial) set_tail_mask(words, count);
  std::vector<std::thread> workers;
  workers.reserve(shards);
  std::array<RootMarkTiming, 64U> shard_timings{};
  if (shards > shard_timings.size())
    throw std::invalid_argument("CPU sieve timing shard limit exceeded");
  for (std::size_t shard = 0U; shard < shards; ++shard) {
    const std::size_t begin = plan.primes.size() * shard / shards;
    const std::size_t end = plan.primes.size() * (shard + 1U) / shards;
    workers.emplace_back([&, shard, begin, end]() {
      shard_timings[shard] = mark_prime_range(
          partial[shard], count, plan, root_factors, offsets,
          representation, mark_mode, factor_origin, begin, end);
    });
  }
  for (auto& worker : workers) worker.join();
  if (runtime_stats != nullptr) {
    runtime_stats->sieve_bitmap_clear_words += word_count * shards;
    runtime_stats->sieve_bitmap_merge_words += word_count * (shards - 1U);
    runtime_stats->sieve_origin_rebases += plan.primes.size();
    std::uint64_t capacity_words = 0U;
    for (std::size_t shard = 0U; shard < shards; ++shard) {
      capacity_words += partial[shard].capacity();
      add_root_mark_timing(runtime_stats, shard_timings[shard]);
    }
    runtime_stats->sieve_bitmap_capacity_words = (std::max)(
        runtime_stats->sieve_bitmap_capacity_words, capacity_words);
  }
  std::vector<std::uint64_t> result = std::move(partial.front());
  for (std::size_t shard = 1U; shard < shards; ++shard)
    for (std::size_t word = 0U; word < word_count; ++word)
      result[word] &= partial[shard][word];
  return result;
}

struct SieveScratch {
  explicit SieveScratch(std::size_t worker_count,
                         std::size_t word_capacity = 0U)
      : partial(worker_count), root_mark_timings(worker_count) {
    if (worker_count == 0U) throw std::invalid_argument("empty sieve scratch");
    if (word_capacity != 0U)
      for (auto& words : partial) words.reserve(word_capacity);
  }

  std::uint64_t capacity_words() const {
    std::uint64_t total = 0U;
    for (const auto& words : partial) total += words.capacity();
    return total;
  }

  std::vector<std::vector<std::uint64_t>> partial;
  std::vector<RootMarkTiming> root_mark_timings;
};

const std::vector<std::uint64_t>& sieve_partitioned_pooled(
    std::uint64_t count, const std::vector<std::uint32_t>& primes,
    const std::vector<std::uint32_t>& roots, std::uint64_t factor_origin,
    CpuWorkerPool& worker_pool, SieveScratch& scratch,
    RuntimeStats* runtime_stats = nullptr) {
  if (scratch.partial.size() < worker_pool.size())
    throw std::logic_error("persistent sieve scratch narrower than pool");
  const std::size_t shards = (std::max<std::size_t>)(
      1U, (std::min<std::size_t>)(worker_pool.size(), primes.size()));
  const std::size_t word_count =
      static_cast<std::size_t>((count + 63ULL) / 64ULL);
  for (std::size_t shard = 0U; shard < shards; ++shard) {
    auto& words = scratch.partial[shard];
    if (runtime_stats != nullptr && words.capacity() < word_count)
      ++runtime_stats->sieve_bitmap_reallocations;
    words.resize(word_count);
    std::fill(words.begin(), words.end(), ~0ULL);
    set_tail_mask(words, count);
  }
  const auto run_shard = [&](std::size_t shard) {
    const std::size_t begin = primes.size() * shard / shards;
    const std::size_t end = primes.size() * (shard + 1U) / shards;
    mark_prime_range(scratch.partial[shard], count, primes, roots,
                     factor_origin, begin, end);
  };
  if (runtime_stats != nullptr) {
    ++runtime_stats->sieve_pool_dispatches;
    runtime_stats->sieve_pool_worker_wakeups += worker_pool.size();
    runtime_stats->sieve_bitmap_clear_words += word_count * shards;
    runtime_stats->sieve_bitmap_merge_words += word_count * (shards - 1U);
    runtime_stats->sieve_origin_rebases += primes.size();
  }
  worker_pool.dispatch(shards, run_shard);
  auto& result = scratch.partial.front();
  for (std::size_t shard = 1U; shard < shards; ++shard)
    for (std::size_t word = 0U; word < word_count; ++word)
      result[word] &= scratch.partial[shard][word];
  if (runtime_stats != nullptr)
    runtime_stats->sieve_bitmap_capacity_words = (std::max)(
        runtime_stats->sieve_bitmap_capacity_words, scratch.capacity_words());
  return result;
}

const std::vector<std::uint64_t>& sieve_partitioned_pooled(
    std::uint64_t count, const CpuRootPlan& plan,
    const std::vector<std::uint32_t>& root_factors,
    const std::array<std::uint32_t, 7>& offsets,
    RootRepresentation representation, std::uint64_t factor_origin,
    CpuWorkerPool& worker_pool, SieveScratch& scratch,
    RuntimeStats* runtime_stats = nullptr,
    RootMarkMode mark_mode = RootMarkMode::batched) {
  if (scratch.partial.size() < worker_pool.size())
    throw std::logic_error("persistent sieve scratch narrower than pool");
  const std::size_t shards = (std::max<std::size_t>)(
      1U, (std::min<std::size_t>)(worker_pool.size(), plan.primes.size()));
  const std::size_t word_count =
      static_cast<std::size_t>((count + 63ULL) / 64ULL);
  for (std::size_t shard = 0U; shard < shards; ++shard) {
    auto& words = scratch.partial[shard];
    if (runtime_stats != nullptr && words.capacity() < word_count)
      ++runtime_stats->sieve_bitmap_reallocations;
    words.resize(word_count);
    std::fill(words.begin(), words.end(), ~0ULL);
    set_tail_mask(words, count);
  }
  if (scratch.root_mark_timings.size() < shards)
    throw std::logic_error("persistent root timing scratch narrower than pool");
  std::fill(scratch.root_mark_timings.begin(),
            scratch.root_mark_timings.begin() +
                static_cast<std::ptrdiff_t>(shards),
            RootMarkTiming{});
  const auto run_shard = [&](std::size_t shard) {
    const std::size_t begin = plan.primes.size() * shard / shards;
    const std::size_t end = plan.primes.size() * (shard + 1U) / shards;
    scratch.root_mark_timings[shard] = mark_prime_range(
        scratch.partial[shard], count, plan, root_factors, offsets,
        representation, mark_mode, factor_origin, begin, end);
  };
  if (runtime_stats != nullptr) {
    ++runtime_stats->sieve_pool_dispatches;
    runtime_stats->sieve_pool_worker_wakeups += worker_pool.size();
    runtime_stats->sieve_bitmap_clear_words += word_count * shards;
    runtime_stats->sieve_bitmap_merge_words += word_count * (shards - 1U);
    runtime_stats->sieve_origin_rebases += plan.primes.size();
    runtime_stats->root_timing_scratch_capacity_entries = (std::max)(
        runtime_stats->root_timing_scratch_capacity_entries,
        static_cast<std::uint64_t>(scratch.root_mark_timings.capacity()));
  }
  worker_pool.dispatch(shards, run_shard);
  if (runtime_stats != nullptr) {
    for (std::size_t shard = 0U; shard < shards; ++shard)
      add_root_mark_timing(runtime_stats,
                           scratch.root_mark_timings[shard]);
  }
  auto& result = scratch.partial.front();
  for (std::size_t shard = 1U; shard < shards; ++shard)
    for (std::size_t word = 0U; word < word_count; ++word)
      result[word] &= scratch.partial[shard][word];
  if (runtime_stats != nullptr)
    runtime_stats->sieve_bitmap_capacity_words = (std::max)(
        runtime_stats->sieve_bitmap_capacity_words, scratch.capacity_words());
  return result;
}

void compact_survivors_range_into(
    const std::vector<std::uint64_t>& words, std::uint64_t bitmap_count,
    std::uint64_t range_begin, std::uint64_t count,
    std::vector<std::uint32_t>& result) {
  if (range_begin > bitmap_count || count > bitmap_count - range_begin)
    throw std::out_of_range("CPU sieve microview exceeds macro bitmap");
  if (count > std::numeric_limits<std::uint32_t>::max())
    throw std::runtime_error("one CPU segment exceeds uint32 local factors");
  result.clear();
  if (count == 0U) return;
  const std::uint64_t range_end = range_begin + count;
  const std::size_t first_word = static_cast<std::size_t>(range_begin >> 6U);
  const std::size_t end_word =
      static_cast<std::size_t>((range_end + 63ULL) >> 6U);
  if (end_word > words.size())
    throw std::out_of_range("CPU sieve microview bitmap storage mismatch");
  for (std::size_t wi = first_word; wi < end_word; ++wi) {
    std::uint64_t bits = words[wi];
    if (wi == first_word && (range_begin & 63ULL) != 0ULL)
      bits &= ~0ULL << (range_begin & 63ULL);
    if (wi + 1U == end_word && (range_end & 63ULL) != 0ULL)
      bits &= (1ULL << (range_end & 63ULL)) - 1ULL;
    while (bits != 0U) {
      const unsigned bit = static_cast<unsigned>(std::countr_zero(bits));
      const std::uint64_t factor =
          static_cast<std::uint64_t>(wi) * 64ULL + bit - range_begin;
      result.push_back(static_cast<std::uint32_t>(factor));
      bits &= bits - 1ULL;
    }
  }
}

void compact_survivors_into(const std::vector<std::uint64_t>& words,
                            std::uint64_t count,
                            std::vector<std::uint32_t>& result) {
  compact_survivors_range_into(words, count, 0U, count, result);
}

std::vector<std::uint32_t> compact_survivors(
    const std::vector<std::uint64_t>& words, std::uint64_t count) {
  std::vector<std::uint32_t> result;
  compact_survivors_into(words, count, result);
  return result;
}

bool fermat2(const mpz_class& n) {
  if (n <= 2 || mpz_even_p(n.get_mpz_t()) != 0) return n == 2;
  const mpz_class base_two = 2;
  mpz_class residue;
  const mpz_class exponent = n - 1;
  mpz_powm(residue.get_mpz_t(), base_two.get_mpz_t(), exponent.get_mpz_t(),
           n.get_mpz_t());
  return residue == 1;
}

bool euler_jacobi2(const mpz_class& n) {
  if (n <= 3 || mpz_even_p(n.get_mpz_t()) != 0) return n == 2 || n == 3;
  const mpz_class base_two = 2;
  mpz_class residue;
  const mpz_class exponent = (n - 1) >> 1U;
  mpz_powm(residue.get_mpz_t(), base_two.get_mpz_t(), exponent.get_mpz_t(),
           n.get_mpz_t());
  const unsigned long modulo_eight = mpz_fdiv_ui(n.get_mpz_t(), 8UL);
  return (modulo_eight == 1UL || modulo_eight == 7UL)
      ? residue == 1
      : residue == n - 1;
}

bool prp_test(const mpz_class& value, Prp prp) {
  return prp == Prp::fermat2 ? fermat2(value) : euler_jacobi2(value);
}

bool exact_test(const mpz_class& value, std::uint32_t rounds) {
  return mpz_probab_prime_p(value.get_mpz_t(), static_cast<int>(rounds)) != 0;
}

bool qualified(const std::array<bool, 7>& verdicts, TuplePolicy policy,
               std::uint32_t& prime_count) {
  prime_count = 0U;
  if (policy == TuplePolicy::strict_prefix) {
    for (const bool pass : verdicts) {
      if (!pass) return false;
      ++prime_count;
    }
    return true;
  }
  if (!verdicts[0] || !verdicts[1]) return false;
  for (const bool pass : verdicts) prime_count += pass ? 1U : 0U;
  return prime_count >= 5U;
}

NonceV1 encode_nonce(std::uint16_t primorial_number, std::uint64_t factor,
                     std::uint64_t offset, std::uint16_t difficulty_offset = 0U) {
  NonceV1 nonce;
  const std::uint16_t version =
      static_cast<std::uint16_t>(2U + (difficulty_offset << 5U));
  nonce.bytes[0] = static_cast<std::uint8_t>(version);
  nonce.bytes[1] = static_cast<std::uint8_t>(version >> 8U);
  for (std::uint32_t i = 0U; i < 8U; ++i) {
    nonce.bytes[2U + i] = static_cast<std::uint8_t>(offset >> (8U * i));
    nonce.bytes[14U + i] = static_cast<std::uint8_t>(factor >> (8U * i));
  }
  nonce.bytes[30] = static_cast<std::uint8_t>(primorial_number);
  nonce.bytes[31] = static_cast<std::uint8_t>(primorial_number >> 8U);
  return nonce;
}

mpz_class reconstruct_nonce_candidate(
    const mpz_class& target, const mpz_class& primorial,
    std::uint32_t expected_primorial_number, const NonceV1& nonce) {
  const std::uint16_t version = static_cast<std::uint16_t>(nonce.bytes[0]) |
      static_cast<std::uint16_t>(nonce.bytes[1]) << 8U;
  if ((version & 31U) != 2U) throw std::runtime_error("invalid Riecoin v1 nonce");
  const std::uint16_t primorial_number =
      static_cast<std::uint16_t>(nonce.bytes[30]) |
      static_cast<std::uint16_t>(nonce.bytes[31]) << 8U;
  if (primorial_number != expected_primorial_number)
    throw std::runtime_error("nonce primorial number differs from session");
  std::uint64_t offset = 0U, factor = 0U;
  for (std::uint32_t i = 0U; i < 8U; ++i) {
    offset |= static_cast<std::uint64_t>(nonce.bytes[2U + i]) << (8U * i);
    factor |= static_cast<std::uint64_t>(nonce.bytes[14U + i]) << (8U * i);
  }
  return candidate_base(target, primorial, offset) + primorial * mpz_from_u64(factor);
}

void hash_u64(std::uint64_t& hash, std::uint64_t value) {
  for (unsigned byte = 0U; byte < 8U; ++byte) {
    hash ^= static_cast<std::uint8_t>(value >> (8U * byte));
    hash *= 1099511628211ULL;
  }
}

void hash_bytes(std::uint64_t& hash, const std::uint8_t* data,
                std::size_t size) {
  hash_u64(hash, static_cast<std::uint64_t>(size));
  for (std::size_t index = 0U; index < size; ++index) {
    hash ^= data[index];
    hash *= 1099511628211ULL;
  }
}

void finalize_result_identity(Counts& counts) {
  std::sort(counts.first_exact_factors.begin(),
            counts.first_exact_factors.end());
  std::sort(counts.first_exact_results.begin(),
            counts.first_exact_results.end());
  std::sort(counts.strict_extension_exact_factors.begin(),
            counts.strict_extension_exact_factors.end());
  std::sort(counts.strict_extension_exact_results.begin(),
            counts.strict_extension_exact_results.end());
  const auto hash_results = [](const std::vector<VerifiedResultIdentity>& values) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const auto& result : values) {
      hash_u64(hash, result.job_index);
      hash_u64(hash, result.request);
      hash_u64(hash, result.segment_origin);
      hash_u64(hash, result.factor);
      hash_u64(hash, result.prime_count);
      hash_bytes(hash, result.nonce.data(), result.nonce.size());
      hash_bytes(hash,
                 reinterpret_cast<const std::uint8_t*>(result.target_hex.data()),
                 result.target_hex.size());
      hash_bytes(hash,
                 reinterpret_cast<const std::uint8_t*>(
                     result.candidate_hex.data()),
                 result.candidate_hex.size());
    }
    return hash;
  };
  counts.result_hash = hash_results(counts.first_exact_results);
  counts.strict_extension_result_hash =
      hash_results(counts.strict_extension_exact_results);
}

struct PrpContext {
  const Config& config;
  const mpz_class& target;
  const mpz_class& base;
  const mpz_class& primorial;
  const std::array<std::uint32_t, 7>& offsets;
  std::uint32_t primorial_number;
  std::uint64_t segment_origin;
  std::uint32_t job_index = 0U;
  std::uint32_t request = 0U;
  std::uint64_t primorial_offset = 0U;
};

struct alignas(64) PrpWorkerScratch {
  Counts counts;
  std::exception_ptr failure;
  std::vector<mpz_class> candidates;
  std::array<std::uint64_t, kFermatBatchSize> factors{};
  std::array<std::uint32_t,
             kFermatBatchSize * kFermatMaxWords> packed{};
  std::array<std::uint32_t, kFermatBatchSize> is_prime{};
};

struct PrpScratch {
  explicit PrpScratch(std::size_t worker_count,
                      bool conventional_batch)
      : workers(worker_count) {
    if (conventional_batch)
      for (auto& worker : workers)
        worker.candidates.resize(kFermatBatchSize);
  }

  std::vector<PrpWorkerScratch> workers;
};

void reset_counts(Counts& counts) {
  counts.positions = 0U;
  counts.strict_prefix.fill(0U);
  counts.prime_count_histogram.fill(0U);
  counts.member_tested.fill(0U);
  counts.member_passed.fill(0U);
  counts.prp_qualified = 0U;
  counts.exact_qualified = 0U;
  counts.exact_rejected = 0U;
  counts.strict_extension_tested = 0U;
  counts.strict_extension_prp_qualified = 0U;
  counts.strict_extension_exact_tested = 0U;
  counts.strict_extension_exact_qualified = 0U;
  counts.strict_extension_exact_rejected = 0U;
  counts.batch_q0_lanes = 0U;
  counts.batch_q0_passes = 0U;
  counts.scalar_q0_lanes = 0U;
  counts.gmp_candidate_materializations = 0U;
  counts.result_hash = 1469598103934665603ULL;
  counts.strict_extension_result_hash = 1469598103934665603ULL;
  counts.first_exact_factors.clear();
  counts.first_exact_results.clear();
  counts.strict_extension_exact_factors.clear();
  counts.strict_extension_exact_results.clear();
  counts.prp_diagnostics = {};
}

void process_candidate(const PrpContext& context, Counts& local,
                       std::uint64_t factor, const mpz_class& candidate,
                       std::optional<bool> known_first,
                       std::optional<bool> known_second = std::nullopt) {
  const bool time_q1plus = context.config.prp_phase_timing &&
      known_first.has_value() && known_first.value();
  const auto q1plus_begin = time_q1plus
      ? Clock::now() : Clock::time_point{};
  if (time_q1plus) ++local.prp_diagnostics.q1plus_candidates;
  std::array<bool, 7> verdicts{};
  bool prefix_alive = true;
  std::uint32_t observed_primes = 0U;
  ++local.strict_prefix[0];
  for (std::size_t member = 0U; member < verdicts.size(); ++member) {
    if (context.config.tuple_policy == TuplePolicy::strict_prefix &&
        !prefix_alive)
      break;
    ++local.member_tested[member];
    verdicts[member] = member == 0U && known_first.has_value()
        ? known_first.value()
        : member == 1U && known_second.has_value() ? known_second.value()
        : prp_test(candidate + context.offsets[member], context.config.prp);
    if (verdicts[member]) {
      ++observed_primes;
      ++local.member_passed[member];
      if (prefix_alive) ++local.strict_prefix[member + 1U];
    } else {
      prefix_alive = false;
      if (context.config.tuple_policy == TuplePolicy::riecoin_v1_min5 &&
          (member < 2U || observed_primes + (6U - member) < 5U))
        break;
    }
  }
  ++local.prime_count_histogram[observed_primes];
  std::uint32_t prp_count = 0U;
  const bool prp_qualifies =
      qualified(verdicts, context.config.tuple_policy, prp_count);
  if (time_q1plus)
    local.prp_diagnostics.q1plus_worker_ms += elapsed_ms(q1plus_begin);
  if (!prp_qualifies) return;
  ++local.prp_qualified;

  bool strict_extension_prp_pass = false;
  if (context.config.strict_extension_offset != 0U) {
    const auto extension_begin = context.config.prp_phase_timing
        ? Clock::now() : Clock::time_point{};
    ++local.strict_extension_tested;
    strict_extension_prp_pass = prp_test(
        candidate + context.config.strict_extension_offset,
        context.config.prp);
    if (strict_extension_prp_pass)
      ++local.strict_extension_prp_qualified;
    if (context.config.prp_phase_timing)
      local.prp_diagnostics.strict_extension_prp_worker_ms +=
          elapsed_ms(extension_begin);
  }

  const auto exact_begin = context.config.prp_phase_timing
      ? Clock::now() : Clock::time_point{};
  std::array<bool, 7> verified{};
  for (std::size_t member = 0U; member < verified.size(); ++member)
    verified[member] = exact_test(candidate + context.offsets[member],
                                  context.config.exact_rounds);
  std::uint32_t verified_count = 0U;
  if (qualified(verified, context.config.tuple_policy, verified_count)) {
    ++local.exact_qualified;
    const NonceV1 nonce = encode_nonce(
        static_cast<std::uint16_t>(context.primorial_number), factor,
        context.primorial_offset);
    if (reconstruct_nonce_candidate(context.target, context.primorial,
                                    context.primorial_number, nonce) != candidate)
      throw std::runtime_error("nonce roundtrip mismatch");
    local.first_exact_factors.push_back(factor);
    const VerifiedResultIdentity identity{
        context.job_index, context.request, context.segment_origin,
        factor, verified_count, nonce.bytes, mpz_hex(context.target),
        mpz_hex(candidate)};
    local.first_exact_results.push_back(identity);
    if (context.config.strict_extension_offset != 0U &&
        strict_extension_prp_pass) {
      const auto extension_exact_begin = context.config.prp_phase_timing
          ? Clock::now() : Clock::time_point{};
      ++local.strict_extension_exact_tested;
      if (exact_test(candidate + context.config.strict_extension_offset,
                     context.config.exact_rounds)) {
        ++local.strict_extension_exact_qualified;
        local.strict_extension_exact_factors.push_back(factor);
        local.strict_extension_exact_results.push_back(identity);
      } else {
        ++local.strict_extension_exact_rejected;
      }
      if (context.config.prp_phase_timing)
        local.prp_diagnostics.strict_extension_exact_worker_ms +=
            elapsed_ms(extension_exact_begin);
    }
  } else {
    ++local.exact_rejected;
  }
  if (context.config.prp_phase_timing)
    local.prp_diagnostics.exact_worker_ms += elapsed_ms(exact_begin);
}

Counts process_survivors(const PrpContext& context,
                         const std::vector<std::uint32_t>& survivors,
                         CpuWorkerPool* worker_pool = nullptr,
                         RuntimeStats* runtime_stats = nullptr,
                         PrpScratch* prp_scratch = nullptr) {
  const bool global_batch_partition =
      context.config.fermat_backend ==
          FermatBackend::rieminer2507_global_batch &&
      context.config.prp == Prp::fermat2 &&
      context.config.tuple_policy == TuplePolicy::strict_prefix;
  const std::size_t full_batches = survivors.size() / kFermatBatchSize;
  const std::size_t available_units = global_batch_partition
      ? (std::max<std::size_t>)(1U, full_batches)
      : (survivors.empty() ? 1U : survivors.size());
  const std::size_t workers_count = (std::max<std::size_t>)(
      1U, (std::min<std::size_t>)(context.config.threads, available_units));
  std::vector<Counts> fresh_locals;
  std::vector<std::exception_ptr> fresh_failures;
  if (prp_scratch == nullptr) {
    fresh_locals.resize(workers_count);
    fresh_failures.resize(workers_count);
  } else {
    if (prp_scratch->workers.size() < workers_count)
      throw std::logic_error("persistent PRP scratch narrower than partition");
    for (std::size_t worker = 0U; worker < workers_count; ++worker) {
      reset_counts(prp_scratch->workers[worker].counts);
      prp_scratch->workers[worker].failure = nullptr;
    }
  }
  const auto local_for = [&](std::size_t worker) -> Counts& {
    return prp_scratch == nullptr ? fresh_locals[worker]
                                  : prp_scratch->workers[worker].counts;
  };
  const auto failure_for = [&](std::size_t worker) -> std::exception_ptr& {
    return prp_scratch == nullptr ? fresh_failures[worker]
                                  : prp_scratch->workers[worker].failure;
  };
  const auto run_worker = [&](std::size_t worker) {
    const auto worker_begin = context.config.prp_phase_timing
        ? Clock::now() : Clock::time_point{};
    const std::size_t begin = global_batch_partition
        ? (full_batches * worker / workers_count) * kFermatBatchSize
        : survivors.size() * worker / workers_count;
    const std::size_t end = global_batch_partition
        ? (worker + 1U == workers_count
               ? survivors.size()
               : (full_batches * (worker + 1U) / workers_count) *
                     kFermatBatchSize)
        : survivors.size() * (worker + 1U) / workers_count;
    try {
        Counts& local = local_for(worker);
        const auto process_one = [&](std::uint64_t factor,
                                     const mpz_class& candidate,
                                     std::optional<bool> known_first) {
          process_candidate(context, local, factor, candidate, known_first);
        };

        std::size_t index = begin;
        const bool conventional_batch =
            context.config.fermat_backend == FermatBackend::rieminer2507_batch ||
            context.config.fermat_backend ==
                FermatBackend::rieminer2507_global_batch;
        const bool direct_batch = context.config.fermat_backend ==
            FermatBackend::rieminer2507_direct_batch;
        if ((conventional_batch || direct_batch) &&
            context.config.prp == Prp::fermat2 &&
            context.config.tuple_policy == TuplePolicy::strict_prefix) {
          if (!cpu_has_avx2())
            throw std::runtime_error("rieMiner batch backend requires AVX2");
          std::optional<DirectCandidateBuilder> direct_builder;
          if (direct_batch)
            direct_builder.emplace(context.base, context.primorial);
          PrpWorkerScratch* worker_scratch = prp_scratch == nullptr
              ? nullptr : &prp_scratch->workers[worker];
          FermatWords direct_cursor_words{};
          std::uint64_t direct_cursor_factor = 0U;
          bool direct_cursor_valid = false;
          while (index + kFermatBatchSize <= end) {
            const auto prepare_begin = context.config.prp_phase_timing
                ? Clock::now() : Clock::time_point{};
            std::vector<mpz_class> fresh_candidates;
            std::array<std::uint64_t, kFermatBatchSize> fresh_factors{};
            std::array<std::uint32_t,
                       kFermatBatchSize * kFermatMaxWords> fresh_packed{};
            std::array<std::uint32_t, kFermatBatchSize> fresh_is_prime{};
            auto& candidates = worker_scratch == nullptr
                ? fresh_candidates : worker_scratch->candidates;
            auto& factors = worker_scratch == nullptr
                ? fresh_factors : worker_scratch->factors;
            auto& packed = worker_scratch == nullptr
                ? fresh_packed : worker_scratch->packed;
            auto& is_prime = worker_scratch == nullptr
                ? fresh_is_prime : worker_scratch->is_prime;
            if (conventional_batch) {
              if (worker_scratch == nullptr)
                candidates.resize(kFermatBatchSize);
              else if (candidates.size() != kFermatBatchSize)
                throw std::logic_error("persistent PRP candidate scratch size");
            }
            if (worker_scratch != nullptr) is_prime.fill(0U);
            std::size_t n_size = 0U;
            std::size_t n_bits = 0U;
            bool same_size = true;
            for (std::size_t batch = 0U; batch < kFermatBatchSize; ++batch) {
              factors[batch] = context.segment_origin + survivors[index + batch];
              std::size_t current_size = 0U;
              std::size_t current_bits = 0U;
              if (direct_batch) {
                if (direct_cursor_valid &&
                    factors[batch] >= direct_cursor_factor &&
                    factors[batch] - direct_cursor_factor <=
                        std::numeric_limits<std::uint32_t>::max()) {
                  current_size = direct_builder->advance(
                      static_cast<std::uint32_t>(factors[batch] -
                                                 direct_cursor_factor),
                      direct_cursor_words);
                } else {
                  current_size = direct_builder->build(factors[batch], 0U,
                                                        direct_cursor_words);
                }
                direct_cursor_factor = factors[batch];
                direct_cursor_valid = current_size != 0U;
                if (current_size != 0U) {
                  current_bits = (current_size - 1U) * 32U +
                      std::bit_width(direct_cursor_words[current_size - 1U]);
                  if (batch == 0U) n_size = current_size;
                  if (current_size == n_size)
                    std::copy_n(direct_cursor_words.begin(), current_size,
                                packed.begin() + batch * n_size);
                }
              } else {
                candidates[batch] = context.base +
                    context.primorial * mpz_from_u64(factors[batch]);
                ++local.gmp_candidate_materializations;
                current_bits =
                    mpz_sizeinbase(candidates[batch].get_mpz_t(), 2);
                current_size =
                    (mpz_sizeinbase(candidates[batch].get_mpz_t(), 2) + 31U) /
                    32U;
                if (batch == 0U) n_size = current_size;
                if (current_size == n_size && n_size <= kFermatMaxWords)
                  std::memcpy(packed.data() + batch * n_size,
                              candidates[batch].get_mpz_t()->_mp_d,
                              n_size * sizeof(std::uint32_t));
              }
              // ISPC receives one normalization shift for the whole batch,
              // so equal word counts alone do not establish its precondition.
              if (batch == 0U) {
                n_size = current_size;
                n_bits = current_bits;
              } else {
                same_size = same_size && current_size == n_size &&
                            current_bits == n_bits;
              }
            }
            if (context.config.prp_phase_timing) {
              local.prp_diagnostics.q0_batch_prepare_worker_ms +=
                  elapsed_ms(prepare_begin);
            }
            ++local.prp_diagnostics.q0_batch_calls;
            if (!same_size || n_size < 6U || n_size > 64U) {
              for (std::size_t batch = 0U; batch < kFermatBatchSize; ++batch) {
                if (direct_batch) {
                  const mpz_class candidate = context.base +
                      context.primorial * mpz_from_u64(factors[batch]);
                  ++local.gmp_candidate_materializations;
                  ++local.scalar_q0_lanes;
                  process_one(factors[batch], candidate, std::nullopt);
                  continue;
                }
                ++local.scalar_q0_lanes;
                process_one(factors[batch], candidates[batch], std::nullopt);
              }
            } else {
              const auto fermat_begin = context.config.prp_phase_timing
                  ? Clock::now() : Clock::time_point{};
              horizon_fermat_test(static_cast<int>(n_size),
                         static_cast<int>(kFermatBatchSize),
                         packed.data(), is_prime.data(), cpu_has_avx512());
              if (context.config.prp_phase_timing)
                local.prp_diagnostics.q0_batch_fermat_worker_ms +=
                    elapsed_ms(fermat_begin);
              local.batch_q0_lanes += kFermatBatchSize;
              for (std::size_t batch = 0U; batch < kFermatBatchSize; ++batch) {
                const bool first_pass = is_prime[batch] != 0U;
                local.batch_q0_passes += first_pass ? 1U : 0U;
                if (direct_batch && !first_pass) {
                  ++local.strict_prefix[0];
                  ++local.member_tested[0];
                  ++local.prime_count_histogram[0];
                  continue;
                }
                if (direct_batch) {
                  const mpz_class candidate = context.base +
                      context.primorial * mpz_from_u64(factors[batch]);
                  ++local.gmp_candidate_materializations;
                  process_one(factors[batch], candidate, first_pass);
                  continue;
                }
                process_one(factors[batch], candidates[batch], first_pass);
              }
            }
            index += kFermatBatchSize;
          }
        }
        const auto scalar_tail_begin = context.config.prp_phase_timing
            ? Clock::now() : Clock::time_point{};
        const std::size_t scalar_tail_begin_index = index;
        for (; index < end; ++index) {
          const std::uint64_t factor =
              context.segment_origin + survivors[index];
          const mpz_class candidate = context.base +
              context.primorial * mpz_from_u64(factor);
          ++local.scalar_q0_lanes;
          ++local.gmp_candidate_materializations;
          process_one(factor, candidate, std::nullopt);
        }
        if (context.config.prp_phase_timing) {
          local.prp_diagnostics.scalar_tail_worker_ms +=
              elapsed_ms(scalar_tail_begin);
          local.prp_diagnostics.scalar_tail_candidates +=
              index - scalar_tail_begin_index;
        }
    } catch (...) {
      failure_for(worker) = std::current_exception();
    }
    if (context.config.prp_phase_timing)
      local_for(worker).prp_diagnostics.worker_total_sum_ms +=
          elapsed_ms(worker_begin);
  };
  if (worker_pool != nullptr) {
    if (workers_count > worker_pool->size())
      throw std::logic_error("CPU worker pool narrower than PRP partition");
    if (runtime_stats != nullptr) {
      ++runtime_stats->prp_pool_dispatches;
      runtime_stats->prp_pool_worker_wakeups += worker_pool->size();
      runtime_stats->prp_pool_inactive_wakeups +=
          worker_pool->size() - workers_count;
    }
    worker_pool->dispatch(workers_count, run_worker);
  } else {
    if (runtime_stats != nullptr) {
      ++runtime_stats->prp_ephemeral_teams;
      runtime_stats->prp_ephemeral_workers_created += workers_count;
    }
    std::vector<std::thread> workers;
    workers.reserve(workers_count);
    for (std::size_t worker = 0U; worker < workers_count; ++worker)
      workers.emplace_back(run_worker, worker);
    for (auto& worker : workers) worker.join();
  }
  for (std::size_t worker = 0U; worker < workers_count; ++worker)
    if (failure_for(worker)) std::rethrow_exception(failure_for(worker));

  Counts total;
  for (std::size_t worker = 0U; worker < workers_count; ++worker) {
    const Counts& local = local_for(worker);
    for (std::size_t i = 0U; i < 8U; ++i) {
      total.strict_prefix[i] += local.strict_prefix[i];
      total.prime_count_histogram[i] += local.prime_count_histogram[i];
    }
    for (std::size_t i = 0U; i < 7U; ++i) {
      total.member_tested[i] += local.member_tested[i];
      total.member_passed[i] += local.member_passed[i];
    }
    total.prp_qualified += local.prp_qualified;
    total.exact_qualified += local.exact_qualified;
    total.exact_rejected += local.exact_rejected;
    total.strict_extension_tested += local.strict_extension_tested;
    total.strict_extension_prp_qualified +=
        local.strict_extension_prp_qualified;
    total.strict_extension_exact_tested +=
        local.strict_extension_exact_tested;
    total.strict_extension_exact_qualified +=
        local.strict_extension_exact_qualified;
    total.strict_extension_exact_rejected +=
        local.strict_extension_exact_rejected;
    total.batch_q0_lanes += local.batch_q0_lanes;
    total.batch_q0_passes += local.batch_q0_passes;
    total.scalar_q0_lanes += local.scalar_q0_lanes;
    total.gmp_candidate_materializations +=
        local.gmp_candidate_materializations;
    total.prp_diagnostics.q0_batch_prepare_worker_ms +=
        local.prp_diagnostics.q0_batch_prepare_worker_ms;
    total.prp_diagnostics.q0_batch_fermat_worker_ms +=
        local.prp_diagnostics.q0_batch_fermat_worker_ms;
    total.prp_diagnostics.q1plus_worker_ms +=
        local.prp_diagnostics.q1plus_worker_ms;
    total.prp_diagnostics.exact_worker_ms +=
        local.prp_diagnostics.exact_worker_ms;
    total.prp_diagnostics.strict_extension_prp_worker_ms +=
        local.prp_diagnostics.strict_extension_prp_worker_ms;
    total.prp_diagnostics.strict_extension_exact_worker_ms +=
        local.prp_diagnostics.strict_extension_exact_worker_ms;
    total.prp_diagnostics.scalar_tail_worker_ms +=
        local.prp_diagnostics.scalar_tail_worker_ms;
    total.prp_diagnostics.worker_total_sum_ms +=
        local.prp_diagnostics.worker_total_sum_ms;
    total.prp_diagnostics.worker_critical_sum_ms = (std::max)(
        total.prp_diagnostics.worker_critical_sum_ms,
        local.prp_diagnostics.worker_total_sum_ms);
    total.prp_diagnostics.q0_batch_calls +=
        local.prp_diagnostics.q0_batch_calls;
    total.prp_diagnostics.q1plus_candidates +=
        local.prp_diagnostics.q1plus_candidates;
    total.prp_diagnostics.scalar_tail_candidates +=
        local.prp_diagnostics.scalar_tail_candidates;
    total.first_exact_factors.insert(total.first_exact_factors.end(),
                                     local.first_exact_factors.begin(),
                                     local.first_exact_factors.end());
    total.first_exact_results.insert(total.first_exact_results.end(),
                                     local.first_exact_results.begin(),
                                     local.first_exact_results.end());
    total.strict_extension_exact_factors.insert(
        total.strict_extension_exact_factors.end(),
        local.strict_extension_exact_factors.begin(),
        local.strict_extension_exact_factors.end());
    total.strict_extension_exact_results.insert(
        total.strict_extension_exact_results.end(),
        local.strict_extension_exact_results.begin(),
        local.strict_extension_exact_results.end());
  }
  finalize_result_identity(total);
  return total;
}

void add_counts(Counts& total, const Counts& part) {
  for (std::size_t i = 0U; i < 8U; ++i) {
    total.strict_prefix[i] += part.strict_prefix[i];
    total.prime_count_histogram[i] += part.prime_count_histogram[i];
  }
  for (std::size_t i = 0U; i < 7U; ++i) {
    total.member_tested[i] += part.member_tested[i];
    total.member_passed[i] += part.member_passed[i];
  }
  total.prp_qualified += part.prp_qualified;
  total.exact_qualified += part.exact_qualified;
  total.exact_rejected += part.exact_rejected;
  total.strict_extension_tested += part.strict_extension_tested;
  total.strict_extension_prp_qualified +=
      part.strict_extension_prp_qualified;
  total.strict_extension_exact_tested +=
      part.strict_extension_exact_tested;
  total.strict_extension_exact_qualified +=
      part.strict_extension_exact_qualified;
  total.strict_extension_exact_rejected +=
      part.strict_extension_exact_rejected;
  total.batch_q0_lanes += part.batch_q0_lanes;
  total.batch_q0_passes += part.batch_q0_passes;
  total.scalar_q0_lanes += part.scalar_q0_lanes;
  total.gmp_candidate_materializations += part.gmp_candidate_materializations;
  total.prp_diagnostics.q0_batch_prepare_worker_ms +=
      part.prp_diagnostics.q0_batch_prepare_worker_ms;
  total.prp_diagnostics.q0_batch_fermat_worker_ms +=
      part.prp_diagnostics.q0_batch_fermat_worker_ms;
  total.prp_diagnostics.q1plus_worker_ms +=
      part.prp_diagnostics.q1plus_worker_ms;
  total.prp_diagnostics.exact_worker_ms +=
      part.prp_diagnostics.exact_worker_ms;
  total.prp_diagnostics.strict_extension_prp_worker_ms +=
      part.prp_diagnostics.strict_extension_prp_worker_ms;
  total.prp_diagnostics.strict_extension_exact_worker_ms +=
      part.prp_diagnostics.strict_extension_exact_worker_ms;
  total.prp_diagnostics.scalar_tail_worker_ms +=
      part.prp_diagnostics.scalar_tail_worker_ms;
  total.prp_diagnostics.worker_total_sum_ms +=
      part.prp_diagnostics.worker_total_sum_ms;
  total.prp_diagnostics.worker_critical_sum_ms +=
      part.prp_diagnostics.worker_critical_sum_ms;
  total.prp_diagnostics.q0_batch_calls += part.prp_diagnostics.q0_batch_calls;
  total.prp_diagnostics.q1plus_candidates +=
      part.prp_diagnostics.q1plus_candidates;
  total.prp_diagnostics.scalar_tail_candidates +=
      part.prp_diagnostics.scalar_tail_candidates;
  total.first_exact_factors.insert(total.first_exact_factors.end(),
                                   part.first_exact_factors.begin(),
                                   part.first_exact_factors.end());
  total.first_exact_results.insert(total.first_exact_results.end(),
                                   part.first_exact_results.begin(),
                                   part.first_exact_results.end());
  total.strict_extension_exact_factors.insert(
      total.strict_extension_exact_factors.end(),
      part.strict_extension_exact_factors.begin(),
      part.strict_extension_exact_factors.end());
  total.strict_extension_exact_results.insert(
      total.strict_extension_exact_results.end(),
      part.strict_extension_exact_results.begin(),
      part.strict_extension_exact_results.end());
  finalize_result_identity(total);
}

struct StreamJobContext {
  StreamJobContext(const mpz_class& target_value, const mpz_class& base_value,
                   const mpz_class& primorial, std::uint32_t job,
                   std::uint32_t request_value,
                   std::uint64_t primorial_offset_value)
      : target(target_value), base(base_value), builder(base, primorial),
        job_index(job), request(request_value),
        primorial_offset(primorial_offset_value) {
    if (!builder.supported())
      throw std::runtime_error(
          "stream Q0 direct candidate geometry exceeds packed backend");
  }

  mpz_class target;
  mpz_class base;
  DirectCandidateBuilder builder;
  std::uint32_t job_index = 0U;
  std::uint32_t request = 0U;
  std::uint64_t primorial_offset = 0U;
  std::uint64_t pending_lanes = 0U;
  bool input_closed = false;
};

struct StreamQ0Lane {
  StreamJobContext* job = nullptr;
  std::uint64_t segment_origin = 0U;
  std::uint64_t factor = 0U;
  FermatWords words{};
  std::uint32_t word_count = 0U;
};

class Q0StreamBatcher {
 public:
  Q0StreamBatcher(const Config& config, const mpz_class& primorial,
                  const std::array<std::uint32_t, 7>& offsets,
                  std::uint32_t primorial_number, CpuWorkerPool& worker_pool,
                  PrpScratch& scratch, RuntimeStats& runtime_stats)
      : config_(config), primorial_(primorial), offsets_(offsets),
        primorial_number_(primorial_number),
        worker_pool_(worker_pool), scratch_(scratch),
        runtime_stats_(runtime_stats),
        window_lanes_(q0_queue_capacity(config, worker_pool.size())),
        rebalance_q1_(config.fermat_backend ==
                      FermatBackend::rieminer2507_stream_rebalance) {
    if (window_lanes_ == 0U || scratch_.workers.size() < worker_pool_.size())
      throw std::logic_error("invalid stream Q0 executor geometry");
    if (config.dynamic_q0_queue && rebalance_q1_)
      throw std::logic_error("dynamic Q0 queue owns its per-chunk tail verdicts");
    if (config.batch_q1 && (!config.dynamic_q0_queue || config.prp != Prp::fermat2))
      throw std::logic_error("Q1 vector compaction requires dynamic Fermat queue");
  }

  StreamJobContext* make_job(
      const mpz_class& target, const mpz_class& base,
      std::uint32_t job_index, std::uint32_t request,
      std::uint64_t primorial_offset = 0U) {
    if (primorial_offset == 0U) primorial_offset = config_.primorial_offset;
    auto job = std::make_unique<StreamJobContext>(
        target, base, primorial_, job_index, request, primorial_offset);
    StreamJobContext* result = job.get();
    jobs_.push_back(std::move(job));
    ++runtime_stats_.q0_stream_contexts;
    runtime_stats_.q0_stream_max_live_contexts = (std::max)(
        runtime_stats_.q0_stream_max_live_contexts,
        static_cast<std::uint64_t>(jobs_.size()));
    return result;
  }

  Counts append(StreamJobContext* job,
                 std::uint64_t segment_origin,
                 const std::vector<std::uint32_t>& survivors) {
    if (!job || job->input_closed)
      throw std::invalid_argument("missing or closed stream Q0 job context");
    Counts emitted;
    for (const std::uint32_t survivor : survivors) {
      if (segment_origin >
          std::numeric_limits<std::uint64_t>::max() - survivor)
        throw std::overflow_error("stream Q0 factor identity overflow");
      StreamQ0Lane lane;
      lane.job = job;
      lane.segment_origin = segment_origin;
      lane.factor = segment_origin + survivor;
      const std::size_t words =
          job->builder.build(lane.factor, 0U, lane.words);
      if (words < 6U || words > kFermatMaxWords)
        throw std::runtime_error("unsupported stream Q0 packed candidate size");
      lane.word_count = static_cast<std::uint32_t>(words);
      // setup_fermat returns one shared normalization shift. Group by exact
      // bit length, not merely storage words, to preserve every Q0 verdict.
      const std::size_t bits = (words - 1U) * 32U +
          std::bit_width(lane.words[words - 1U]);
      auto& bucket = buckets_[bits];
      bucket.push_back(std::move(lane));
      ++job->pending_lanes;
      ++pending_lanes_;
      ++runtime_stats_.q0_stream_lanes_enqueued;
      runtime_stats_.q0_stream_max_pending = (std::max)(
          runtime_stats_.q0_stream_max_pending, pending_lanes_);
      if (bucket.size() == window_lanes_) {
        add_counts(emitted, flush_bucket(bits, false));
      } else if (pending_lanes_ == window_lanes_) {
        for (std::size_t bucket_bits = kFermatMinBits;
             bucket_bits <= kFermatMaxBits; ++bucket_bits)
          if (!buckets_[bucket_bits].empty())
            add_counts(emitted, flush_bucket(bucket_bits, false));
      }
    }
    return emitted;
  }

  void close_job(StreamJobContext* job) {
    if (!job || job->input_closed)
      throw std::invalid_argument("missing or already closed stream Q0 job");
    job->input_closed = true;
    collect_retired_jobs();
  }

  Counts flush() {
    for (auto& job : jobs_) job->input_closed = true;
    Counts emitted;
    for (std::size_t bits = kFermatMinBits; bits <= kFermatMaxBits; ++bits)
      if (!buckets_[bits].empty())
        add_counts(emitted, flush_bucket(bits, true));
    if (pending_lanes_ != 0U)
      throw std::logic_error("stream Q0 terminal drain retained lanes");
    collect_retired_jobs();
    if (!jobs_.empty())
      throw std::logic_error("stream Q0 terminal drain retained contexts");
    return emitted;
  }

  std::uint64_t cancel() {
    const std::uint64_t cancelled = pending_lanes_;
    for (auto& bucket : buckets_)
      std::vector<StreamQ0Lane>().swap(bucket);
    cached_empty_bucket_ = 0U;
    for (auto& job : jobs_) {
      job->pending_lanes = 0U;
      job->input_closed = true;
    }
    jobs_.clear();
    pending_lanes_ = 0U;
    runtime_stats_.q0_stream_lanes_cancelled += cancelled;
    return cancelled;
  }

  std::uint64_t pending_lanes() const { return pending_lanes_; }

 private:
  void collect_retired_jobs() {
    for (auto iterator = jobs_.begin(); iterator != jobs_.end();) {
      if ((*iterator)->input_closed && (*iterator)->pending_lanes == 0U) {
        iterator = jobs_.erase(iterator);
        ++runtime_stats_.q0_stream_contexts_retired;
      } else {
        ++iterator;
      }
    }
  }

  Counts flush_bucket(std::size_t bit_count, bool terminal) {
    auto& lanes = buckets_[bit_count];
    if (lanes.empty()) return {};
    const std::size_t word_count = (bit_count + 31U) / 32U;
    const bool use_simd = cpu_has_avx2();
    const auto ifma_limbs=(word_count*32U+51U)/52U;
    const bool vector_q1=config_.batch_q1 && use_simd &&
        horizon_ifma52_enabled() &&
        (ifma_limbs==20U || ifma_limbs==24U || ifma_limbs==25U ||
         ifma_limbs==30U || ifma_limbs==40U);
    if (lanes.size() > window_lanes_)
      throw std::logic_error("stream Q0 bucket exceeded bounded window");
    const std::size_t group_count =
        (lanes.size() + kFermatBatchSize - 1U) / kFermatBatchSize;
    if (group_count == 0U ||
        (!config_.dynamic_q0_queue && group_count > worker_pool_.size()))
      throw std::logic_error("stream Q0 invalid group count");
    const std::size_t active_workers =
        (std::min)(group_count, worker_pool_.size());
    std::vector<std::uint8_t> q0_verdicts;
    if (vector_q1) q0_verdicts.resize(lanes.size());

    bool crosses_segment = false;
    bool crosses_job = false;
    for (std::size_t index = 1U; index < lanes.size(); ++index) {
      crosses_segment = crosses_segment ||
          lanes[index].segment_origin != lanes.front().segment_origin;
      crosses_job = crosses_job ||
          lanes[index].job->job_index != lanes.front().job->job_index ||
          lanes[index].job->request != lanes.front().job->request ||
          lanes[index].job->primorial_offset !=
              lanes.front().job->primorial_offset;
    }

    std::uint64_t padding_lanes = 0U;
    for (std::size_t worker = 0U; worker < active_workers; ++worker) {
      reset_counts(scratch_.workers[worker].counts);
      scratch_.workers[worker].failure = nullptr;
    }
    for (std::size_t group = 0U; group < group_count; ++group) {
      const std::size_t begin = group * kFermatBatchSize;
      const std::size_t real = (std::min)(
          kFermatBatchSize, lanes.size() - begin);
      const std::size_t aligned = (real + 15U) / 16U * 16U;
      if (use_simd) padding_lanes += aligned - real;
    }

    const auto run_worker = [&](std::size_t worker, std::size_t group) {
      PrpWorkerScratch& local_scratch = scratch_.workers[worker];
      Counts& local = local_scratch.counts;
      const auto worker_begin = config_.prp_phase_timing
          ? Clock::now() : Clock::time_point{};
      try {
        const std::size_t begin = group * kFermatBatchSize;
        const std::size_t real = (std::min)(
            kFermatBatchSize, lanes.size() - begin);
        if (!use_simd) {
          // Preserve the same stream identities, drain/cancellation and tuple
          // verifier while never entering the AVX2/AVX512 primitive.
          const auto scalar_begin = config_.prp_phase_timing
              ? Clock::now() : Clock::time_point{};
          for (std::size_t lane_index = 0U; lane_index < real; ++lane_index) {
            const StreamQ0Lane& lane = lanes[begin + lane_index];
            mpz_class candidate;
            mpz_import(candidate.get_mpz_t(), word_count, -1,
                       sizeof(std::uint32_t), 0, 0, lane.words.data());
            ++local.gmp_candidate_materializations;
            ++local.scalar_q0_lanes;
            const PrpContext context{
                config_, lane.job->target, lane.job->base, primorial_, offsets_,
                primorial_number_, lane.segment_origin,
                lane.job->job_index, lane.job->request,
                lane.job->primorial_offset};
            process_candidate(context, local, lane.factor, candidate, std::nullopt);
          }
          if (config_.prp_phase_timing) {
            local.prp_diagnostics.scalar_tail_worker_ms += elapsed_ms(scalar_begin);
            local.prp_diagnostics.scalar_tail_candidates += real;
          }
        } else {
        const std::size_t aligned = (real + 15U) / 16U * 16U;
        const auto prepare_begin = config_.prp_phase_timing
            ? Clock::now() : Clock::time_point{};
        local_scratch.is_prime.fill(0U);
        for (std::size_t lane_index = 0U; lane_index < real; ++lane_index) {
          const StreamQ0Lane& lane = lanes[begin + lane_index];
          std::copy_n(
              lane.words.begin(), word_count,
              local_scratch.packed.begin() + lane_index * word_count);
        }
        for (std::size_t lane_index = real; lane_index < aligned; ++lane_index)
          std::copy_n(
              lanes[begin + real - 1U].words.begin(), word_count,
              local_scratch.packed.begin() + lane_index * word_count);
        if (config_.prp_phase_timing) {
          local.prp_diagnostics.q0_batch_prepare_worker_ms +=
              elapsed_ms(prepare_begin);
        }
        ++local.prp_diagnostics.q0_batch_calls;
        const auto fermat_begin = config_.prp_phase_timing
            ? Clock::now() : Clock::time_point{};
        horizon_fermat_test(static_cast<int>(word_count), static_cast<int>(aligned),
                   local_scratch.packed.data(),
                   local_scratch.is_prime.data(), cpu_has_avx512());
        if (config_.prp_phase_timing)
          local.prp_diagnostics.q0_batch_fermat_worker_ms +=
              elapsed_ms(fermat_begin);

        local.batch_q0_lanes += real;
        for (std::size_t lane_index = 0U; lane_index < real; ++lane_index) {
          const StreamQ0Lane& lane = lanes[begin + lane_index];
          const bool first_pass = local_scratch.is_prime[lane_index] != 0U;
          local.batch_q0_passes += first_pass ? 1U : 0U;
          if (!first_pass) {
            ++local.strict_prefix[0];
            ++local.member_tested[0];
            ++local.prime_count_histogram[0];
            continue;
          }
          if (vector_q1) {q0_verdicts[begin + lane_index] = 1U; continue;}
          if (rebalance_q1_) continue;
          mpz_class candidate;
          mpz_import(candidate.get_mpz_t(), word_count, -1,
                     sizeof(std::uint32_t), 0, 0, lane.words.data());
          ++local.gmp_candidate_materializations;
          const PrpContext context{
              config_, lane.job->target, lane.job->base, primorial_, offsets_,
              primorial_number_, lane.segment_origin,
              lane.job->job_index, lane.job->request,
              lane.job->primorial_offset};
          process_candidate(context, local, lane.factor, candidate, first_pass);
        }
        }  // SIMD route; scalar fallback already processed the complete tuple.
      } catch (...) {
        local_scratch.failure = std::current_exception();
      }
      if (config_.prp_phase_timing)
        local.prp_diagnostics.worker_total_sum_ms += elapsed_ms(worker_begin);
    };

    ++runtime_stats_.prp_pool_dispatches;
    runtime_stats_.prp_pool_worker_wakeups += worker_pool_.size();
    runtime_stats_.prp_pool_inactive_wakeups +=
        worker_pool_.size() - active_workers;
    std::atomic<std::size_t> next_group{0U};
    worker_pool_.dispatch(active_workers, [&](std::size_t worker) {
      if (!config_.dynamic_q0_queue) { run_worker(worker, worker); return; }
      for (;;) {
        const auto group = next_group.fetch_add(1U, std::memory_order_relaxed);
        if (group >= group_count) break;
        run_worker(worker, group);
        if (scratch_.workers[worker].failure) break;
      }
    });
    for (std::size_t worker = 0U; worker < active_workers; ++worker)
      if (scratch_.workers[worker].failure)
        std::rethrow_exception(scratch_.workers[worker].failure);

    Counts total;
    for (std::size_t worker = 0U; worker < active_workers; ++worker)
      add_counts(total, scratch_.workers[worker].counts);
    if (vector_q1) {
      std::vector<std::size_t> selected;
      selected.reserve(static_cast<std::size_t>(total.batch_q0_passes));
      for (std::size_t i=0; i<q0_verdicts.size(); ++i)
        if (q0_verdicts[i]) selected.push_back(i);
      if (selected.size()!=total.batch_q0_passes)
        throw std::logic_error("Q1 compacted population mismatch");
      const auto groups=(selected.size()+kFermatBatchSize-1U)/kFermatBatchSize;
      const auto workers=(std::min)(groups,worker_pool_.size());
      for(std::size_t w=0;w<workers;++w) {
        reset_counts(scratch_.workers[w].counts);
        scratch_.workers[w].failure=nullptr;
      }
      std::atomic<std::size_t> next{0U};
      if(workers) worker_pool_.dispatch(workers,[&](std::size_t worker) {
        auto& state=scratch_.workers[worker];
        auto& local=state.counts;
        const auto started=Clock::now();
        try {
          for(;;) {
            const auto group=next.fetch_add(1U,std::memory_order_relaxed);
            if(group>=groups)break;
            const auto begin=group*kFermatBatchSize;
            const auto real=(std::min)(kFermatBatchSize,selected.size()-begin);
            const auto aligned=(real+15U)/16U*16U;
            std::array<bool,kFermatBatchSize> overflow{};
            for(std::size_t i=0;i<real;++i) {
              const auto& lane=lanes[selected[begin+i]];
              std::uint64_t carry=offsets_[1];
              for(std::size_t j=0;j<word_count;++j) {
                const auto value=std::uint64_t(lane.words[j])+carry;
                state.packed[i*word_count+j]=static_cast<std::uint32_t>(value);
                carry=value>>32U;
              }
              overflow[i]=carry!=0;
              if(overflow[i])std::copy_n(lane.words.begin(),word_count,
                                         state.packed.begin()+i*word_count);
            }
            for(std::size_t i=real;i<aligned;++i)
              std::copy_n(state.packed.begin()+(real-1U)*word_count,word_count,
                           state.packed.begin()+i*word_count);
            const auto vector_begin=Clock::now();
            horizon_fermat_test(static_cast<int>(word_count),static_cast<int>(aligned),
                               state.packed.data(),state.is_prime.data(),cpu_has_avx512());
            local.prp_diagnostics.q1plus_worker_ms+=elapsed_ms(vector_begin);
            for(std::size_t i=0;i<real;++i) {
              const auto& lane=lanes[selected[begin+i]];
              mpz_class candidate;
              mpz_import(candidate.get_mpz_t(),word_count,-1,sizeof(std::uint32_t),
                         0,0,lane.words.data());
              ++local.gmp_candidate_materializations;
              const PrpContext context{config_,lane.job->target,lane.job->base,
                primorial_,offsets_,primorial_number_,lane.segment_origin,
                lane.job->job_index,lane.job->request,lane.job->primorial_offset};
              const std::optional<bool> second=overflow[i] ? std::nullopt :
                  std::optional<bool>(state.is_prime[i]!=0U);
              process_candidate(context,local,lane.factor,candidate,true,second);
            }
          }
        }catch(...){state.failure=std::current_exception();}
        local.prp_diagnostics.worker_total_sum_ms+=elapsed_ms(started);
      });
      if(workers) {
        ++runtime_stats_.prp_pool_dispatches;
        runtime_stats_.prp_pool_worker_wakeups+=worker_pool_.size();
        runtime_stats_.prp_pool_inactive_wakeups+=worker_pool_.size()-workers;
      }
      for(std::size_t w=0;w<workers;++w) {
        if(scratch_.workers[w].failure)std::rethrow_exception(scratch_.workers[w].failure);
        add_counts(total,scratch_.workers[w].counts);
      }
    }
    if (rebalance_q1_ && use_simd) {
      std::vector<std::size_t> q1_lanes;
      q1_lanes.reserve(static_cast<std::size_t>(total.batch_q0_passes));
      for (std::size_t worker = 0U; worker < group_count; ++worker) {
        const std::size_t begin = worker * kFermatBatchSize;
        const std::size_t real = (std::min)(
            kFermatBatchSize, lanes.size() - begin);
        for (std::size_t lane_index = 0U; lane_index < real; ++lane_index)
          if (scratch_.workers[worker].is_prime[lane_index] != 0U)
            q1_lanes.push_back(begin + lane_index);
      }
      if (q1_lanes.size() != total.batch_q0_passes)
        throw std::logic_error("stream Q1 rebalance pass ledger mismatch");
      if (!q1_lanes.empty()) {
        const std::size_t q1_workers = (std::min)(
            worker_pool_.size(), q1_lanes.size());
        for (std::size_t worker = 0U; worker < q1_workers; ++worker) {
          reset_counts(scratch_.workers[worker].counts);
          scratch_.workers[worker].failure = nullptr;
        }
        const auto run_q1_worker = [&](std::size_t worker) {
          PrpWorkerScratch& local_scratch = scratch_.workers[worker];
          Counts& local = local_scratch.counts;
          const auto worker_begin = config_.prp_phase_timing
              ? Clock::now() : Clock::time_point{};
          try {
            const std::size_t begin = q1_lanes.size() * worker / q1_workers;
            const std::size_t end =
                q1_lanes.size() * (worker + 1U) / q1_workers;
            for (std::size_t index = begin; index < end; ++index) {
              const StreamQ0Lane& lane = lanes[q1_lanes[index]];
              mpz_class candidate;
              mpz_import(candidate.get_mpz_t(), word_count, -1,
                         sizeof(std::uint32_t), 0, 0, lane.words.data());
              ++local.gmp_candidate_materializations;
              const PrpContext context{
                  config_, lane.job->target, lane.job->base, primorial_,
                  offsets_, primorial_number_,
                  lane.segment_origin, lane.job->job_index,
                  lane.job->request, lane.job->primorial_offset};
              process_candidate(context, local, lane.factor, candidate, true);
            }
          } catch (...) {
            local_scratch.failure = std::current_exception();
          }
          if (config_.prp_phase_timing)
            local.prp_diagnostics.worker_total_sum_ms +=
                elapsed_ms(worker_begin);
        };
        ++runtime_stats_.prp_pool_dispatches;
        runtime_stats_.prp_pool_worker_wakeups += worker_pool_.size();
        runtime_stats_.prp_pool_inactive_wakeups +=
            worker_pool_.size() - q1_workers;
        ++runtime_stats_.q1_rebalance_dispatches;
        runtime_stats_.q1_rebalance_candidates += q1_lanes.size();
        runtime_stats_.q1_rebalance_worker_wakeups += worker_pool_.size();
        runtime_stats_.q1_rebalance_inactive_wakeups +=
            worker_pool_.size() - q1_workers;
        worker_pool_.dispatch(q1_workers, run_q1_worker);
        for (std::size_t worker = 0U; worker < q1_workers; ++worker)
          if (scratch_.workers[worker].failure)
            std::rethrow_exception(scratch_.workers[worker].failure);
        for (std::size_t worker = 0U; worker < q1_workers; ++worker)
          add_counts(total, scratch_.workers[worker].counts);
      }
    }
    const std::uint64_t committed = lanes.size();
    runtime_stats_.q0_stream_lanes_committed += committed;
    runtime_stats_.q0_stream_padding_lanes += padding_lanes;
    if (use_simd) {
      runtime_stats_.q0_stream_kernel_calls += group_count;
      runtime_stats_.q0_stream_kernel_lanes += committed + padding_lanes;
    } else {
      runtime_stats_.q0_stream_scalar_lanes += committed;
    }
    ++runtime_stats_.q0_stream_flushes;
    if (terminal)
      ++runtime_stats_.q0_stream_terminal_flushes;
    else
      ++runtime_stats_.q0_stream_capacity_flushes;
    if (crosses_segment)
      ++runtime_stats_.q0_stream_cross_segment_flushes;
    if (crosses_job) ++runtime_stats_.q0_stream_cross_job_flushes;
    for (const StreamQ0Lane& lane : lanes) {
      if (!lane.job || lane.job->pending_lanes == 0U)
        throw std::logic_error("stream Q0 context pending-lane underflow");
      --lane.job->pending_lanes;
    }
    pending_lanes_ -= committed;
    lanes.clear();
    // Retain only one empty bucket's allocation. Exact-bit grouping must not
    // accumulate a full window of historical capacity at every bit length.
    // The common fixed-width route keeps reusing its existing allocation.
    if (cached_empty_bucket_ != 0U && cached_empty_bucket_ != bit_count &&
        buckets_[cached_empty_bucket_].empty())
      std::vector<StreamQ0Lane>().swap(buckets_[cached_empty_bucket_]);
    cached_empty_bucket_ = bit_count;
    collect_retired_jobs();
    return total;
  }

  const Config& config_;
  const mpz_class& primorial_;
  const std::array<std::uint32_t, 7>& offsets_;
  std::uint32_t primorial_number_ = 0U;
  CpuWorkerPool& worker_pool_;
  PrpScratch& scratch_;
  RuntimeStats& runtime_stats_;
  std::size_t window_lanes_ = 0U;
  std::array<std::vector<StreamQ0Lane>, kFermatMaxBits + 1U> buckets_{};
  std::size_t cached_empty_bucket_ = 0U;
  std::list<std::unique_ptr<StreamJobContext>> jobs_;
  std::uint64_t pending_lanes_ = 0U;
  bool rebalance_q1_ = false;
};

void audit_bitmap_range(const std::vector<std::uint64_t>& words,
                        std::uint64_t bitmap_count,
                        std::uint64_t range_begin, std::uint64_t count,
                        const std::vector<std::uint32_t>& primes,
                        const std::vector<std::uint32_t>& roots,
                        std::uint64_t factor_origin,
                        std::uint32_t sample_limit, Exactness& exactness) {
  if (range_begin > bitmap_count || count > bitmap_count - range_begin)
    throw std::out_of_range("CPU audit microview exceeds macro bitmap");
  if (sample_limit == 0U) return;
  for (std::uint64_t local = 0U; local < count; ++local) {
    const std::uint64_t bitmap_factor = range_begin + local;
    const bool survivor =
        ((words[static_cast<std::size_t>(bitmap_factor >> 6U)] >>
          (bitmap_factor & 63ULL)) & 1ULL) != 0U;
    if (survivor && exactness.survivor_samples < sample_limit) {
      ++exactness.survivor_samples;
      for (std::size_t pi = 0U; pi < primes.size(); ++pi) {
        const std::uint32_t p = primes[pi];
        const std::uint32_t absolute_mod =
            static_cast<std::uint32_t>((factor_origin + local) % p);
        for (std::size_t member = 0U; member < 7U; ++member)
          if (absolute_mod == roots[pi * 7U + member])
            ++exactness.survivor_divisibility_mismatches;
      }
    } else if (!survivor && exactness.rejected_samples < sample_limit) {
      ++exactness.rejected_samples;
      bool divisor_found = false;
      for (std::size_t pi = 0U; pi < primes.size() && !divisor_found; ++pi) {
        const std::uint32_t p = primes[pi];
        const std::uint32_t absolute_mod =
            static_cast<std::uint32_t>((factor_origin + local) % p);
        for (std::size_t member = 0U; member < 7U; ++member)
          divisor_found = divisor_found || absolute_mod == roots[pi * 7U + member];
      }
      if (!divisor_found) ++exactness.rejected_without_divisor;
    }
    if (exactness.survivor_samples >= sample_limit &&
        exactness.rejected_samples >= sample_limit) break;
  }
}

void audit_bitmap(const std::vector<std::uint64_t>& words,
                  std::uint64_t count,
                  const std::vector<std::uint32_t>& primes,
                  const std::vector<std::uint32_t>& roots,
                  std::uint64_t factor_origin, std::uint32_t sample_limit,
                  Exactness& exactness) {
  audit_bitmap_range(words, count, 0U, count, primes, roots, factor_origin,
                     sample_limit, exactness);
}

void audit_bitmap_range(
    const std::vector<std::uint64_t>& words, std::uint64_t bitmap_count,
    std::uint64_t range_begin, std::uint64_t count,
    const CpuRootPlan& plan, const std::vector<std::uint32_t>& root_factors,
    const std::array<std::uint32_t, 7>& offsets,
    RootRepresentation representation, std::uint64_t factor_origin,
    std::uint32_t sample_limit, Exactness& exactness,
    RuntimeStats* runtime_stats = nullptr) {
  if (range_begin > bitmap_count || count > bitmap_count - range_begin)
    throw std::out_of_range("CPU audit microview exceeds macro bitmap");
  const std::size_t words_per_prime =
      root_words_per_prime(representation);
  if (root_factors.size() != plan.primes.size() * words_per_prime)
    throw std::invalid_argument("CPU audit root geometry mismatch");
  if (sample_limit == 0U) return;
  std::array<std::uint8_t, 6> gap_codes{};
  if (representation == RootRepresentation::seed_inverse)
    gap_codes = root_gap_codes(offsets);
  const auto has_divisor = [&](std::uint64_t absolute_factor,
                               bool stop_after_first) {
    bool divisor_found = false;
    for (std::size_t pi = 0U; pi < plan.primes.size(); ++pi) {
      const std::uint32_t prime = plan.primes[pi];
      const std::uint32_t factor_mod =
          static_cast<std::uint32_t>(absolute_factor % prime);
      if (representation == RootRepresentation::dense7) {
        const std::uint32_t* roots =
            root_factors.data() + pi * offsets.size();
        for (std::size_t member = 0U; member < offsets.size(); ++member)
          divisor_found = divisor_found || factor_mod == roots[member];
      } else {
        const auto reconstruction_begin = Clock::now();
        const auto roots = reconstruct_prime_roots(
            plan, root_factors, gap_codes, pi);
        if (runtime_stats != nullptr) {
          runtime_stats->audit_reconstruction_ms +=
              elapsed_ms(reconstruction_begin);
          ++runtime_stats->audit_reconstruction_primes;
          runtime_stats->audit_reconstruction_members +=
              offsets.size() - 1U;
        }
        for (const std::uint32_t root : roots)
          divisor_found = divisor_found || factor_mod == root;
      }
      if (stop_after_first && divisor_found) break;
    }
    return divisor_found;
  };
  for (std::uint64_t local = 0U; local < count; ++local) {
    const std::uint64_t bitmap_factor = range_begin + local;
    const bool survivor =
        ((words[static_cast<std::size_t>(bitmap_factor >> 6U)] >>
          (bitmap_factor & 63ULL)) & 1ULL) != 0U;
    if (survivor && exactness.survivor_samples < sample_limit) {
      ++exactness.survivor_samples;
      if (has_divisor(factor_origin + local, false))
        ++exactness.survivor_divisibility_mismatches;
    } else if (!survivor && exactness.rejected_samples < sample_limit) {
      ++exactness.rejected_samples;
      if (!has_divisor(factor_origin + local, true))
        ++exactness.rejected_without_divisor;
    }
    if (exactness.survivor_samples >= sample_limit &&
        exactness.rejected_samples >= sample_limit)
      break;
  }
}

void audit_bitmap(
    const std::vector<std::uint64_t>& words, std::uint64_t count,
    const CpuRootPlan& plan, const std::vector<std::uint32_t>& root_factors,
    const std::array<std::uint32_t, 7>& offsets,
    RootRepresentation representation, std::uint64_t factor_origin,
    std::uint32_t sample_limit, Exactness& exactness,
    RuntimeStats* runtime_stats = nullptr) {
  audit_bitmap_range(words, count, 0U, count, plan, root_factors, offsets,
                     representation, factor_origin, sample_limit, exactness,
                     runtime_stats);
}

template <std::size_t N>
std::string json_array(const std::array<std::uint64_t, N>& values) {
  std::ostringstream out;
  out << '[';
  for (std::size_t i = 0U; i < values.size(); ++i) {
    if (i != 0U) out << ',';
    out << values[i];
  }
  out << ']';
  return out.str();
}

std::string json_vector(const std::vector<std::uint64_t>& values,
                        std::size_t limit = 16U) {
  std::ostringstream out;
  out << '[';
  const std::size_t count = (std::min)(values.size(), limit);
  for (std::size_t i = 0U; i < count; ++i) {
    if (i != 0U) out << ',';
    out << '"' << values[i] << '"';
  }
  out << ']';
  return out.str();
}

std::string hex_bytes(const std::array<std::uint8_t, 32>& bytes) {
  std::ostringstream out;
  out << std::hex << std::setfill('0');
  for (const std::uint8_t byte : bytes)
    out << std::setw(2) << static_cast<unsigned>(byte);
  return out.str();
}

std::string json_exact_results(
    const std::vector<VerifiedResultIdentity>& values,
    std::size_t limit = 16U) {
  std::ostringstream out;
  out << '[';
  const std::size_t count = (std::min)(values.size(), limit);
  for (std::size_t index = 0U; index < count; ++index) {
    if (index != 0U) out << ',';
    const auto& value = values[index];
    out << "{\"job_index\":" << value.job_index
        << ",\"request\":" << value.request
        << ",\"segment_origin\":\"" << value.segment_origin << "\""
        << ",\"factor\":\"" << value.factor << "\""
        << ",\"prime_count\":" << value.prime_count
        << ",\"nonce_hex\":\"" << hex_bytes(value.nonce) << "\""
        << ",\"target_hex\":\""
        << json_escape(value.target_hex) << "\""
        << ",\"candidate_hex\":\""
        << json_escape(value.candidate_hex) << "\"}";
  }
  out << ']';
  return out.str();
}

void write_atomic(const std::filesystem::path& path, const std::string& text) {
  if (path.empty()) return;
  const std::filesystem::path temporary = path.string() + ".tmp";
  {
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    if (!file) throw std::runtime_error("unable to open output temporary file");
    file << text << '\n';
    file.flush();
    if (!file) throw std::runtime_error("unable to write output temporary file");
  }
  std::error_code error;
  std::filesystem::remove(path, error);
  error.clear();
  std::filesystem::rename(temporary, path, error);
  if (error) throw std::runtime_error("unable to publish output JSON: " + error.message());
}

struct RunResult {
  Config config;
  FermatBackend requested_fermat_backend = FermatBackend::gmp_scalar;
  std::uint32_t primorial_number = 0U;
  mpz_class primorial;
  std::uint64_t jobs_started = 0U;
  std::uint64_t jobs_completed = 0U;
  Counts counts;
  ReceiptStats receipts;
  RuntimeStats runtime_stats;
  Timings timings;
  Exactness exactness;
  PrimePlanReceipt prime_plan_receipt;
  bool cancelled = false;
};

bool cancellation_requested(const Config& config) {
  return config.cancel_flag != nullptr &&
      config.cancel_flag->load(std::memory_order_acquire);
}

struct PipelineIdentity {
  std::uint64_t ticket = 0U;
  std::uint32_t job_index = 0U;
  std::uint32_t request = 0U;
  std::uint32_t segment_index = 0U;
  std::uint64_t absolute_origin = 0U;
  std::uint64_t count = 0U;
  bool last_in_job = false;
};

bool operator==(const PipelineIdentity& left, const PipelineIdentity& right) {
  return left.ticket == right.ticket && left.job_index == right.job_index &&
      left.request == right.request &&
      left.segment_index == right.segment_index &&
      left.absolute_origin == right.absolute_origin &&
      left.count == right.count && left.last_in_job == right.last_in_job;
}

enum class PipelineSlotPhase { free, producing, ready, consuming };

struct PipelineSlot {
  PipelineIdentity identity{};
  mpz_class target;
  mpz_class base;
  std::vector<std::uint32_t> survivors;
  std::exception_ptr failure;
  PipelineSlotPhase phase = PipelineSlotPhase::free;
};

class PipelineRing {
 public:
  explicit PipelineRing(std::uint32_t active_slots)
      : active_slots_(active_slots) {
    if (active_slots_ == 0U || active_slots_ > slots_.size())
      throw std::invalid_argument("CPU pipeline supports one or two slots");
  }

  PipelineSlot* begin_produce(const PipelineIdentity& identity) {
    const auto wait_begin = Clock::now();
    std::unique_lock<std::mutex> lock(mutex_);
    if (identity.ticket != next_producer_)
      throw std::logic_error("nonmonotone CPU pipeline producer ticket");
    PipelineSlot& slot = slots_[index(identity.ticket)];
    free_cv_.wait(lock, [&]() {
      return cancelled_ || slot.phase == PipelineSlotPhase::free;
    });
    producer_blocked_ms_ += elapsed_ms(wait_begin);
    if (cancelled_) return nullptr;
    slot.identity = identity;
    slot.failure = nullptr;
    slot.phase = PipelineSlotPhase::producing;
    ++next_producer_;
    return &slot;
  }

  bool publish(PipelineSlot& slot) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (slot.phase != PipelineSlotPhase::producing)
      throw std::logic_error("out-of-phase CPU pipeline publication");
    if (cancelled_) {
      slot.phase = PipelineSlotPhase::free;
      free_cv_.notify_all();
      return false;
    }
    slot.phase = PipelineSlotPhase::ready;
    ++ready_count_;
    max_ready_ = (std::max)(max_ready_, ready_count_);
    ready_cv_.notify_all();
    return true;
  }

  PipelineSlot* begin_consume(const PipelineIdentity& identity) {
    const auto wait_begin = Clock::now();
    std::unique_lock<std::mutex> lock(mutex_);
    if (identity.ticket != next_consumer_)
      throw std::logic_error("nonmonotone CPU pipeline consumer ticket");
    PipelineSlot& slot = slots_[index(identity.ticket)];
    ready_cv_.wait(lock, [&]() {
      return cancelled_ || terminal_failure_ ||
          slot.phase == PipelineSlotPhase::ready;
    });
    consumer_blocked_ms_ += elapsed_ms(wait_begin);
    if (slot.phase != PipelineSlotPhase::ready) {
      const std::exception_ptr failure = terminal_failure_;
      lock.unlock();
      if (failure) std::rethrow_exception(failure);
      return nullptr;
    }
    if (!(slot.identity == identity))
      throw std::logic_error("stale or mismatched CPU pipeline slot");
    slot.phase = PipelineSlotPhase::consuming;
    --ready_count_;
    return &slot;
  }

  void finish_consume(PipelineSlot& slot) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (slot.phase != PipelineSlotPhase::consuming ||
        slot.identity.ticket != next_consumer_)
      throw std::logic_error("out-of-phase CPU pipeline commit");
    slot.phase = PipelineSlotPhase::free;
    ++next_consumer_;
    free_cv_.notify_all();
  }

  void producer_done() {
    std::lock_guard<std::mutex> lock(mutex_);
    producer_done_ = true;
    ready_cv_.notify_all();
  }

  void producer_failed(std::exception_ptr failure) {
    std::lock_guard<std::mutex> lock(mutex_);
    terminal_failure_ = failure;
    producer_done_ = true;
    ready_cv_.notify_all();
  }

  void cancel() {
    std::lock_guard<std::mutex> lock(mutex_);
    cancelled_ = true;
    free_cv_.notify_all();
    ready_cv_.notify_all();
  }

  void verify_clean_drain(std::uint64_t expected_units) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!producer_done_ || terminal_failure_ || cancelled_ ||
        next_producer_ != expected_units || next_consumer_ != expected_units ||
        ready_count_ != 0U)
      throw std::logic_error("unclean CPU pipeline terminal receipt");
    for (std::uint32_t index = 0U; index < active_slots_; ++index)
      if (slots_[index].phase != PipelineSlotPhase::free)
        throw std::logic_error("CPU pipeline drained with retained slot");
  }

  double producer_blocked_ms() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return producer_blocked_ms_;
  }
  double consumer_blocked_ms() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return consumer_blocked_ms_;
  }
  std::uint64_t max_ready() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return max_ready_;
  }

 private:
  std::size_t index(std::uint64_t ticket) const {
    return static_cast<std::size_t>(ticket % active_slots_);
  }

  const std::uint32_t active_slots_;
  mutable std::mutex mutex_;
  std::condition_variable free_cv_;
  std::condition_variable ready_cv_;
  std::array<PipelineSlot, 2> slots_{};
  std::uint64_t next_producer_ = 0U;
  std::uint64_t next_consumer_ = 0U;
  std::uint64_t ready_count_ = 0U;
  std::uint64_t max_ready_ = 0U;
  double producer_blocked_ms_ = 0.0;
  double consumer_blocked_ms_ = 0.0;
  std::exception_ptr terminal_failure_;
  bool producer_done_ = false;
  bool cancelled_ = false;
};

PipelineIdentity pipeline_identity(const Config& config,
                                   std::uint64_t segment_capacity,
                                   std::uint64_t segments_per_job,
                                   std::uint64_t ticket) {
  const std::uint64_t job64 = ticket / segments_per_job;
  const std::uint64_t segment64 = ticket % segments_per_job;
  if (job64 > std::numeric_limits<std::uint32_t>::max() ||
      segment64 > std::numeric_limits<std::uint32_t>::max() ||
      job64 > std::numeric_limits<std::uint32_t>::max() - config.request_start)
    throw std::overflow_error("CPU pipeline identity overflow");
  const std::uint64_t local_origin = segment64 * segment_capacity;
  const std::uint64_t count = (std::min)(
      segment_capacity, config.factor_count - local_origin);
  return {ticket, static_cast<std::uint32_t>(job64),
          static_cast<std::uint32_t>(config.request_start + job64),
          static_cast<std::uint32_t>(segment64),
          config.factor_origin + local_origin, count,
          segment64 + 1U == segments_per_job};
}

void add_runtime_stats(RuntimeStats& total, const RuntimeStats& part) {
  total.prp_pool_dispatches += part.prp_pool_dispatches;
  total.prp_pool_worker_wakeups += part.prp_pool_worker_wakeups;
  total.prp_pool_inactive_wakeups += part.prp_pool_inactive_wakeups;
  total.prp_ephemeral_teams += part.prp_ephemeral_teams;
  total.prp_ephemeral_workers_created += part.prp_ephemeral_workers_created;
  total.persistent_workers_created += part.persistent_workers_created;
  total.persistent_prp_scratch_workers +=
      part.persistent_prp_scratch_workers;
  total.root_pool_dispatches += part.root_pool_dispatches;
  total.root_pool_worker_wakeups += part.root_pool_worker_wakeups;
  total.root_recurrence_updates += part.root_recurrence_updates;
  total.root_recurrence_limb_words += part.root_recurrence_limb_words;
  total.root_recurrence_factor_words_updated +=
      part.root_recurrence_factor_words_updated;
  total.root_identity_reuses += part.root_identity_reuses;
  total.root_identity_rebuilds += part.root_identity_rebuilds;
  total.root_identity_transitions += part.root_identity_transitions;
  total.prime_table_capacity_bytes = (std::max)(
      total.prime_table_capacity_bytes, part.prime_table_capacity_bytes);
  total.root_plan_prime_capacity_bytes = (std::max)(
      total.root_plan_prime_capacity_bytes,
      part.root_plan_prime_capacity_bytes);
  total.root_plan_inverse_capacity_bytes = (std::max)(
      total.root_plan_inverse_capacity_bytes,
      part.root_plan_inverse_capacity_bytes);
  total.root_factor_capacity_bytes = (std::max)(
      total.root_factor_capacity_bytes, part.root_factor_capacity_bytes);
  total.root_factor_dense_equivalent_bytes = (std::max)(
      total.root_factor_dense_equivalent_bytes,
      part.root_factor_dense_equivalent_bytes);
  total.root_state_capacity_bytes = (std::max)(
      total.root_state_capacity_bytes, part.root_state_capacity_bytes);
  total.root_state_dense_equivalent_bytes = (std::max)(
      total.root_state_dense_equivalent_bytes,
      part.root_state_dense_equivalent_bytes);
  total.root_storage_capacity_bytes = (std::max)(
      total.root_storage_capacity_bytes, part.root_storage_capacity_bytes);
  total.root_storage_dense_equivalent_bytes = (std::max)(
      total.root_storage_dense_equivalent_bytes,
      part.root_storage_dense_equivalent_bytes);
  total.root_storage_saved_vs_dense_bytes = (std::max)(
      total.root_storage_saved_vs_dense_bytes,
      part.root_storage_saved_vs_dense_bytes);
  total.root_factor_reallocations += part.root_factor_reallocations;
  total.root_reconstruction_primes += part.root_reconstruction_primes;
  total.root_reconstruction_members += part.root_reconstruction_members;
  total.root_reconstruction_batches += part.root_reconstruction_batches;
  total.root_reconstruction_worker_ms +=
      part.root_reconstruction_worker_ms;
  total.sieve_mark_worker_ms += part.sieve_mark_worker_ms;
  total.root_fused_mark_batches += part.root_fused_mark_batches;
  total.root_fused_mark_worker_ms += part.root_fused_mark_worker_ms;
  total.root_timing_scratch_capacity_entries = (std::max)(
      total.root_timing_scratch_capacity_entries,
      part.root_timing_scratch_capacity_entries);
  total.root_timing_scratch_reallocations +=
      part.root_timing_scratch_reallocations;
  total.audit_reconstruction_primes += part.audit_reconstruction_primes;
  total.audit_reconstruction_members += part.audit_reconstruction_members;
  total.audit_reconstruction_ms += part.audit_reconstruction_ms;
  total.sieve_pool_dispatches += part.sieve_pool_dispatches;
  total.sieve_pool_worker_wakeups += part.sieve_pool_worker_wakeups;
  total.sieve_ephemeral_teams += part.sieve_ephemeral_teams;
  total.sieve_ephemeral_workers_created +=
      part.sieve_ephemeral_workers_created;
  total.persistent_sieve_scratch_workers +=
      part.persistent_sieve_scratch_workers;
  total.sieve_macro_volumes += part.sieve_macro_volumes;
  total.sieve_micro_segments += part.sieve_micro_segments;
  total.sieve_macro_positions += part.sieve_macro_positions;
  total.sieve_micro_positions_committed +=
      part.sieve_micro_positions_committed;
  total.sieve_macro_positions_discarded +=
      part.sieve_macro_positions_discarded;
  total.sieve_bitmap_capacity_words = (std::max)(
      total.sieve_bitmap_capacity_words, part.sieve_bitmap_capacity_words);
  total.sieve_bitmap_reallocations += part.sieve_bitmap_reallocations;
  total.sieve_bitmap_clear_words += part.sieve_bitmap_clear_words;
  total.sieve_bitmap_merge_words += part.sieve_bitmap_merge_words;
  total.sieve_origin_rebases += part.sieve_origin_rebases;
  total.pipeline_units_prepared += part.pipeline_units_prepared;
  total.pipeline_units_committed += part.pipeline_units_committed;
  total.pipeline_max_ready = (std::max)(total.pipeline_max_ready,
                                        part.pipeline_max_ready);
  total.pipeline_coordinator_threads_created +=
      part.pipeline_coordinator_threads_created;
  total.q0_stream_lanes_enqueued += part.q0_stream_lanes_enqueued;
  total.q0_stream_lanes_committed += part.q0_stream_lanes_committed;
  total.q0_stream_padding_lanes += part.q0_stream_padding_lanes;
  total.q0_stream_flushes += part.q0_stream_flushes;
  total.q0_stream_contexts += part.q0_stream_contexts;
  total.q0_stream_contexts_retired += part.q0_stream_contexts_retired;
  total.q0_stream_max_live_contexts = (std::max)(
      total.q0_stream_max_live_contexts, part.q0_stream_max_live_contexts);
  total.q0_stream_kernel_calls += part.q0_stream_kernel_calls;
  total.q0_stream_kernel_lanes += part.q0_stream_kernel_lanes;
  total.q0_stream_scalar_lanes += part.q0_stream_scalar_lanes;
  total.q0_stream_max_pending = (std::max)(
      total.q0_stream_max_pending, part.q0_stream_max_pending);
  total.q0_stream_capacity_flushes += part.q0_stream_capacity_flushes;
  total.q0_stream_terminal_flushes += part.q0_stream_terminal_flushes;
  total.q0_stream_cross_segment_flushes +=
      part.q0_stream_cross_segment_flushes;
  total.q0_stream_cross_job_flushes += part.q0_stream_cross_job_flushes;
  total.q0_stream_lanes_cancelled += part.q0_stream_lanes_cancelled;
  total.q1_rebalance_dispatches += part.q1_rebalance_dispatches;
  total.q1_rebalance_candidates += part.q1_rebalance_candidates;
  total.q1_rebalance_worker_wakeups += part.q1_rebalance_worker_wakeups;
  total.q1_rebalance_inactive_wakeups +=
      part.q1_rebalance_inactive_wakeups;
  total.r156_batch_dispatches += part.r156_batch_dispatches;
  total.r156_rootless_work_identities +=
      part.r156_rootless_work_identities;
  total.r156_attempted_primes += part.r156_attempted_primes;
  total.r156_attempted_prime_lanes += part.r156_attempted_prime_lanes;
  total.r156_accepted_prime_lanes += part.r156_accepted_prime_lanes;
  total.r156_member_vector_steps += part.r156_member_vector_steps;
  total.r156_member_scalar_steps += part.r156_member_scalar_steps;
  total.r156_bitmap_marks += part.r156_bitmap_marks;
  total.r156_private_bitmap_peak_bytes = (std::max)(
      total.r156_private_bitmap_peak_bytes,
      part.r156_private_bitmap_peak_bytes);
  total.r156_cancelled_work_lanes += part.r156_cancelled_work_lanes;
  total.r158_affine_batches += part.r158_affine_batches;
  total.r158_general_fallback_batches += part.r158_general_fallback_batches;
  total.r158_affine_schedule_peak_bytes = (std::max)(
      total.r158_affine_schedule_peak_bytes,
      part.r158_affine_schedule_peak_bytes);
  total.r158_wide_step_reductions += part.r158_wide_step_reductions;
  total.r158_signed_residual_adjustments +=
      part.r158_signed_residual_adjustments;
  total.r158_wide_lane_reductions_eliminated +=
      part.r158_wide_lane_reductions_eliminated;
  total.r158_unique_hit_certificates += part.r158_unique_hit_certificates;
  total.r158_unique_hit_lane_tests += part.r158_unique_hit_lane_tests;
  total.r158_unique_hits += part.r158_unique_hits;
  total.r158_progression_calls_avoided +=
      part.r158_progression_calls_avoided;
  total.r158_dense_progression_calls += part.r158_dense_progression_calls;
  total.r158_historical_progression_calls +=
      part.r158_historical_progression_calls;
  total.r158_general_fallback_historical_calls +=
      part.r158_general_fallback_historical_calls;
  total.r167_grid_dispatches += part.r167_grid_dispatches;
  total.r167_offset_lanes = (std::max)(total.r167_offset_lanes,
                                       part.r167_offset_lanes);
  total.r167_jobs_per_offset = (std::max)(total.r167_jobs_per_offset,
                                          part.r167_jobs_per_offset);
  total.r167_total_work_lanes += part.r167_total_work_lanes;
  total.r167_quotient_grid_batches += part.r167_quotient_grid_batches;
  total.r167_r164_fallback_batches += part.r167_r164_fallback_batches;
  total.r167_r157_fallback_batches += part.r167_r157_fallback_batches;
  total.r167_anchor_base_reductions_avoided +=
      part.r167_anchor_base_reductions_avoided;
  total.r167_quotient_reductions += part.r167_quotient_reductions;
  total.r167_anchor_base_input_words_avoided +=
      part.r167_anchor_base_input_words_avoided;
  total.r167_quotient_input_words += part.r167_quotient_input_words;
  total.r167_schedule_quotient_words = (std::max)(
      total.r167_schedule_quotient_words,
      part.r167_schedule_quotient_words);
  total.r167_schedule_anchor_base_words = (std::max)(
      total.r167_schedule_anchor_base_words,
      part.r167_schedule_anchor_base_words);
}

void execute_slot_pipeline(
    const Config& config, const CpuRootPlan& root_plan,
    std::vector<std::uint32_t>& root_factors,
    RunResult& result, CpuWorkerPool& preparation_pool,
    CpuWorkerPool& prp_pool, PrpScratch& prp_scratch) {
  const std::uint64_t segment_capacity = 1ULL << config.sieve_bits;
  const std::uint64_t segments_per_job =
      (config.factor_count + segment_capacity - 1U) / segment_capacity;
  if (segments_per_job == 0U ||
      config.max_jobs >
          std::numeric_limits<std::uint64_t>::max() / segments_per_job)
    throw std::overflow_error("CPU pipeline unit count overflow");
  const std::uint64_t expected_units =
      static_cast<std::uint64_t>(config.max_jobs) * segments_per_job;
  const std::uint32_t active_slots =
      config.pipeline == PipelineMode::slot1 ? 1U : 2U;
  PipelineRing ring(active_slots);
  SieveScratch sieve_scratch(preparation_pool.size());
  RuntimeStats producer_stats;
  producer_stats.persistent_sieve_scratch_workers = preparation_pool.size();
  Timings producer_timings;
  Exactness producer_exactness;
  std::uint64_t producer_jobs_started = 0U;

  Config consumer_config = config;
  consumer_config.threads = static_cast<std::uint32_t>(prp_pool.size());

  const auto thread_setup_begin = Clock::now();
  std::thread producer([&]() {
    try {
      mpz_class current_target;
      mpz_class current_base;
      mpz_class previous_base;
      bool previous_base_valid = false;
      for (std::uint64_t ticket = 0U; ticket < expected_units; ++ticket) {
        const PipelineIdentity identity = pipeline_identity(
            config, segment_capacity, segments_per_job, ticket);
        PipelineSlot* slot = ring.begin_produce(identity);
        if (slot == nullptr) return;
        try {
          if (identity.segment_index == 0U) {
            ++producer_jobs_started;
            if (!config.target_hex.empty()) {
              if (mpz_set_str(current_target.get_mpz_t(),
                              config.target_hex.c_str(), 16) != 0)
                throw std::runtime_error("invalid target hex");
            } else {
              current_target = benchmark_target(
                  config.difficulty, config.height, identity.request);
            }
            mpz_class next_base = candidate_base(
                current_target, result.primorial, config.primorial_offset);
            const auto roots_begin = Clock::now();
            if (previous_base_valid && next_base == previous_base) {
              ++producer_stats.root_identity_reuses;
            } else if (config.root_transition == RootTransition::recurrence &&
                previous_base_valid) {
              ++producer_stats.root_identity_transitions;
              advance_cpu_roots(
                  root_plan, previous_base.get_mpz_t(), next_base.get_mpz_t(),
                  result.primorial.get_mpz_t(), root_factors,
                  &preparation_pool, &producer_stats,
                  config.root_representation);
            } else {
              ++producer_stats.root_identity_rebuilds;
              fill_cpu_roots(root_plan, next_base.get_mpz_t(),
                             kPatterns[config.pattern], root_factors,
                             &preparation_pool, &producer_stats,
                             config.root_representation);
            }
            producer_timings.roots_ms += elapsed_ms(roots_begin);
            if (config.pipeline_fail_after_roots_ticket == identity.ticket)
              throw std::runtime_error(
                  "CPU pipeline failpoint after roots ticket " +
                  std::to_string(identity.ticket));
            previous_base = next_base;
            previous_base_valid = true;
            current_base = std::move(next_base);
          }
          slot->target = current_target;
          slot->base = current_base;
          const auto sieve_begin = Clock::now();
          const auto& words = sieve_partitioned_pooled(
              identity.count, root_plan, root_factors,
              kPatterns[config.pattern], config.root_representation,
              identity.absolute_origin, preparation_pool, sieve_scratch,
              &producer_stats, config.root_mark_mode);
          producer_timings.sieve_ms += elapsed_ms(sieve_begin);
          if (config.pipeline_fail_after_sieve_ticket == identity.ticket)
            throw std::runtime_error(
                "CPU pipeline failpoint after sieve ticket " +
                std::to_string(identity.ticket));
          if (config.oracle_samples != 0U) {
            const auto audit_begin = Clock::now();
            audit_bitmap(words, identity.count, root_plan, root_factors,
                         kPatterns[config.pattern],
                         config.root_representation,
                         identity.absolute_origin, config.oracle_samples,
                         producer_exactness, &producer_stats);
            producer_timings.audit_ms += elapsed_ms(audit_begin);
          }
          const auto compact_begin = Clock::now();
          compact_survivors_into(words, identity.count, slot->survivors);
          producer_timings.compact_ms += elapsed_ms(compact_begin);
          ++producer_stats.pipeline_units_prepared;
        } catch (...) {
          slot->failure = std::current_exception();
        }
        const bool published = ring.publish(*slot);
        if (!published) return;
        if (slot->failure) {
          ring.producer_done();
          return;
        }
      }
      ring.producer_done();
    } catch (...) {
      ring.producer_failed(std::current_exception());
    }
  });
  ++result.runtime_stats.pipeline_coordinator_threads_created;
  result.timings.pipeline_thread_setup_ms = elapsed_ms(thread_setup_begin);

  std::exception_ptr consumer_failure;
  try {
    for (std::uint64_t ticket = 0U; ticket < expected_units; ++ticket) {
      const PipelineIdentity identity = pipeline_identity(
          config, segment_capacity, segments_per_job, ticket);
      PipelineSlot* slot = ring.begin_consume(identity);
      if (slot == nullptr)
        throw std::runtime_error("CPU pipeline cancelled before expected unit");
      try {
        if (slot->failure) std::rethrow_exception(slot->failure);
        if (config.pipeline_fail_prp_ticket == identity.ticket)
          throw std::runtime_error(
              "CPU pipeline failpoint before PRP ticket " +
              std::to_string(identity.ticket));
        const auto prp_begin = Clock::now();
        const PrpContext context{
            consumer_config, slot->target, slot->base, result.primorial,
            kPatterns[config.pattern], result.primorial_number,
            identity.absolute_origin, identity.job_index, identity.request,
            config.primorial_offset};
        const Counts part = process_survivors(
            context, slot->survivors, &prp_pool, &result.runtime_stats,
            &prp_scratch);
        result.timings.prp_ms += elapsed_ms(prp_begin);
        emit_exact_results(config, part);
        add_counts(result.counts, part);
        result.counts.positions += identity.count;
        result.receipts.q0_entered += part.strict_prefix[0];
        result.receipts.q0_passed += part.strict_prefix[1];
        result.receipts.exact_results += part.exact_qualified;
        ++result.receipts.q1_flush_receipts;
        ++result.runtime_stats.pipeline_units_committed;
        if (identity.last_in_job) ++result.jobs_completed;
        ring.finish_consume(*slot);
      } catch (...) {
        const std::exception_ptr failure = std::current_exception();
        try {
          ring.finish_consume(*slot);
        } catch (...) {
        }
        std::rethrow_exception(failure);
      }
    }
  } catch (...) {
    consumer_failure = std::current_exception();
    ring.cancel();
  }

  const auto thread_teardown_begin = Clock::now();
  if (producer.joinable()) producer.join();
  result.timings.pipeline_thread_teardown_ms =
      elapsed_ms(thread_teardown_begin);
  if (consumer_failure) std::rethrow_exception(consumer_failure);

  ring.verify_clean_drain(expected_units);
  result.jobs_started = producer_jobs_started;
  result.exactness = producer_exactness;
  result.timings.roots_ms += producer_timings.roots_ms;
  result.timings.sieve_ms += producer_timings.sieve_ms;
  result.timings.audit_ms += producer_timings.audit_ms;
  result.timings.compact_ms += producer_timings.compact_ms;
  result.timings.pipeline_producer_blocked_ms = ring.producer_blocked_ms();
  result.timings.pipeline_consumer_blocked_ms = ring.consumer_blocked_ms();
  producer_stats.pipeline_max_ready = ring.max_ready();
  add_runtime_stats(result.runtime_stats, producer_stats);
}

#if RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH
#include "riecoin_prime_major_affine_work_batch_r157_integration.inc"
#if RIECOIN_ENABLE_EXPERIMENTAL_R167_OFFSET_GRID
#include "riecoin_persistent_offset_grid_r167_integration.inc"
#endif
#endif

RunResult execute(Config config) {
  const auto process_begin = Clock::now();
  const double cpu_begin = process_cpu_ms();
  if (config.cancel_flag != nullptr && config.pipeline != PipelineMode::bulk)
    throw std::invalid_argument(
        "CPU cancellation currently requires the bulk pipeline");
  apply_local_process_policy(config);
  RunResult result;
  result.requested_fermat_backend = config.fermat_backend;

  const bool r162_mapped = config.prime_plan_read_storage ==
      PrimePlanReadStorage::mapped;
  PrimePlanBundle prime_plan;
#if RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH
  std::optional<R162MappedPrimePlanBundle> mapped_prime_plan;
#endif
  if (r162_mapped) {
#if RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH
    mapped_prime_plan.emplace(
        acquire_mapped_prime_plan_r162(config, result.timings));
    result.primorial_number = mapped_prime_plan->primorial_number;
    result.primorial = std::move(mapped_prime_plan->primorial);
    result.prime_plan_receipt = std::move(mapped_prime_plan->receipt);
#else
    throw std::logic_error("R162 mapped acquisition compile gate mismatch");
#endif
  } else {
    prime_plan = acquire_prime_plan(config, result.timings);
    result.primorial_number = prime_plan.primorial_number;
    result.primorial = std::move(prime_plan.primorial);
    result.prime_plan_receipt = std::move(prime_plan.receipt);
  }
  if (config.fermat_backend == FermatBackend::rieminer2507_auto_batch) {
    bool stream_width_supported = true;
    if (config.factor_count == 0U ||
        config.factor_origin > std::numeric_limits<std::uint64_t>::max() -
                                   (config.factor_count - 1U))
      throw std::overflow_error("auto Fermat factor interval overflow");
    const std::uint64_t last_factor =
        config.factor_origin + config.factor_count - 1U;
    for (std::uint32_t job_index = 0U;
         job_index < config.max_jobs && stream_width_supported; ++job_index) {
      if (job_index >
          std::numeric_limits<std::uint32_t>::max() - config.request_start)
        throw std::overflow_error("auto Fermat request identity overflow");
      const std::uint32_t request = config.request_start + job_index;
      mpz_class target;
      if (!config.target_hex.empty()) {
        if (mpz_set_str(target.get_mpz_t(), config.target_hex.c_str(), 16) != 0)
          throw std::runtime_error("invalid target hex");
      } else {
        target = benchmark_target(config.difficulty, config.height, request);
      }
      const mpz_class base = candidate_base(target, result.primorial,
                                             config.primorial_offset);
      for (const std::uint64_t factor :
           std::array<std::uint64_t, 2>{config.factor_origin, last_factor}) {
        const mpz_class candidate =
            base + result.primorial * mpz_from_u64(factor);
        const std::size_t words =
            (mpz_sizeinbase(candidate.get_mpz_t(), 2) + 31U) / 32U;
        if (words < 6U || words > kFermatMaxWords) {
          stream_width_supported = false;
          break;
        }
      }
    }
    config.fermat_backend = stream_width_supported
        ? FermatBackend::rieminer2507_stream_batch
        : FermatBackend::rieminer2507_global_batch;
  }
  result.config = config;
  const CpuRootPlan root_plan = std::move(prime_plan.root_plan);
  const bool r156_rootless =
      config.root_work_batch == RootWorkBatchMode::r156_prime_major;
  std::size_t root_plan_size = root_plan.primes.size();
#if RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH
  if (mapped_prime_plan.has_value())
    root_plan_size = mapped_prime_plan->root_plan.size();
#endif
  std::vector<std::uint32_t> root_factors;
  if (!r156_rootless)
    root_factors.resize(root_plan_size *
                        root_words_per_prime(config.root_representation));
  result.runtime_stats.prime_table_capacity_bytes = 0U;
  result.runtime_stats.root_plan_prime_capacity_bytes =
      vector_capacity_bytes(root_plan.primes);
  result.runtime_stats.root_plan_inverse_capacity_bytes =
      vector_capacity_bytes(root_plan.primorial_inverses);
  result.runtime_stats.root_factor_capacity_bytes =
      vector_capacity_bytes(root_factors);
  if (root_plan_size >
      std::numeric_limits<std::uint64_t>::max() /
          (kPatterns[config.pattern].size() * sizeof(std::uint32_t)))
    throw std::overflow_error("dense root equivalent byte count overflow");
  result.runtime_stats.root_factor_dense_equivalent_bytes =
      static_cast<std::uint64_t>(root_plan_size) *
      kPatterns[config.pattern].size() * sizeof(std::uint32_t);
  result.runtime_stats.root_state_capacity_bytes = checked_add_bytes(
      checked_add_bytes(result.runtime_stats.root_plan_prime_capacity_bytes,
                        result.runtime_stats.root_plan_inverse_capacity_bytes),
      result.runtime_stats.root_factor_capacity_bytes);
  result.runtime_stats.root_state_dense_equivalent_bytes = checked_add_bytes(
      checked_add_bytes(result.runtime_stats.root_plan_prime_capacity_bytes,
                        result.runtime_stats.root_plan_inverse_capacity_bytes),
      result.runtime_stats.root_factor_dense_equivalent_bytes);
  result.runtime_stats.root_storage_capacity_bytes = checked_add_bytes(
      result.runtime_stats.prime_table_capacity_bytes,
      result.runtime_stats.root_state_capacity_bytes);
  result.runtime_stats.root_storage_dense_equivalent_bytes = checked_add_bytes(
      result.runtime_stats.prime_table_capacity_bytes,
      result.runtime_stats.root_state_dense_equivalent_bytes);
  result.runtime_stats.root_storage_saved_vs_dense_bytes =
      result.runtime_stats.root_storage_dense_equivalent_bytes >=
              result.runtime_stats.root_storage_capacity_bytes
          ? result.runtime_stats.root_storage_dense_equivalent_bytes -
                result.runtime_stats.root_storage_capacity_bytes
          : 0U;
  const auto metric_begin = Clock::now();
  const std::uint64_t segment_capacity = 1ULL << config.sieve_bits;
  const SieveMacroGeometry macro_geometry = sieve_macro_geometry(config);
  if (macro_geometry.position_capacity == 0U)
    throw std::runtime_error("empty sieve macro geometry");
  if (config.sieve_macro_segments > 1U &&
      macro_geometry.scratch_bytes > kMaxSieveMacroScratchBytes)
    throw std::runtime_error(
        "sieve macro scratch exceeds the 512 MiB checked cap");
  if (macro_geometry.word_capacity_per_worker >
      std::numeric_limits<std::size_t>::max())
    throw std::overflow_error("sieve macro word capacity exceeds size_t");
  std::unique_ptr<CpuWorkerPool> worker_pool;
  std::unique_ptr<CpuWorkerPool> preparation_pool;
  if (config.worker_runtime == WorkerRuntime::persistent) {
    const auto pool_begin = Clock::now();
    if (config.pipeline == PipelineMode::bulk) {
      worker_pool = std::make_unique<CpuWorkerPool>(config.threads);
    } else {
      preparation_pool = std::make_unique<CpuWorkerPool>(
          config.pipeline_producer_threads);
      worker_pool = std::make_unique<CpuWorkerPool>(
          config.threads - config.pipeline_producer_threads);
    }
    result.runtime_stats.persistent_workers_created = config.threads;
    result.timings.worker_pool_setup_ms = elapsed_ms(pool_begin);
  }
  std::unique_ptr<PrpScratch> prp_scratch;
  if (config.prp_scratch == PrpScratchMode::persistent) {
    const auto scratch_begin = Clock::now();
    const bool conventional_batch =
        config.fermat_backend == FermatBackend::rieminer2507_batch ||
        config.fermat_backend == FermatBackend::rieminer2507_global_batch;
    const std::uint32_t scratch_workers = config.pipeline == PipelineMode::bulk
        ? config.threads
        : config.threads - config.pipeline_producer_threads;
    prp_scratch = std::make_unique<PrpScratch>(scratch_workers,
                                               conventional_batch);
    result.runtime_stats.persistent_prp_scratch_workers = scratch_workers;
    result.timings.prp_scratch_setup_ms = elapsed_ms(scratch_begin);
  }
  std::unique_ptr<SieveScratch> bulk_sieve_scratch;
  std::vector<std::uint32_t> persistent_survivors;
  if (config.pipeline == PipelineMode::bulk &&
      config.sieve_runtime == SieveRuntime::persistent &&
      !r156_rootless) {
    const auto scratch_begin = Clock::now();
    const std::size_t reserved_words = static_cast<std::size_t>(
        macro_geometry.word_capacity_per_worker);
    bulk_sieve_scratch = std::make_unique<SieveScratch>(config.threads,
                                                        reserved_words);
    result.runtime_stats.persistent_sieve_scratch_workers = config.threads;
    result.runtime_stats.sieve_bitmap_capacity_words =
        bulk_sieve_scratch->capacity_words();
    result.timings.sieve_scratch_setup_ms = elapsed_ms(scratch_begin);
  }
  std::unique_ptr<Q0StreamBatcher> q0_stream;
  if (config.fermat_backend == FermatBackend::rieminer2507_stream_batch ||
      config.fermat_backend ==
          FermatBackend::rieminer2507_stream_rebalance) {
    if (worker_pool == nullptr || prp_scratch == nullptr)
      throw std::logic_error("stream Q0 requires persistent pool and scratch");
    q0_stream = std::make_unique<Q0StreamBatcher>(
        config, result.primorial, kPatterns[config.pattern],
        result.primorial_number, *worker_pool, *prp_scratch,
        result.runtime_stats);
  }
  const auto commit_prp_part = [&](const Counts& part) {
    emit_exact_results(config, part);
    add_counts(result.counts, part);
    result.receipts.q0_entered += part.strict_prefix[0];
    result.receipts.q0_passed += part.strict_prefix[1];
    result.receipts.exact_results += part.exact_qualified;
  };
  if (config.pipeline != PipelineMode::bulk) {
    if (preparation_pool == nullptr || worker_pool == nullptr ||
        prp_scratch == nullptr)
      throw std::logic_error("incomplete CPU slot pipeline runtime");
    execute_slot_pipeline(config, root_plan, root_factors, result,
                          *preparation_pool, *worker_pool, *prp_scratch);
  } else if (r156_rootless) {
#if RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH
    if (worker_pool == nullptr)
      throw std::logic_error("R156 rootless batch requires worker pool");
    if (mapped_prime_plan.has_value()) {
#if RIECOIN_ENABLE_EXPERIMENTAL_R167_OFFSET_GRID
      if (config.primorial_offsets.size() > 1U) {
        execute_r167_persistent_offset_grid(
            config, mapped_prime_plan->root_plan, result, *worker_pool,
            prp_scratch.get(), q0_stream.get(), segment_capacity);
      } else {
#endif
      execute_r156_work_batches(
          config, mapped_prime_plan->root_plan, result, *worker_pool,
          prp_scratch.get(), q0_stream.get(), segment_capacity);
#if RIECOIN_ENABLE_EXPERIMENTAL_R167_OFFSET_GRID
      }
#endif
    } else {
      const r162_plan::SplitPrimePlanView owned_plan(
          std::span<const std::uint32_t>(root_plan.primes),
          std::span<const std::uint32_t>(root_plan.primorial_inverses));
      execute_r156_work_batches(config, owned_plan, result, *worker_pool,
                                prp_scratch.get(), q0_stream.get(),
                                segment_capacity);
    }
#else
    throw std::logic_error("R156 rootless batch compile gate mismatch");
#endif
  } else {
    try {
    bool stop = false;
    mpz_class previous_base;
    bool previous_base_valid = false;
    for (std::uint32_t job_index = 0U;
         job_index < config.max_jobs && !stop; ++job_index) {
    if (cancellation_requested(config)) {
      result.cancelled = true;
      break;
    }
    ++result.jobs_started;
    if (job_index >
        std::numeric_limits<std::uint32_t>::max() - config.request_start)
      throw std::overflow_error("CPU job request identity overflow");
    const std::uint32_t request = config.request_start + job_index;
    mpz_class target;
    if (!config.target_hex.empty()) {
      if (mpz_set_str(target.get_mpz_t(), config.target_hex.c_str(), 16) != 0)
        throw std::runtime_error("invalid target hex");
    } else {
      target = benchmark_target(config.difficulty, config.height, request);
    }
    const mpz_class base = candidate_base(target, result.primorial,
                                           config.primorial_offset);
    StreamJobContext* stream_job = nullptr;
    if (q0_stream != nullptr)
      stream_job = q0_stream->make_job(target, base, job_index, request);
    const auto roots_begin = Clock::now();
    if (previous_base_valid && base == previous_base) {
      ++result.runtime_stats.root_identity_reuses;
    } else if (config.root_transition == RootTransition::recurrence &&
        previous_base_valid) {
      ++result.runtime_stats.root_identity_transitions;
      advance_cpu_roots(
          root_plan, previous_base.get_mpz_t(), base.get_mpz_t(),
          result.primorial.get_mpz_t(), root_factors,
          config.root_fill == RootFillMode::pooled ? worker_pool.get()
                                                   : nullptr,
          &result.runtime_stats, config.root_representation);
    } else {
      ++result.runtime_stats.root_identity_rebuilds;
      fill_cpu_roots(root_plan, base.get_mpz_t(), kPatterns[config.pattern],
                     root_factors,
                     config.root_fill == RootFillMode::pooled
                         ? worker_pool.get() : nullptr,
                     &result.runtime_stats, config.root_representation);
    }
    result.timings.roots_ms += elapsed_ms(roots_begin);
    previous_base = base;
    previous_base_valid = true;

    std::uint64_t local_origin = 0U;
    while (local_origin < config.factor_count) {
      if (config.duration_seconds != 0U && result.counts.positions != 0U &&
          elapsed_ms(metric_begin) >= 1000.0 * config.duration_seconds) {
        stop = true;
        break;
      }
      const std::uint64_t macro_count = (std::min)(
          macro_geometry.position_capacity,
          config.factor_count - local_origin);
      const std::uint64_t macro_absolute_origin =
          config.factor_origin + local_origin;
      const auto sieve_begin = Clock::now();
      std::vector<std::uint64_t> fresh_words;
      const std::vector<std::uint64_t>* words = nullptr;
      if (bulk_sieve_scratch != nullptr) {
        words = &sieve_partitioned_pooled(
            macro_count, root_plan, root_factors, kPatterns[config.pattern],
            config.root_representation, macro_absolute_origin, *worker_pool,
            *bulk_sieve_scratch, &result.runtime_stats,
            config.root_mark_mode);
      } else {
        fresh_words = config.engine == Engine::reference
            ? sieve_reference(macro_count, root_plan, root_factors,
                               kPatterns[config.pattern],
                               config.root_representation,
                               macro_absolute_origin, &result.runtime_stats,
                               config.root_mark_mode)
            : sieve_partitioned(macro_count, root_plan, root_factors,
                                 kPatterns[config.pattern],
                                  config.root_representation,
                                  macro_absolute_origin, config.threads,
                                  &result.runtime_stats,
                                  config.root_mark_mode);
        words = &fresh_words;
        if (config.engine == Engine::partitioned) {
          ++result.runtime_stats.sieve_ephemeral_teams;
          result.runtime_stats.sieve_ephemeral_workers_created +=
              (std::min<std::size_t>)(config.threads,
                                      root_plan.primes.size());
        }
      }
      result.timings.sieve_ms += elapsed_ms(sieve_begin);
      ++result.runtime_stats.sieve_macro_volumes;
      result.runtime_stats.sieve_macro_positions += macro_count;

      std::uint64_t micro_begin = 0U;
      while (micro_begin < macro_count) {
        if (cancellation_requested(config)) {
          result.cancelled = true;
          stop = true;
          discard_sieve_macro_tail(result.runtime_stats, macro_count,
                                   micro_begin);
          break;
        }
        if (config.duration_seconds != 0U &&
            result.counts.positions != 0U &&
            elapsed_ms(metric_begin) >= 1000.0 * config.duration_seconds) {
          stop = true;
          discard_sieve_macro_tail(result.runtime_stats, macro_count,
                                   micro_begin);
          break;
        }
        const std::uint64_t count = (std::min)(
            segment_capacity, macro_count - micro_begin);
        const std::uint64_t absolute_origin =
            macro_absolute_origin + micro_begin;
        if (config.oracle_samples != 0U) {
          const auto audit_begin = Clock::now();
          audit_bitmap_range(
              *words, macro_count, micro_begin, count, root_plan, root_factors,
              kPatterns[config.pattern], config.root_representation,
              absolute_origin, config.oracle_samples, result.exactness,
              &result.runtime_stats);
          result.timings.audit_ms += elapsed_ms(audit_begin);
        }
        const auto compact_begin = Clock::now();
        std::vector<std::uint32_t> fresh_survivors;
        const std::vector<std::uint32_t>* survivors = nullptr;
        if (bulk_sieve_scratch != nullptr) {
          compact_survivors_range_into(*words, macro_count, micro_begin,
                                        count, persistent_survivors);
          survivors = &persistent_survivors;
        } else {
          compact_survivors_range_into(*words, macro_count, micro_begin,
                                        count, fresh_survivors);
          survivors = &fresh_survivors;
        }
        result.timings.compact_ms += elapsed_ms(compact_begin);
        const auto prp_begin = Clock::now();
        Counts part;
        if (q0_stream != nullptr) {
          part = q0_stream->append(stream_job, absolute_origin, *survivors);
        } else {
          const PrpContext context{
              config, target, base, result.primorial,
              kPatterns[config.pattern], result.primorial_number,
              absolute_origin, job_index, request, config.primorial_offset};
          part = process_survivors(
              context, *survivors, worker_pool.get(), &result.runtime_stats,
              prp_scratch.get());
        }
        result.timings.prp_ms += elapsed_ms(prp_begin);
        commit_prp_part(part);
        result.counts.positions += count;
        ++result.runtime_stats.sieve_micro_segments;
        result.runtime_stats.sieve_micro_positions_committed += count;
        if (q0_stream == nullptr) ++result.receipts.q1_flush_receipts;
        micro_begin += count;
        local_origin += count;
      }
      if (stop) break;
      if (micro_begin != macro_count)
        throw std::logic_error("sieve macro microview drain mismatch");
    }
      if (q0_stream != nullptr) q0_stream->close_job(stream_job);
      if (local_origin == config.factor_count) ++result.jobs_completed;
    }
    } catch (const std::exception& error) {
      if (q0_stream != nullptr) {
        std::ostringstream message;
        message << "stream Q0 fail-closed cancellation: enqueued="
                << result.runtime_stats.q0_stream_lanes_enqueued
                << " committed="
                << result.runtime_stats.q0_stream_lanes_committed
                << " pending=" << q0_stream->pending_lanes()
                << " cause=" << error.what();
        throw std::runtime_error(message.str());
      }
      throw;
    }
  }
  if (q0_stream != nullptr && result.cancelled) {
    q0_stream->cancel();
    q0_stream.reset();
  } else if (q0_stream != nullptr) {
    try {
      const auto prp_begin = Clock::now();
      const Counts terminal = q0_stream->flush();
      result.timings.prp_ms += elapsed_ms(prp_begin);
      commit_prp_part(terminal);
      if (q0_stream->pending_lanes() != 0U)
        throw std::logic_error("stream Q0 did not drain before teardown");
      result.receipts.q1_flush_receipts =
          result.runtime_stats.q0_stream_flushes;
      q0_stream.reset();
    } catch (const std::exception& error) {
      std::ostringstream message;
      message << "stream Q0 terminal drain failed: enqueued="
              << result.runtime_stats.q0_stream_lanes_enqueued
              << " committed="
              << result.runtime_stats.q0_stream_lanes_committed
              << " pending=" << q0_stream->pending_lanes()
              << " cause=" << error.what();
      throw std::runtime_error(message.str());
    }
  }
  if (bulk_sieve_scratch != nullptr) {
    const auto teardown_begin = Clock::now();
    bulk_sieve_scratch.reset();
    persistent_survivors.clear();
    persistent_survivors.shrink_to_fit();
    result.timings.sieve_scratch_teardown_ms = elapsed_ms(teardown_begin);
  }
  if (prp_scratch != nullptr) {
    const auto teardown_begin = Clock::now();
    prp_scratch.reset();
    result.timings.prp_scratch_teardown_ms = elapsed_ms(teardown_begin);
  }
  if (worker_pool != nullptr) {
    const auto teardown_begin = Clock::now();
    worker_pool.reset();
    result.timings.worker_pool_teardown_ms += elapsed_ms(teardown_begin);
  }
  if (preparation_pool != nullptr) {
    const auto teardown_begin = Clock::now();
    preparation_pool.reset();
    result.timings.worker_pool_teardown_ms += elapsed_ms(teardown_begin);
  }
  result.timings.metric_wall_ms = elapsed_ms(metric_begin);
  result.timings.process_wall_ms = elapsed_ms(process_begin);
  result.timings.process_cpu_ms = process_cpu_ms() - cpu_begin;
  return result;
}

std::string result_json(const RunResult& result) {
  const bool r156_rootless = result.config.root_work_batch ==
      RootWorkBatchMode::r156_prime_major;
  const bool stream_backend =
      result.config.fermat_backend == FermatBackend::rieminer2507_stream_batch ||
      result.config.fermat_backend ==
          FermatBackend::rieminer2507_stream_rebalance;
  const std::uint64_t active_slots =
      result.config.pipeline == PipelineMode::slot2 ? 2U : 1U;
  const bool pipeline_conservation =
      result.config.pipeline == PipelineMode::bulk ||
      (result.runtime_stats.pipeline_units_prepared ==
           result.runtime_stats.pipeline_units_committed &&
       result.runtime_stats.pipeline_units_committed ==
           result.receipts.q1_flush_receipts &&
       result.runtime_stats.pipeline_max_ready <= active_slots &&
       result.runtime_stats.pipeline_coordinator_threads_created == 1U);
  const bool stream_conservation =
      !stream_backend ||
      (result.runtime_stats.q0_stream_lanes_enqueued ==
            result.runtime_stats.q0_stream_lanes_committed +
                result.runtime_stats.q0_stream_lanes_cancelled &&
       result.runtime_stats.q0_stream_kernel_lanes +
               result.runtime_stats.q0_stream_scalar_lanes ==
           result.runtime_stats.q0_stream_lanes_committed +
               result.runtime_stats.q0_stream_padding_lanes &&
       result.runtime_stats.q0_stream_capacity_flushes +
               result.runtime_stats.q0_stream_terminal_flushes ==
           result.runtime_stats.q0_stream_flushes &&
       result.runtime_stats.q0_stream_max_pending <=
           q0_queue_capacity(result.config, result.config.threads) &&
       result.receipts.q1_flush_receipts ==
           result.runtime_stats.q0_stream_flushes &&
       result.counts.scalar_q0_lanes ==
           result.runtime_stats.q0_stream_scalar_lanes &&
       result.counts.batch_q0_lanes + result.counts.scalar_q0_lanes ==
           result.runtime_stats.q0_stream_lanes_committed);
  const bool rebalance_conservation =
      result.config.fermat_backend !=
          FermatBackend::rieminer2507_stream_rebalance ||
      (result.runtime_stats.q1_rebalance_candidates ==
           result.counts.batch_q0_passes &&
       result.counts.gmp_candidate_materializations ==
            result.runtime_stats.q1_rebalance_candidates +
                result.runtime_stats.q0_stream_scalar_lanes);
  const SieveMacroGeometry macro_geometry =
      sieve_macro_geometry(result.config);
  const std::uint64_t expected_macro_capacity_words =
      macro_geometry.word_capacity_per_worker * result.config.threads;
  const bool sieve_macro_conservation =
      result.config.pipeline != PipelineMode::bulk ||
      (result.runtime_stats.sieve_macro_positions ==
           result.runtime_stats.sieve_micro_positions_committed +
               result.runtime_stats.sieve_macro_positions_discarded &&
       result.runtime_stats.sieve_micro_positions_committed ==
           result.counts.positions &&
        (result.config.duration_seconds != 0U || result.cancelled ||
         result.runtime_stats.sieve_macro_positions_discarded == 0U) &&
       result.runtime_stats.sieve_bitmap_merge_words <=
           result.runtime_stats.sieve_bitmap_clear_words &&
        (result.config.sieve_runtime != SieveRuntime::persistent ||
         (result.runtime_stats.sieve_bitmap_capacity_words >=
              expected_macro_capacity_words &&
          result.runtime_stats.sieve_bitmap_reallocations == 0U)));
  const bool compact_roots = result.config.root_representation ==
      RootRepresentation::seed_inverse;
  const bool fused_root_mark =
      result.config.root_mark_mode == RootMarkMode::fused;
  const bool root_memory_conservation =
      result.runtime_stats.root_state_capacity_bytes ==
          result.runtime_stats.root_plan_prime_capacity_bytes +
              result.runtime_stats.root_plan_inverse_capacity_bytes +
              result.runtime_stats.root_factor_capacity_bytes &&
      result.runtime_stats.root_state_dense_equivalent_bytes ==
          result.runtime_stats.root_plan_prime_capacity_bytes +
              result.runtime_stats.root_plan_inverse_capacity_bytes +
              result.runtime_stats.root_factor_dense_equivalent_bytes &&
      result.runtime_stats.root_storage_capacity_bytes ==
          result.runtime_stats.prime_table_capacity_bytes +
              result.runtime_stats.root_state_capacity_bytes &&
      result.runtime_stats.root_storage_dense_equivalent_bytes ==
          result.runtime_stats.prime_table_capacity_bytes +
              result.runtime_stats.root_state_dense_equivalent_bytes &&
      result.runtime_stats.root_storage_dense_equivalent_bytes >=
          result.runtime_stats.root_storage_capacity_bytes &&
      result.runtime_stats.root_storage_saved_vs_dense_bytes ==
          result.runtime_stats.root_storage_dense_equivalent_bytes -
              result.runtime_stats.root_storage_capacity_bytes;
  const bool root_representation_conservation =
      root_memory_conservation && (
      r156_rootless
          ? (result.runtime_stats.root_factor_capacity_bytes == 0U &&
             result.runtime_stats.root_factor_reallocations == 0U &&
             result.runtime_stats.root_reconstruction_primes == 0U &&
             result.runtime_stats.root_reconstruction_members == 0U &&
             result.runtime_stats.root_reconstruction_batches == 0U &&
             result.runtime_stats.r156_accepted_prime_lanes <=
                 result.runtime_stats.r156_attempted_prime_lanes &&
             (result.cancelled ||
              result.runtime_stats.r156_accepted_prime_lanes ==
                  result.runtime_stats.r156_rootless_work_identities *
                      result.prime_plan_receipt.root_plan_records))
          : (result.runtime_stats.root_factor_reallocations == 0U &&
             result.runtime_stats.root_timing_scratch_reallocations == 0U &&
             result.runtime_stats.root_factor_dense_equivalent_bytes >=
                 result.runtime_stats.root_factor_capacity_bytes &&
             result.runtime_stats.root_storage_saved_vs_dense_bytes ==
                 result.runtime_stats.root_factor_dense_equivalent_bytes -
                     result.runtime_stats.root_factor_capacity_bytes &&
             (!compact_roots
                  ? (result.runtime_stats.root_storage_saved_vs_dense_bytes ==
                         0U &&
                     result.runtime_stats.root_reconstruction_primes == 0U &&
                     result.runtime_stats.root_reconstruction_members == 0U &&
                     result.runtime_stats.root_reconstruction_batches == 0U)
                  : ((result.runtime_stats.root_factor_dense_equivalent_bytes ==
                           0U &&
                      result.runtime_stats.root_factor_capacity_bytes == 0U &&
                      result.runtime_stats.root_reconstruction_primes == 0U) ||
                     (result.runtime_stats.root_factor_capacity_bytes <
                          result.runtime_stats.root_factor_dense_equivalent_bytes &&
                      result.runtime_stats.root_reconstruction_primes ==
                          result.runtime_stats.sieve_origin_rebases &&
                      result.runtime_stats.root_reconstruction_members ==
                          6U * result.runtime_stats.root_reconstruction_primes &&
                      (result.runtime_stats.root_reconstruction_primes == 0U ||
                       result.runtime_stats.root_reconstruction_batches != 0U))))));
  const bool r158_hitmask_conservation =
      !r156_rootless ||
      (result.runtime_stats.r158_historical_progression_calls ==
           result.runtime_stats.r158_dense_progression_calls +
               result.runtime_stats.r158_progression_calls_avoided +
               result.runtime_stats.r158_general_fallback_historical_calls &&
       result.runtime_stats.r158_unique_hit_lane_tests ==
           result.runtime_stats.r158_progression_calls_avoided &&
       result.runtime_stats.r158_unique_hits <=
           result.runtime_stats.r158_unique_hit_lane_tests);
  const bool root_mark_mode_conservation =
      (r156_rootless
           ? (r158_hitmask_conservation &&
              ((result.cancelled && result.jobs_started == 0U) ||
               (result.runtime_stats.r156_batch_dispatches != 0U &&
                (result.cancelled ||
                 result.runtime_stats.r156_member_vector_steps +
                         result.runtime_stats.r156_member_scalar_steps !=
                     0U))))
           : (!fused_root_mark
           ? (result.runtime_stats.root_fused_mark_batches == 0U &&
              result.runtime_stats.root_fused_mark_worker_ms == 0.0)
           : (compact_roots &&
              result.runtime_stats.root_fused_mark_batches ==
                  result.runtime_stats.root_reconstruction_batches &&
              result.runtime_stats.root_reconstruction_worker_ms == 0.0 &&
              result.runtime_stats.sieve_mark_worker_ms == 0.0 &&
               (result.runtime_stats.root_reconstruction_primes == 0U ||
                result.runtime_stats.root_fused_mark_batches != 0U))));
  const bool root_identity_conservation =
      result.runtime_stats.root_identity_reuses +
              result.runtime_stats.root_identity_rebuilds +
              result.runtime_stats.root_identity_transitions +
              result.runtime_stats.r156_rootless_work_identities ==
          result.jobs_started;
  const bool prime_plan_conservation =
      !result.prime_plan_receipt.fallback_used &&
      result.runtime_stats.prime_table_capacity_bytes == 0U &&
      result.prime_plan_receipt.root_plan_records <=
          result.prime_plan_receipt.prime_records &&
      result.prime_plan_receipt.prime_records -
              result.prime_plan_receipt.root_plan_records == result.primorial_number &&
      ((result.config.prime_plan_cache_mode == PrimePlanCacheMode::generate &&
        !result.prime_plan_receipt.cache_hit &&
        !result.prime_plan_receipt.cache_published &&
        result.prime_plan_receipt.cache_sha256.empty()) ||
       (result.config.prime_plan_cache_mode == PrimePlanCacheMode::read &&
        result.prime_plan_receipt.cache_hit &&
        !result.prime_plan_receipt.cache_published &&
        !result.prime_plan_receipt.deep_inverse_verification &&
        (result.config.prime_plan_read_storage == PrimePlanReadStorage::copy ||
         (result.prime_plan_receipt.source ==
              "content_addressed_mapped_cache" &&
          result.prime_plan_receipt.mapping_sha_verified &&
          result.prime_plan_receipt.root_plan_private_bytes == 0U &&
          result.prime_plan_receipt.mapped_file_bytes ==
              result.prime_plan_receipt.cache_file_bytes &&
          result.prime_plan_receipt.decoded_private_bytes_avoided ==
              result.prime_plan_receipt.mapped_suffix_bytes &&
          result.prime_plan_receipt.mapped_suffix_bytes != 0U)) &&
        result.prime_plan_receipt.cache_sha256.size() == 64U) ||
       (result.config.prime_plan_cache_mode == PrimePlanCacheMode::build &&
        result.prime_plan_receipt.cache_hit &&
        result.prime_plan_receipt.cache_published &&
        result.prime_plan_receipt.deep_inverse_verification &&
        result.prime_plan_receipt.cache_sha256.size() == 64U));
  const bool r167_multi_offset = result.config.primorial_offsets.size() > 1U;
  const std::uint64_t r167_selected_paths =
      result.runtime_stats.r167_quotient_grid_batches +
      result.runtime_stats.r167_r164_fallback_batches +
      result.runtime_stats.r167_r157_fallback_batches;
  const bool r167_grid_conservation =
      !r167_multi_offset ||
      (result.runtime_stats.r167_offset_lanes ==
           result.config.primorial_offsets.size() &&
       result.runtime_stats.r167_jobs_per_offset == result.config.max_jobs &&
       result.runtime_stats.r167_total_work_lanes ==
           result.config.primorial_offsets.size() * result.config.max_jobs &&
       r167_selected_paths == 1U &&
       result.runtime_stats.r167_grid_dispatches ==
           result.runtime_stats.r167_quotient_grid_batches +
               result.runtime_stats.r167_r164_fallback_batches &&
       (result.cancelled ||
        (result.jobs_started == result.runtime_stats.r167_total_work_lanes &&
         result.jobs_completed == result.jobs_started)));
  const bool exactness_pass =
      result.exactness.survivor_divisibility_mismatches == 0U &&
      result.exactness.rejected_without_divisor == 0U &&
      result.exactness.nonce_roundtrip_mismatches == 0U &&
      result.receipts.per_append_receipts == 0U &&
      result.receipts.q0_entered == result.counts.strict_prefix[0] &&
      result.receipts.q0_passed == result.counts.strict_prefix[1] &&
      result.receipts.exact_results == result.counts.exact_qualified &&
      result.counts.first_exact_factors.size() ==
          result.counts.exact_qualified &&
      result.counts.first_exact_results.size() ==
          result.counts.exact_qualified &&
      result.counts.batch_q0_lanes + result.counts.scalar_q0_lanes ==
          result.counts.strict_prefix[0] &&
      result.counts.batch_q0_passes <= result.counts.batch_q0_lanes &&
      result.counts.gmp_candidate_materializations <=
          result.counts.strict_prefix[0] &&
      ((result.config.strict_extension_offset == 0U &&
        result.counts.strict_extension_tested == 0U &&
        result.counts.strict_extension_prp_qualified == 0U &&
        result.counts.strict_extension_exact_tested == 0U &&
        result.counts.strict_extension_exact_qualified == 0U &&
        result.counts.strict_extension_exact_rejected == 0U &&
        result.counts.strict_extension_exact_factors.empty() &&
        result.counts.strict_extension_exact_results.empty()) ||
       (result.config.strict_extension_offset != 0U &&
        result.counts.strict_extension_tested ==
            result.counts.prp_qualified &&
        result.counts.strict_extension_prp_qualified <=
            result.counts.strict_extension_tested &&
        result.counts.strict_extension_exact_tested <=
            result.counts.exact_qualified &&
        result.counts.strict_extension_exact_qualified +
                result.counts.strict_extension_exact_rejected ==
            result.counts.strict_extension_exact_tested &&
        result.counts.strict_extension_exact_qualified <=
            result.counts.strict_extension_prp_qualified &&
        result.counts.strict_extension_exact_factors.size() ==
            result.counts.strict_extension_exact_qualified &&
        result.counts.strict_extension_exact_results.size() ==
            result.counts.strict_extension_exact_qualified)) &&
      pipeline_conservation &&
      stream_conservation && rebalance_conservation &&
      sieve_macro_conservation && root_representation_conservation &&
      root_mark_mode_conservation && root_identity_conservation &&
      prime_plan_conservation && r167_grid_conservation;
  const double seconds = result.timings.metric_wall_ms / 1000.0;
  const double cps = seconds > 0.0
      ? static_cast<double>(result.counts.strict_prefix[0]) / seconds : 0.0;
  const double positions_per_s = seconds > 0.0
      ? static_cast<double>(result.counts.positions) / seconds : 0.0;
  const bool ratio_defined = result.counts.strict_prefix[1] != 0U;
  const double ratio = ratio_defined
      ? static_cast<double>(result.counts.strict_prefix[0]) /
            static_cast<double>(result.counts.strict_prefix[1])
      : 0.0;
  const bool q7_ratio_defined = result.counts.strict_prefix[7] != 0U;
  const double q7_r_global = q7_ratio_defined
      ? static_cast<double>(result.counts.strict_prefix[0]) /
            static_cast<double>(result.counts.strict_prefix[7])
      : 0.0;
  const bool q8_ratio_defined =
      result.counts.strict_extension_prp_qualified != 0U;
  const double q8_r_global = q8_ratio_defined
      ? static_cast<double>(result.counts.strict_prefix[0]) /
            static_cast<double>(
                result.counts.strict_extension_prp_qualified)
      : 0.0;
  std::ostringstream out;
  out << std::fixed << std::setprecision(6)
      << "{\"schema\":\"riecoin-cpu-b231-r167-v1\""
      << ",\"request_id\":\"" << kRequestId << "\""
      << ",\"terminal_status\":\"" << (exactness_pass ? "pass" : "fail") << "\""
      << ",\"boundary\":\"cpu_offline_no_ui_gpu_network\""
      << ",\"cancelled\":" << (result.cancelled ? "true" : "false")
      << ",\"engine_contract\":{\"base\":\"B231\",\"policy\":\"R167\""
      << ",\"b231_sha256\":\"" << kB231Sha << "\""
      << ",\"r154_sha256\":\"" << kR154Sha << "\""
      << ",\"r154_source_sha256\":\"" << kR154SourceSha << "\""
      << ",\"queued_core_sha256\":\"" << kQueuedCoreSha << "\""
      << ",\"prime_root_sha256\":\"" << kPrimeRootSha << "\"}"
      << ",\"official_reference\":{\"name\":\"rieMiner 2507\""
      << ",\"commit\":\"" << kOfficialCommit << "\""
      << ",\"win64_avx2_sha256\":\"" << kOfficialBinarySha << "\""
      << ",\"batch_fermat_source_sha256\":\"" << kOfficialFermatSourceSha << "\""
      << ",\"batch_fermat_avx2_sha256\":\"" << kOfficialFermatAvx2Sha << "\""
      << ",\"batch_fermat_avx512_sha256\":\"" << kOfficialFermatAvx512Sha << "\"}"
      << ",\"config\":{\"engine\":\"" << engine_name(result.config.engine) << "\""
      << ",\"prp\":\"" << prp_name(result.config.prp) << "\""
      << ",\"tuple_policy\":\"" << tuple_policy_name(result.config.tuple_policy) << "\""
      << ",\"worker_runtime\":\""
      << worker_runtime_name(result.config.worker_runtime) << "\""
      << ",\"prp_scratch\":\""
      << prp_scratch_name(result.config.prp_scratch) << "\""
      << ",\"root_fill\":\""
      << root_fill_name(result.config.root_fill) << "\""
      << ",\"root_transition\":\""
      << root_transition_name(result.config.root_transition) << "\""
      << ",\"root_work_batch\":\""
      << root_work_batch_name(result.config.root_work_batch) << "\""
      << ",\"root_representation\":\""
      << root_representation_name(result.config.root_representation) << "\""
      << ",\"root_mark_mode\":\""
      << root_mark_mode_name(result.config.root_mark_mode) << "\""
      << ",\"sieve_runtime\":\""
      << sieve_runtime_name(result.config.sieve_runtime) << "\""
      << ",\"pipeline\":\""
      << pipeline_name(result.config.pipeline) << "\""
      << ",\"prime_plan_cache_mode\":\""
      << prime_plan_cache_mode_name(result.config.prime_plan_cache_mode)
      << "\""
      << ",\"prime_plan_cache_read_storage\":\""
      << prime_plan_read_storage_name(result.config.prime_plan_read_storage) << "\""
      << ",\"prime_plan_cache_file\":\""
      << json_escape(result.config.prime_plan_cache_file) << "\""
      << ",\"prime_plan_cache_expected_sha256\":\""
      << json_escape(lowercase_hex(result.config.prime_plan_cache_sha256))
      << "\""
      << ",\"pipeline_producer_threads\":"
      << result.config.pipeline_producer_threads
      << ",\"pipeline_consumer_threads\":"
      << (result.config.pipeline == PipelineMode::bulk
              ? result.config.threads
              : result.config.threads -
                    result.config.pipeline_producer_threads)
      << ",\"fermat_backend\":\""
      << fermat_backend_name(result.config.fermat_backend) << "\""
      << ",\"fermat_backend_requested\":\""
      << fermat_backend_name(result.requested_fermat_backend) << "\""
      << ",\"fermat_backend_auto_fallback\":"
      << (result.requested_fermat_backend ==
                  FermatBackend::rieminer2507_auto_batch &&
              result.config.fermat_backend ==
                  FermatBackend::rieminer2507_global_batch
          ? "true" : "false")
      << ",\"fermat_simd\":\""
      << (result.config.fermat_backend == FermatBackend::gmp_scalar
              ? "gmp_scalar"
              : cpu_fermat_isa()) << "\""
      << ",\"cpu_avx2_available\":" << (cpu_has_avx2() ? "true" : "false")
      << ",\"cpu_avx512_available\":" << (cpu_has_avx512() ? "true" : "false")
      << ",\"stream_scalar_isa_fallback\":"
      << (stream_backend && !cpu_has_avx2() ? "true" : "false")
      << ",\"difficulty\":" << result.config.difficulty
      << ",\"pattern\":" << result.config.pattern
      << ",\"offsets\":[" << kPatterns[result.config.pattern][0];
  for (std::size_t i = 1U; i < 7U; ++i)
    out << ',' << kPatterns[result.config.pattern][i];
  out << "]"
      << ",\"prime_limit\":" << result.config.prime_limit
       << ",\"sieve_bits\":" << result.config.sieve_bits
       << ",\"sieve_iterations\":" << result.config.sieve_iterations
       << ",\"sieve_macro_segments\":"
       << result.config.sieve_macro_segments
       << ",\"sieve_macro_position_capacity\":\""
       << macro_geometry.position_capacity << "\""
       << ",\"sieve_macro_scratch_bytes\":\""
       << macro_geometry.scratch_bytes << "\""
       << ",\"sieve_macro_scratch_cap_bytes\":\""
       << kMaxSieveMacroScratchBytes << "\""
      << ",\"factor_count_per_job\":\"" << result.config.factor_count << "\""
      << ",\"primorial_factor_max\":\""
      << result.config.primorial_factor_max << "\""
      << ",\"factor_origin\":\"" << result.config.factor_origin << "\""
      << ",\"primorial_number\":" << result.primorial_number
      << ",\"primorial_hex\":\"" << mpz_hex(result.primorial) << "\""
      << ",\"primorial_offset\":\"" << result.config.primorial_offset << "\""
      << ",\"primorial_offsets\":[";
  for (std::size_t index = 0U;
       index < result.config.primorial_offsets.size(); ++index) {
    if (index != 0U) out << ',';
    out << '\"' << result.config.primorial_offsets[index] << '\"';
  }
  out << "]"
      << ",\"primorial_offset_count\":"
      << result.config.primorial_offsets.size()
      << ",\"jobs_per_offset\":" << result.config.max_jobs
      << ",\"total_configured_jobs\":\""
      << result.config.primorial_offsets.size() * result.config.max_jobs
      << "\""
      << ",\"threads\":" << result.config.threads
      << ",\"height\":" << result.config.height
      << ",\"request_start\":" << result.config.request_start
      << ",\"max_jobs\":" << result.config.max_jobs
      << ",\"duration_seconds\":" << result.config.duration_seconds
       << ",\"initial_target_bits\":"
       << result.config.initial_target_bits
       << ",\"forced_primorial_number\":"
       << result.config.forced_primorial_number
      << ",\"oracle_samples\":" << result.config.oracle_samples
      << ",\"strict_extension_offset\":"
      << result.config.strict_extension_offset
      << ",\"probable_prime_verification_rounds\":" << result.config.exact_rounds
      << ",\"prp_phase_timing\":"
      << (result.config.prp_phase_timing ? "true" : "false")
      << ",\"affinity_mask\":\"0x" << std::hex << result.config.affinity_mask
      << std::dec << "\"}"
      << ",\"prime_plan_acquisition\":{\"source\":\""
      << json_escape(result.prime_plan_receipt.source) << "\""
      << ",\"cache_sha256\":\""
      << json_escape(result.prime_plan_receipt.cache_sha256) << "\""
      << ",\"read_storage\":\""
      << json_escape(result.prime_plan_receipt.read_storage) << "\""
      << ",\"cache_file_bytes\":\""
      << result.prime_plan_receipt.cache_file_bytes << "\""
      << ",\"cache_payload_bytes\":\""
      << result.prime_plan_receipt.cache_payload_bytes << "\""
      << ",\"prime_records\":\""
      << result.prime_plan_receipt.prime_records << "\""
      << ",\"root_plan_records\":\""
      << result.prime_plan_receipt.root_plan_records << "\""
      << ",\"inverse_equations_checked\":\""
      << result.prime_plan_receipt.inverse_equations_checked << "\""
      << ",\"generated_prime_table_peak_bytes\":\""
      << result.prime_plan_receipt.generated_prime_table_peak_bytes << "\""
      << ",\"primorial_prefix_bytes\":\""
      << result.prime_plan_receipt.primorial_prefix_bytes << "\""
      << ",\"root_plan_private_bytes\":\""
      << result.prime_plan_receipt.root_plan_private_bytes << "\""
      << ",\"steady_private_plan_bytes\":\""
      << result.prime_plan_receipt.steady_private_plan_bytes << "\""
      << ",\"acquisition_peak_private_bytes\":\""
      << result.prime_plan_receipt.acquisition_peak_private_bytes << "\""
      << ",\"mapped_file_bytes\":\""
      << result.prime_plan_receipt.mapped_file_bytes << "\""
      << ",\"mapped_suffix_bytes\":\""
      << result.prime_plan_receipt.mapped_suffix_bytes << "\""
      << ",\"decoded_private_bytes_avoided\":\""
      << result.prime_plan_receipt.decoded_private_bytes_avoided << "\""
      << ",\"zero_decode_write_bytes_avoided\":\""
      << result.prime_plan_receipt.zero_decode_write_bytes_avoided << "\""
      << ",\"cache_hit\":"
      << (result.prime_plan_receipt.cache_hit ? "true" : "false")
      << ",\"cache_published\":"
      << (result.prime_plan_receipt.cache_published ? "true" : "false")
      << ",\"deep_inverse_verification\":"
      << (result.prime_plan_receipt.deep_inverse_verification ? "true"
                                                              : "false")
      << ",\"fallback_used\":"
      << (result.prime_plan_receipt.fallback_used ? "true" : "false")
      << ",\"mapping_sha_verified\":"
      << (result.prime_plan_receipt.mapping_sha_verified ? "true" : "false")
      << ",\"mapping_post_use_sha_verified\":"
      << (result.prime_plan_receipt.mapping_post_use_sha_verified
              ? "true" : "false")
      << ",\"logical_binding\":\"inclusive_L+ordered_primes+N+P+aligned_inverses\""
      << ",\"read_validation\":\"exact SHA-256 + canonical structure; inverse equations certified once by build mode and fixed-domain differential\""
      << ",\"root_identity_binding\":\"P+B+pattern+representation; factor range applied fresh during marking\"}"
      << ",\"jobs\":{\"started\":" << result.jobs_started
      << ",\"completed\":" << result.jobs_completed << "}"
      << ",\"counts\":{\"positions\":\"" << result.counts.positions << "\""
      << ",\"strict_prefix\":" << json_array(result.counts.strict_prefix)
      << ",\"prime_count_histogram\":" << json_array(result.counts.prime_count_histogram)
      << ",\"member_tested\":" << json_array(result.counts.member_tested)
      << ",\"member_passed\":" << json_array(result.counts.member_passed)
      << ",\"prp_qualified\":" << result.counts.prp_qualified
      << ",\"exact_qualified\":" << result.counts.exact_qualified
      << ",\"exact_rejected\":" << result.counts.exact_rejected
      << ",\"strict_extension_tested\":"
      << result.counts.strict_extension_tested
      << ",\"strict_extension_prp_qualified\":"
      << result.counts.strict_extension_prp_qualified
      << ",\"strict_extension_exact_tested\":"
      << result.counts.strict_extension_exact_tested
      << ",\"strict_extension_exact_qualified\":"
      << result.counts.strict_extension_exact_qualified
      << ",\"strict_extension_exact_rejected\":"
      << result.counts.strict_extension_exact_rejected
      << ",\"consensus_probable_prime_verified\":" << result.counts.exact_qualified
      << ",\"probable_prime_verification_rejected\":" << result.counts.exact_rejected
      << ",\"batch_q0_lanes\":" << result.counts.batch_q0_lanes
      << ",\"batch_q0_passes\":" << result.counts.batch_q0_passes
      << ",\"scalar_q0_lanes\":" << result.counts.scalar_q0_lanes
      << ",\"gmp_candidate_materializations\":"
      << result.counts.gmp_candidate_materializations
      << ",\"first_exact_factors\":" << json_vector(result.counts.first_exact_factors)
      << ",\"first_exact_results\":"
      << json_exact_results(result.counts.first_exact_results)
      << ",\"result_hash\":\"" << result.counts.result_hash << "\""
      << ",\"strict_extension_exact_factors\":"
      << json_vector(result.counts.strict_extension_exact_factors)
      << ",\"strict_extension_exact_results\":"
      << json_exact_results(result.counts.strict_extension_exact_results)
      << ",\"strict_extension_result_hash\":\""
      << result.counts.strict_extension_result_hash << "\"}"
      << ",\"rates\":{\"n0_per_metric_wall_s\":" << cps
      << ",\"positions_per_metric_wall_s\":" << positions_per_s
      << ",\"r_n0_n1\":" << (ratio_defined ? std::to_string(ratio) : "null")
      << ",\"r_defined\":" << (ratio_defined ? "true" : "false")
      << ",\"strict_q7_per_metric_wall_s\":"
      << (seconds > 0.0
              ? static_cast<double>(result.counts.strict_prefix[7]) / seconds
              : 0.0)
      << ",\"strict_q7_per_day\":"
      << (seconds > 0.0
              ? 86400.0 * static_cast<double>(
                    result.counts.strict_prefix[7]) / seconds
              : 0.0)
      << ",\"strict_q7_r_global\":"
      << (q7_ratio_defined ? std::to_string(q7_r_global) : "null")
      << ",\"strict_extension_per_metric_wall_s\":"
      << (seconds > 0.0
              ? static_cast<double>(
                    result.counts.strict_extension_prp_qualified) / seconds
              : 0.0)
      << ",\"strict_extension_per_day\":"
      << (seconds > 0.0
              ? 86400.0 * static_cast<double>(
                    result.counts.strict_extension_prp_qualified) / seconds
              : 0.0)
      << ",\"strict_extension_r_global\":"
      << (q8_ratio_defined ? std::to_string(q8_r_global) : "null") << "}"
      << ",\"timings_ms\":{\"prime_table\":" << result.timings.prime_table_ms
      << ",\"root_plan_setup\":" << result.timings.root_plan_ms
      << ",\"prime_plan_cache_read\":"
      << result.timings.prime_plan_cache_read_ms
      << ",\"prime_plan_cache_write_verify\":"
      << result.timings.prime_plan_cache_write_verify_ms
      << ",\"roots\":" << result.timings.roots_ms
      << ",\"sieve\":" << result.timings.sieve_ms
      << ",\"audit\":" << result.timings.audit_ms
      << ",\"compact\":" << result.timings.compact_ms
      << ",\"prp_and_exact\":" << result.timings.prp_ms
      << ",\"worker_pool_setup\":"
      << result.timings.worker_pool_setup_ms
      << ",\"worker_pool_teardown\":"
      << result.timings.worker_pool_teardown_ms
      << ",\"prp_scratch_setup\":"
      << result.timings.prp_scratch_setup_ms
      << ",\"prp_scratch_teardown\":"
      << result.timings.prp_scratch_teardown_ms
      << ",\"sieve_scratch_setup\":"
      << result.timings.sieve_scratch_setup_ms
      << ",\"sieve_scratch_teardown\":"
      << result.timings.sieve_scratch_teardown_ms
      << ",\"pipeline_thread_setup\":"
      << result.timings.pipeline_thread_setup_ms
      << ",\"pipeline_thread_teardown\":"
      << result.timings.pipeline_thread_teardown_ms
      << ",\"pipeline_producer_blocked\":"
      << result.timings.pipeline_producer_blocked_ms
      << ",\"pipeline_consumer_blocked\":"
      << result.timings.pipeline_consumer_blocked_ms
      << ",\"metric_wall\":" << result.timings.metric_wall_ms
      << ",\"process_wall\":" << result.timings.process_wall_ms
      << ",\"process_cpu\":" << result.timings.process_cpu_ms << "}"
      << ",\"r154_receipts\":{\"policy\":\"defer_q1_copy_receipt\""
      << ",\"per_append\":" << result.receipts.per_append_receipts
      << ",\"q1_flush\":" << result.receipts.q1_flush_receipts
      << ",\"q0_entered\":" << result.receipts.q0_entered
      << ",\"q0_passed\":" << result.receipts.q0_passed
      << ",\"exact_results\":" << result.receipts.exact_results
      << ",\"conservation\":" << (exactness_pass ? "true" : "false") << "}"
      << ",\"cpu_native_receipts\":{\"q0_lane_conservation\":"
      << (result.counts.batch_q0_lanes + result.counts.scalar_q0_lanes ==
                  result.counts.strict_prefix[0] ? "true" : "false")
      << ",\"gmp_materialization_fraction\":"
      << (result.counts.strict_prefix[0] == 0U ? 0.0 :
          static_cast<double>(result.counts.gmp_candidate_materializations) /
              static_cast<double>(result.counts.strict_prefix[0]))
      << ",\"worker_pool_scope\":\""
      << (r167_multi_offset
              ? "one_mapped_acquisition_one_arena_three_offset_lanes_one_elastic_pool"
              : (r156_rootless
              ? "rootless_prime_major_work_batch_then_exact_prp"
              : (stream_backend
              ? "shared_roots_then_cross_job_q0_p7"
              : (result.config.pipeline == PipelineMode::bulk
                      ? "shared_roots_then_prp_p3"
                      : "independent_preparation_and_prp_p4")))) << "\""
      << ",\"prp_pool_dispatches\":"
      << result.runtime_stats.prp_pool_dispatches
      << ",\"prp_pool_worker_wakeups\":"
      << result.runtime_stats.prp_pool_worker_wakeups
      << ",\"prp_pool_inactive_wakeups\":"
      << result.runtime_stats.prp_pool_inactive_wakeups
      << ",\"prp_ephemeral_teams\":"
      << result.runtime_stats.prp_ephemeral_teams
      << ",\"prp_ephemeral_workers_created\":"
      << result.runtime_stats.prp_ephemeral_workers_created
      << ",\"persistent_workers_created\":"
      << result.runtime_stats.persistent_workers_created
      << ",\"persistent_prp_scratch_workers\":"
      << result.runtime_stats.persistent_prp_scratch_workers
      << ",\"root_pool_dispatches\":"
      << result.runtime_stats.root_pool_dispatches
      << ",\"root_pool_worker_wakeups\":"
      << result.runtime_stats.root_pool_worker_wakeups
      << ",\"root_recurrence_updates\":"
      << result.runtime_stats.root_recurrence_updates
      << ",\"root_recurrence_limb_words\":"
      << result.runtime_stats.root_recurrence_limb_words
      << ",\"root_recurrence_factor_words_updated\":\""
      << result.runtime_stats.root_recurrence_factor_words_updated << "\""
      << ",\"root_identity_reuses\":\""
      << result.runtime_stats.root_identity_reuses << "\""
      << ",\"root_identity_rebuilds\":\""
      << result.runtime_stats.root_identity_rebuilds << "\""
      << ",\"root_identity_transitions\":\""
      << result.runtime_stats.root_identity_transitions << "\""
      << ",\"prime_table_capacity_bytes\":\""
      << result.runtime_stats.prime_table_capacity_bytes << "\""
      << ",\"root_plan_prime_capacity_bytes\":\""
      << result.runtime_stats.root_plan_prime_capacity_bytes << "\""
      << ",\"root_plan_inverse_capacity_bytes\":\""
      << result.runtime_stats.root_plan_inverse_capacity_bytes << "\""
      << ",\"root_factor_capacity_bytes\":\""
      << result.runtime_stats.root_factor_capacity_bytes << "\""
      << ",\"root_factor_dense_equivalent_bytes\":\""
      << result.runtime_stats.root_factor_dense_equivalent_bytes << "\""
      << ",\"root_state_capacity_bytes\":\""
      << result.runtime_stats.root_state_capacity_bytes << "\""
      << ",\"root_state_dense_equivalent_bytes\":\""
      << result.runtime_stats.root_state_dense_equivalent_bytes << "\""
      << ",\"root_storage_capacity_bytes\":\""
      << result.runtime_stats.root_storage_capacity_bytes << "\""
      << ",\"root_storage_dense_equivalent_bytes\":\""
      << result.runtime_stats.root_storage_dense_equivalent_bytes << "\""
      << ",\"root_storage_scope\":\"steady_owned_plan_plus_root_state; acquisition_peak_reported_separately\""
      << ",\"root_storage_saved_vs_dense_bytes\":\""
      << result.runtime_stats.root_storage_saved_vs_dense_bytes << "\""
      << ",\"root_factor_reallocations\":"
      << result.runtime_stats.root_factor_reallocations
      << ",\"root_reconstruction_primes\":\""
      << result.runtime_stats.root_reconstruction_primes << "\""
      << ",\"root_reconstruction_members\":\""
      << result.runtime_stats.root_reconstruction_members << "\""
      << ",\"root_reconstruction_batches\":\""
      << result.runtime_stats.root_reconstruction_batches << "\""
      << ",\"root_reconstruction_worker_ms\":"
      << result.runtime_stats.root_reconstruction_worker_ms
      << ",\"sieve_mark_worker_ms\":"
      << result.runtime_stats.sieve_mark_worker_ms
      << ",\"root_fused_mark_batches\":\""
      << result.runtime_stats.root_fused_mark_batches << "\""
      << ",\"root_fused_mark_worker_ms\":"
      << result.runtime_stats.root_fused_mark_worker_ms
      << ",\"root_timing_scratch_capacity_entries\":\""
      << result.runtime_stats.root_timing_scratch_capacity_entries << "\""
      << ",\"root_timing_scratch_reallocations\":"
      << result.runtime_stats.root_timing_scratch_reallocations
      << ",\"audit_reconstruction_primes\":\""
      << result.runtime_stats.audit_reconstruction_primes << "\""
      << ",\"audit_reconstruction_members\":\""
      << result.runtime_stats.audit_reconstruction_members << "\""
      << ",\"audit_reconstruction_ms\":"
      << result.runtime_stats.audit_reconstruction_ms
      << ",\"sieve_pool_dispatches\":"
      << result.runtime_stats.sieve_pool_dispatches
      << ",\"sieve_pool_worker_wakeups\":"
      << result.runtime_stats.sieve_pool_worker_wakeups
      << ",\"sieve_ephemeral_teams\":"
      << result.runtime_stats.sieve_ephemeral_teams
      << ",\"sieve_ephemeral_workers_created\":"
      << result.runtime_stats.sieve_ephemeral_workers_created
       << ",\"persistent_sieve_scratch_workers\":"
       << result.runtime_stats.persistent_sieve_scratch_workers
       << ",\"sieve_macro_volumes\":"
       << result.runtime_stats.sieve_macro_volumes
       << ",\"sieve_micro_segments\":"
       << result.runtime_stats.sieve_micro_segments
       << ",\"sieve_macro_positions\":\""
       << result.runtime_stats.sieve_macro_positions << "\""
       << ",\"sieve_micro_positions_committed\":\""
       << result.runtime_stats.sieve_micro_positions_committed << "\""
       << ",\"sieve_macro_positions_discarded\":\""
       << result.runtime_stats.sieve_macro_positions_discarded << "\""
       << ",\"sieve_bitmap_capacity_words\":\""
       << result.runtime_stats.sieve_bitmap_capacity_words << "\""
       << ",\"sieve_bitmap_reallocations\":"
       << result.runtime_stats.sieve_bitmap_reallocations
       << ",\"sieve_bitmap_clear_words\":\""
       << result.runtime_stats.sieve_bitmap_clear_words << "\""
       << ",\"sieve_bitmap_merge_words\":\""
       << result.runtime_stats.sieve_bitmap_merge_words << "\""
       << ",\"sieve_origin_rebases\":\""
       << result.runtime_stats.sieve_origin_rebases << "\""
       << ",\"sieve_macro_conservation\":"
       << (sieve_macro_conservation ? "true" : "false")
      << ",\"root_representation_conservation\":"
      << (root_representation_conservation ? "true" : "false")
      << ",\"root_mark_mode_conservation\":"
      << (root_mark_mode_conservation ? "true" : "false")
      << ",\"root_memory_conservation\":"
      << (root_memory_conservation ? "true" : "false")
      << ",\"root_identity_conservation\":"
      << (root_identity_conservation ? "true" : "false")
      << ",\"prime_plan_conservation\":"
      << (prime_plan_conservation ? "true" : "false")
      << ",\"pipeline_units_prepared\":"
      << result.runtime_stats.pipeline_units_prepared
      << ",\"pipeline_units_committed\":"
      << result.runtime_stats.pipeline_units_committed
      << ",\"pipeline_max_ready\":"
      << result.runtime_stats.pipeline_max_ready
      << ",\"pipeline_coordinator_threads_created\":"
      << result.runtime_stats.pipeline_coordinator_threads_created
      << ",\"pipeline_conservation\":"
      << (pipeline_conservation ? "true" : "false")
      << ",\"q0_stream_lanes_enqueued\":"
      << result.runtime_stats.q0_stream_lanes_enqueued
      << ",\"q0_stream_lanes_committed\":"
      << result.runtime_stats.q0_stream_lanes_committed
      << ",\"q0_stream_padding_lanes\":"
      << result.runtime_stats.q0_stream_padding_lanes
      << ",\"q0_stream_flushes\":"
      << result.runtime_stats.q0_stream_flushes
      << ",\"q0_stream_contexts\":"
      << result.runtime_stats.q0_stream_contexts
      << ",\"q0_stream_contexts_retired\":"
      << result.runtime_stats.q0_stream_contexts_retired
      << ",\"q0_stream_max_live_contexts\":"
      << result.runtime_stats.q0_stream_max_live_contexts
      << ",\"q0_stream_kernel_calls\":"
      << result.runtime_stats.q0_stream_kernel_calls
      << ",\"q0_stream_kernel_lanes\":"
      << result.runtime_stats.q0_stream_kernel_lanes
      << ",\"q0_stream_scalar_lanes\":"
      << result.runtime_stats.q0_stream_scalar_lanes
      << ",\"q0_stream_max_pending\":"
      << result.runtime_stats.q0_stream_max_pending
      << ",\"q0_stream_capacity_flushes\":"
      << result.runtime_stats.q0_stream_capacity_flushes
      << ",\"q0_stream_terminal_flushes\":"
      << result.runtime_stats.q0_stream_terminal_flushes
      << ",\"q0_stream_cross_segment_flushes\":"
      << result.runtime_stats.q0_stream_cross_segment_flushes
      << ",\"q0_stream_cross_job_flushes\":"
      << result.runtime_stats.q0_stream_cross_job_flushes
      << ",\"q0_stream_lanes_cancelled\":"
      << result.runtime_stats.q0_stream_lanes_cancelled
      << ",\"q1_rebalance_dispatches\":"
      << result.runtime_stats.q1_rebalance_dispatches
      << ",\"q1_rebalance_candidates\":"
      << result.runtime_stats.q1_rebalance_candidates
      << ",\"q1_rebalance_worker_wakeups\":"
      << result.runtime_stats.q1_rebalance_worker_wakeups
      << ",\"q1_rebalance_inactive_wakeups\":"
      << result.runtime_stats.q1_rebalance_inactive_wakeups
      << ",\"q1_rebalance_conservation\":"
      << (rebalance_conservation ? "true" : "false")
      << ",\"q0_stream_pending_lanes\":"
      << (result.runtime_stats.q0_stream_lanes_enqueued -
          result.runtime_stats.q0_stream_lanes_committed)
      << ",\"q0_stream_kernel_alignment\":" << (cpu_has_avx2() ? 16U : 1U)
      << ",\"q0_stream_simd\":\""
      << cpu_fermat_isa() << "\""
      << ",\"q0_stream_conservation\":"
      << (stream_conservation ? "true" : "false")
      << ",\"r156_batch_dispatches\":"
      << result.runtime_stats.r156_batch_dispatches
      << ",\"r156_rootless_work_identities\":\""
      << result.runtime_stats.r156_rootless_work_identities << "\""
      << ",\"r156_attempted_primes\":\""
      << result.runtime_stats.r156_attempted_primes << "\""
      << ",\"r156_attempted_prime_lanes\":\""
      << result.runtime_stats.r156_attempted_prime_lanes << "\""
      << ",\"r156_accepted_prime_lanes\":\""
      << result.runtime_stats.r156_accepted_prime_lanes << "\""
      << ",\"r156_member_vector_steps\":\""
      << result.runtime_stats.r156_member_vector_steps << "\""
      << ",\"r156_member_scalar_steps\":\""
      << result.runtime_stats.r156_member_scalar_steps << "\""
      << ",\"r156_bitmap_marks\":\""
      << result.runtime_stats.r156_bitmap_marks << "\""
      << ",\"r156_private_bitmap_peak_bytes\":\""
      << result.runtime_stats.r156_private_bitmap_peak_bytes << "\""
      << ",\"r156_cancelled_work_lanes\":\""
      << result.runtime_stats.r156_cancelled_work_lanes << "\""
      << ",\"r158_affine_batches\":"
      << result.runtime_stats.r158_affine_batches
      << ",\"r158_general_fallback_batches\":"
      << result.runtime_stats.r158_general_fallback_batches
      << ",\"r158_affine_schedule_peak_bytes\":\""
      << result.runtime_stats.r158_affine_schedule_peak_bytes << "\""
      << ",\"r158_wide_step_reductions\":\""
      << result.runtime_stats.r158_wide_step_reductions << "\""
      << ",\"r158_signed_residual_adjustments\":\""
      << result.runtime_stats.r158_signed_residual_adjustments << "\""
      << ",\"r158_wide_lane_reductions_eliminated\":\""
      << result.runtime_stats.r158_wide_lane_reductions_eliminated << "\""
      << ",\"r158_unique_hit_certificates\":\""
      << result.runtime_stats.r158_unique_hit_certificates << "\""
      << ",\"r158_unique_hit_lane_tests\":\""
      << result.runtime_stats.r158_unique_hit_lane_tests << "\""
      << ",\"r158_unique_hits\":\""
      << result.runtime_stats.r158_unique_hits << "\""
      << ",\"r158_progression_calls_avoided\":\""
      << result.runtime_stats.r158_progression_calls_avoided << "\""
      << ",\"r158_dense_progression_calls\":\""
      << result.runtime_stats.r158_dense_progression_calls << "\""
      << ",\"r158_historical_progression_calls\":\""
      << result.runtime_stats.r158_historical_progression_calls << "\""
      << ",\"r158_general_fallback_historical_calls\":\""
      << result.runtime_stats.r158_general_fallback_historical_calls << "\""
      << ",\"r158_hitmask_conservation\":"
      << (r158_hitmask_conservation ? "true" : "false")
      << ",\"r167_grid_dispatches\":"
      << result.runtime_stats.r167_grid_dispatches
      << ",\"r167_offset_lanes\":\""
      << result.runtime_stats.r167_offset_lanes << "\""
      << ",\"r167_jobs_per_offset\":\""
      << result.runtime_stats.r167_jobs_per_offset << "\""
      << ",\"r167_total_work_lanes\":\""
      << result.runtime_stats.r167_total_work_lanes << "\""
      << ",\"r167_quotient_grid_batches\":"
      << result.runtime_stats.r167_quotient_grid_batches
      << ",\"r167_r164_fallback_batches\":"
      << result.runtime_stats.r167_r164_fallback_batches
      << ",\"r167_r157_fallback_batches\":"
      << result.runtime_stats.r167_r157_fallback_batches
      << ",\"r167_anchor_base_reductions_avoided\":\""
      << result.runtime_stats.r167_anchor_base_reductions_avoided << "\""
      << ",\"r167_quotient_reductions\":\""
      << result.runtime_stats.r167_quotient_reductions << "\""
      << ",\"r167_anchor_base_input_words_avoided\":\""
      << result.runtime_stats.r167_anchor_base_input_words_avoided << "\""
      << ",\"r167_quotient_input_words\":\""
      << result.runtime_stats.r167_quotient_input_words << "\""
      << ",\"r167_schedule_quotient_words\":\""
      << result.runtime_stats.r167_schedule_quotient_words << "\""
      << ",\"r167_schedule_anchor_base_words\":\""
      << result.runtime_stats.r167_schedule_anchor_base_words << "\""
      << ",\"r167_grid_conservation\":"
      << (r167_grid_conservation ? "true" : "false")
      << ",\"r156_publication_contract\":\"all-prime-shards-join_then-single-complete-grid-publication; cancelled attempt publishes no bitmap or result\"}"
      << ",\"prp_phase_diagnostics\":{\"enabled\":"
      << (result.config.prp_phase_timing ? "true" : "false")
      << ",\"q0_batch_prepare_worker_ms\":"
      << result.counts.prp_diagnostics.q0_batch_prepare_worker_ms
      << ",\"q0_batch_fermat_worker_ms\":"
      << result.counts.prp_diagnostics.q0_batch_fermat_worker_ms
      << ",\"q1plus_worker_ms\":"
      << result.counts.prp_diagnostics.q1plus_worker_ms
      << ",\"exact_worker_ms\":"
      << result.counts.prp_diagnostics.exact_worker_ms
      << ",\"strict_extension_prp_worker_ms\":"
      << result.counts.prp_diagnostics.strict_extension_prp_worker_ms
      << ",\"strict_extension_exact_worker_ms\":"
      << result.counts.prp_diagnostics.strict_extension_exact_worker_ms
      << ",\"scalar_tail_worker_ms\":"
      << result.counts.prp_diagnostics.scalar_tail_worker_ms
      << ",\"worker_total_sum_ms\":"
      << result.counts.prp_diagnostics.worker_total_sum_ms
      << ",\"worker_critical_sum_ms\":"
      << result.counts.prp_diagnostics.worker_critical_sum_ms
      << ",\"q0_batch_calls\":"
      << result.counts.prp_diagnostics.q0_batch_calls
      << ",\"q1plus_candidates\":"
      << result.counts.prp_diagnostics.q1plus_candidates
      << ",\"scalar_tail_candidates\":"
      << result.counts.prp_diagnostics.scalar_tail_candidates << "}"
      << ",\"exactness\":{\"survivor_samples\":" << result.exactness.survivor_samples
      << ",\"survivor_divisibility_mismatches\":"
      << result.exactness.survivor_divisibility_mismatches
      << ",\"rejected_samples\":" << result.exactness.rejected_samples
      << ",\"rejected_without_divisor\":" << result.exactness.rejected_without_divisor
      << ",\"nonce_roundtrip_mismatches\":" << result.exactness.nonce_roundtrip_mismatches
      << ",\"audit_status\":\""
      << (result.config.oracle_samples == 0U ? "disabled_for_timed_comparison"
                                             : (exactness_pass ? "pass" : "fail"))
      << "\",\"pass\":" << (exactness_pass ? "true" : "false") << "}"
      << ",\"probable_prime_verification\":{\"method\":\"mpz_probab_prime_p\""
      << ",\"rounds\":" << result.config.exact_rounds
      << ",\"claim\":\"consensus_compatible_probable_prime_not_primality_proof\"}}";
  return out.str();
}

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(std::string("self-test: ") + message);
}

int self_test() {
  std::uint64_t cancellation_jobs_started = 0U;
  std::uint64_t cancellation_jobs_completed = 0U;
  std::uint64_t cancellation_stream_lanes = 0U;
  const auto primes = riecoin_prime_root_precompute::primes_to(100U);
  const std::vector<std::uint32_t> expected{
      2U,3U,5U,7U,11U,13U,17U,19U,23U,29U,31U,37U,41U,43U,47U,53U,
      59U,61U,67U,71U,73U,79U,83U,89U,97U};
  require(primes == expected, "segmented prime table");
  {
    Sha256Stream hash;
    const std::array<std::uint8_t, 3> abc{{'a', 'b', 'c'}};
    hash.update(abc.data(), abc.size());
    require(sha256_hex(hash.finish()) ==
                "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
            "BCrypt SHA-256 known vector");
  }
  {
    constexpr std::uint32_t hostile_prime = 4'294'967'291U;
    mpz_class hostile_primorial = 1;
    hostile_primorial <<= 137U;
    hostile_primorial += 12'345U;
    const std::uint64_t hostile_factor = 0x0000010000001234ULL;
    constexpr std::uint32_t hostile_member = 20U;
    const std::uint64_t product =
        (mpz_fdiv_ui(hostile_primorial.get_mpz_t(), hostile_prime) *
         (hostile_factor % hostile_prime)) % hostile_prime;
    const std::uint64_t desired_base =
        (hostile_prime - (product + hostile_member) % hostile_prime) %
        hostile_prime;
    mpz_class hostile_base = 1;
    hostile_base <<= 211U;
    hostile_base -= mpz_fdiv_ui(hostile_base.get_mpz_t(), hostile_prime);
    hostile_base += mpz_from_u64(desired_base);
    const mpz_class hostile_candidate =
        hostile_base + hostile_primorial * mpz_from_u64(hostile_factor) +
        hostile_member;
    require(exact_raw_divisor_hit(hostile_base, hostile_primorial,
                                  hostile_factor, hostile_member,
                                  hostile_prime, hostile_prime) &&
                mpz_divisible_ui_p(hostile_candidate.get_mpz_t(),
                                   hostile_prime) != 0 &&
                !exact_raw_divisor_hit(hostile_base, hostile_primorial,
                                       hostile_factor, hostile_member + 2U,
                                       hostile_prime, hostile_prime),
            "large-prime multi-limb raw divisor oracle");
    bool composite_rejected = false;
    try {
      (void)exact_raw_divisor_hit(
          hostile_base, hostile_primorial, hostile_factor, hostile_member,
          std::numeric_limits<std::uint32_t>::max(),
          std::numeric_limits<std::uint32_t>::max());
    } catch (const std::invalid_argument&) {
      composite_rejected = true;
    }
    require(composite_rejected, "UINT32_MAX composite witness rejection");
  }
  {
#ifdef _WIN32
    const std::string cache_suffix = std::to_string(GetCurrentProcessId());
#else
    const std::string cache_suffix = "portable";
#endif
    const std::filesystem::path cache_path =
        std::filesystem::temp_directory_path() /
        ("riecoin-r155-plan-selftest-" + cache_suffix + ".bin");
    const std::filesystem::path corrupt_path =
        std::filesystem::temp_directory_path() /
        ("riecoin-r155-plan-selftest-" + cache_suffix + ".corrupt.bin");
    const std::filesystem::path header_corrupt_path =
        std::filesystem::temp_directory_path() /
        ("riecoin-r155-plan-selftest-" + cache_suffix +
         ".header-corrupt.bin");
    const std::filesystem::path truncated_path =
        std::filesystem::temp_directory_path() /
        ("riecoin-r155-plan-selftest-" + cache_suffix + ".truncated.bin");
    const std::filesystem::path build_path =
        std::filesystem::temp_directory_path() /
        ("riecoin-r155-plan-selftest-" + cache_suffix + ".build.bin");
    std::error_code ignored;
    std::filesystem::remove(cache_path, ignored);
    ignored.clear();
    std::filesystem::remove(corrupt_path, ignored);
    ignored.clear();
    std::filesystem::remove(header_corrupt_path, ignored);
    ignored.clear();
    std::filesystem::remove(truncated_path, ignored);
    ignored.clear();
    std::filesystem::remove(build_path, ignored);
    const std::vector<std::uint32_t> tiny_primes{2U, 3U, 5U, 7U};
    Config cache_config;
    cache_config.prime_limit = 7U;
    cache_config.forced_primorial_number = 2U;
    cache_config.prime_plan_cache_file = cache_path.string();
    PrimePlanBundle tiny_bundle;
    tiny_bundle.primorial_number = 2U;
    tiny_bundle.primorial = 6;
    tiny_bundle.root_plan = build_cpu_root_plan(
        tiny_primes, 2U, tiny_bundle.primorial.get_mpz_t());
    require(tiny_bundle.root_plan.primorial_inverses ==
                std::vector<std::uint32_t>({1U, 6U}),
            "tiny prime plan inverse fixture");
    const std::string cache_digest = write_prime_plan_cache_atomic(
        cache_config, tiny_primes, tiny_bundle);
    require(cache_digest ==
                "29499047f538b20a8b469d649843b492528384d591c0995f2963caa43fe2f665",
            "canonical tiny prime plan SHA-256");
    Config build_config = cache_config;
    build_config.prime_plan_cache_mode = PrimePlanCacheMode::build;
    build_config.prime_plan_cache_file = build_path.string();
    Timings build_timings;
    const PrimePlanBundle built = acquire_prime_plan(build_config,
                                                      build_timings);
    require(built.primorial_number == tiny_bundle.primorial_number &&
                built.primorial == tiny_bundle.primorial &&
                built.root_plan.primes == tiny_bundle.root_plan.primes &&
                built.root_plan.primorial_inverses ==
                    tiny_bundle.root_plan.primorial_inverses &&
                built.receipt.source == "cache_build_verified" &&
                built.receipt.cache_hit && built.receipt.cache_published &&
                built.receipt.deep_inverse_verification &&
                !built.receipt.fallback_used &&
                built.receipt.primorial_prefix_bytes == 0U &&
                built.receipt.cache_sha256 == cache_digest,
            "no-part cache build/release/reload contract");
    const PrimePlanBundle loaded = load_prime_plan_cache(
        cache_config, cache_digest, true);
    require(loaded.primorial_number == tiny_bundle.primorial_number &&
                loaded.primorial == tiny_bundle.primorial &&
                loaded.root_plan.primes == tiny_bundle.root_plan.primes &&
                loaded.root_plan.primorial_inverses ==
                    tiny_bundle.root_plan.primorial_inverses &&
                loaded.receipt.cache_hit &&
                !loaded.receipt.fallback_used,
            "content-addressed prime plan roundtrip");
    bool wrong_digest_rejected = false;
    try {
      (void)load_prime_plan_cache(cache_config, std::string(64U, '0'), true);
    } catch (const std::runtime_error&) {
      wrong_digest_rejected = true;
    }
    require(wrong_digest_rejected,
            "prime plan wrong digest fails without fallback");
    std::ifstream cache_input(cache_path, std::ios::binary);
    std::vector<std::uint8_t> cache_bytes{
        std::istreambuf_iterator<char>(cache_input),
        std::istreambuf_iterator<char>()};
    require(!cache_bytes.empty(), "prime plan corruption fixture read");
    const auto write_corruption_fixture = [](
        const std::filesystem::path& path,
        const std::vector<std::uint8_t>& bytes) {
      std::ofstream output(path, std::ios::binary | std::ios::trunc);
      output.write(reinterpret_cast<const char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()));
      output.flush();
      if (!output)
        throw std::runtime_error("prime plan corruption fixture write");
    };
    std::vector<std::uint8_t> payload_corrupt_bytes = cache_bytes;
    payload_corrupt_bytes.back() ^= 1U;
    write_corruption_fixture(corrupt_path, payload_corrupt_bytes);
    Config corrupt_config = cache_config;
    corrupt_config.prime_plan_cache_file = corrupt_path.string();
    bool corruption_rejected = false;
    try {
      (void)load_prime_plan_cache(corrupt_config, cache_digest, true);
    } catch (const std::runtime_error&) {
      corruption_rejected = true;
    }
    require(corruption_rejected,
            "prime plan corruption fails without fallback");
    std::vector<std::uint8_t> header_corrupt_bytes = cache_bytes;
    header_corrupt_bytes.front() ^= 1U;
    write_corruption_fixture(header_corrupt_path, header_corrupt_bytes);
    Config header_corrupt_config = cache_config;
    header_corrupt_config.prime_plan_cache_file = header_corrupt_path.string();
    bool header_corruption_rejected = false;
    try {
      (void)load_prime_plan_cache(
          header_corrupt_config, cache_digest, true);
    } catch (const std::runtime_error&) {
      header_corruption_rejected = true;
    }
    require(header_corruption_rejected,
            "prime plan header corruption fails without fallback");
    std::vector<std::uint8_t> truncated_bytes = cache_bytes;
    truncated_bytes.pop_back();
    write_corruption_fixture(truncated_path, truncated_bytes);
    Config truncated_config = cache_config;
    truncated_config.prime_plan_cache_file = truncated_path.string();
    bool truncation_rejected = false;
    try {
      (void)load_prime_plan_cache(truncated_config, cache_digest, true);
    } catch (const std::runtime_error&) {
      truncation_rejected = true;
    }
    require(truncation_rejected,
            "prime plan truncation fails without fallback");
#if RIECOIN_ENABLE_EXPERIMENTAL_R156_WORK_BATCH
    const auto mapped_config_for = [&](const std::filesystem::path& path,
                                       const std::string& digest) {
      Config mapped_config = cache_config;
      mapped_config.prime_plan_cache_mode = PrimePlanCacheMode::read;
      mapped_config.prime_plan_read_storage = PrimePlanReadStorage::mapped;
      mapped_config.root_work_batch = RootWorkBatchMode::r156_prime_major;
      mapped_config.prime_plan_cache_file = path.string();
      mapped_config.prime_plan_cache_sha256 = digest;
      return mapped_config;
    };
    const auto mapped_rejects = [&](Config hostile) {
      Timings hostile_timings;
      try {
        (void)acquire_mapped_prime_plan_r162(hostile, hostile_timings);
      } catch (const std::exception&) {
        return true;
      }
      return false;
    };
    Timings mapped_timings;
    R162MappedPrimePlanBundle mapped = acquire_mapped_prime_plan_r162(
        mapped_config_for(cache_path, cache_digest), mapped_timings);
    bool mapped_record_parity = mapped.root_plan.size() ==
        tiny_bundle.root_plan.primes.size();
    for (std::size_t index = 0U;
         index < mapped.root_plan.size() && mapped_record_parity; ++index) {
      const r162_plan::PrimeInverseRecord record =
          mapped.root_plan.record(index);
      mapped_record_parity =
          record.prime == tiny_bundle.root_plan.primes[index] &&
          record.inverse == tiny_bundle.root_plan.primorial_inverses[index];
    }
    require(mapped.primorial_number == tiny_bundle.primorial_number &&
                mapped.primorial == tiny_bundle.primorial &&
                mapped_record_parity &&
                mapped.receipt.source == "content_addressed_mapped_cache" &&
                mapped.receipt.root_plan_records == 2U &&
                mapped.receipt.mapped_file_bytes == 88U &&
                mapped.receipt.mapped_suffix_bytes == 16U &&
                mapped.receipt.decoded_private_bytes_avoided == 16U &&
                mapped.receipt.zero_decode_write_bytes_avoided == 32U &&
                mapped.receipt.root_plan_private_bytes == 0U &&
                mapped.receipt.mapping_sha_verified &&
                !mapped.receipt.mapping_post_use_sha_verified,
            "mapped prime plan exact zero-copy acquisition parity");
    require(mapped_rejects(mapped_config_for(
                cache_path, std::string(64U, '0'))),
            "mapped prime plan wrong digest rejection");
    require(mapped_rejects(mapped_config_for(corrupt_path, cache_digest)),
            "mapped prime plan payload corruption rejection");
    require(mapped_rejects(
                mapped_config_for(header_corrupt_path, cache_digest)),
            "mapped prime plan header corruption rejection");
    require(mapped_rejects(mapped_config_for(truncated_path, cache_digest)),
            "mapped prime plan truncation rejection");
#endif
    ignored.clear();
    std::filesystem::remove(cache_path, ignored);
    ignored.clear();
    std::filesystem::remove(corrupt_path, ignored);
    ignored.clear();
    std::filesystem::remove(header_corrupt_path, ignored);
    ignored.clear();
    std::filesystem::remove(truncated_path, ignored);
    ignored.clear();
    std::filesystem::remove(build_path, ignored);
  }
  const auto offset_check_primes =
      riecoin_prime_root_precompute::primes_to(307U);
  for (std::size_t pattern = 0U; pattern < kPatterns.size(); ++pattern)
    for (const auto prime : offset_check_primes)
      for (const auto member : kPatterns[pattern])
        require((kDefaultPrimorialOffsets[pattern] + member) % prime != 0U,
                "default primorial offset admissibility");
  require(fermat2(mpz_class(11)) && euler_jacobi2(mpz_class(11)),
          "known prime PRP");
  require(!fermat2(mpz_class(15)) && !euler_jacobi2(mpz_class(15)),
          "known composite PRP");
  for (const auto offset : kPatterns[0])
    require(exact_test(mpz_class(11U + offset), 32U),
            "known seven-prime constellation");
  {
    Config extension_config;
    std::vector<VerifiedResultIdentity> delivered_exact_results;
    extension_config.exact_result_sink =
        [&](const VerifiedResultIdentity& identity) {
          delivered_exact_results.push_back(identity);
        };
    extension_config.prp = Prp::fermat2;
    extension_config.tuple_policy = TuplePolicy::strict_prefix;
    extension_config.strict_extension_offset = 26U;
    extension_config.primorial_offset = 10U;
    const mpz_class extension_target = 0;
    const mpz_class extension_primorial = 1;
    const mpz_class extension_base = candidate_base(
        extension_target, extension_primorial,
        extension_config.primorial_offset);
    const PrpContext extension_context{
        extension_config, extension_target, extension_base,
        extension_primorial, kPatterns[0], 0U, 0U, 0U, 0U,
        extension_config.primorial_offset};
    Counts extension_counts;
    process_candidate(extension_context, extension_counts, 0U,
                      extension_base, std::nullopt);
    finalize_result_identity(extension_counts);
    emit_exact_results(extension_config, extension_counts);
    require(delivered_exact_results.size() == 1U,
            "exact result sink delivered wrong proof count");
    require(delivered_exact_results == extension_counts.first_exact_results,
            "exact result sink identity mismatch");
    require(std::all_of(extension_counts.strict_prefix.begin(),
                        extension_counts.strict_prefix.end(),
                        [](std::uint64_t value) { return value == 1U; }) &&
                extension_counts.strict_extension_tested == 1U &&
                extension_counts.strict_extension_prp_qualified == 1U &&
                extension_counts.strict_extension_exact_tested == 1U &&
                extension_counts.strict_extension_exact_qualified == 1U &&
                extension_counts.strict_extension_exact_rejected == 0U &&
                extension_counts.strict_extension_exact_factors ==
                    std::vector<std::uint64_t>{0U} &&
                extension_counts.strict_extension_exact_results.size() == 1U,
            "strict +26 extension recognizes known prime octuplet");

    Config disabled_config = extension_config;
    disabled_config.strict_extension_offset = 0U;
    const PrpContext disabled_context{
        disabled_config, extension_target, extension_base,
        extension_primorial, kPatterns[0], 0U, 0U, 0U, 0U,
        disabled_config.primorial_offset};
    Counts disabled_counts;
    process_candidate(disabled_context, disabled_counts, 0U,
                      extension_base, std::nullopt);
    finalize_result_identity(disabled_counts);
    require(disabled_counts.strict_prefix == extension_counts.strict_prefix &&
                disabled_counts.exact_qualified == 1U &&
                disabled_counts.strict_extension_tested == 0U &&
                disabled_counts.strict_extension_prp_qualified == 0U &&
                disabled_counts.strict_extension_exact_tested == 0U &&
                disabled_counts.strict_extension_exact_qualified == 0U &&
                disabled_counts.strict_extension_exact_factors.empty() &&
                disabled_counts.strict_extension_exact_results.empty(),
            "disabled strict extension is inert");
  }

  {
    Config stream_cancel_config;
    stream_cancel_config.difficulty = 256.0;
    stream_cancel_config.initial_target_bits = 176U;
    stream_cancel_config.threads = 2U;
    stream_cancel_config.fermat_backend =
        FermatBackend::rieminer2507_stream_batch;
    const auto stream_primes =
        riecoin_prime_root_precompute::primes_to(20'000U);
    const auto stream_primorial_number = derive_primorial_number(
        stream_primes, stream_cancel_config.initial_target_bits, 32'768U);
    const mpz_class stream_primorial =
        primorial_for(stream_primes, stream_primorial_number);
    const mpz_class stream_target = benchmark_target(256.0, 1U, 91U);
    const mpz_class stream_base = candidate_base(
        stream_target, stream_primorial,
        stream_cancel_config.primorial_offset);
    CpuWorkerPool stream_pool(2U);
    PrpScratch stream_scratch(2U, false);
    RuntimeStats stream_stats;
    Q0StreamBatcher stream_batcher(
        stream_cancel_config, stream_primorial, kPatterns[0],
        stream_primorial_number, stream_pool, stream_scratch, stream_stats);
    StreamJobContext* stream_job = stream_batcher.make_job(
        stream_target, stream_base, 0U, 91U);
    const Counts premature = stream_batcher.append(
        stream_job, 0U, std::vector<std::uint32_t>{0U});
    require(premature.strict_prefix[0] == 0U &&
                stream_batcher.pending_lanes() == 1U,
            "stream cancellation fixture flushed prematurely");
    require(stream_batcher.cancel() == 1U &&
                stream_batcher.pending_lanes() == 0U,
            "stream cancellation did not discard pending lane");
    require(stream_stats.q0_stream_lanes_enqueued == 1U &&
                stream_stats.q0_stream_lanes_committed == 0U &&
                stream_stats.q0_stream_lanes_cancelled == 1U,
            "stream cancellation conservation mismatch");
    cancellation_stream_lanes = stream_stats.q0_stream_lanes_cancelled;
  }

  Config fixture;
  fixture.difficulty = 256.0;
  fixture.initial_target_bits = 176U;
  fixture.prime_limit = 20'000U;
  fixture.sieve_bits = 12U;
  fixture.sieve_iterations = 1U;
  fixture.factor_count = 1ULL << 12U;
  fixture.threads = 3U;
  fixture.prp = Prp::fermat2;
  fixture.tuple_policy = TuplePolicy::strict_prefix;
  const auto fixture_primes = riecoin_prime_root_precompute::primes_to(fixture.prime_limit);
  const std::uint32_t pnumber = derive_primorial_number(
      fixture_primes, fixture.initial_target_bits, fixture.factor_count);
  const std::uint32_t wider_factor_pnumber = derive_primorial_number(
      fixture_primes, fixture.initial_target_bits, 1ULL << 18U);
  require(wider_factor_pnumber < pnumber,
          "primorial factor maximum decouples from segment volume");
  const mpz_class primorial = primorial_for(fixture_primes, pnumber);
  const mpz_class target = benchmark_target(fixture.difficulty, 1U, 0U);
  const mpz_class base = candidate_base(target, primorial, fixture.primorial_offset);
  const auto roots = riecoin_prime_root_precompute::roots_for(
      fixture_primes, pnumber, primorial.get_mpz_t(), base.get_mpz_t(),
      kPatterns[0]);
  const CpuRootPlan cached_root_plan = build_cpu_root_plan(
      fixture_primes, pnumber, primorial.get_mpz_t());
  std::vector<std::uint32_t> cached_roots;
  fill_cpu_roots(cached_root_plan, base.get_mpz_t(), kPatterns[0],
                 cached_roots);
  require(cached_root_plan.primes == roots.primes &&
              cached_roots == roots.first_factors,
          "cached CPU root plan parity");
  std::vector<std::uint32_t> compact_roots;
  fill_cpu_roots(cached_root_plan, base.get_mpz_t(), kPatterns[0],
                 compact_roots, nullptr, nullptr,
                 RootRepresentation::seed_inverse);
  require(compact_roots.size() == cached_root_plan.primes.size() &&
              expand_root_seeds(cached_root_plan, compact_roots,
                                kPatterns[0]) == roots.first_factors,
          "seed-inverse primary root reconstruction parity");
  const auto rejects_root_pattern = [](const std::array<std::uint32_t, 7>&
                                           offsets) {
    try {
      (void)root_gap_codes(offsets);
    } catch (const std::invalid_argument&) {
      return true;
    }
    return false;
  };
  require(rejects_root_pattern({{1U, 3U, 7U, 9U, 13U, 19U, 21U}}) &&
              rejects_root_pattern({{0U, 2U, 10U, 12U, 16U, 22U, 24U}}),
          "seed-inverse rejects nonzero origin and unsupported gaps");
  const mpz_class mirror_base = candidate_base(
      benchmark_target(fixture.difficulty, 1U, 1U), primorial,
      kDefaultPrimorialOffsets[1]);
  const auto mirror_roots = riecoin_prime_root_precompute::roots_for(
      fixture_primes, pnumber, primorial.get_mpz_t(), mirror_base.get_mpz_t(),
      kPatterns[1]);
  fill_cpu_roots(cached_root_plan, mirror_base.get_mpz_t(), kPatterns[1],
                 cached_roots);
  require(cached_roots == mirror_roots.first_factors,
          "cached CPU root plan mirror parity");
  fill_cpu_roots(cached_root_plan, mirror_base.get_mpz_t(), kPatterns[1],
                 compact_roots, nullptr, nullptr,
                 RootRepresentation::seed_inverse);
  require(expand_root_seeds(cached_root_plan, compact_roots,
                            kPatterns[1]) == mirror_roots.first_factors,
          "seed-inverse mirror root reconstruction parity");
  {
    CpuWorkerPool root_workers(fixture.threads);
    RuntimeStats root_runtime_stats;
    std::vector<std::uint32_t> pooled_roots;
    fill_cpu_roots(cached_root_plan, base.get_mpz_t(), kPatterns[0],
                   pooled_roots, &root_workers, &root_runtime_stats);
    require(pooled_roots == roots.first_factors,
            "pooled CPU root fill primary parity");
    fill_cpu_roots(cached_root_plan, mirror_base.get_mpz_t(), kPatterns[1],
                   pooled_roots, &root_workers, &root_runtime_stats);
    require(pooled_roots == mirror_roots.first_factors &&
                root_runtime_stats.root_pool_dispatches == 2U &&
                root_runtime_stats.root_pool_worker_wakeups ==
                    2U * fixture.threads,
            "pooled CPU root fill mirror parity and lifecycle receipt");
    RuntimeStats compact_root_runtime_stats;
    std::vector<std::uint32_t> pooled_seeds;
    fill_cpu_roots(cached_root_plan, base.get_mpz_t(), kPatterns[0],
                   pooled_seeds, &root_workers,
                   &compact_root_runtime_stats,
                   RootRepresentation::seed_inverse);
    require(expand_root_seeds(cached_root_plan, pooled_seeds,
                              kPatterns[0]) == roots.first_factors &&
                compact_root_runtime_stats.root_pool_dispatches == 1U &&
                compact_root_runtime_stats.root_pool_worker_wakeups ==
                    fixture.threads,
            "pooled seed-inverse root fill parity and lifecycle receipt");
  }
  for (std::uint32_t pattern = 0U; pattern < 2U; ++pattern) {
    const mpz_class recurrence_base0 = candidate_base(
        benchmark_target(fixture.difficulty, 1U, 0U), primorial,
        kDefaultPrimorialOffsets[pattern]);
    const mpz_class recurrence_base1 = candidate_base(
        benchmark_target(fixture.difficulty, 1U, 1U), primorial,
        kDefaultPrimorialOffsets[pattern]);
    const auto recurrence_roots0 = riecoin_prime_root_precompute::roots_for(
        fixture_primes, pnumber, primorial.get_mpz_t(),
        recurrence_base0.get_mpz_t(), kPatterns[pattern]);
    const auto recurrence_roots1 = riecoin_prime_root_precompute::roots_for(
        fixture_primes, pnumber, primorial.get_mpz_t(),
        recurrence_base1.get_mpz_t(), kPatterns[pattern]);
    std::vector<std::uint32_t> recurrent =
        recurrence_roots0.first_factors;
    RuntimeStats recurrence_stats;
    {
      CpuWorkerPool recurrence_workers(fixture.threads);
      advance_cpu_roots(cached_root_plan, recurrence_base0.get_mpz_t(),
                        recurrence_base1.get_mpz_t(), primorial.get_mpz_t(),
                        recurrent, &recurrence_workers, &recurrence_stats);
    }
    require(recurrent == recurrence_roots1.first_factors &&
                recurrence_stats.root_recurrence_updates == 1U &&
                recurrence_stats.root_pool_dispatches == 1U,
            "forward pooled CPU root recurrence parity");
    advance_cpu_roots(cached_root_plan, recurrence_base1.get_mpz_t(),
                      recurrence_base0.get_mpz_t(), primorial.get_mpz_t(),
                      recurrent, nullptr, &recurrence_stats);
    require(recurrent == recurrence_roots0.first_factors &&
                recurrence_stats.root_recurrence_updates == 2U,
            "reverse scalar CPU root recurrence parity");
    std::vector<std::uint32_t> recurrent_seeds;
    fill_cpu_roots(cached_root_plan, recurrence_base0.get_mpz_t(),
                   kPatterns[pattern], recurrent_seeds, nullptr, nullptr,
                   RootRepresentation::seed_inverse);
    RuntimeStats compact_recurrence_stats;
    {
      CpuWorkerPool recurrence_workers(fixture.threads);
      advance_cpu_roots(
          cached_root_plan, recurrence_base0.get_mpz_t(),
          recurrence_base1.get_mpz_t(), primorial.get_mpz_t(),
          recurrent_seeds, &recurrence_workers, &compact_recurrence_stats,
          RootRepresentation::seed_inverse);
    }
    require(expand_root_seeds(cached_root_plan, recurrent_seeds,
                              kPatterns[pattern]) ==
                    recurrence_roots1.first_factors &&
                compact_recurrence_stats.root_recurrence_updates == 1U &&
                compact_recurrence_stats.root_pool_dispatches == 1U,
            "forward pooled seed-inverse recurrence parity");
    advance_cpu_roots(
        cached_root_plan, recurrence_base1.get_mpz_t(),
        recurrence_base0.get_mpz_t(), primorial.get_mpz_t(),
        recurrent_seeds, nullptr, &compact_recurrence_stats,
        RootRepresentation::seed_inverse);
    require(expand_root_seeds(cached_root_plan, recurrent_seeds,
                              kPatterns[pattern]) ==
                    recurrence_roots0.first_factors &&
                compact_recurrence_stats.root_recurrence_updates == 2U,
            "reverse scalar seed-inverse recurrence parity");
    require(compact_recurrence_stats.
                    root_recurrence_factor_words_updated ==
                2U * cached_root_plan.primes.size() &&
                recurrence_stats.root_recurrence_factor_words_updated ==
                    7U * compact_recurrence_stats.
                             root_recurrence_factor_words_updated,
            "seed-inverse recurrence updates exactly one seventh root words");
  }
  for (std::size_t pi = 0U; pi < roots.primes.size(); ++pi)
    for (std::size_t member = 0U; member < 7U; ++member) {
      const std::uint32_t p = roots.primes[pi];
      const std::uint32_t root = roots.first_factors[pi * 7U + member];
      const mpz_class divisible = base + primorial * root + kPatterns[0][member];
      require(mpz_fdiv_ui(divisible.get_mpz_t(), p) == 0U,
              "root equation");
    }
  const auto reference = sieve_reference(fixture.factor_count, roots.primes,
                                          roots.first_factors, 0U);
  const auto partitioned = sieve_partitioned(
      fixture.factor_count, roots.primes, roots.first_factors, 0U,
      fixture.threads);
  require(reference == partitioned, "reference/partitioned bitmap parity");
  fill_cpu_roots(cached_root_plan, base.get_mpz_t(), kPatterns[0],
                 compact_roots, nullptr, nullptr,
                 RootRepresentation::seed_inverse);
  RuntimeStats compact_reference_stats;
  const auto compact_reference = sieve_reference(
      fixture.factor_count, cached_root_plan, compact_roots, kPatterns[0],
      RootRepresentation::seed_inverse, 0U, &compact_reference_stats);
  RuntimeStats compact_partitioned_stats;
  const auto compact_partitioned = sieve_partitioned(
      fixture.factor_count, cached_root_plan, compact_roots, kPatterns[0],
      RootRepresentation::seed_inverse, 0U, fixture.threads,
      &compact_partitioned_stats);
  RuntimeStats fused_reference_stats;
  const auto fused_reference = sieve_reference(
      fixture.factor_count, cached_root_plan, compact_roots, kPatterns[0],
      RootRepresentation::seed_inverse, 0U, &fused_reference_stats,
      RootMarkMode::fused);
  RuntimeStats fused_partitioned_stats;
  const auto fused_partitioned = sieve_partitioned(
      fixture.factor_count, cached_root_plan, compact_roots, kPatterns[0],
      RootRepresentation::seed_inverse, 0U, fixture.threads,
      &fused_partitioned_stats, RootMarkMode::fused);
  const auto dense_nonzero_origin = sieve_reference(
      fixture.factor_count, roots.primes, roots.first_factors, 37U);
  const auto compact_nonzero_origin = sieve_reference(
      fixture.factor_count, cached_root_plan, compact_roots, kPatterns[0],
      RootRepresentation::seed_inverse, 37U);
  const auto fused_nonzero_origin = sieve_reference(
      fixture.factor_count, cached_root_plan, compact_roots, kPatterns[0],
      RootRepresentation::seed_inverse, 37U, nullptr, RootMarkMode::fused);
  require(compact_reference == reference &&
              compact_partitioned == reference &&
              fused_reference == reference &&
              fused_partitioned == reference &&
              compact_nonzero_origin == dense_nonzero_origin &&
              fused_nonzero_origin == dense_nonzero_origin,
          "seed-inverse batched/fused/reference/partitioned bitmap parity");
  const auto compact_ephemeral_receipt_pass = [&](const RuntimeStats& stats) {
    return stats.sieve_origin_rebases == cached_root_plan.primes.size() &&
        stats.root_reconstruction_primes == stats.sieve_origin_rebases &&
        stats.root_reconstruction_members ==
            6U * stats.root_reconstruction_primes &&
        stats.root_reconstruction_batches != 0U &&
        stats.root_reconstruction_worker_ms > 0.0 &&
        stats.sieve_mark_worker_ms > 0.0;
  };
  require(compact_ephemeral_receipt_pass(compact_reference_stats) &&
              compact_ephemeral_receipt_pass(compact_partitioned_stats),
          "seed-inverse reference/ephemeral reconstruction receipts");
  const auto fused_ephemeral_receipt_pass = [&](const RuntimeStats& stats) {
    return stats.sieve_origin_rebases == cached_root_plan.primes.size() &&
        stats.root_reconstruction_primes == stats.sieve_origin_rebases &&
        stats.root_reconstruction_members ==
            6U * stats.root_reconstruction_primes &&
        stats.root_reconstruction_batches != 0U &&
        stats.root_fused_mark_batches == stats.root_reconstruction_batches &&
        stats.root_fused_mark_worker_ms > 0.0 &&
        stats.root_reconstruction_worker_ms == 0.0 &&
        stats.sieve_mark_worker_ms == 0.0;
  };
  require(fused_ephemeral_receipt_pass(fused_reference_stats) &&
              fused_ephemeral_receipt_pass(fused_partitioned_stats),
          "fused seed-inverse reference/ephemeral timing receipts");
  Exactness dense_audit;
  Exactness compact_audit;
  RuntimeStats compact_audit_stats;
  audit_bitmap(reference, fixture.factor_count, roots.primes,
               roots.first_factors, 0U, 16U, dense_audit);
  audit_bitmap(compact_reference, fixture.factor_count, cached_root_plan,
               compact_roots, kPatterns[0],
               RootRepresentation::seed_inverse, 0U, 16U, compact_audit,
               &compact_audit_stats);
  require(dense_audit.survivor_samples == compact_audit.survivor_samples &&
              dense_audit.rejected_samples == compact_audit.rejected_samples &&
              compact_audit.survivor_divisibility_mismatches == 0U &&
              compact_audit.rejected_without_divisor == 0U &&
              compact_audit_stats.audit_reconstruction_primes != 0U &&
              compact_audit_stats.audit_reconstruction_members ==
                  6U * compact_audit_stats.audit_reconstruction_primes,
          "seed-inverse audit certificate parity");
  Exactness disabled_audit;
  RuntimeStats disabled_audit_stats;
  audit_bitmap(reference, fixture.factor_count, cached_root_plan,
               roots.first_factors,
               {{0U, 2U, 10U, 12U, 16U, 22U, 24U}},
               RootRepresentation::dense7, 0U, 0U, disabled_audit,
               &disabled_audit_stats);
  require(disabled_audit.survivor_samples == 0U &&
              disabled_audit.rejected_samples == 0U &&
              disabled_audit_stats.audit_reconstruction_primes == 0U &&
              disabled_audit_stats.audit_reconstruction_ms == 0.0,
          "disabled audit is inert and dense7 does not require seed gaps");
  for (std::uint64_t factor = 0U; factor < fixture.factor_count; ++factor) {
    bool eliminated = false;
    for (std::size_t pi = 0U; pi < roots.primes.size() && !eliminated; ++pi)
      for (std::size_t member = 0U; member < 7U; ++member)
        eliminated = eliminated || factor % roots.primes[pi] ==
            roots.first_factors[pi * 7U + member];
    const bool bit = ((reference[static_cast<std::size_t>(factor >> 6U)] >>
                       (factor & 63ULL)) & 1ULL) != 0U;
    require(bit == !eliminated, "exhaustive bitmap oracle");
  }
  for (std::uint32_t pattern = 0U; pattern < 2U; ++pattern) {
    const auto& pattern_primes = pattern == 0U ? roots.primes
                                               : mirror_roots.primes;
    const auto& pattern_roots = pattern == 0U ? roots.first_factors
                                               : mirror_roots.first_factors;
    const mpz_class& pattern_base = pattern == 0U ? base : mirror_base;
    std::vector<std::uint32_t> pattern_seeds;
    fill_cpu_roots(cached_root_plan, pattern_base.get_mpz_t(),
                   kPatterns[pattern], pattern_seeds, nullptr, nullptr,
                   RootRepresentation::seed_inverse);
    for (const std::uint32_t macro_segments :
         std::array<std::uint32_t, 3>{1U, 2U, 4U}) {
      constexpr std::uint64_t micro_capacity = 32U;
      constexpr std::uint64_t work_origin = 37U;
      const std::uint64_t macro_capacity =
          micro_capacity * macro_segments;
      const std::uint64_t work_count = macro_capacity + 17U;
      std::vector<std::uint64_t> expected_absolute;
      for (std::uint64_t local = 0U; local < work_count;
           local += micro_capacity) {
        const std::uint64_t count = (std::min)(
            micro_capacity, work_count - local);
        const auto micro_words = sieve_reference(
            count, pattern_primes, pattern_roots, work_origin + local);
        const auto micro_survivors = compact_survivors(micro_words, count);
        for (const std::uint32_t survivor : micro_survivors)
          expected_absolute.push_back(work_origin + local + survivor);
      }
      for (const std::uint32_t threads :
           std::array<std::uint32_t, 3>{1U, 2U, 4U}) {
        CpuWorkerPool macro_workers(threads);
        const std::size_t macro_words = static_cast<std::size_t>(
            (macro_capacity + 63ULL) / 64ULL);
        SieveScratch macro_scratch(threads, macro_words);
        SieveScratch compact_macro_scratch(threads, macro_words);
        SieveScratch fused_macro_scratch(threads, macro_words);
        RuntimeStats macro_stats;
        RuntimeStats compact_macro_stats;
        RuntimeStats fused_macro_stats;
        std::vector<std::uint64_t> observed_absolute;
        std::vector<std::uint64_t> compact_observed_absolute;
        std::vector<std::uint64_t> fused_observed_absolute;
        std::uint64_t macro_origin = 0U;
        while (macro_origin < work_count) {
          const std::uint64_t count = (std::min)(
              macro_capacity, work_count - macro_origin);
          const auto expected_words = sieve_reference(
              count, pattern_primes, pattern_roots,
              work_origin + macro_origin);
          const auto& pooled_words = sieve_partitioned_pooled(
              count, pattern_primes, pattern_roots,
              work_origin + macro_origin, macro_workers, macro_scratch,
              &macro_stats);
          require(pooled_words == expected_words,
                  "macro pooled/reference bitmap parity");
          const auto& compact_pooled_words = sieve_partitioned_pooled(
              count, cached_root_plan, pattern_seeds, kPatterns[pattern],
              RootRepresentation::seed_inverse, work_origin + macro_origin,
              macro_workers, compact_macro_scratch, &compact_macro_stats);
          require(compact_pooled_words == expected_words,
                  "seed-inverse macro pooled/reference bitmap parity");
          const auto& fused_pooled_words = sieve_partitioned_pooled(
              count, cached_root_plan, pattern_seeds, kPatterns[pattern],
              RootRepresentation::seed_inverse, work_origin + macro_origin,
              macro_workers, fused_macro_scratch, &fused_macro_stats,
              RootMarkMode::fused);
          require(fused_pooled_words == expected_words,
                  "fused seed-inverse macro pooled/reference bitmap parity");
          for (std::uint64_t micro_begin = 0U; micro_begin < count;
               micro_begin += micro_capacity) {
            const std::uint64_t micro_count = (std::min)(
                micro_capacity, count - micro_begin);
            std::vector<std::uint32_t> micro_survivors;
            compact_survivors_range_into(
                pooled_words, count, micro_begin, micro_count,
                micro_survivors);
            for (const std::uint32_t survivor : micro_survivors)
              observed_absolute.push_back(
                  work_origin + macro_origin + micro_begin + survivor);
            std::vector<std::uint32_t> compact_micro_survivors;
            compact_survivors_range_into(
                compact_pooled_words, count, micro_begin, micro_count,
                compact_micro_survivors);
            for (const std::uint32_t survivor : compact_micro_survivors)
              compact_observed_absolute.push_back(
                  work_origin + macro_origin + micro_begin + survivor);
            std::vector<std::uint32_t> fused_micro_survivors;
            compact_survivors_range_into(
                fused_pooled_words, count, micro_begin, micro_count,
                fused_micro_survivors);
            for (const std::uint32_t survivor : fused_micro_survivors)
              fused_observed_absolute.push_back(
                  work_origin + macro_origin + micro_begin + survivor);
          }
          macro_origin += count;
        }
        require(observed_absolute == expected_absolute &&
                    compact_observed_absolute == expected_absolute &&
                    fused_observed_absolute == expected_absolute,
                "dense/batched/fused macro ordered microview parity");
        require(macro_stats.sieve_pool_dispatches == 2U &&
                    macro_stats.sieve_bitmap_reallocations == 0U &&
                    macro_stats.sieve_origin_rebases ==
                        2U * pattern_primes.size() &&
                    macro_stats.sieve_bitmap_capacity_words >=
                        static_cast<std::uint64_t>(threads) * macro_words,
                "macro T1/T2/T4 persistent scratch lifecycle receipt");
        require(compact_macro_stats.sieve_pool_dispatches == 2U &&
                    compact_macro_stats.sieve_bitmap_reallocations == 0U &&
                    compact_macro_stats.sieve_origin_rebases ==
                        2U * pattern_primes.size() &&
                    compact_macro_stats.root_reconstruction_primes ==
                        compact_macro_stats.sieve_origin_rebases &&
                    compact_macro_stats.root_reconstruction_members ==
                        6U * compact_macro_stats.root_reconstruction_primes &&
                    compact_macro_stats.root_reconstruction_batches != 0U &&
                    compact_macro_stats.sieve_bitmap_capacity_words >=
                        static_cast<std::uint64_t>(threads) * macro_words,
                "seed-inverse M1/M2/M4 T1/T2/T4 reconstruction receipt");
        require(fused_macro_stats.sieve_pool_dispatches == 2U &&
                    fused_macro_stats.sieve_bitmap_reallocations == 0U &&
                    fused_macro_stats.sieve_origin_rebases ==
                        2U * pattern_primes.size() &&
                    fused_macro_stats.root_reconstruction_primes ==
                        fused_macro_stats.sieve_origin_rebases &&
                    fused_macro_stats.root_reconstruction_members ==
                        6U * fused_macro_stats.root_reconstruction_primes &&
                    fused_macro_stats.root_fused_mark_batches ==
                        fused_macro_stats.root_reconstruction_batches &&
                    fused_macro_stats.root_fused_mark_worker_ms > 0.0 &&
                    fused_macro_stats.root_reconstruction_worker_ms == 0.0 &&
                    fused_macro_stats.sieve_mark_worker_ms == 0.0,
                "fused seed M1/M2/M4 T1/T2/T4 timing receipt");
      }
    }
  }
  {
    const mpz_class depth_target = -primorial;
    const mpz_class depth_base = 11U;
    std::vector<std::uint32_t> depth_roots;
    fill_cpu_roots(cached_root_plan, depth_base.get_mpz_t(), kPatterns[0],
                   depth_roots);
    const std::size_t shallow_size = cached_root_plan.primes.size() / 2U;
    require(shallow_size != 0U &&
                shallow_size < cached_root_plan.primes.size(),
            "bounded shallow/deep sieve split");
    const std::vector<std::uint32_t> shallow_primes(
        cached_root_plan.primes.begin(),
        cached_root_plan.primes.begin() + shallow_size);
    const std::vector<std::uint32_t> shallow_roots(
        depth_roots.begin(), depth_roots.begin() + shallow_size * 7U);
    constexpr std::uint64_t depth_count = 257U;
    const auto shallow_bitmap = sieve_reference(
        depth_count, shallow_primes, shallow_roots, 0U);
    const auto deep_bitmap = sieve_reference(
        depth_count, cached_root_plan.primes, depth_roots, 0U);
    std::vector<std::uint32_t> depth_seeds;
    fill_cpu_roots(cached_root_plan, depth_base.get_mpz_t(), kPatterns[0],
                   depth_seeds, nullptr, nullptr,
                   RootRepresentation::seed_inverse);
    const auto compact_deep_bitmap = sieve_reference(
        depth_count, cached_root_plan, depth_seeds, kPatterns[0],
        RootRepresentation::seed_inverse, 0U);
    require(compact_deep_bitmap == deep_bitmap,
            "seed-inverse deep bitmap identity");
    std::uint64_t removed = 0U;
    for (std::size_t word = 0U; word < deep_bitmap.size(); ++word)
      require((deep_bitmap[word] & ~shallow_bitmap[word]) == 0U,
              "deep sieve is a bitwise subset of shallow sieve");
    for (std::uint64_t factor = 0U; factor < depth_count; ++factor) {
      const bool shallow_bit =
          ((shallow_bitmap[static_cast<std::size_t>(factor >> 6U)] >>
            (factor & 63ULL)) & 1ULL) != 0U;
      const bool deep_bit =
          ((deep_bitmap[static_cast<std::size_t>(factor >> 6U)] >>
            (factor & 63ULL)) & 1ULL) != 0U;
      if (!shallow_bit || deep_bit) continue;
      ++removed;
      bool tail_divisor = false;
      for (std::size_t pi = shallow_size;
           pi < cached_root_plan.primes.size() && !tail_divisor; ++pi) {
        const std::uint32_t prime = cached_root_plan.primes[pi];
        const std::uint32_t factor_mod =
            static_cast<std::uint32_t>(factor % prime);
        for (std::size_t member = 0U; member < 7U; ++member)
          tail_divisor = tail_divisor ||
              factor_mod == depth_roots[pi * 7U + member];
      }
      require(tail_divisor,
              "each deep-only rejection has a tail-prime divisor witness");
    }
    require(removed != 0U && (deep_bitmap.front() & 1ULL) != 0U,
            "depth fixture has removed work and preserves known Q7");
    Config depth_fixture = fixture;
    depth_fixture.threads = 1U;
    depth_fixture.factor_count = depth_count;
    depth_fixture.primorial_offset = 11U;
    const PrpContext depth_context{
        depth_fixture, depth_target, depth_base, primorial, kPatterns[0],
        pnumber, 0U, 7U, 99U, depth_fixture.primorial_offset};
    const Counts shallow_counts = process_survivors(
        depth_context, compact_survivors(shallow_bitmap, depth_count));
    const Counts deep_counts = process_survivors(
        depth_context, compact_survivors(deep_bitmap, depth_count));
    const Counts compact_deep_counts = process_survivors(
        depth_context, compact_survivors(compact_deep_bitmap, depth_count));
    require(deep_counts.exact_qualified != 0U &&
                !deep_counts.first_exact_factors.empty() &&
                deep_counts.first_exact_factors.front() == 0U &&
                shallow_counts.exact_qualified == deep_counts.exact_qualified &&
                shallow_counts.first_exact_factors ==
                    deep_counts.first_exact_factors &&
                shallow_counts.first_exact_results ==
                    deep_counts.first_exact_results &&
                shallow_counts.result_hash == deep_counts.result_hash &&
                compact_deep_counts.strict_prefix ==
                    deep_counts.strict_prefix &&
                compact_deep_counts.first_exact_factors ==
                    deep_counts.first_exact_factors &&
                compact_deep_counts.first_exact_results ==
                    deep_counts.first_exact_results &&
                compact_deep_counts.result_hash == deep_counts.result_hash,
            "shallow/deep true-Q7 exact identity conservation");
  }
  {
    RuntimeStats duration_discard;
    duration_discard.sieve_macro_positions = 145U;
    duration_discard.sieve_micro_positions_committed = 64U;
    discard_sieve_macro_tail(duration_discard, 145U, 64U);
    require(duration_discard.sieve_macro_positions_discarded == 81U &&
                duration_discard.sieve_macro_positions ==
                    duration_discard.sieve_micro_positions_committed +
                        duration_discard.sieve_macro_positions_discarded,
            "duration macro suffix discard conservation");
  }
  const auto survivors = compact_survivors(reference, fixture.factor_count);
  const PrpContext context{fixture, target, base, primorial, kPatterns[0],
                           pnumber, 0U, 0U, 0U,
                           fixture.primorial_offset};
  const Counts threaded = process_survivors(context, survivors);
  Config scalar_fixture = fixture;
  scalar_fixture.threads = 1U;
  const PrpContext scalar_context{scalar_fixture, target, base, primorial,
                                  kPatterns[0], pnumber, 0U, 0U, 0U,
                                  scalar_fixture.primorial_offset};
  const Counts scalar = process_survivors(scalar_context, survivors);
  require(threaded.strict_prefix == scalar.strict_prefix,
          "threaded/scalar tuple ledger parity");
  require(threaded.exact_qualified == scalar.exact_qualified,
          "threaded/scalar exact result parity");
  require(threaded.first_exact_factors == scalar.first_exact_factors &&
              threaded.first_exact_results == scalar.first_exact_results &&
              threaded.result_hash == scalar.result_hash,
          "threaded/scalar exact result identity");
  std::vector<std::uint32_t> batch_inputs(128U);
  std::iota(batch_inputs.begin(), batch_inputs.end(), 0U);
  Config batch_scalar_fixture = scalar_fixture;
  batch_scalar_fixture.threads = 1U;
  const PrpContext batch_scalar_context{
      batch_scalar_fixture, target, base, primorial, kPatterns[0],
      pnumber, 0U, 0U, 0U, batch_scalar_fixture.primorial_offset};
  const Counts batch_scalar = process_survivors(batch_scalar_context, batch_inputs);
  Config batch_fixture = batch_scalar_fixture;
  batch_fixture.fermat_backend = FermatBackend::rieminer2507_batch;
  const PrpContext batch_context{batch_fixture, target, base, primorial,
                                 kPatterns[0], pnumber, 0U, 0U, 0U,
                                 batch_fixture.primorial_offset};
  const Counts batch = process_survivors(batch_context, batch_inputs);
  require(batch.strict_prefix == batch_scalar.strict_prefix &&
              batch.prime_count_histogram == batch_scalar.prime_count_histogram &&
              batch.member_tested == batch_scalar.member_tested &&
              batch.member_passed == batch_scalar.member_passed,
          "rieMiner batch/scalar Fermat tuple ledger parity");
  require(batch.first_exact_factors == batch_scalar.first_exact_factors &&
              batch.first_exact_results == batch_scalar.first_exact_results &&
              batch.result_hash == batch_scalar.result_hash,
          "rieMiner batch/scalar verified result identity");
  Config global_batch_fixture = batch_fixture;
  global_batch_fixture.threads = 8U;
  global_batch_fixture.fermat_backend =
      FermatBackend::rieminer2507_global_batch;
  const PrpContext global_batch_context{
      global_batch_fixture, target, base, primorial, kPatterns[0],
      pnumber, 0U, 0U, 0U, global_batch_fixture.primorial_offset};
  const Counts global_batch =
      process_survivors(global_batch_context, batch_inputs);
  require(global_batch.strict_prefix == batch_scalar.strict_prefix &&
              global_batch.prime_count_histogram ==
                  batch_scalar.prime_count_histogram &&
              global_batch.member_tested == batch_scalar.member_tested &&
              global_batch.member_passed == batch_scalar.member_passed &&
              global_batch.first_exact_factors ==
                  batch_scalar.first_exact_factors &&
              global_batch.first_exact_results ==
                  batch_scalar.first_exact_results &&
              global_batch.result_hash == batch_scalar.result_hash,
          "global batch/scalar ledger and result parity");
  require(global_batch.batch_q0_lanes == batch_inputs.size() &&
              global_batch.scalar_q0_lanes == 0U,
          "global batch preserves full SIMD occupancy across workers");
  RuntimeStats pooled_runtime_stats;
  CpuWorkerPool pooled_workers(global_batch_fixture.threads);
  const Counts pooled_global_batch = process_survivors(
      global_batch_context, batch_inputs, &pooled_workers,
      &pooled_runtime_stats);
  require(pooled_global_batch.strict_prefix == global_batch.strict_prefix &&
              pooled_global_batch.prime_count_histogram ==
                  global_batch.prime_count_histogram &&
              pooled_global_batch.member_tested == global_batch.member_tested &&
              pooled_global_batch.member_passed == global_batch.member_passed &&
              pooled_global_batch.first_exact_factors ==
                  global_batch.first_exact_factors &&
              pooled_global_batch.first_exact_results ==
                  global_batch.first_exact_results &&
              pooled_global_batch.result_hash == global_batch.result_hash,
          "persistent PRP pool/global batch ledger and result parity");
  require(pooled_runtime_stats.prp_pool_dispatches == 1U &&
              pooled_runtime_stats.prp_ephemeral_teams == 0U &&
              pooled_runtime_stats.prp_ephemeral_workers_created == 0U,
          "persistent PRP pool lifecycle receipt");
  PrpScratch persistent_prp_scratch(global_batch_fixture.threads, true);
  RuntimeStats scratch_runtime_stats;
  const Counts scratch_global_batch = process_survivors(
      global_batch_context, batch_inputs, &pooled_workers,
      &scratch_runtime_stats, &persistent_prp_scratch);
  require(scratch_global_batch.strict_prefix == global_batch.strict_prefix &&
              scratch_global_batch.prime_count_histogram ==
                  global_batch.prime_count_histogram &&
              scratch_global_batch.member_tested == global_batch.member_tested &&
              scratch_global_batch.member_passed == global_batch.member_passed &&
              scratch_global_batch.first_exact_factors ==
                  global_batch.first_exact_factors &&
              scratch_global_batch.first_exact_results ==
                  global_batch.first_exact_results &&
              scratch_global_batch.result_hash == global_batch.result_hash,
          "persistent PRP scratch/global batch ledger and result parity");
  require(scratch_runtime_stats.prp_pool_dispatches == 1U,
          "persistent PRP scratch lifecycle receipt");
  for (const std::size_t input_count :
       std::array<std::size_t, 11>{0U, 1U, 63U, 64U, 65U, 127U, 128U,
                                   129U, 511U, 512U, 513U}) {
    std::vector<std::uint32_t> boundary_inputs(input_count);
    std::iota(boundary_inputs.begin(), boundary_inputs.end(), 0U);
    const Counts boundary_scalar =
        process_survivors(batch_scalar_context, boundary_inputs);
    const Counts boundary_global =
        process_survivors(global_batch_context, boundary_inputs);
    const Counts boundary_pooled = process_survivors(
        global_batch_context, boundary_inputs, &pooled_workers, nullptr,
        &persistent_prp_scratch);
    require(boundary_global.strict_prefix == boundary_scalar.strict_prefix &&
                boundary_global.prime_count_histogram ==
                    boundary_scalar.prime_count_histogram &&
                boundary_global.member_tested == boundary_scalar.member_tested &&
                boundary_global.member_passed == boundary_scalar.member_passed &&
                boundary_global.first_exact_factors ==
                    boundary_scalar.first_exact_factors &&
                boundary_global.first_exact_results ==
                    boundary_scalar.first_exact_results &&
                boundary_global.result_hash == boundary_scalar.result_hash &&
                boundary_pooled.strict_prefix == boundary_global.strict_prefix &&
                boundary_pooled.prime_count_histogram ==
                    boundary_global.prime_count_histogram &&
                boundary_pooled.member_tested == boundary_global.member_tested &&
                boundary_pooled.member_passed == boundary_global.member_passed &&
                boundary_pooled.first_exact_factors ==
                    boundary_global.first_exact_factors &&
                boundary_pooled.first_exact_results ==
                    boundary_global.first_exact_results &&
                boundary_pooled.result_hash == boundary_global.result_hash,
            "global batch boundary matrix exact parity");
    // Independent GMP oracle for the batch ABI: a complete group is SIMD
    // eligible only when every candidate has the same binary length.
    std::uint64_t expected_batch_lanes = 0U;
    for (std::size_t begin = 0U;
         begin + kFermatBatchSize <= input_count;
         begin += kFermatBatchSize) {
      std::size_t first_bits = 0U;
      bool homogeneous = true;
      for (std::size_t lane = 0U; lane < kFermatBatchSize; ++lane) {
        const mpz_class candidate = batch_scalar_context.base +
            batch_scalar_context.primorial * mpz_from_u64(
                batch_scalar_context.segment_origin +
                boundary_inputs[begin + lane]);
        const std::size_t bits = mpz_sizeinbase(candidate.get_mpz_t(), 2);
        if (lane == 0U) first_bits = bits;
        homogeneous = homogeneous && bits == first_bits &&
                      bits >= kFermatMinBits && bits <= kFermatMaxBits;
      }
      if (homogeneous) expected_batch_lanes += kFermatBatchSize;
    }
    require(boundary_global.batch_q0_lanes == expected_batch_lanes &&
                boundary_global.scalar_q0_lanes ==
                    input_count - expected_batch_lanes &&
                boundary_pooled.batch_q0_lanes == expected_batch_lanes &&
                boundary_pooled.scalar_q0_lanes ==
                    input_count - expected_batch_lanes,
            ("global batch boundary matrix lane conservation input=" +
             std::to_string(input_count) + " expected_simd=" +
             std::to_string(expected_batch_lanes) + " global_simd=" +
             std::to_string(boundary_global.batch_q0_lanes) + " global_scalar=" +
             std::to_string(boundary_global.scalar_q0_lanes) + " pooled_simd=" +
             std::to_string(boundary_pooled.batch_q0_lanes) + " pooled_scalar=" +
             std::to_string(boundary_pooled.scalar_q0_lanes)).c_str());
  }
  const DirectCandidateBuilder direct_builder(base, primorial);
  require(direct_builder.supported(), "direct packed candidate builder support");
  for (const std::uint64_t factor :
       std::array<std::uint64_t, 6>{0U, 1U, 0xffffffffULL,
                                    0x100000000ULL, 0x100000001ULL,
                                    (1ULL << 36U) - 1U}) {
    for (const std::uint32_t member_offset :
         std::array<std::uint32_t, 3>{0U, 2U, 20U}) {
      FermatWords words{};
      const std::size_t word_count =
          direct_builder.build(factor, member_offset, words);
      require(word_count != 0U, "direct packed candidate size");
      mpz_class reconstructed;
      mpz_import(reconstructed.get_mpz_t(), word_count, -1,
                 sizeof(std::uint32_t), 0, 0, words.data());
      require(reconstructed == base + primorial * mpz_from_u64(factor) +
                                   member_offset,
              "direct packed candidate arithmetic parity");
    }
  }
  FermatWords cursor_words{};
  std::uint64_t cursor_factor = 0U;
  require(direct_builder.build(cursor_factor, 0U, cursor_words) != 0U,
          "direct recurrence initial candidate");
  for (const std::uint64_t next_factor :
       std::array<std::uint64_t, 4>{1U, 37U, 4099U, (1ULL << 18U) - 1U}) {
    const std::size_t word_count = direct_builder.advance(
        static_cast<std::uint32_t>(next_factor - cursor_factor), cursor_words);
    require(word_count != 0U, "direct recurrence candidate size");
    mpz_class reconstructed;
    mpz_import(reconstructed.get_mpz_t(), word_count, -1,
               sizeof(std::uint32_t), 0, 0, cursor_words.data());
    require(reconstructed == base + primorial * mpz_from_u64(next_factor),
            "direct recurrence arithmetic parity");
    cursor_factor = next_factor;
  }
  Config direct_fixture = batch_fixture;
  direct_fixture.fermat_backend =
      FermatBackend::rieminer2507_direct_batch;
  const PrpContext direct_context{direct_fixture, target, base, primorial,
                                  kPatterns[0], pnumber, 0U, 0U, 0U,
                                  direct_fixture.primorial_offset};
  const Counts direct = process_survivors(direct_context, batch_inputs);
  require(direct.strict_prefix == batch_scalar.strict_prefix &&
              direct.prime_count_histogram == batch_scalar.prime_count_histogram &&
              direct.member_tested == batch_scalar.member_tested &&
              direct.member_passed == batch_scalar.member_passed,
          "direct batch/scalar Fermat tuple ledger parity");
  require(direct.first_exact_factors == batch_scalar.first_exact_factors &&
              direct.first_exact_results == batch_scalar.first_exact_results &&
              direct.result_hash == batch_scalar.result_hash,
          "direct batch/scalar verified result identity");
  require(direct.batch_q0_lanes == batch_inputs.size() &&
              direct.gmp_candidate_materializations == direct.batch_q0_passes &&
              direct.gmp_candidate_materializations < batch_inputs.size(),
          "direct batch avoids rejected Q0 GMP materialization");
  for (std::uint32_t pattern = 0U; pattern < 2U; ++pattern) {
    Config stream_fixture = batch_fixture;
    stream_fixture.pattern = pattern;
    stream_fixture.primorial_offset = kDefaultPrimorialOffsets[pattern];
    stream_fixture.threads = 2U;
    stream_fixture.worker_runtime = WorkerRuntime::persistent;
    stream_fixture.prp_scratch = PrpScratchMode::persistent;
    stream_fixture.pipeline = PipelineMode::bulk;
    stream_fixture.fermat_backend = FermatBackend::rieminer2507_stream_batch;
    const mpz_class stream_target0 = benchmark_target(
        stream_fixture.difficulty, 1U, 17U + pattern);
    const mpz_class stream_target1 = benchmark_target(
        stream_fixture.difficulty, 1U, 117U + pattern);
    const mpz_class stream_base0 = candidate_base(
        stream_target0, primorial, stream_fixture.primorial_offset);
    const mpz_class stream_base1 = candidate_base(
        stream_target1, primorial, stream_fixture.primorial_offset);
    require(stream_target0 != stream_target1 && stream_base0 != stream_base1,
            "cross-job stream distinct target/base fixture");
    std::vector<std::uint32_t> stream_first(37U);
    std::vector<std::uint32_t> stream_second(92U);
    std::iota(stream_first.begin(), stream_first.end(), 0U);
    std::iota(stream_second.begin(), stream_second.end(), 0U);
    const auto first_q0_factor = [&]() {
      for (std::uint32_t factor = 1000U; factor < 200000U; ++factor)
        if (fermat2(stream_base0 + primorial * mpz_from_u64(factor)))
          return factor;
      throw std::runtime_error("missing deterministic first stream Q0 pass");
    }();
    const auto second_q0_survivor = [&]() {
      for (std::uint32_t survivor = 1000U; survivor < 200000U; ++survivor)
        if (fermat2(stream_base1 + primorial *
                   mpz_from_u64(4096U + survivor)))
          return survivor;
      throw std::runtime_error("missing deterministic second stream Q0 pass");
    }();
    stream_first.front() = first_q0_factor;
    stream_second.front() = second_q0_survivor;

    Config stream_scalar_fixture = stream_fixture;
    stream_scalar_fixture.threads = 1U;
    stream_scalar_fixture.fermat_backend = FermatBackend::gmp_scalar;
    const PrpContext first_scalar_context{
        stream_scalar_fixture, stream_target0, stream_base0, primorial,
        kPatterns[pattern], pnumber, 0U, 3U, 117U,
        stream_scalar_fixture.primorial_offset};
    const PrpContext second_scalar_context{
        stream_scalar_fixture, stream_target1, stream_base1, primorial,
        kPatterns[pattern], pnumber, 4096U, 4U, 118U,
        stream_scalar_fixture.primorial_offset};
    Counts stream_scalar;
    const Counts first_scalar =
        process_survivors(first_scalar_context, stream_first);
    const Counts second_scalar =
        process_survivors(second_scalar_context, stream_second);
    require(first_scalar.strict_prefix[1] != 0U &&
                second_scalar.strict_prefix[1] != 0U,
            "cross-job stream fixture forces Q0 pass in each context");
    add_counts(stream_scalar, first_scalar);
    add_counts(stream_scalar, second_scalar);

    RuntimeStats stream_stats;
    CpuWorkerPool stream_pool(stream_fixture.threads);
    PrpScratch stream_scratch(stream_fixture.threads, false);
    Q0StreamBatcher stream_batcher(
        stream_fixture, primorial, kPatterns[pattern], pnumber, stream_pool,
        stream_scratch, stream_stats);
    const auto first_job = stream_batcher.make_job(
        stream_target0, stream_base0, 3U, 117U);
    const auto second_job = stream_batcher.make_job(
        stream_target1, stream_base1, 4U, 118U);
    Counts streamed;
    add_counts(streamed,
               stream_batcher.append(first_job, 0U, stream_first));
    add_counts(streamed,
               stream_batcher.append(second_job, 4096U, stream_second));
    add_counts(streamed, stream_batcher.flush());
    require(streamed.strict_prefix == stream_scalar.strict_prefix &&
                streamed.prime_count_histogram ==
                    stream_scalar.prime_count_histogram &&
                streamed.member_tested == stream_scalar.member_tested &&
                streamed.member_passed == stream_scalar.member_passed &&
                streamed.first_exact_factors ==
                    stream_scalar.first_exact_factors &&
                streamed.first_exact_results ==
                    stream_scalar.first_exact_results &&
                streamed.result_hash == stream_scalar.result_hash,
            "cross-job stream/scalar complete ledger and identity parity");
    require(streamed.batch_q0_lanes == 129U &&
                streamed.scalar_q0_lanes == 0U &&
                streamed.gmp_candidate_materializations ==
                    streamed.batch_q0_passes,
            "cross-job stream direct packing and lane conservation");
    require(stream_stats.q0_stream_lanes_enqueued == 129U &&
                stream_stats.q0_stream_lanes_committed == 129U &&
                stream_stats.q0_stream_padding_lanes == 15U &&
                 stream_stats.q0_stream_flushes == 2U &&
                 stream_stats.q0_stream_contexts == 2U &&
                 stream_stats.q0_stream_contexts_retired == 2U &&
                 stream_stats.q0_stream_max_live_contexts == 2U &&
                stream_stats.q0_stream_kernel_calls == 3U &&
                stream_stats.q0_stream_kernel_lanes == 144U &&
                stream_stats.q0_stream_max_pending == 128U &&
                stream_stats.q0_stream_capacity_flushes == 1U &&
                stream_stats.q0_stream_terminal_flushes == 1U &&
                stream_stats.q0_stream_cross_segment_flushes == 1U &&
                stream_stats.q0_stream_cross_job_flushes == 1U &&
                stream_batcher.pending_lanes() == 0U,
            "cross-job stream bounded terminal padding receipt");

    Config rebalance_fixture = stream_fixture;
    rebalance_fixture.fermat_backend =
        FermatBackend::rieminer2507_stream_rebalance;
    RuntimeStats rebalance_stats;
    Q0StreamBatcher rebalance_batcher(
        rebalance_fixture, primorial, kPatterns[pattern], pnumber, stream_pool,
        stream_scratch, rebalance_stats);
    const auto rebalance_first_job = rebalance_batcher.make_job(
        stream_target0, stream_base0, 3U, 117U);
    const auto rebalance_second_job = rebalance_batcher.make_job(
        stream_target1, stream_base1, 4U, 118U);
    Counts rebalanced;
    add_counts(rebalanced, rebalance_batcher.append(
                               rebalance_first_job, 0U, stream_first));
    add_counts(rebalanced, rebalance_batcher.append(
                               rebalance_second_job, 4096U, stream_second));
    add_counts(rebalanced, rebalance_batcher.flush());
    require(rebalanced.strict_prefix == stream_scalar.strict_prefix &&
                rebalanced.prime_count_histogram ==
                    stream_scalar.prime_count_histogram &&
                rebalanced.member_tested == stream_scalar.member_tested &&
                rebalanced.member_passed == stream_scalar.member_passed &&
                rebalanced.first_exact_results ==
                    stream_scalar.first_exact_results &&
                rebalanced.result_hash == stream_scalar.result_hash,
            "global Q1 rebalance/scalar complete ledger and identity parity");
    require(rebalanced.batch_q0_lanes == 129U &&
                rebalanced.scalar_q0_lanes == 0U &&
                rebalance_stats.q1_rebalance_candidates ==
                    rebalanced.batch_q0_passes &&
                rebalanced.gmp_candidate_materializations ==
                    rebalance_stats.q1_rebalance_candidates,
            "global Q1 rebalance candidate conservation");
    require(rebalance_stats.q1_rebalance_dispatches >= 1U &&
                rebalance_stats.q1_rebalance_dispatches <=
                    rebalance_stats.q0_stream_flushes &&
                rebalance_stats.q1_rebalance_worker_wakeups ==
                    rebalance_stats.q1_rebalance_dispatches *
                        stream_fixture.threads &&
                rebalance_batcher.pending_lanes() == 0U,
            "global Q1 rebalance persistent pool lifecycle receipt");
  }
  {
    Counts identity_a;
    Counts identity_b;
    VerifiedResultIdentity result_a;
    result_a.job_index = 3U;
    result_a.request = 91U;
    result_a.segment_origin = 4096U;
    result_a.factor = 12345U;
    result_a.target_hex = "cafe";
    result_a.candidate_hex = "deadbeef";
    VerifiedResultIdentity result_b = result_a;
    result_b.request = 92U;
    identity_a.first_exact_factors.push_back(result_a.factor);
    identity_b.first_exact_factors.push_back(result_b.factor);
    identity_a.first_exact_results.push_back(result_a);
    identity_b.first_exact_results.push_back(result_b);
    finalize_result_identity(identity_a);
    finalize_result_identity(identity_b);
    require(identity_a.result_hash != identity_b.result_hash,
            "verified result hash binds request identity");
    Counts identity_c = identity_a;
    identity_c.first_exact_results.front().target_hex = "babe";
    finalize_result_identity(identity_c);
    require(identity_a.result_hash != identity_c.result_hash,
            "verified result hash binds target identity");
  }
  const auto same_pipeline_counts = [](const Counts& left,
                                       const Counts& right) {
    return left.positions == right.positions &&
        left.strict_prefix == right.strict_prefix &&
        left.prime_count_histogram == right.prime_count_histogram &&
        left.member_tested == right.member_tested &&
        left.member_passed == right.member_passed &&
        left.prp_qualified == right.prp_qualified &&
        left.exact_qualified == right.exact_qualified &&
        left.exact_rejected == right.exact_rejected &&
        left.batch_q0_lanes == right.batch_q0_lanes &&
        left.batch_q0_passes == right.batch_q0_passes &&
        left.scalar_q0_lanes == right.scalar_q0_lanes &&
        left.gmp_candidate_materializations ==
            right.gmp_candidate_materializations &&
        left.first_exact_factors == right.first_exact_factors &&
        left.first_exact_results == right.first_exact_results &&
        left.result_hash == right.result_hash;
  };
  for (std::uint32_t pattern = 0U; pattern < 2U; ++pattern) {
    Config pipeline_fixture;
    pipeline_fixture.difficulty = 256.0;
    pipeline_fixture.initial_target_bits = 176U;
    pipeline_fixture.pattern = pattern;
    pipeline_fixture.primorial_offset = kDefaultPrimorialOffsets[pattern];
    pipeline_fixture.prime_limit = 20'000U;
    pipeline_fixture.sieve_bits = 14U;
    pipeline_fixture.sieve_iterations = 2U;
    pipeline_fixture.factor_count = (1ULL << 15U) + 65U;
    pipeline_fixture.primorial_factor_max = pipeline_fixture.factor_count;
    pipeline_fixture.factor_origin = 37U;
    pipeline_fixture.threads = 4U;
    pipeline_fixture.pipeline_producer_threads = 1U;
    pipeline_fixture.max_jobs = 3U;
    pipeline_fixture.request_start = 91U;
    pipeline_fixture.oracle_samples = 16U;
    pipeline_fixture.prp = Prp::fermat2;
    pipeline_fixture.tuple_policy = TuplePolicy::strict_prefix;
    pipeline_fixture.worker_runtime = WorkerRuntime::persistent;
    pipeline_fixture.prp_scratch = PrpScratchMode::persistent;
    pipeline_fixture.root_fill = RootFillMode::pooled;
    pipeline_fixture.sieve_runtime = SieveRuntime::persistent;
    pipeline_fixture.fermat_backend =
        FermatBackend::rieminer2507_global_batch;
    if (pattern == 0U) {
      std::atomic<bool> cancel_flag{false};
      Config cancel_fixture = pipeline_fixture;
      cancel_fixture.max_jobs = 1000U;
      cancel_fixture.cancel_flag = &cancel_flag;
      std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        cancel_flag.store(true, std::memory_order_release);
      });
      const RunResult cancelled = execute(cancel_fixture);
      canceller.join();
      cancellation_jobs_started = cancelled.jobs_started;
      cancellation_jobs_completed = cancelled.jobs_completed;
      require(cancelled.cancelled, "in-flight cancellation was not observed");
      require(cancelled.jobs_started != 0U &&
                  cancelled.jobs_completed < cancel_fixture.max_jobs,
              "in-flight cancellation did not bound work");
      require(result_json(cancelled).find("\"terminal_status\":\"pass\"") !=
                  std::string::npos,
              "in-flight cancellation failed conservation");
    }
    Config legacy_sieve_fixture = pipeline_fixture;
    legacy_sieve_fixture.sieve_runtime = SieveRuntime::ephemeral;
    const RunResult legacy_sieve = execute(legacy_sieve_fixture);
    const RunResult bulk_pipeline = execute(pipeline_fixture);
    Config macro2_fixture = pipeline_fixture;
    macro2_fixture.sieve_macro_segments = 2U;
    const RunResult macro2_pipeline = execute(macro2_fixture);
    Config macro4_fixture = pipeline_fixture;
    macro4_fixture.sieve_macro_segments = 4U;
    const RunResult macro4_pipeline = execute(macro4_fixture);
    Config slot1_fixture = pipeline_fixture;
    slot1_fixture.pipeline = PipelineMode::slot1;
    const RunResult slot1_pipeline = execute(slot1_fixture);
    Config slot2_fixture = pipeline_fixture;
    slot2_fixture.pipeline = PipelineMode::slot2;
    const RunResult slot2_pipeline = execute(slot2_fixture);
    Config recurrence_bulk_fixture = pipeline_fixture;
    recurrence_bulk_fixture.root_transition = RootTransition::recurrence;
    const RunResult recurrence_bulk = execute(recurrence_bulk_fixture);
    Config recurrence_slot2_fixture = slot2_fixture;
    recurrence_slot2_fixture.root_transition = RootTransition::recurrence;
    const RunResult recurrence_slot2 = execute(recurrence_slot2_fixture);
    Config compact_bulk_fixture = pipeline_fixture;
    compact_bulk_fixture.root_representation =
        RootRepresentation::seed_inverse;
    const RunResult compact_bulk = execute(compact_bulk_fixture);
    Config compact_macro2_fixture = macro2_fixture;
    compact_macro2_fixture.root_representation =
        RootRepresentation::seed_inverse;
    const RunResult compact_macro2 = execute(compact_macro2_fixture);
    Config compact_macro4_fixture = macro4_fixture;
    compact_macro4_fixture.root_representation =
        RootRepresentation::seed_inverse;
    const RunResult compact_macro4 = execute(compact_macro4_fixture);
    Config compact_slot2_fixture = slot2_fixture;
    compact_slot2_fixture.root_representation =
        RootRepresentation::seed_inverse;
    const RunResult compact_slot2 = execute(compact_slot2_fixture);
    Config compact_recurrence_fixture = recurrence_bulk_fixture;
    compact_recurrence_fixture.root_representation =
        RootRepresentation::seed_inverse;
    const RunResult compact_recurrence = execute(compact_recurrence_fixture);
    Config dense_stream_fixture = macro2_fixture;
    dense_stream_fixture.fermat_backend =
        FermatBackend::rieminer2507_stream_batch;
    const RunResult dense_stream = execute(dense_stream_fixture);
    Config compact_stream_fixture = dense_stream_fixture;
    compact_stream_fixture.root_representation =
        RootRepresentation::seed_inverse;
    const RunResult compact_stream = execute(compact_stream_fixture);
    Config fused_stream_recurrence_fixture = compact_stream_fixture;
    fused_stream_recurrence_fixture.root_transition =
        RootTransition::recurrence;
    fused_stream_recurrence_fixture.root_mark_mode = RootMarkMode::fused;
    const RunResult fused_stream_recurrence =
        execute(fused_stream_recurrence_fixture);
    require(same_pipeline_counts(legacy_sieve.counts,
                                 bulk_pipeline.counts) &&
                same_pipeline_counts(bulk_pipeline.counts,
                                 slot1_pipeline.counts) &&
                same_pipeline_counts(bulk_pipeline.counts,
                                     slot2_pipeline.counts) &&
                 same_pipeline_counts(bulk_pipeline.counts,
                                      recurrence_bulk.counts) &&
                 same_pipeline_counts(bulk_pipeline.counts,
                                      recurrence_slot2.counts) &&
                 same_pipeline_counts(bulk_pipeline.counts,
                                      macro2_pipeline.counts) &&
                 same_pipeline_counts(bulk_pipeline.counts,
                                      macro4_pipeline.counts),
            "bulk/slot/macro M1/M2/M4 complete ledger parity");
    require(same_pipeline_counts(bulk_pipeline.counts,
                                 compact_bulk.counts) &&
                same_pipeline_counts(bulk_pipeline.counts,
                                     compact_macro2.counts) &&
                same_pipeline_counts(bulk_pipeline.counts,
                                     compact_macro4.counts) &&
                same_pipeline_counts(bulk_pipeline.counts,
                                     compact_slot2.counts) &&
                same_pipeline_counts(bulk_pipeline.counts,
                                      compact_recurrence.counts) &&
                same_pipeline_counts(dense_stream.counts,
                                      compact_stream.counts) &&
                same_pipeline_counts(compact_stream.counts,
                                      fused_stream_recurrence.counts),
            "dense/batched/fused M1/M2/M4/P5/P7 identity parity");
    const auto compact_root_receipt_pass = [](const RunResult& run) {
      const auto& stats = run.runtime_stats;
      return stats.root_factor_capacity_bytes <
                 stats.root_factor_dense_equivalent_bytes &&
          stats.root_state_capacity_bytes ==
              stats.root_plan_prime_capacity_bytes +
                  stats.root_plan_inverse_capacity_bytes +
                  stats.root_factor_capacity_bytes &&
          stats.root_state_dense_equivalent_bytes ==
              stats.root_plan_prime_capacity_bytes +
                  stats.root_plan_inverse_capacity_bytes +
                  stats.root_factor_dense_equivalent_bytes &&
          stats.root_storage_capacity_bytes ==
              stats.prime_table_capacity_bytes +
                  stats.root_state_capacity_bytes &&
          stats.root_storage_dense_equivalent_bytes ==
              stats.prime_table_capacity_bytes +
                  stats.root_state_dense_equivalent_bytes &&
          stats.root_storage_saved_vs_dense_bytes ==
              stats.root_storage_dense_equivalent_bytes -
                  stats.root_storage_capacity_bytes &&
          stats.root_factor_reallocations == 0U &&
          stats.root_timing_scratch_reallocations == 0U &&
          stats.root_timing_scratch_capacity_entries >=
              (run.config.pipeline == PipelineMode::bulk
                   ? run.config.threads
                   : run.config.pipeline_producer_threads) &&
          stats.root_reconstruction_primes == stats.sieve_origin_rebases &&
          stats.root_reconstruction_members ==
              6U * stats.root_reconstruction_primes &&
          stats.root_reconstruction_batches != 0U &&
          stats.root_reconstruction_worker_ms > 0.0 &&
          stats.sieve_mark_worker_ms > 0.0 &&
          result_json(run).find("\"root_memory_conservation\":true") !=
              std::string::npos &&
          result_json(run).find("\"terminal_status\":\"pass\"") !=
              std::string::npos;
    };
    const auto fused_root_receipt_pass = [](const RunResult& run) {
      const auto& stats = run.runtime_stats;
      return run.config.root_representation ==
                 RootRepresentation::seed_inverse &&
          run.config.root_mark_mode == RootMarkMode::fused &&
          stats.root_factor_capacity_bytes <
              stats.root_factor_dense_equivalent_bytes &&
          stats.root_factor_reallocations == 0U &&
          stats.root_timing_scratch_reallocations == 0U &&
          stats.root_reconstruction_primes == stats.sieve_origin_rebases &&
          stats.root_reconstruction_members ==
              6U * stats.root_reconstruction_primes &&
          stats.root_fused_mark_batches ==
              stats.root_reconstruction_batches &&
          stats.root_fused_mark_worker_ms > 0.0 &&
          stats.root_reconstruction_worker_ms == 0.0 &&
          stats.sieve_mark_worker_ms == 0.0 &&
          result_json(run).find("\"root_mark_mode_conservation\":true") !=
              std::string::npos &&
          result_json(run).find("\"terminal_status\":\"pass\"") !=
              std::string::npos;
    };
    require(bulk_pipeline.runtime_stats.root_factor_capacity_bytes ==
                    bulk_pipeline.runtime_stats.
                        root_factor_dense_equivalent_bytes &&
                bulk_pipeline.runtime_stats.
                        root_storage_saved_vs_dense_bytes == 0U &&
                bulk_pipeline.runtime_stats.root_reconstruction_primes == 0U &&
                compact_root_receipt_pass(compact_bulk) &&
                compact_root_receipt_pass(compact_macro2) &&
                compact_root_receipt_pass(compact_macro4) &&
                compact_root_receipt_pass(compact_slot2) &&
                compact_root_receipt_pass(compact_recurrence) &&
                compact_root_receipt_pass(compact_stream) &&
                fused_root_receipt_pass(fused_stream_recurrence) &&
                compact_bulk.runtime_stats.root_storage_capacity_bytes +
                        compact_bulk.runtime_stats.
                            root_storage_saved_vs_dense_bytes ==
                    bulk_pipeline.runtime_stats.root_storage_capacity_bytes,
            "seed-inverse actual bytes/reconstruction/no-reallocation receipt");
    require(legacy_sieve.runtime_stats.sieve_ephemeral_teams == 9U &&
                bulk_pipeline.runtime_stats.sieve_pool_dispatches == 9U &&
                bulk_pipeline.runtime_stats.
                        persistent_sieve_scratch_workers == 4U,
            "ephemeral/persistent sieve lifecycle receipt");
    require(bulk_pipeline.runtime_stats.sieve_macro_volumes == 9U &&
                macro2_pipeline.runtime_stats.sieve_macro_volumes == 6U &&
                macro4_pipeline.runtime_stats.sieve_macro_volumes == 3U &&
                macro2_pipeline.runtime_stats.sieve_micro_segments == 9U &&
                macro4_pipeline.runtime_stats.sieve_micro_segments == 9U &&
                macro2_pipeline.runtime_stats.sieve_macro_positions ==
                    macro2_pipeline.counts.positions &&
                macro4_pipeline.runtime_stats.sieve_macro_positions ==
                    macro4_pipeline.counts.positions &&
                macro2_pipeline.runtime_stats.
                        sieve_micro_positions_committed ==
                    macro2_pipeline.counts.positions &&
                macro4_pipeline.runtime_stats.
                        sieve_micro_positions_committed ==
                    macro4_pipeline.counts.positions &&
                macro2_pipeline.runtime_stats.
                        sieve_macro_positions_discarded == 0U &&
                macro4_pipeline.runtime_stats.
                        sieve_macro_positions_discarded == 0U &&
                bulk_pipeline.runtime_stats.sieve_bitmap_reallocations ==
                    0U &&
                macro2_pipeline.runtime_stats.sieve_bitmap_reallocations ==
                    0U &&
                macro4_pipeline.runtime_stats.sieve_bitmap_reallocations ==
                    0U,
            "macro ragged-tail lifecycle and position conservation receipt");
    require(recurrence_bulk.runtime_stats.root_recurrence_updates == 2U &&
                recurrence_slot2.runtime_stats.root_recurrence_updates == 2U,
            "bulk/slot root recurrence lifecycle receipt");
    require(bulk_pipeline.exactness.survivor_samples ==
                    slot1_pipeline.exactness.survivor_samples &&
                bulk_pipeline.exactness.rejected_samples ==
                    slot1_pipeline.exactness.rejected_samples &&
                slot1_pipeline.exactness.survivor_samples ==
                    slot2_pipeline.exactness.survivor_samples &&
                slot1_pipeline.exactness.rejected_samples ==
                    slot2_pipeline.exactness.rejected_samples,
            "bulk/slot audit coverage parity");
    require(slot1_pipeline.jobs_started == 3U &&
                slot1_pipeline.jobs_completed == 3U &&
                slot2_pipeline.jobs_started == 3U &&
                slot2_pipeline.jobs_completed == 3U &&
                slot1_pipeline.runtime_stats.pipeline_units_prepared == 9U &&
                slot1_pipeline.runtime_stats.pipeline_units_committed == 9U &&
                slot2_pipeline.runtime_stats.pipeline_units_prepared == 9U &&
                slot2_pipeline.runtime_stats.pipeline_units_committed == 9U &&
                slot1_pipeline.receipts.q1_flush_receipts == 9U &&
                slot2_pipeline.receipts.q1_flush_receipts == 9U,
            "slot pipeline lifecycle conservation");
    require(slot1_pipeline.runtime_stats.pipeline_max_ready <= 1U &&
                slot2_pipeline.runtime_stats.pipeline_max_ready <= 2U &&
                slot1_pipeline.runtime_stats.
                        pipeline_coordinator_threads_created == 1U &&
                slot2_pipeline.runtime_stats.
                        pipeline_coordinator_threads_created == 1U,
            "slot pipeline bounded occupancy and coordinator receipt");
    if (pattern == 0U) {
      const auto failure_message = [](Config failure_config) {
        try {
          (void)execute(std::move(failure_config));
        } catch (const std::exception& error) {
          return std::string(error.what());
        }
        return std::string{};
      };
      for (std::uint32_t failpoint = 0U; failpoint < 3U; ++failpoint) {
        Config fault_slot1 = pipeline_fixture;
        Config fault_slot2 = pipeline_fixture;
        fault_slot1.pipeline = PipelineMode::slot1;
        fault_slot2.pipeline = PipelineMode::slot2;
        if (failpoint == 0U) {
          fault_slot1.pipeline_fail_after_roots_ticket = 0U;
          fault_slot2.pipeline_fail_after_roots_ticket = 0U;
        } else if (failpoint == 1U) {
          fault_slot1.pipeline_fail_after_sieve_ticket = 0U;
          fault_slot2.pipeline_fail_after_sieve_ticket = 0U;
        } else {
          fault_slot1.pipeline_fail_prp_ticket = 0U;
          fault_slot2.pipeline_fail_prp_ticket = 0U;
        }
        const std::string slot1_failure = failure_message(fault_slot1);
        const std::string slot2_failure = failure_message(fault_slot2);
        require(!slot1_failure.empty() &&
                    slot1_failure == slot2_failure &&
                    slot1_failure.find("ticket 0") != std::string::npos,
                "slot1/slot2 deterministic failure identity and drain");
      }
    }
  }
  const std::uint64_t nonce_factor = 0x0000000100001234ULL;
  const NonceV1 nonce = encode_nonce(static_cast<std::uint16_t>(pnumber),
                                     nonce_factor, fixture.primorial_offset);
  require(reconstruct_nonce_candidate(target, primorial, pnumber, nonce) ==
              candidate_base(target, primorial, fixture.primorial_offset) +
                  primorial * mpz_from_u64(nonce_factor),
          "nonce roundtrip above 32-bit factor");

  std::cout << "{\"schema\":\"riecoin-cpu-self-test-r162-v1\","
               "\"request_id\":\"R-20260827-002\",\"tests\":110,"
               "\"test_count_semantics\":\"static_require_sites_with_parameterized_loops\","
               "\"sieve_macro_segments\":[1,2,4],"
               "\"sieve_macro_threads\":[1,2,4],"
               "\"cancellation_jobs_started\":" << cancellation_jobs_started
            << ",\"cancellation_jobs_completed\":"
            << cancellation_jobs_completed
            << ",\"cancellation_stream_lanes_discarded\":"
            << cancellation_stream_lanes
            << ","
               "\"sieve_depth_certificate\":\"pass\","
               "\"bitmap_words\":" << reference.size()
            << ",\"survivors\":" << survivors.size()
            << ",\"strict_prefix\":" << json_array(threaded.strict_prefix)
            << ",\"terminal_status\":\"pass\"}" << std::endl;
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    Config config = parse_config(argc, argv);
    if (config.self_test) return self_test();
    RunResult result = execute(config);
    const std::string json = result_json(result);
    if (!config.output_json.empty()) write_atomic(config.output_json, json);
    std::cout << json << std::endl;
    return json.find("\"terminal_status\":\"pass\"") != std::string::npos ? 0 : 2;
  } catch (const std::exception& error) {
    std::cerr << "{\"schema\":\"riecoin-cpu-error-v1\",\"request_id\":\""
              << kRequestId << "\",\"terminal_status\":\"error\",\"message\":\""
              << json_escape(error.what()) << "\"}" << std::endl;
    return 1;
  }
}
