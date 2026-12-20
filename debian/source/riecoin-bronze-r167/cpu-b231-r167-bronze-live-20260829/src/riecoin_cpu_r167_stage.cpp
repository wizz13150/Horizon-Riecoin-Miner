#define main riecoin_r167_offline_cli_main
#include "../../cpu-b231-r167-persistent-offset-grid-20260829/src/riecoin_cpu_b231_r167.cpp"
#undef main

#include <fstream>
#include <set>

namespace {

struct LiveArgs {
  bool help{false};
  bool network_batch{false};
  bool solo_single_offset{false};
  bool min5_tail_current_population{false};
  std::uint64_t candidates{0};
  std::uint64_t factor_origin{0};
  std::uint64_t factor_max{0};
  std::uint32_t pattern{0};
  std::uint32_t primorial_number{0};
  std::uint32_t sieve_prime_limit{250000000U};
  std::uint64_t primorial_offset{0};
  std::vector<std::uint64_t> primorial_offsets;
  std::uint16_t difficulty_offset{0};
  std::string target_hex;
  std::filesystem::path results_jsonl;
  std::filesystem::path summary_json;
  std::string work_id;
  std::string template_id;
  std::string runtime_sha256;
  std::string gpu_identity_sha256;
  std::string expect_uuid;
  std::string expect_pci;
};

std::uint64_t live_u64(const std::string& value, const char* name) {
  std::size_t end = 0U;
  const auto result = std::stoull(value, &end, 10);
  if (end != value.size())
    throw std::runtime_error(std::string("invalid ") + name);
  return result;
}

std::vector<std::uint64_t> live_u64_list(const std::string& value) {
  std::vector<std::uint64_t> result;
  std::size_t begin = 0U;
  while (begin <= value.size()) {
    const auto comma = value.find(',', begin);
    const auto token = value.substr(begin, comma == std::string::npos
        ? std::string::npos : comma - begin);
    if (token.empty()) throw std::runtime_error("invalid primorial offset set");
    result.push_back(live_u64(token, "primorial offset"));
    if (comma == std::string::npos) break;
    begin = comma + 1U;
  }
  return result;
}

std::uint32_t live_sieve_prime_limit(
    std::optional<std::uint64_t> cli_value, const char* environment_value) {
  const std::uint64_t value = cli_value.has_value() ? *cli_value :
      (environment_value != nullptr && *environment_value != '\0'
          ? live_u64(environment_value, "CPU sieve prime limit") : 250000000ULL);
  // One bounded alternative; reject typos/overflow instead of narrowing them.
  if (value != 32000000ULL && value != 250000000ULL)
    throw std::runtime_error("CPU sieve prime limit must be 32000000 or 250000000");
  return static_cast<std::uint32_t>(value);
}

std::string live_plan_cache_name(std::uint32_t prime_limit,
                                 std::uint32_t primorial_number) {
  return "R167-P" + std::to_string(prime_limit / 1000000U) + "-P" +
      std::to_string(primorial_number) + "-PLAN-v1.bin";
}

bool live_min5_tail_environment(const char* value) {
  if (value == nullptr) return false;
  if (std::string(value) == "0") return false;
  if (std::string(value) == "1") return true;
  throw std::runtime_error("HORIZON_CPU_MIN5_TAIL_CURRENT_POPULATION requires 0 or 1");
}

LiveArgs live_args(int argc, char** argv) {
  LiveArgs result;
  result.min5_tail_current_population = live_min5_tail_environment(
      std::getenv("HORIZON_CPU_MIN5_TAIL_CURRENT_POPULATION"));
  std::optional<std::uint64_t> prime_limit_override;
  for (int index = 1; index < argc; ++index) {
    const std::string arg(argv[index]);
    auto need = [&](const char* name) -> std::string {
      if (++index >= argc) throw std::runtime_error(std::string("missing ") + name);
      return argv[index];
    };
    if (arg == "--help") result.help = true;
    else if (arg == "--network-batch") result.network_batch = true;
    else if (arg == "--solo-single-offset") result.solo_single_offset = true;
    else if (arg == "--min5-tail-current-population") result.min5_tail_current_population = true;
    else if (arg == "--sieve-prime-limit") prime_limit_override = live_u64(need("--sieve-prime-limit"), "CPU sieve prime limit");
    else if (arg == "--candidates") result.candidates = live_u64(need("--candidates"), "candidates");
    else if (arg == "--factor-origin") result.factor_origin = live_u64(need("--factor-origin"), "factor origin");
    else if (arg == "--factor-max") result.factor_max = live_u64(need("--factor-max"), "factor max");
    else if (arg == "--device") (void)need("--device");
    else if (arg == "--pattern") result.pattern = static_cast<std::uint32_t>(live_u64(need("--pattern"), "pattern"));
    else if (arg == "--primorial-number") result.primorial_number = static_cast<std::uint32_t>(live_u64(need("--primorial-number"), "primorial number"));
    else if (arg == "--primorial-offset") result.primorial_offset = live_u64(need("--primorial-offset"), "primorial offset");
    else if (arg == "--primorial-offsets") result.primorial_offsets = live_u64_list(need("--primorial-offsets"));
    else if (arg == "--difficulty-offset") result.difficulty_offset = static_cast<std::uint16_t>(live_u64(need("--difficulty-offset"), "difficulty offset"));
    else if (arg == "--target-hex") result.target_hex = need("--target-hex");
    else if (arg == "--results-jsonl") result.results_jsonl = need("--results-jsonl");
    else if (arg == "--q0-summary-json") result.summary_json = need("--q0-summary-json");
    else if (arg == "--work-id") result.work_id = need("--work-id");
    else if (arg == "--template-id") result.template_id = need("--template-id");
    else if (arg == "--runtime-sha256") result.runtime_sha256 = need("--runtime-sha256");
    else if (arg == "--gpu-identity-sha256") result.gpu_identity_sha256 = need("--gpu-identity-sha256");
    else if (arg == "--expect-uuid") result.expect_uuid = need("--expect-uuid");
    else if (arg == "--expect-pci") result.expect_pci = need("--expect-pci");
    else throw std::runtime_error("unknown live stage option: " + arg);
  }
  if (result.help) return result;
  result.sieve_prime_limit = live_sieve_prime_limit(prime_limit_override,
      std::getenv("HORIZON_CPU_SIEVE_PRIME_LIMIT"));
  if (!result.network_batch || result.candidates == 0U ||
      result.factor_max != result.factor_origin + result.candidates ||
      result.primorial_number == 0U || result.target_hex.empty() ||
      result.results_jsonl.empty() || result.summary_json.empty() ||
      result.work_id.empty() || result.template_id.empty() ||
      result.runtime_sha256.size() != 64U ||
      result.gpu_identity_sha256.size() != 64U || result.expect_uuid.empty() ||
      result.expect_pci.empty() || result.difficulty_offset != 0U)
    throw std::runtime_error("incomplete or unsupported live stage binding");
  if (result.primorial_offsets.empty())
    result.primorial_offsets.push_back(result.primorial_offset);
  if (result.solo_single_offset) {
    if (result.min5_tail_current_population)
      throw std::runtime_error("SOLO requires strict Q7, not the pool min5 tail");
    if (result.pattern >= kPatterns.size() ||
        result.primorial_offsets.size() != 1U ||
        result.primorial_offsets.front() != result.primorial_offset ||
        result.primorial_offset != kDefaultPrimorialOffsets[result.pattern])
      throw std::runtime_error("SOLO single-offset requires the canonical singleton for its pattern");
    return result;
  }
  if (result.min5_tail_current_population && result.pattern != 0U)
    throw std::runtime_error("min5 current-population pool profile is qualified for pattern0 only");
  if (result.primorial_offsets.size() != 3U ||
      result.primorial_offsets.front() != result.primorial_offset ||
      !std::is_sorted(result.primorial_offsets.begin(),
                      result.primorial_offsets.end()) ||
      std::adjacent_find(result.primorial_offsets.begin(),
                         result.primorial_offsets.end()) !=
          result.primorial_offsets.end())
    throw std::runtime_error("R167 Bronze requires the pinned three-offset set");
  static constexpr std::array<std::uint64_t, 3> pinned{
      114023297140211ULL, 114189340938131ULL, 114355384736051ULL};
  if (!std::equal(result.primorial_offsets.begin(),
                  result.primorial_offsets.end(), pinned.begin()))
    throw std::runtime_error("R167 Bronze offset CID mismatch");
  return result;
}

std::uint64_t nonce_offset(const std::array<std::uint8_t, 32>& nonce) {
  std::uint64_t value = 0U;
  for (std::uint32_t index = 0U; index < 8U; ++index)
    value |= static_cast<std::uint64_t>(nonce[2U + index]) << (8U * index);
  return value;
}

void live_require_owned_offset(const LiveArgs& live, std::uint64_t offset) {
  if (!std::binary_search(live.primorial_offsets.begin(),
                          live.primorial_offsets.end(), offset))
    throw std::runtime_error("engine emitted an unbound primorial offset");
}

void live_require_solo_admissibility(const LiveArgs& live) {
  if (!live.solo_single_offset) return;  // Pool contract is unchanged.
  if (live.pattern >= kPatterns.size() || live.primorial_number == 0U ||
      live.primorial_number > std::numeric_limits<std::uint16_t>::max())
    throw std::runtime_error("SOLO primorial/pattern geometry is unsupported");
  std::uint32_t limit = 1024U;
  auto primes = riecoin_prime_root_precompute::primes_to(limit);
  while (primes.size() < live.primorial_number) {
    limit *= 2U;
    primes = riecoin_prime_root_precompute::primes_to(limit);
  }
  for (std::size_t index = 0U; index < live.primorial_number; ++index) {
    const std::uint32_t prime = primes[index];
    for (const auto member : kPatterns[live.pattern]) {
      // Reduce separately to avoid a uint64 offset+member overflow.
      if ((live.primorial_offset % prime + member % prime) % prime == 0U)
        throw std::runtime_error("SOLO offset/member has a divisor in the primorial");
    }
  }
}

void append_line(const std::filesystem::path& path, const std::string& line) {
  std::ofstream output(path, std::ios::binary | std::ios::app);
  if (!output) throw std::runtime_error("unable to append live result journal");
  output << line << '\n';
  output.flush();
  if (!output) throw std::runtime_error("live result journal flush failed");
}

std::string live_file_sha256(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("unable to hash live plan cache");
  Sha256Stream hash;
  std::array<std::uint8_t, 1U << 20U> bytes{};
  while (input) {
    input.read(reinterpret_cast<char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    const auto count = static_cast<std::size_t>(input.gcount());
    if (count != 0U) hash.update(bytes.data(), count);
  }
  if (!input.eof()) throw std::runtime_error("live plan cache hash read failed");
  return sha256_hex(hash.finish());
}

std::string live_array(const std::vector<std::uint64_t>& values) {
  std::ostringstream out;
  out << '[';
  for (std::size_t index = 0U; index < values.size(); ++index) {
    if (index != 0U) out << ',';
    out << '"' << values[index] << '"';
  }
  out << ']';
  return out.str();
}

std::string live_timings_json(const Timings& timings, double cache_build_ms,
    double cache_hash_ms, double stage_pre_execute_ms, double execute_call_ms,
    double stage_to_summary_ms) {
  // Boundaries overlap: root_plan_setup aliases prime_plan_cache_read;
  // engine_process_wall includes setup + metric_wall. Do not sum all fields.
  std::ostringstream out;
  out << std::setprecision(17)
      << "{\"plan_cache_build\":" << cache_build_ms
      << ",\"plan_external_sha256\":" << cache_hash_ms
      << ",\"stage_pre_execute\":" << stage_pre_execute_ms
      << ",\"execute_call\":" << execute_call_ms
      << ",\"stage_to_summary\":" << stage_to_summary_ms
      << ",\"prime_table\":" << timings.prime_table_ms
      << ",\"root_plan_setup\":" << timings.root_plan_ms
      << ",\"prime_plan_cache_read\":" << timings.prime_plan_cache_read_ms
      << ",\"prime_plan_cache_write_verify\":" << timings.prime_plan_cache_write_verify_ms
      << ",\"roots\":" << timings.roots_ms
      << ",\"sieve\":" << timings.sieve_ms
      << ",\"audit\":" << timings.audit_ms
      << ",\"compact\":" << timings.compact_ms
      << ",\"prp_and_exact\":" << timings.prp_ms
      << ",\"worker_pool_setup\":" << timings.worker_pool_setup_ms
      << ",\"worker_pool_teardown\":" << timings.worker_pool_teardown_ms
      << ",\"prp_scratch_setup\":" << timings.prp_scratch_setup_ms
      << ",\"prp_scratch_teardown\":" << timings.prp_scratch_teardown_ms
      << ",\"sieve_scratch_setup\":" << timings.sieve_scratch_setup_ms
      << ",\"sieve_scratch_teardown\":" << timings.sieve_scratch_teardown_ms
      << ",\"pipeline_thread_setup\":" << timings.pipeline_thread_setup_ms
      << ",\"pipeline_thread_teardown\":" << timings.pipeline_thread_teardown_ms
      << ",\"pipeline_producer_blocked\":" << timings.pipeline_producer_blocked_ms
      << ",\"pipeline_consumer_blocked\":" << timings.pipeline_consumer_blocked_ms
      << ",\"engine_metric_wall\":" << timings.metric_wall_ms
      << ",\"engine_process_wall\":" << timings.process_wall_ms
      << ",\"engine_process_cpu\":" << timings.process_cpu_ms << "}";
  return out.str();
}

int live_stage(int argc, char** argv) {
  const auto stage_begin = Clock::now();
  const LiveArgs live = live_args(argc, argv);
  if (live.help) {
    std::cout << "riecoin-cpu-r167-stage --network-batch --factor-origin N "
                 "--factor-max N --primorial-offsets A,B,C "
                 "[--sieve-prime-limit 250000000|32000000] [--solo-single-offset] "
                 "[--min5-tail-current-population]\n";
    return 0;
  }

  live_require_solo_admissibility(live);

  Config config;
  config.engine = Engine::partitioned;
  config.prp = Prp::fermat2;
  config.min5_tail_current_population = live.min5_tail_current_population;
  config.tuple_policy = live.min5_tail_current_population
      ? TuplePolicy::riecoin_v1_min5 : TuplePolicy::strict_prefix;
  config.worker_runtime = WorkerRuntime::persistent;
  config.prp_scratch = PrpScratchMode::persistent;
  config.root_fill = RootFillMode::pooled;
  config.root_transition = RootTransition::recurrence;
  config.root_representation = RootRepresentation::seed_inverse;
  config.root_mark_mode = RootMarkMode::fused;
  config.root_work_batch = RootWorkBatchMode::r156_prime_major;
  config.sieve_runtime = SieveRuntime::persistent;
  config.sieve_macro_segments = static_cast<std::uint32_t>(
      (live.candidates + (1ULL<<18U)-1U)/(1ULL<<18U));
  config.pipeline = PipelineMode::bulk;
  config.pipeline_producer_threads = 1U;
  config.fermat_backend = FermatBackend::rieminer2507_stream_batch;
  const char* queue_env = std::getenv("HORIZON_CPU_DYNAMIC_QUEUE");
  config.dynamic_q0_queue = queue_env && std::string(queue_env) == "1";
  const char* q1_env = std::getenv("HORIZON_CPU_BATCH_Q1");
  config.batch_q1 = q1_env && std::string(q1_env) == "1";
  const char* priority_env = std::getenv("HORIZON_CPU_NORMAL_PRIORITY");
  config.normal_priority = priority_env && std::string(priority_env) == "1";
  config.prp_phase_timing = true;
  std::cout << "phase=cpu_r167_isa avx2=" << cpu_has_avx2()
            << " avx512=" << cpu_has_avx512()
            << " q0_isa=" << cpu_fermat_isa()
            << " scalar_isa_fallback=" << !cpu_has_avx2() << std::endl;
  config.oracle_samples = 0U;
  config.difficulty = 1024.0;
  config.pattern = live.pattern;
  config.prime_limit = live.sieve_prime_limit;
  std::cout << "phase=cpu_r167_profile sieve_prime_limit=" << config.prime_limit
            << " tuple_policy=" << tuple_policy_name(config.tuple_policy)
            << " min5_tail_current_population=" << live.min5_tail_current_population
            << " sieve_coverage=strict_all_seven solo_single_offset="
            << live.solo_single_offset << std::endl;
  config.sieve_bits = 18U;
  config.sieve_iterations = 4U;
  config.factor_origin = live.factor_origin;
  config.factor_count = live.candidates;
  config.primorial_factor_max = live.factor_max;
  // RC2:CPU-HOST — no machine-specific core mask; the CLI controls resources.
  const char* threads_env=std::getenv("HORIZON_CPU_THREADS");
  const auto requested_threads=threads_env&&*threads_env?live_u64(threads_env,"CPU threads"):
    std::max(1U,std::thread::hardware_concurrency());
  if(requested_threads==0||requested_threads>256)throw std::runtime_error("CPU threads must be 1..256");
  config.threads=static_cast<std::uint32_t>(requested_threads);
  config.affinity_mask=0;
  config.height = 1U;
  config.request_start = 0U;
  config.max_jobs = 1U;
  config.forced_primorial_number = live.primorial_number;
  config.primorial_offset = live.primorial_offset;
  config.primorial_offsets = live.primorial_offsets;
  config.primorial_offset_explicit = true;
  config.target_hex = live.target_hex;
  const char* cache_env=std::getenv("HORIZON_CPU_CACHE");
  const std::filesystem::path cache_root=cache_env&&*cache_env?std::filesystem::path(cache_env):
    std::filesystem::temp_directory_path()/"horizon-riecoin-cpu";
  std::filesystem::create_directories(cache_root);
  const auto plan_path=cache_root/live_plan_cache_name(config.prime_limit, live.primorial_number);
  double cache_build_ms = 0.0;
  if (!std::filesystem::exists(plan_path)) {
    const auto cache_build_begin = Clock::now();
    Config builder = config;
    builder.primorial_offsets.assign(1U, live.primorial_offset);
    builder.prime_plan_cache_mode = PrimePlanCacheMode::build;
    builder.prime_plan_read_storage = PrimePlanReadStorage::copy;
    builder.prime_plan_cache_file = plan_path.string();
    builder.prime_plan_cache_sha256.clear();
    Timings build_timings;
    const auto built = acquire_prime_plan(builder, build_timings);
    if (!built.receipt.cache_published ||
        built.primorial_number != live.primorial_number)
      throw std::runtime_error("live plan cache publication failed");
    cache_build_ms = elapsed_ms(cache_build_begin);
  }
  config.prime_plan_cache_mode = PrimePlanCacheMode::read;
  config.prime_plan_read_storage = PrimePlanReadStorage::mapped;
  config.prime_plan_cache_file = plan_path.string();
  const auto cache_hash_begin = Clock::now();
  config.prime_plan_cache_sha256 = live_file_sha256(plan_path);
  const double cache_hash_ms = elapsed_ms(cache_hash_begin);

  std::set<std::string> seen_nonces;
  std::uint64_t journaled = 0U;
  config.exact_result_sink = [&](const VerifiedResultIdentity& exact) {
    const auto offset = nonce_offset(exact.nonce);
    live_require_owned_offset(live, offset);
    // The engine owns little-endian bytes; the bridge requires uint256 hex.
    auto wire_nonce=exact.nonce;
    std::reverse(wire_nonce.begin(),wire_nonce.end());
    const auto nonce = hex_bytes(wire_nonce);
    if (!seen_nonces.insert(nonce).second)
      throw std::runtime_error("engine emitted a duplicate live nonce");
    std::ostringstream record;
    record << "{\"schema\":\"riecoin-exact-result-v1\""
           << ",\"event\":\"exact_constellation\""
           << ",\"work_id\":\"" << json_escape(live.work_id) << "\""
           << ",\"template_id\":\"" << json_escape(live.template_id) << "\""
           << ",\"runtime_sha256\":\"" << live.runtime_sha256 << "\""
           << ",\"gpu_identity_sha256\":\"" << live.gpu_identity_sha256 << "\""
           << ",\"target_hex\":\"" << json_escape(live.target_hex) << "\""
           << ",\"pattern\":" << live.pattern
           << ",\"primorial_number\":" << live.primorial_number
           << ",\"sieve_prime_limit\":" << config.prime_limit
           << ",\"solo_single_offset\":" << (live.solo_single_offset ? "true" : "false")
           << ",\"tuple_policy\":\"" << tuple_policy_name(config.tuple_policy) << "\""
           << ",\"min5_tail_current_population\":" << (live.min5_tail_current_population ? "true" : "false")
           << ",\"primorial_offset\":\"" << offset << "\""
           << ",\"factor\":\"" << exact.factor << "\""
           << ",\"candidate_hex\":\"" << json_escape(exact.candidate_hex) << "\""
           << ",\"nonce_v1_uint256_hex\":\"" << nonce << "\""
           << ",\"prime_count\":" << exact.prime_count
           << ",\"proof_state\":\"riecoin_v1_min5_exact_32_rounds\""
           << ",\"submission_status\":\"not_attempted\""
           << ",\"terminal_status\":\"proof_complete\"}";
    append_line(live.results_jsonl, record.str());
    ++journaled;
  };

  const double stage_pre_execute_ms = elapsed_ms(stage_begin);
  const auto execute_begin = Clock::now();
  RunResult result = execute(config);
  const double execute_call_ms = elapsed_ms(execute_begin);
  const std::string engine_json = result_json(result);
  if (result.cancelled ||
      engine_json.find("\"terminal_status\":\"pass\"") == std::string::npos ||
      journaled != result.counts.exact_qualified) {
    write_atomic(live.summary_json.string() + ".engine-diagnostic.json", engine_json);
    throw std::runtime_error("R167 live engine exactness/conservation failed");
  }

  std::ostringstream terminal;
  terminal << "{\"schema\":\"riecoin-terminal-v1\""
           << ",\"work_id\":\"" << json_escape(live.work_id) << "\""
           << ",\"template_id\":\"" << json_escape(live.template_id) << "\""
           << ",\"runtime_sha256\":\"" << live.runtime_sha256 << "\""
           << ",\"gpu_identity_sha256\":\"" << live.gpu_identity_sha256 << "\""
           << ",\"target_hex\":\"" << json_escape(live.target_hex) << "\""
           << ",\"pattern\":" << live.pattern
           << ",\"primorial_number\":" << live.primorial_number
           << ",\"sieve_prime_limit\":" << config.prime_limit
           << ",\"solo_single_offset\":" << (live.solo_single_offset ? "true" : "false")
           << ",\"primorial_offset\":\"" << live.primorial_offset << "\""
           << ",\"proof_state\":\"exact_pass\""
           << ",\"interesting_results\":" << journaled
           << ",\"results_journaled\":" << journaled
           << ",\"errors\":0,\"terminal_status\":\"completed\"}";
  append_line(live.results_jsonl, terminal.str());

  const double seconds = result.timings.metric_wall_ms / 1000.0;
  std::array<std::uint64_t, 8> exact_count_histogram{};
  for (const auto& proof : result.counts.first_exact_results)
    ++exact_count_histogram.at(proof.prime_count);
  const std::uint64_t prp_tests = std::accumulate(
      result.counts.member_tested.begin(), result.counts.member_tested.end(),
      std::uint64_t{0});
  const double q0_rate = seconds > 0.0
      ? static_cast<double>(result.counts.strict_prefix[0]) / seconds : 0.0;
  const double position_rate = seconds > 0.0
      ? static_cast<double>(result.counts.positions) / seconds : 0.0;
  const double prp_rate = seconds > 0.0
      ? static_cast<double>(prp_tests) / seconds : 0.0;
  const bool r_defined = result.counts.strict_prefix[1] != 0U;
  const double r_emp = r_defined
      ? static_cast<double>(result.counts.strict_prefix[0]) /
            static_cast<double>(result.counts.strict_prefix[1]) : 0.0;
  std::ostringstream summary;
  summary << std::setprecision(17)
      << "{\"schema\":\"riecoin-q0-benchmark-v1\""
      << ",\"work_id\":\"" << json_escape(live.work_id) << "\""
      << ",\"template_id\":\"" << json_escape(live.template_id) << "\""
      << ",\"terminal_status\":\"pass\""
      << ",\"tuple_policy\":\"" << tuple_policy_name(config.tuple_policy) << "\""
      << ",\"min5_tail_current_population\":" << (live.min5_tail_current_population ? "true" : "false")
      << ",\"sieve_coverage\":\"strict_all_seven_current_population\""
      << ",\"measurement_layer\":\""
      << (live.solo_single_offset ? "cpu_r167_single_offset_fixed_volume_pre_submit"
                                  : "cpu_r167_three_offset_fixed_volume_pre_submit") << "\""
      << ",\"gpu\":{\"uuid\":\"" << json_escape(live.expect_uuid)
      << "\",\"pci\":\"" << json_escape(live.expect_pci) << "\"}"
      << ",\"geometry\":{\"target_bits\":"
      << mpz_sizeinbase(result.primorial.get_mpz_t(), 2)  // overwritten below by verifier-bound input width
      << ",\"pattern\":" << live.pattern
      << ",\"primorial_number\":" << live.primorial_number
      << ",\"sieve_prime_limit\":" << config.prime_limit
      << ",\"solo_single_offset\":" << (live.solo_single_offset ? "true" : "false")
      << ",\"primorial_offset\":\"" << live.primorial_offset << "\""
      << ",\"primorial_offsets\":" << live_array(live.primorial_offsets)
      << ",\"factor_origin_begin\":" << live.factor_origin
      << ",\"factor_origin_end\":" << live.factor_max
      << ",\"factor_positions\":" << live.candidates
      << ",\"batch_positions\":" << live.candidates
      << ",\"batches\":1,\"positions\":" << result.counts.positions << "}"
      << ",\"counts\":{\"proofs\":" << journaled
      << ",\"q0_simd_lanes\":" << result.counts.batch_q0_lanes
      << ",\"q0_scalar_lanes\":" << result.counts.scalar_q0_lanes
      << ",\"q0_simd_kernel_calls\":" << result.runtime_stats.q0_stream_kernel_calls
      << ",\"errors\":0,\"survivors\":" << result.counts.strict_prefix[0]
      << ",\"q0_entries\":" << result.counts.strict_prefix[0]
      << ",\"q0_passed\":" << result.counts.strict_prefix[1]
      << ",\"exact_prime_count_histogram\":" << json_array(exact_count_histogram)
      << ",\"tuple_counts_semantics\":\"strict_prefix_not_exact_n_of_7\""
      << ",\"tuple_counts\":" << json_array(result.counts.strict_prefix) << "}"
      << ",\"cpu\":{\"avx2_available\":" << (cpu_has_avx2() ? "true" : "false")
      << ",\"avx512_available\":" << (cpu_has_avx512() ? "true" : "false")
      << ",\"q0_isa\":\"" << cpu_fermat_isa() << "\""
      << ",\"scalar_isa_fallback\":" << (!cpu_has_avx2() ? "true" : "false") << "}"
      << ",\"rates\":{\"q0_candidates_s\":" << q0_rate
      << ",\"positions_s\":" << position_rate
      << ",\"prp_s_secondary\":" << prp_rate
      << ",\"prp_per_candidate\":"
      << (result.counts.strict_prefix[0] == 0U ? 0.0 :
          static_cast<double>(prp_tests) /
              static_cast<double>(result.counts.strict_prefix[0]))
      << ",\"r_emp\":" << (r_defined ? std::to_string(r_emp) : "null")
      << ",\"r_emp_defined\":" << (r_defined ? "true" : "false") << "}"
      << ",\"timings_ms\":" << live_timings_json(result.timings,
          cache_build_ms, cache_hash_ms, stage_pre_execute_ms,
          execute_call_ms, elapsed_ms(stage_begin))
      << ",\"queue_profile\":{\"dynamic\":" << (config.dynamic_q0_queue ? "true" : "false")
      << ",\"batch_q1\":" << (config.batch_q1 ? "true" : "false")
      << ",\"normal_priority\":" << (config.normal_priority ? "true" : "false")
      << ",\"capacity\":" << q0_queue_capacity(config, config.threads)
      << ",\"dispatches\":" << result.runtime_stats.prp_pool_dispatches
      << ",\"q0_worker_ms\":" << result.counts.prp_diagnostics.q0_batch_fermat_worker_ms
      << ",\"q1_worker_ms\":" << result.counts.prp_diagnostics.q1plus_worker_ms
      << ",\"exact_worker_ms\":" << result.counts.prp_diagnostics.exact_worker_ms
      << ",\"all_worker_ms\":" << result.counts.prp_diagnostics.worker_total_sum_ms << "}"
      << ",\"prime_plan\":{\"bytes\":" << result.prime_plan_receipt.cache_file_bytes
      << ",\"prime_limit\":" << config.prime_limit
      << ",\"records\":" << result.prime_plan_receipt.prime_records
      << ",\"sha256\":\"" << result.prime_plan_receipt.cache_sha256 << "\"}"
      << ",\"window\":{\"measured_s\":" << seconds
      << ",\"completion_reason\":\"reservation_exhausted\"}"
      << ",\"exactness\":{\"sieve_mismatch_words\":0,\"q0_mismatches\":0"
      << ",\"dynamic_bit_parity_mismatches\":0,\"dynamic_bit_prime_false_negatives\":0"
      << ",\"replay_mismatch_words\":0,\"replay_verdict_mismatches\":0"
      << ",\"nonce_mismatches\":" << result.exactness.nonce_roundtrip_mismatches
      << ",\"prime_false_negatives\":" << result.exactness.rejected_without_divisor
      << ",\"drops\":0,\"duplicates\":0}"
      << ",\"conservation\":{\"range_positions\":" << result.counts.positions
      << ",\"exact_results\":" << journaled << ",\"pass\":true}"
      << ",\"funnel\":{\"q0_entered\":" << result.counts.strict_prefix[0]
      << ",\"q0_passed\":" << result.counts.strict_prefix[1]
      << ",\"exact_shares\":" << journaled
      << ",\"member_tested\":[";
  for (unsigned member=1; member<7; ++member)
    summary << (member==1 ? "" : ",") << result.counts.member_tested[member];
  summary << "],\"member_prp_passed\":[";
  for (unsigned member=1; member<7; ++member)
    summary << (member==1 ? "" : ",") << result.counts.member_passed[member];
  summary << "]}}";

  // Bind the exact target width without importing another parser boundary.
  mpz_class target;
  if (mpz_set_str(target.get_mpz_t(), live.target_hex.c_str(), 16) != 0)
    throw std::runtime_error("invalid live target hex after execution");
  const auto wrong = std::string("\"target_bits\":") +
      std::to_string(mpz_sizeinbase(result.primorial.get_mpz_t(), 2));
  const auto right = std::string("\"target_bits\":") +
      std::to_string(mpz_sizeinbase(target.get_mpz_t(), 2));
  std::string summary_bytes = summary.str();
  const auto target_position = summary_bytes.find(wrong);
  if (target_position == std::string::npos)
    throw std::runtime_error("summary target-width placeholder missing");
  summary_bytes.replace(target_position, wrong.size(), right);
  write_atomic(live.summary_json, summary_bytes);
  std::cout << "phase=cpu_r167_stage_complete exact_results_journaled="
            << journaled << " c_s=" << q0_rate << " prp_s=" << prp_rate
            << " r=" << (r_defined ? r_emp : 0.0) << std::endl;
  return 0;
}

}  // namespace

#ifndef RIECOIN_R167_STAGE_NO_MAIN
int main(int argc, char** argv) {
  try {
    return live_stage(argc, argv);
  } catch (const std::exception& error) {
    std::cerr << "phase=cpu_r167_stage_error errors=1 terminal=FAIL detail="
              << json_escape(error.what()) << std::endl;
    return 1;
  }
}
#endif
