#include "cpu_pool_adapter_contract.hpp"
#include "../../src/network/riecoin_stage_bridge.hpp"

#include <boost/json.hpp>

#include <atomic>
#include <chrono>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#define main riecoin_cpu_offline_cli_main_disabled_for_composition_test
#include "riecoin_cpu_b231_r154.cpp"
#undef main

namespace {

void check(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

riecoin::network::WorkAssignment prepare_work(
    riecoin::network::StratumSession& session) {
  auto start = session.start();
  check(start.outbound.size() == 1U, "subscribe fixture failed");
  auto subscribed = session.ingest(
      R"({"id":0,"result":[[["mining.notify","00"]],"a1b2",2],"error":null})");
  check(subscribed.outbound.size() == 1U, "authorize fixture failed");
  (void)session.ingest(R"({"id":1,"result":true,"error":null})");
  check(session.authorized(), "authorization fixture failed");

  std::vector<std::uint8_t> coinbase1(50U, 0U);
  coinbase1[42] = 3U;
  coinbase1[43] = 0x34U;
  coinbase1[44] = 0x12U;
  coinbase1[45] = 0x01U;
  boost::json::array patterns{
      boost::json::array{0, 2, 4, 2, 4, 6, 2},
      boost::json::array{0, 2, 6, 4, 2, 4, 2}};
  boost::json::object notify{
      {"id", nullptr}, {"method", "mining.notify"},
      {"params", boost::json::array{
          "cpu-composed-job", std::string(64U, '0'),
          riecoin::network::hex_encode(coinbase1), "", boost::json::array{},
          "20000000", "00019000", "0000000068ad0000", true, 1,
          std::move(patterns)}}};
  auto ready = session.ingest(boost::json::serialize(notify));
  check(ready.work_available && ready.invalidate_current_work,
        "clean work fixture failed");
  return session.allocate_work({0U, 1U}, 0U, 1U << 28U);
}

riecoin::network::Dispatch clean_notify(
    riecoin::network::StratumSession& session, const std::string& job_id) {
  std::vector<std::uint8_t> coinbase1(50U, 0U);
  coinbase1[42] = 3U;
  coinbase1[43] = 0x34U;
  coinbase1[44] = 0x12U;
  coinbase1[45] = 0x01U;
  boost::json::array patterns{
      boost::json::array{0, 2, 4, 2, 4, 6, 2},
      boost::json::array{0, 2, 6, 4, 2, 4, 2}};
  boost::json::object notify{
      {"id", nullptr}, {"method", "mining.notify"},
      {"params", boost::json::array{
          job_id, std::string(64U, '1'),
          riecoin::network::hex_encode(coinbase1), "", boost::json::array{},
          "20000000", "00019000", "0000000068ad0001", true, 1,
          std::move(patterns)}}};
  return session.ingest(boost::json::serialize(notify));
}

}  // namespace

int main() {
  using riecoin::cpu::BoundExactCpuProof;
  using riecoin::cpu::CpuPoolAdapterContract;
  riecoin::network::StratumSession session("cpu-composed-worker", "fixture-secret", 0U);
  const auto work = prepare_work(session);
  CpuPoolAdapterContract adapter(4096U);
  adapter.bind(work);

  Config config;
  config.engine = Engine::partitioned;
  config.prp = Prp::fermat2;
  config.tuple_policy = TuplePolicy::riecoin_v1_min5;
  config.worker_runtime = WorkerRuntime::persistent;
  config.prp_scratch = PrpScratchMode::persistent;
  config.root_fill = RootFillMode::pooled;
  config.root_transition = RootTransition::recurrence;
  config.root_representation = RootRepresentation::seed_inverse;
  config.root_mark_mode = RootMarkMode::fused;
  config.sieve_runtime = SieveRuntime::persistent;
  config.pipeline = PipelineMode::bulk;
  config.fermat_backend = FermatBackend::rieminer2507_global_batch;
  config.target_hex = work.target_hex;
  config.initial_target_bits = work.target_bits;
  config.pattern = work.pattern;
  config.prime_limit = 1'000'000U;
  config.sieve_bits = 18U;
  config.sieve_iterations = 1U;
  config.sieve_macro_segments = 1U;
  config.threads = 4U;
  config.max_jobs = 1U;
  config.factor_origin = work.factor_origin;
  config.factor_count = 1U << 28U;
  config.primorial_factor_max = config.factor_count;
  config.primorial_offset = 114023297140211ULL;
  config.primorial_offset_explicit = true;
  config.forced_primorial_number =
      riecoin::network::select_consensus_primorial(
          work, 256U, config.primorial_offset,
          config.factor_origin + config.factor_count);
  config.oracle_samples = 32U;
  config.exact_result_sink = [&](const riecoin::cpu::ExactResult& exact) {
    adapter.admit(BoundExactCpuProof{work.work_id, work.generation, exact});
  };

  const RunResult run = execute(config);
  check(run.counts.exact_qualified != 0U,
        "CPU engine produced no exact share fixture");
  check(adapter.queue_size() == run.counts.exact_qualified,
        "engine-to-adapter exact result conservation mismatch");

  const auto proof = adapter.pop_for_shared_submission();
  const std::string nonce = riecoin::network::make_nonce_v1_hex(
      static_cast<std::uint16_t>(run.primorial_number), proof.exact.factor,
      config.primorial_offset, 0U);
  auto submission = session.submit(work, nonce, proof.exact.prime_count);
  if (submission.outbound.size() != 1U || submission.events.size() != 1U) {
    const std::string detail = submission.events.empty()
        ? "no event" : boost::json::serialize(submission.events.front());
    throw std::runtime_error("adapter-to-Stratum submission failed: " + detail);
  }
  const auto request_id = submission.events[0].at("request_id").to_number<std::uint64_t>();
  check(request_id == 2U, "unexpected Stratum submission request id");
  auto acknowledgement = session.ingest(
      R"({"id":2,"result":true,"error":null})");
  check(acknowledgement.events.size() == 1U,
        "Stratum acknowledgement correlation failed");

  const auto cancellation = adapter.cancel_and_confirm_stop();
  const std::uint64_t generated = run.counts.exact_qualified;
  const std::uint64_t submitted = 1U;
  const std::uint64_t invalidated = cancellation.invalidated_unsubmitted;
  check(generated == submitted + invalidated,
        "full CPU proof conservation equation failed");
  adapter.verify_clean_shutdown();
  const auto status = session.status_event("cpu_composed_status");
  check(status.at("submitted").to_number<std::uint64_t>() == 1U &&
            status.at("accepted").to_number<std::uint64_t>() == 1U &&
            status.at("rejected").to_number<std::uint64_t>() == 0U &&
            status.at("stale").to_number<std::uint64_t>() == 0U &&
            status.at("errors").to_number<std::uint64_t>() == 0U &&
            status.at("pending_submissions").to_number<std::uint64_t>() == 0U,
        "Stratum terminal conservation mismatch");

  // P37: a clean_jobs notification arrives while the same real CPU engine is
  // producing. The producer must acknowledge cancellation before its old
  // adapter queue is invalidated or a fresh generation is bound.
  CpuPoolAdapterContract epoch_adapter(4096U);
  epoch_adapter.bind(work);
  std::atomic<bool> cancel_flag{false};
  std::atomic<std::uint64_t> admitted_before_stop{0U};
  Config epoch_config = config;
  epoch_config.max_jobs = 1000U;
  epoch_config.cancel_flag = &cancel_flag;
  epoch_config.exact_result_sink = [&](const riecoin::cpu::ExactResult& exact) {
    epoch_adapter.admit(BoundExactCpuProof{work.work_id, work.generation, exact});
    admitted_before_stop.fetch_add(1U, std::memory_order_release);
  };
  RunResult interrupted;
  std::exception_ptr producer_failure;
  std::thread producer([&] {
    try {
      interrupted = execute(epoch_config);
    } catch (...) {
      producer_failure = std::current_exception();
    }
  });
  const auto wait_deadline = std::chrono::steady_clock::now() +
      std::chrono::seconds(30);
  while (admitted_before_stop.load(std::memory_order_acquire) == 0U &&
         std::chrono::steady_clock::now() < wait_deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  check(admitted_before_stop.load(std::memory_order_acquire) != 0U,
        "active-production fixture produced no proof before clean_jobs");
  auto replacement = clean_notify(session, "cpu-composed-job-fresh");
  check(replacement.work_available && replacement.invalidate_current_work,
        "replacement clean_jobs did not invalidate current work");
  cancel_flag.store(true, std::memory_order_release);
  producer.join();
  if (producer_failure) std::rethrow_exception(producer_failure);
  check(interrupted.cancelled && interrupted.jobs_started != 0U &&
            interrupted.jobs_completed < epoch_config.max_jobs,
        "CPU producer did not stop at bounded cancellation boundary");
  const std::uint64_t admitted_at_stop =
      admitted_before_stop.load(std::memory_order_acquire);
  const auto epoch_cancel = epoch_adapter.cancel_and_confirm_stop();
  check(epoch_cancel.producer_stop_confirmed && epoch_cancel.queue_empty &&
            epoch_cancel.invalidated_unsubmitted == admitted_at_stop,
        "old generation invalidation conservation failed");
  check(admitted_before_stop.load(std::memory_order_acquire) == admitted_at_stop,
        "proof admitted after producer stop confirmation");
  const auto fresh_work = session.allocate_work({0U, 1U}, 0U, 1U << 20U);
  check(fresh_work.generation > work.generation &&
            fresh_work.clean_epoch > work.clean_epoch,
        "fresh work did not advance generation and clean epoch");
  epoch_adapter.bind(fresh_work);
  bool stale_rejected = false;
  try {
    epoch_adapter.admit(BoundExactCpuProof{work.work_id, work.generation,
                                           proof.exact});
  } catch (const std::invalid_argument&) {
    stale_rejected = true;
  }
  check(stale_rejected && epoch_adapter.queue_size() == 0U,
        "old generation proof crossed the fresh binding");
  epoch_adapter.finish_and_confirm_stop();
  epoch_adapter.verify_clean_shutdown();

  std::cout << "{\"schema\":\"riecoin-cpu-engine-stratum-composition-v1\","
            << "\"terminal_status\":\"pass\",\"network_used\":false,"
            << "\"target_bits\":" << work.target_bits
            << ",\"target_offset_bits\":" << work.target_offset_bits
            << ",\"primorial_number\":" << run.primorial_number
            << ",\"positions\":\"" << run.counts.positions << "\""
            << ",\"strict_prefix\":" << json_array(run.counts.strict_prefix)
            << ",\"generated\":" << generated
            << ",\"submitted\":" << submitted
            << ",\"accepted\":1,\"rejected\":0,\"stale\":0,"
            << "\"errors\":0,\"pending\":0,\"invalidated_unsubmitted\":"
            << invalidated << ",\"conservation_pass\":true,"
            << "\"clean_jobs_active_production\":true,"
            << "\"old_generation\":" << work.generation
            << ",\"fresh_generation\":" << fresh_work.generation
            << ",\"old_admitted_before_stop\":" << admitted_at_stop
            << ",\"old_invalidated\":"
            << epoch_cancel.invalidated_unsubmitted
            << ",\"post_stop_admissions\":0,"
            << "\"stale_old_proof_rejected\":true}\n";
  return 0;
}
