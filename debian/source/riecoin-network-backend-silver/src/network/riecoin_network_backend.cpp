#include "riecoin_stratum_protocol.hpp"
#include "riecoin_stage_bridge.hpp"
#include "riecoin_pool_ingress.hpp"

#include <boost/json.hpp>
#include <boost/multiprecision/cpp_int.hpp>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#else
#include "rc2_posix.hpp"
#define _popen popen
#define _pclose pclose
#endif

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using boost::multiprecision::cpp_int;
using riecoin::network::Dispatch;
using riecoin::network::Outbound;
using riecoin::network::StratumSession;
using riecoin::network::StageBridge;
using riecoin::network::StageConfig;
using riecoin::network::WorkAssignment;

namespace {

// Endpoint and credentials share one user-owned configuration snapshot.

std::optional<fs::path> g_protocol_event_journal;

struct PoolConfig {
  std::string host;
  std::uint16_t port{0};
  std::string payout_address;
  fs::path credential_source;
  std::string username;
  std::string password;
  bool inline_credentials{false};
  std::string gpu_uuid;
  std::string gpu_pci;
  bool network_enabled{false};
  std::uint32_t minimum_prime_count{5U};
  std::string observability_gate;
  boost::json::object canary_reservations;
  ~PoolConfig() {
    if (!password.empty()) SecureZeroMemory(password.data(), password.size());
  }
};

struct Credentials {
  std::string username;
  std::string password;
  ~Credentials() {
    if (!password.empty()) SecureZeroMemory(password.data(), password.size());
  }
};

struct Options {
  fs::path config{"C:/Gapcoin/Riecoin-CUDA/config/riecoin-pool.json"};
  fs::path stage_exe;
  fs::path live_state{"C:/Gapcoin/Riecoin-CUDA/state/live-network"};
  std::uint32_t positions{65536U};
  std::uint32_t primorial_number{114U};
  std::uint64_t primorial_offset{114023297140211ULL};
  std::uint16_t difficulty_offset{0U};
  std::uint32_t device_index{0U};
  std::uint32_t production_session_seconds{0U};
  std::uint64_t production_max_batches{1U};
  std::uint32_t rejected_audit_per_stage{8U};
  std::uint64_t factor_origin{0U};
  std::uint64_t live_stage_limit{0U};
  std::string control_token;
  bool self_test{false};
  bool config_check{false};
  bool stage_fixture{false};
  bool live{false};
};

class FatalNetworkError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// An owned UI handoff drains the current stage and its ACKs; it never kills
// a worker merely because a sampled pending counter happened to be zero.
class GracefulStop {
 public:
  using Clock = std::chrono::steady_clock;
  bool requested() const noexcept { return !request_id_.empty(); }
  const std::string& request_id() const noexcept { return request_id_; }
  bool ready(bool stage_running, std::uint64_t pending) const noexcept {
    return requested() && !stage_running && pending == 0U;
  }
  bool expired(Clock::time_point now) const noexcept {
    return requested() && now - started_ >= std::chrono::seconds(120);
  }
  bool observe(const std::string& text, std::uint64_t pid,
               const std::string& token, Clock::time_point now) {
    if (requested() || token.empty() || text.size() > 4096U) return false;
    try {
      const auto value = boost::json::parse(text);
      const auto& object = value.as_object();
      if (object.at("schema").as_string() != "riecoin-graceful-stop-v1" ||
          object.at("action").as_string() != "drain" ||
          object.at("backend_pid").to_number<std::uint64_t>() != pid ||
          object.at("control_token").as_string() != token)
        return false;
      const std::string id(object.at("request_id").as_string().c_str());
      if (id.empty() || id.size() > 128U ||
          !std::all_of(id.begin(), id.end(), [](unsigned char c) {
            return std::isalnum(c) || c == '-' || c == '_' || c == ':';
          })) return false;
      request_id_ = id;
      started_ = now;
      return true;
    } catch (const std::exception&) { return false; }
  }
  bool poll_file(const fs::path& path, const std::string& token) {
    if (requested() || token.empty()) return false;
    std::error_code error;
    const auto bytes = fs::file_size(path, error);
    if (error || bytes == 0U || bytes > 4096U) return false;
    std::ifstream input(path, std::ios::binary);
    std::string text(static_cast<std::size_t>(bytes), '\0');
    if (!input.read(text.data(), static_cast<std::streamsize>(bytes))) return false;
    return observe(text, GetCurrentProcessId(), token, Clock::now());
  }
 private:
  std::string request_id_;
  Clock::time_point started_{};
};

enum class StageDispatchAction { none, start, replace };

StageDispatchAction stage_dispatch_action(const Dispatch& dispatch,
                                           bool authorized,
                                           bool has_template,
                                           bool stage_running,
                                           bool allow_stage_start = true) noexcept {
  if (!allow_stage_start || !dispatch.work_available || !authorized || !has_template)
    return StageDispatchAction::none;
  if (!stage_running) return StageDispatchAction::start;
  return dispatch.invalidate_current_work ? StageDispatchAction::replace
                                          : StageDispatchAction::none;
}

Dispatch submit_validated_proof(StratumSession& session, const WorkAssignment& work,
    const riecoin::network::ExactShare& proof,
    StratumSession::Clock::time_point now = StratumSession::Clock::now()) {
  auto dispatch = session.submit(work, proof.nonce_v1_uint256_hex, proof.prime_count, now);
  for (auto& event : dispatch.events) {
    // handle_dispatch flushes this request_id -> (work,nonce) binding before
    // touching the socket. Later ACKs keep the protocol's exact request ID.
    event["nonce_v1_uint256_hex"] = proof.nonce_v1_uint256_hex;
    event["template_id"] = work.template_id;
    event["clean_epoch"] = work.clean_epoch;
    event["full_constellation_verified"] = proof.prime_count == 7U;
    event["network_block_confirmed"] = false;
    if (proof.prime_count == 7U) {
      event["block_candidate_id"] = work.work_id + "|" + proof.nonce_v1_uint256_hex;
      event["block_candidate_scope"] = "job_header_target_and_pattern_gmp32_not_network_confirmation";
    }
  }
  return dispatch;
}

class NetworkCanary {
 public:
  using Clock = std::chrono::steady_clock;
  static constexpr std::chrono::seconds drain_timeout{30};

  explicit NetworkCanary(std::uint64_t limit, Clock::time_point now = Clock::now())
      : limit_(limit), started_(now) {}
  bool enabled() const noexcept { return limit_ != 0U; }
  bool draining() const noexcept { return enabled() && completed_ == limit_; }
  bool allows_stage_start() const noexcept { return !sealed_ && !draining(); }
  std::uint64_t queued_submissions() const noexcept {
    return static_cast<std::uint64_t>(shares_.size());
  }

  void started(const std::string& work_id) {
    if (!enabled()) return;
    if (!allows_stage_start() || !active_work_id_.empty() || !active_proofs_.empty() || work_id.empty() ||
        work_id == last_work_id_)
      throw FatalNetworkError("canary_stage_start_after_limit_or_overlap");
    active_work_id_ = work_id;
    last_work_id_ = work_id;
  }

  void proof_admitted(const riecoin::network::StageProof& proof) {
    if (!enabled()) return;
    if (sealed_ || active_work_id_.empty() || proof.work.work_id != active_work_id_ ||
        !proof.share.previously_admitted || proof.share.prime_count < 5U ||
        proof.share.prime_count > 7U ||
        exact_results_ == std::numeric_limits<std::uint64_t>::max() ||
        active_proofs_.count(proof.share.nonce_v1_uint256_hex) != 0U)
      throw FatalNetworkError("canary_individual_proof_binding_or_duplicate");
    active_proofs_.emplace(proof.share.nonce_v1_uint256_hex, proof.share.prime_count);
    shares_.push_back(QueuedShare{proof.work, proof.share});
    ++exact_results_;
  }

  template<class DurableSink>
  void invalidate_queued(std::uint64_t clean_epoch, DurableSink&& persist) {
    for (auto it = shares_.begin(); it != shares_.end();) {
      if (it->work.clean_epoch >= clean_epoch) { ++it; continue; }
      boost::json::object receipt{{"schema", riecoin::network::kEventSchema},
          {"phase", "share_obsolete_unsubmitted"}, {"work_id", it->work.work_id},
          {"template_id", it->work.template_id}, {"clean_epoch", it->work.clean_epoch},
          {"invalidated_by_clean_epoch", clean_epoch},
          {"nonce_v1_uint256_hex", it->proof.nonce_v1_uint256_hex},
          {"prime_count", it->proof.prime_count}, {"reason", "pool_work_invalidated"},
          {"submission_status", "never_sent"}, {"terminal_status", "obsolete_not_sent"}};
      persist(receipt);  // Preserve the exact identity BEFORE removing it from the queue.
      ++invalidated_unsubmitted_;
      it = shares_.erase(it);
    }
  }

  void stage_invalidated(const boost::json::object& cancellation) {
    if (!enabled()) return;
    const double wall_s = cancellation.at("stage_wall_s").to_number<double>();
    if (!allows_stage_start() || active_work_id_.empty() ||
        cancellation.at("work_id").as_string() != active_work_id_ ||
        cancellation.at("phase").as_string() != "work_cancelled" ||
        cancellation.at("reason").as_string() != "pool_work_invalidated" ||
        cancellation.at("terminal_status").as_string() != "interrupted" ||
        !cancellation.at("stop_confirmed").as_bool() ||
        !cancellation.at("retry_safe").as_bool() ||
        !cancellation.at("failure_evidence_checked").as_bool() ||
        !std::isfinite(wall_s) || wall_s < 0.0 ||
        !std::isfinite(interrupted_wall_s_ + wall_s) ||
        interrupted_ == std::numeric_limits<std::uint64_t>::max())
      throw FatalNetworkError("canary_stage_invalidation_not_proven");
    ++interrupted_;
    interrupted_wall_s_ += wall_s;
    last_interrupted_work_id_ = active_work_id_;
    interrupted_exact_results_ += active_proofs_.size();
    active_proofs_.clear();
    active_work_id_.clear();
    // Individual proven shares and their ACKs survive; interrupted stage work
    // still earns NO completed-stage/N0 credit and never resets the clock.
  }

  void stage_completed(const riecoin::network::StageOutcome& outcome,
                       Clock::time_point now) {
    if (!enabled()) return;
    const auto& event = outcome.terminal_event;
    const auto& conservation = event.at("conservation").as_object();
    const auto shares = static_cast<std::uint64_t>(outcome.shares.size());
    const auto q0_entered = event.at("q0_entered").to_number<std::uint64_t>();
    if (!allows_stage_start() || active_work_id_ != outcome.work.work_id ||
        event.at("work_id").as_string() != outcome.work.work_id ||
        event.at("phase").as_string() != "stage_complete" ||
        event.at("terminal_status").as_string() != "completed" ||
        event.at("exactness").as_string() != "pass" ||
        !conservation.at("pass").as_bool() ||
        event.at("proofs").to_number<std::uint64_t>() != shares ||
        event.at("exact_results").to_number<std::uint64_t>() != shares ||
        (event.if_contains("errors") &&
         event.at("errors").to_number<std::uint64_t>() != 0U) ||
        q0_entered > std::numeric_limits<std::uint64_t>::max() - q0_entered_)
      throw FatalNetworkError("canary_stage_exact_conservation_failed");
    std::map<std::string, std::uint32_t> terminal_proofs;
    std::uint64_t new_proofs = 0U;
    for (const auto& share : outcome.shares) {
      if (!terminal_proofs.emplace(share.nonce_v1_uint256_hex, share.prime_count).second)
        throw FatalNetworkError("canary_terminal_duplicate_proof");
      const auto admitted = active_proofs_.find(share.nonce_v1_uint256_hex);
      if (admitted != active_proofs_.end()) {
        if (!share.previously_admitted || admitted->second != share.prime_count)
          throw FatalNetworkError("canary_terminal_admitted_proof_changed");
      } else {
        if (share.previously_admitted)
          throw FatalNetworkError("canary_terminal_admission_not_routed");
        ++new_proofs;
      }
    }
    if (terminal_proofs.size() != active_proofs_.size() + new_proofs ||
        new_proofs > std::numeric_limits<std::uint64_t>::max() - exact_results_)
      throw FatalNetworkError("canary_terminal_admitted_proof_missing");
    exact_results_ += new_proofs;
    completed_exact_results_ += shares;
    q0_entered_ += q0_entered;
    for (const auto& share : outcome.shares)
      if (!share.previously_admitted) shares_.push_back(QueuedShare{outcome.work, share});
    ++completed_;
    active_proofs_.clear();
    active_work_id_.clear();
    last_stage_conservation_ = conservation;
    if (draining()) drain_started_ = now;
  }

  std::optional<Dispatch> next_submission(StratumSession& session,
                                         Clock::time_point now = Clock::now()) {
    if (!enabled() || sealed_ || session.fatal() || shares_.empty() ||
        session.pending_submissions() != 0U ||
        (draining() && now - *drain_started_ >= drain_timeout))
      return {};
    const auto& share = shares_.front();
    auto dispatch = submit_validated_proof(session, share.work, share.proof, now);
    shares_.pop_front();
    return dispatch;
  }

  std::optional<boost::json::object> poll(const boost::json::object& status,
                                        Clock::time_point now) {
    if (sealed_ || !draining()) return {};
    if (count(status, "errors") != 0U || count(status, "rejected") != 0U)
      return failure(status, "canary_protocol_error_or_rejection", now);
    if (!conserved(status))
      return failure(status, "canary_submission_conservation_failed", now);
    if (now - *drain_started_ >= drain_timeout)
      return failure(status, "canary_submission_drain_timeout", now);
    if (shares_.empty() && count(status, "pending_submissions") == 0U) {
      sealed_ = true;
      return terminal(status, {}, now);
    }
    return {};
  }

  boost::json::object failure(boost::json::object status,
                              const std::string& reason,
                              Clock::time_point now = Clock::now()) {
    sealed_ = true;
    return terminal(std::move(status), reason, now);
  }

 private:
  static std::uint64_t count(const boost::json::object& status, const char* key) {
    const auto* value = status.if_contains(key);
    return value ? value->to_number<std::uint64_t>() : 0U;
  }

  bool conserved(const boost::json::object& status) const {
    const auto submitted = count(status, "submitted");
    const auto stale = count(status, "stale");
    const auto local_stale = count(status, "local_stale");
    // Local stale results were never sent; only pool stale responses drain IDs.
    return local_stale <= stale &&
        cpp_int(submitted) + local_stale + invalidated_unsubmitted_ +
            queued_submissions() == exact_results_ &&
        cpp_int(count(status, "accepted")) + count(status, "rejected") +
            (stale - local_stale) + count(status, "pending_submissions") == submitted;
  }

  boost::json::object terminal(boost::json::object status,
                               const std::string& error, Clock::time_point now) const {
    for (const char* key : {"submitted", "accepted", "rejected", "stale",
                            "errors", "local_stale", "pending_submissions"})
      if (!status.if_contains(key)) status[key] = 0U;
    const bool conservation_pass = draining() && active_work_id_.empty() &&
                                   conserved(status);
    const bool drained = conservation_pass && shares_.empty() &&
                         count(status, "pending_submissions") == 0U;
    const bool completed = error.empty() && drained &&
        count(status, "errors") == 0U && count(status, "rejected") == 0U;
    status["schema"] = riecoin::network::kEventSchema;
    status["phase"] = "network_canary_complete";
    status["work_id"] = last_work_id_;
    status["last_work_id"] = last_work_id_;
    status["live_stage_limit"] = limit_;
    status["stages_completed"] = completed_;
    status["stages_interrupted"] = interrupted_;
    status["interrupted_stage_wall_s"] = interrupted_wall_s_;
    status["last_interrupted_work_id"] = last_interrupted_work_id_;
    status["exact_results"] = exact_results_;
    status["exact_results_scope"] = "individual_proofs_across_completed_and_interrupted_stages";
    status["completed_stage_exact_results"] = completed_exact_results_;
    status["interrupted_stage_exact_results"] = interrupted_exact_results_;
    status["invalidated_unsubmitted"] = invalidated_unsubmitted_;
    status["queued_submissions"] = queued_submissions();
    boost::json::array queued_identities;
    for (const auto& queued : shares_)
      queued_identities.push_back(boost::json::object{{"work_id", queued.work.work_id},
          {"nonce_v1_uint256_hex", queued.proof.nonce_v1_uint256_hex},
          {"prime_count", queued.proof.prime_count}});
    status["queued_proof_identities"] = std::move(queued_identities);
    status["stage_conservation"] = last_stage_conservation_;
    status["conservation_pass"] = conservation_pass;
    status["drain_complete"] = drained;
    status["drain_timeout_s"] = drain_timeout.count();
    const double wall_s = std::chrono::duration<double>(now - started_).count();
    const bool rate_defined = completed_ != 0U && wall_s > 0.0;
    status["canary_wall_s"] = wall_s;
    status["measurement_layer"] = "live_network_e2e";
    status["rate_scope"] = "validated_completed_stage_candidates_per_total_canary_wall_second";
    status["q0_entered"] = q0_entered_;
    status["canary_e2e_c_s"] = rate_defined ? static_cast<double>(q0_entered_) / wall_s : 0.0;
    status["canary_e2e_c_s_defined"] = rate_defined;
    status["drain_wall_s"] = drain_started_
        ? std::chrono::duration<double>(now - *drain_started_).count() : 0.0;
    status["pool_verified"] = count(status, "accepted") > 0U;
    status["terminal_status"] = completed ? "completed" : "failed";
    if (!error.empty()) {
      status["error_class"] = error;
      if (count(status, "errors") == 0U) status["errors"] = 1U;
    }
    return status;
  }

  std::uint64_t limit_{0U};
  std::uint64_t completed_{0U};
  std::uint64_t interrupted_{0U};
  std::uint64_t exact_results_{0U};
  std::uint64_t completed_exact_results_{0U};
  std::uint64_t interrupted_exact_results_{0U};
  std::uint64_t invalidated_unsubmitted_{0U};
  std::uint64_t q0_entered_{0U};
  bool sealed_{false};
  struct QueuedShare {
    WorkAssignment work;
    riecoin::network::ExactShare proof;
  };
  std::deque<QueuedShare> shares_;
  std::map<std::string, std::uint32_t> active_proofs_;
  std::string active_work_id_;
  std::string last_work_id_;
  std::string last_interrupted_work_id_;
  double interrupted_wall_s_{0.0};
  boost::json::object last_stage_conservation_;
  Clock::time_point started_;
  std::optional<Clock::time_point> drain_started_;
};

std::string trim(std::string value) {
  const auto keep = [](unsigned char c) { return !std::isspace(c); };
  value.erase(value.begin(), std::find_if(value.begin(), value.end(), keep));
  value.erase(std::find_if(value.rbegin(), value.rend(), keep).base(), value.end());
  return value;
}

std::string lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

std::string power_of_two_target(std::uint32_t bits) {
  if (bits == 0U) throw std::runtime_error("zero target width");
  static constexpr char digits[] = "1248";
  const std::uint32_t exponent = bits - 1U;
  return std::string(1U, digits[exponent & 3U]) +
         std::string(exponent / 4U, '0');
}

std::uint64_t parse_u64(const std::string& value, const char* name) {
  std::size_t end = 0;
  const auto parsed = std::stoull(value, &end, 10);
  if (end != value.size()) throw std::runtime_error(std::string("invalid ") + name);
  return parsed;
}

Options parse_options(int argc, char** argv) {
  Options result;
  for (int i = 1; i < argc; ++i) {
    const std::string arg(argv[i]);
    auto need = [&](const char* name) -> std::string {
      if (++i >= argc) throw std::runtime_error(std::string("missing ") + name);
      return argv[i];
    };
    if (arg == "--self-test") result.self_test = true;
    else if (arg == "--config-check") result.config_check = true;
    else if (arg == "--stage-fixture") result.stage_fixture = true;
    else if (arg == "--live") result.live = true;
    else if (arg == "--config") result.config = need("--config");
    else if (arg == "--stage-exe") result.stage_exe = need("--stage-exe");
    else if (arg == "--live-state") result.live_state = need("--live-state");
    else if (arg == "--positions")
      result.positions = static_cast<std::uint32_t>(parse_u64(need("--positions"), "positions"));
    else if (arg == "--primorial-number")
      result.primorial_number = static_cast<std::uint32_t>(
          parse_u64(need("--primorial-number"), "primorial number"));
    else if (arg == "--primorial-offset")
      result.primorial_offset = parse_u64(need("--primorial-offset"), "primorial offset");
    else if (arg == "--difficulty-offset")
      result.difficulty_offset = static_cast<std::uint16_t>(
          parse_u64(need("--difficulty-offset"), "difficulty offset"));
    else if (arg == "--device")
      result.device_index = static_cast<std::uint32_t>(
          parse_u64(need("--device"), "device index"));
    else if (arg == "--production-session-seconds")
      result.production_session_seconds = static_cast<std::uint32_t>(
          parse_u64(need("--production-session-seconds"), "production session seconds"));
    else if (arg == "--production-max-batches")
      result.production_max_batches = parse_u64(
          need("--production-max-batches"), "production max batches");
    else if (arg == "--rejected-audit-per-stage")
      result.rejected_audit_per_stage = static_cast<std::uint32_t>(
          parse_u64(need("--rejected-audit-per-stage"), "rejected audit per stage"));
    else if (arg == "--factor-origin")
      result.factor_origin = parse_u64(need("--factor-origin"), "factor origin");
    else if (arg == "--control-token")
      result.control_token = need("--control-token");
    else if (arg == "--live-stage-limit") {
      const auto value = need("--live-stage-limit");
      if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos)
        throw std::runtime_error("invalid live stage limit");
      result.live_stage_limit = parse_u64(value, "live stage limit");
    }
    else if (arg == "--help") {
      std::cout << "riecoin-network-backend --self-test | --config-check | "
                   "--stage-fixture | --live "
                   "--config PATH --stage-exe PATH [--live-state PATH] "
                   "[--positions N --primorial-number N --primorial-offset N "
                   "--difficulty-offset N --device N --factor-origin N "
                   "--production-session-seconds N --production-max-batches N "
                    "--rejected-audit-per-stage N --live-stage-limit N --control-token ID]\n";
      std::exit(0);
    } else throw std::runtime_error("unknown option");
  }
  if (static_cast<unsigned int>(result.self_test) +
          static_cast<unsigned int>(result.config_check) +
          static_cast<unsigned int>(result.stage_fixture) +
          static_cast<unsigned int>(result.live) != 1U)
    throw std::runtime_error("choose exactly one execution mode");
  if (result.positions == 0U || result.primorial_number == 0U ||
      result.primorial_number > 65535U || result.difficulty_offset > 2047U)
    throw std::runtime_error("invalid bounded mining geometry");
  if ((result.production_session_seconds != 0U &&
       result.production_session_seconds < 30U) ||
      result.production_max_batches == 0U ||
      result.rejected_audit_per_stage > 1024U || result.device_index > 31U)
    throw std::runtime_error("invalid bounded production configuration");
  return result;
}

boost::json::value read_json(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("required JSON file unavailable");
  std::ostringstream bytes;
  bytes << input.rdbuf();
  boost::system::error_code ec;
  auto value = boost::json::parse(bytes.str(), ec);
  if (ec || !value.is_object()) throw std::runtime_error("required JSON file invalid");
  return value;
}

// A reservation is an allocation for a timed stage, not its launch count.
// Keep old CLI/Silver semantics unless an operator supplied a narrowly bound
// canary override. Consensus still checks the WHOLE effective factor window.
std::uint64_t canary_reserved_batches(const Options& options,
    const PoolConfig& config, const std::string& stage_sha256) {
  if (options.live_stage_limit == 0U || options.production_session_seconds == 0U)
    return options.production_max_batches;
  if (config.canary_reservations.size() > 8U)
    throw std::runtime_error("too many canary reservation overrides");
  const auto* entry = config.canary_reservations.if_contains(lower(stage_sha256));
  if (!entry) return options.production_max_batches;
  const auto& rule = entry->as_object();
  if (lower(std::string(rule.at("gpu_uuid").as_string())) != lower(config.gpu_uuid))
    return options.production_max_batches;
  const auto integer = [&](const char* name) {
    const auto& value = rule.at(name);
    if ((!value.is_int64() && !value.is_uint64()) ||
        (value.is_int64() && value.as_int64() < 0))
      throw std::runtime_error("invalid canary reservation integer");
    return value.to_number<std::uint64_t>();
  };
  if (integer("positions") != options.positions ||
      integer("measured_seconds") != options.production_session_seconds)
    throw std::runtime_error("canary reservation geometry binding mismatch");
  const auto batches = integer("max_batches");
  if (batches == 0U || batches % 16U != 0U || options.positions == 0U ||
      batches > (std::numeric_limits<std::uint64_t>::max() -
                  options.factor_origin) / options.positions)
    throw std::runtime_error("canary factor reservation overflow or partial bundle");
  return batches;
}

PoolConfig load_pool_config(const fs::path& path) {
  const auto value = read_json(path);
  const auto& object = value.as_object();
  if (object.at("schema").as_string() != "riecoin-pool-config-v1" ||
      object.at("network").as_string() != "mainnet")
    throw std::runtime_error("pool config schema/network mismatch");
  PoolConfig result;
  result.host = std::string(object.at("host").as_string().c_str());
  const auto port = object.at("port").to_number<std::uint64_t>();
  if (port == 0U || port > 65535U) throw std::runtime_error("invalid configured pool port");
  result.port = static_cast<std::uint16_t>(port);
  result.payout_address = std::string(object.at("payout_address").as_string().c_str());
  result.gpu_uuid = std::string(object.at("gpu_uuid").as_string().c_str());
  result.gpu_pci = std::string(object.at("gpu_pci").as_string().c_str());
  result.network_enabled = object.at("network_mining_enabled").as_bool();
  if (const auto* minimum = object.if_contains("minimum_prime_count")) {
    const auto count = minimum->to_number<std::uint64_t>();
    if (count < 5U || count > 7U)
      throw std::runtime_error("submission minimum must be between five and seven");
    result.minimum_prime_count = static_cast<std::uint32_t>(count);
  }
  result.observability_gate = std::string(object.at("observability_gate").as_string().c_str());
  if (const auto* limits = object.if_contains("canary_reservations"))
    result.canary_reservations = limits->as_object();
  if (object.if_contains("username") || object.if_contains("password")) {
    result.inline_credentials = true;
    result.username = std::string(object.at("username").as_string().c_str());
    result.password = std::string(object.at("password").as_string().c_str());
  } else {
    // Read-only compatibility for existing private profiles. New files are inline.
    const fs::path source(std::string(object.at("credential_source").as_string().c_str()));
    result.credential_source = source.is_absolute() ? source : path.parent_path() / source;
  }
  if (result.host.empty() || result.host.size() > 253U || result.port == 0U ||
      result.payout_address.empty() || result.payout_address.size() > 128U ||
      result.host.find_first_of("\r\n\t /\\") != std::string::npos ||
      result.payout_address.find_first_of("\r\n\t ") != std::string::npos)
    throw std::runtime_error("invalid configured pool endpoint or payout address");
  return result;
}

Credentials load_credentials(const fs::path& path, const PoolConfig& config) {
  if (config.inline_credentials) {
    if (config.username.empty() || config.password.empty() ||
        config.username.find_first_of("\r\n") != std::string::npos ||
        config.password.find_first_of("\r\n") != std::string::npos ||
        config.username.find('\0') != std::string::npos ||
        config.password.find('\0') != std::string::npos)
      throw std::runtime_error("missing or invalid inline pool credentials");
    // Never re-read the file here: an edit cannot splice a new account into an old endpoint.
    Credentials result;
    result.username = config.username;
    result.password = config.password;
    return result;
  }
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("protected credential source unavailable");
  std::map<std::string, std::string> values;
  std::string line;
  while (std::getline(input, line)) {
    line = trim(line);
    if (line.empty() || line[0] == '#' || line[0] == ';') continue;
    const auto equals = line.find('=');
    if (equals == std::string::npos) continue;
    std::string key = lower(trim(line.substr(0, equals)));
    std::replace(key.begin(), key.end(), '-', '_');
    values[key] = trim(line.substr(equals + 1U));
    SecureZeroMemory(line.data(), line.size());
  }
  Credentials result;
  for (const char* key : {"username", "worker", "account", "user"})
    if (result.username.empty() && values.count(key)) result.username = values[key];
  for (const char* key : {"password", "token", "secret", "pass"})
    if (result.password.empty() && values.count(key)) result.password = values[key];
  std::string bound_host;
  for (const char* key : {"host", "pool_host"})
    if (bound_host.empty() && values.count(key)) bound_host = values[key];
  std::string bound_port;
  if (values.count("port")) bound_port = values["port"];
  std::string bound_address;
  for (const char* key : {"payout_address", "payoutaddress", "address"})
    if (bound_address.empty() && values.count(key)) bound_address = values[key];
  const std::string mode = values.count("mode") ? lower(values["mode"]) : std::string{};
  for (auto& entry : values)
    if (entry.first != "username" && entry.first != "worker" &&
        entry.first != "account" && entry.first != "user")
      SecureZeroMemory(entry.second.data(), entry.second.size());
  if (result.username.empty() || result.password.empty())
    throw std::runtime_error("protected credential source has unsupported key names");
  if (mode != "pool" || bound_host != config.host ||
      parse_u64(bound_port, "credential pool port") != config.port ||
      bound_address != config.payout_address)
    throw std::runtime_error("credential source endpoint/payout binding mismatch");
  return result;
}

bool durable_protocol_event(const boost::json::object& event) {
  const auto* phase = event.if_contains("phase");
  if (phase == nullptr || !phase->is_string()) return false;
  return phase->as_string() != "q0_measure_progress";
}

void append_protocol_event(const boost::json::object& event) {
  if (!g_protocol_event_journal || !durable_protocol_event(event)) return;
  fs::create_directories(g_protocol_event_journal->parent_path());
  HANDLE file = CreateFileW(g_protocol_event_journal->c_str(), FILE_APPEND_DATA,
                            FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    throw std::runtime_error("protocol event journal open failed");
  std::string line = boost::json::serialize(event) + "\n";
  DWORD written = 0;
  const bool ok = WriteFile(file, line.data(), static_cast<DWORD>(line.size()),
                            &written, nullptr) &&
                  written == line.size() && FlushFileBuffers(file);
  CloseHandle(file);
  if (!ok) throw std::runtime_error("protocol event journal append failed");
}

void emit(boost::json::object event) {
  event["backend_pid"] = static_cast<std::uint64_t>(GetCurrentProcessId());
  event["event_tick_ms"] = static_cast<std::uint64_t>(GetTickCount64());
  append_protocol_event(event);
  std::cout << boost::json::serialize(event) << '\n' << std::flush;
}

void emit_all(std::vector<boost::json::object>& events) {
  for (auto& event : events) emit(std::move(event));
}

void emit_closed_session_status(boost::json::object event) {
  event["active_pending_submissions"] = 0U;
  event["outcomes_unknown"] = event.if_contains("pending_submissions")
      ? event.at("pending_submissions") : boost::json::value(0U);
  emit(std::move(event));
}

bool send_all(SOCKET socket, const Outbound& message) {
  std::size_t sent = 0;
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(5);
  while (sent < message.wire.size()) {
    const auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(
        deadline - std::chrono::steady_clock::now());
    if (remaining.count() <= 0) return false;
    fd_set writable, exceptional;
    FD_ZERO(&writable); FD_ZERO(&exceptional);
    FD_SET(socket, &writable); FD_SET(socket, &exceptional);
    timeval timeout{
        static_cast<long>(remaining.count() / 1000000),
        static_cast<long>(remaining.count() % 1000000)};
    const int ready = select(static_cast<int>(socket)+1, nullptr, &writable, &exceptional, &timeout);
    if (ready <= 0 || FD_ISSET(socket, &exceptional)) return false;
    const std::size_t request = std::min<std::size_t>(
        message.wire.size() - sent,
        static_cast<std::size_t>(std::numeric_limits<int>::max()));
    const int chunk = static_cast<int>(send(socket, message.wire.data() + sent,
                           static_cast<int>(request),
#ifdef _WIN32
                           0
#else
                           MSG_NOSIGNAL
#endif
                           ));
    if (chunk == SOCKET_ERROR) {
      const int error = WSAGetLastError();
      if (error == WSAEWOULDBLOCK || error == WSAEINTR) continue;
      return false;
    }
    if (chunk == 0) return false;
    sent += static_cast<std::size_t>(chunk);
  }
  return true;
}

std::vector<std::uint8_t> counter_bytes(cpp_int value, std::size_t width) {
  std::vector<std::uint8_t> result(width, 0U);
  for (std::size_t i = width; i-- > 0;) {
    result[i] = static_cast<std::uint8_t>((value & 255).convert_to<unsigned>());
    value >>= 8;
  }
  return result;
}

void atomic_write(const fs::path& path, const std::string& bytes) {
  fs::create_directories(path.parent_path());
  fs::path temporary = path;
  temporary += ".tmp." + std::to_string(GetCurrentProcessId()) + "." +
      std::to_string(GetTickCount64());
  HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    throw std::runtime_error("cannot create live-state transaction");
  bool written = true;
  std::size_t offset = 0;
  while (offset < bytes.size()) {
    const DWORD request = static_cast<DWORD>(std::min<std::size_t>(
        bytes.size() - offset, std::numeric_limits<DWORD>::max()));
    DWORD completed = 0;
    if (!WriteFile(file, bytes.data() + offset, request, &completed, nullptr) ||
        completed == 0U) {
      written = false;
      break;
    }
    offset += completed;
  }
  const bool flushed = written && FlushFileBuffers(file);
  CloseHandle(file);
  if (!flushed) {
    DeleteFileW(temporary.c_str());
    throw std::runtime_error("cannot durably flush live state");
  }
  if (!MoveFileExW(temporary.c_str(), path.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    throw std::runtime_error("cannot publish live state atomically");
}

struct SessionTerminalReceipt {
  boost::json::object snapshot;
  std::vector<boost::json::object> unknown_outcomes;
  bool reconnect_allowed{false};
};

SessionTerminalReceipt persist_session_before_reset(
    const fs::path& live_state, const std::string& connection_id,
    const StratumSession& session, const std::string& reason,
    bool allow_reconnect, StratumSession::Clock::time_point now = StratumSession::Clock::now()) {
  if (connection_id.empty() ||
      connection_id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") !=
          std::string::npos)
    throw FatalNetworkError("invalid session receipt identity");
  SessionTerminalReceipt receipt;
  receipt.snapshot = session.status_event("session_ended");
  receipt.unknown_outcomes = session.unknown_submission_outcomes(reason, now);
  receipt.reconnect_allowed = allow_reconnect && session.reconnect_allowed();
  auto& snapshot = receipt.snapshot;
  snapshot["connection_id"] = connection_id;
  snapshot["error_class"] = reason;
  // An operator stop with every ACK resolved is not a backend failure.
  snapshot["backend_errors"] =
      reason == "operator_graceful_stop" && receipt.unknown_outcomes.empty() ? 0U : 1U;
  snapshot["terminal_status"] = receipt.unknown_outcomes.empty()
      ? "disconnected_no_pending" : "outcomes_unknown";
  snapshot["outcomes_unknown"] = receipt.unknown_outcomes.size();
  snapshot["active_pending_submissions"] = 0U;
  snapshot["reconnect_allowed"] = receipt.reconnect_allowed;
  snapshot["resubmission_allowed"] = false;
  snapshot["ack_timeout_s"] = StratumSession::submission_ack_timeout.count();
  const fs::path archive = live_state / "session-terminals" / (connection_id + ".json");
  snapshot["terminal_receipt"] = archive.string();
  boost::json::array outcomes;
  for (auto& outcome : receipt.unknown_outcomes) {
    outcome["connection_id"] = connection_id;
    outcome["terminal_receipt"] = archive.string();
    outcomes.push_back(outcome);
  }
  snapshot["unknown_submission_outcomes"] = std::move(outcomes);
  if (fs::exists(archive)) throw FatalNetworkError("session terminal receipt already exists");
  const std::string encoded = boost::json::serialize(snapshot) + "\n";
  // Immutable receipt first; then the compact authoritative active snapshot.
  // Both writes flush and atomically publish before callers reset the session.
  atomic_write(archive, encoded);
  atomic_write(live_state / "session-active.json", encoded);
  return receipt;
}

void emit_session_terminal(SessionTerminalReceipt& receipt) {
  emit(receipt.snapshot);
  emit_all(receipt.unknown_outcomes);
}

class RangeLedger {
 public:
  explicit RangeLedger(fs::path path, std::uint64_t initial_factor_origin = 0U)
      : path_(std::move(path)), initial_factor_origin_(initial_factor_origin) {
#ifdef _WIN32
    mutex_ = CreateMutexW(nullptr, FALSE,
                          L"Local\\RiecoinNetworkRangeLedgerV1");
#else
    mutex_ = rc2_open_lock(path_);
#endif
    if (mutex_ == nullptr) throw std::runtime_error("range ledger mutex unavailable");
  }
  ~RangeLedger() { if (mutex_) CloseHandle(mutex_); }
  RangeLedger(const RangeLedger&) = delete;
  RangeLedger& operator=(const RangeLedger&) = delete;

  std::pair<std::vector<std::uint8_t>, std::uint64_t> reserve(
      std::size_t nonce_width, std::uint64_t positions) {
    const DWORD wait = WaitForSingleObject(mutex_, 10000U);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
      throw std::runtime_error("range ledger lock timeout");
    struct Unlock {
      HANDLE handle;
      ~Unlock() { ReleaseMutex(handle); }
    } unlock{mutex_};
    cpp_int nonce_counter = 0;
    std::uint64_t factor_origin = initial_factor_origin_;
    if (fs::exists(path_)) {
      const auto state = read_json(path_).as_object();
      if ((state.at("schema").as_string() != "riecoin-live-range-ledger-v1" &&
           state.at("schema").as_string() != "riecoin-live-range-ledger-v2") ||
          state.at("nonce_width").to_number<std::uint64_t>() != nonce_width)
        throw std::runtime_error("range ledger schema/nonce width mismatch");
      nonce_counter = cpp_int(std::string(state.at("next_extra_nonce2").as_string().c_str()));
      // A fresh extranonce2 creates a fresh header/target. Factors are LOCAL
      // to that target, not a second ever-growing global namespace. Preserve
      // the durable nonce counter on v1 migration, never its invalid origin.
    } else {
      std::vector<std::uint8_t> seed(nonce_width, 0U);
#ifdef _WIN32
      if (BCryptGenRandom(nullptr, seed.data(), static_cast<ULONG>(seed.size()),
                          BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
#else
      if(seed.size()>static_cast<std::size_t>(std::numeric_limits<int>::max())||
         RAND_bytes(seed.data(),static_cast<int>(seed.size()))!=1)
#endif
        throw std::runtime_error("secure nonce seed unavailable");
      seed[0] &= 0x7fU;  // Reserve at least half the namespace for monotonic use.
      for (const auto byte : seed) { nonce_counter <<= 8; nonce_counter += byte; }
    }
    const cpp_int modulus = cpp_int(1) << (8U * nonce_width);
    if (nonce_counter < 0 || nonce_counter >= modulus)
      throw std::runtime_error("extraNonce2 namespace exhausted");
    if (factor_origin > std::numeric_limits<std::uint64_t>::max() - positions)
      throw std::runtime_error("factor namespace exhausted");
    const auto nonce = counter_bytes(nonce_counter, nonce_width);
    const cpp_int next_nonce = nonce_counter + 1;
    boost::json::object next{{"schema", "riecoin-live-range-ledger-v2"},
                             {"nonce_width", nonce_width},
                             {"next_extra_nonce2", next_nonce.str()},
                             {"next_factor_origin", initial_factor_origin_},
                             {"factor_scope", "unique_extra_nonce2_target"},
                             {"last_reserved_positions", positions}};
    atomic_write(path_, boost::json::serialize(next) + "\n");
    return {nonce, factor_origin};
  }

 private:
  fs::path path_;
  std::uint64_t initial_factor_origin_{0U};
  HANDLE mutex_{nullptr};
};

class E2eWindow {
 public:
  std::optional<boost::json::object> add(
      const boost::json::object& batch,
      const boost::json::object& protocol_status) {
    const auto bits = batch.at("target_bits").to_number<std::uint64_t>();
    if (target_bits_ != 0U && target_bits_ != bits) reset();
    target_bits_ = bits;
    const double wall = batch.at("batch_wall_s").to_number<double>();
    const auto entered = batch.at("q0_entered").to_number<std::uint64_t>();
    const auto passed = batch.at("q0_passed").to_number<std::uint64_t>();
    const double component =
        batch.at("component_q0_candidates_s").to_number<double>();
    wall_seconds_ += wall;
    positions_ += batch.at("positions").to_number<std::uint64_t>();
    q0_entered_ += entered;
    q0_passed_ += passed;
    exact_results_ += batch.at("exact_results").to_number<std::uint64_t>();
    if (component > 0.0) component_seconds_ += static_cast<double>(entered) / component;
    ++batches_;
    if (wall_seconds_ < 30.0) return {};

    const double e2e_c_s = wall_seconds_ > 0.0
        ? static_cast<double>(q0_entered_) / wall_seconds_ : 0.0;
    boost::json::object summary{
        {"schema", "riecoin-network-summary-v1"},
        {"measurement_layer", "completed_stage_wall_pre_submit"},
        {"rate_scope", "completed_stage_wall_excludes_connection_interruptions_and_acks"},
        {"phase", "network_summary"}, {"target_bits", target_bits_},
        {"e2e_c_s", e2e_c_s},
        {"component_q0_candidates_s", component_seconds_ > 0.0
            ? boost::json::value(static_cast<double>(q0_entered_) / component_seconds_)
            : boost::json::value(nullptr)},
        {"q0_entered", q0_entered_}, {"q0_passed", q0_passed_},
        {"positions", positions_}, {"exact_results", exact_results_},
        {"accepted", protocol_status.at("accepted")},
        {"rejected", protocol_status.at("rejected")},
        {"stale", protocol_status.at("stale")},
        {"errors", protocol_status.at("errors")},
        {"window", boost::json::object{{"measured_s", wall_seconds_},
                                        {"batches", batches_}}},
        {"conservation", boost::json::object{
            {"range_positions", positions_}, {"q0_entered", q0_entered_},
            {"q0_passed", q0_passed_}, {"validated_results", exact_results_},
            {"pass", true}}},
        {"terminal_status", "pass"}};
    if (q0_passed_ > 0U) {
      const double measured_r = static_cast<double>(q0_entered_) /
                                static_cast<double>(q0_passed_);
      summary["r"] = measured_r;
      summary["r_defined"] = true;
      summary["b_d"] = 86400.0 * e2e_c_s / std::pow(measured_r, 7.0);
    } else {
      summary["r"] = nullptr;
      summary["r_defined"] = false;
      summary["b_d"] = nullptr;
    }
    reset();
    return summary;
  }

 private:
  void reset() {
    target_bits_ = 0U;
    wall_seconds_ = 0.0;
    component_seconds_ = 0.0;
    positions_ = q0_entered_ = q0_passed_ = exact_results_ = batches_ = 0U;
  }
  std::uint64_t target_bits_{0};
  std::uint64_t positions_{0};
  std::uint64_t q0_entered_{0};
  std::uint64_t q0_passed_{0};
  std::uint64_t exact_results_{0};
  std::uint64_t batches_{0};
  double wall_seconds_{0.0};
  double component_seconds_{0.0};
};

bool stage_supports_network_batch(const fs::path& stage) {
  if (stage.empty() || !fs::is_regular_file(stage)) return false;
  // Runtime DLLs are deployed beside the stage; the launcher supplies only bundle paths.
#ifdef _WIN32
  const std::string command = '"' + stage.string() + "\" --help 2>&1";
#else
  // Quote a POSIX shell argument, including apostrophes; no user string is code.
  std::string command="'";
  for(char c:stage.string()) command += c=='\'' ? "'\"'\"'" : std::string(1,c);
  command += "' --help 2>&1";
#endif
  FILE* pipe = _popen(command.c_str(), "r");
  if (pipe == nullptr) return false;
  std::string output;
  char buffer[512];
  while (fgets(buffer, sizeof(buffer), pipe)) {
    output += buffer;
    if (output.size() > 64U * 1024U) break;
  }
  const int exit_code = _pclose(pipe);
  return exit_code == 0 && output.find("--factor-origin") != std::string::npos &&
         output.find("--network-batch") != std::string::npos;
}

void publish_dispatch(const Options& options, const PoolConfig& config,
                      const WorkAssignment& work) {
  boost::json::object dispatch{
      {"schema", "riecoin-live-stage-dispatch-v1"},
      {"phase", "work_dispatched"}, {"work_id", work.work_id},
      {"template_id", work.template_id}, {"height", work.height},
      {"pool_job_id", work.pool_job_id},
      {"extra_nonce2_hex", work.extra_nonce2_hex},
      {"ntime_submit_hex", work.ntime_submit_hex},
      {"generation", work.generation}, {"clean_epoch", work.clean_epoch},
      {"pattern", work.pattern}, {"target_hex", work.target_hex},
      {"target_bits", work.target_bits}, {"factor_origin", work.factor_origin},
      {"target_offset_bits", work.target_offset_bits},
      {"primorial_number", work.primorial_number},
      {"positions", work.positions},
      {"gpu_uuid", config.gpu_uuid}, {"gpu_pci", config.gpu_pci},
      {"exactness", "waiting"}, {"terminal_status", "running"}};
  const fs::path path = options.live_state / "dispatch" /
                        fs::path(work.work_id + ".json");
  atomic_write(path, boost::json::serialize(dispatch) + "\n");
  emit(std::move(dispatch));
}

void start_next_batch(StratumSession& session, RangeLedger& ledger,
                       StageBridge& stage, const Options& options,
                       const PoolConfig& config, NetworkCanary& canary) {
  if (!canary.allows_stage_start())
    throw FatalNetworkError("canary_stage_limit_already_reached");
  std::uint64_t reserved_positions = options.positions;
  if (options.production_session_seconds != 0U) {
    if (options.production_max_batches >
        std::numeric_limits<std::uint64_t>::max() / reserved_positions)
      throw std::runtime_error("production range reservation overflow");
    reserved_positions *= options.production_max_batches;
  }
  auto reservation = ledger.reserve(session.extra_nonce2_length(),
                                    reserved_positions);
  auto work = session.allocate_work(reservation.first,
                                          reservation.second,
                                          options.positions);
  if (reserved_positions > std::numeric_limits<std::uint64_t>::max() -
                               work.factor_origin)
    throw std::runtime_error("production factor reservation overflow");
  work.primorial_number = riecoin::network::select_consensus_primorial(
      work, options.primorial_number, options.primorial_offset,
      work.factor_origin + reserved_positions);
  riecoin::network::require_consensus_factor_window(work, work.primorial_number,
      options.primorial_offset, work.factor_origin + reserved_positions);
  publish_dispatch(options, config, work);
  canary.started(work.work_id);
  stage.start(work);
  emit({{"schema", riecoin::network::kEventSchema}, {"phase", "stage_started"},
        {"work_id", work.work_id}, {"template_id", work.template_id},
        {"factor_origin", work.factor_origin}, {"positions", work.positions},
        {"accepted", 0}, {"rejected", 0}, {"stale", 0}, {"errors", 0},
        {"terminal_status", "running"}});
}

void handle_dispatch(SOCKET socket, Dispatch dispatch, StratumSession& session,
                     RangeLedger& ledger, StageBridge& stage,
                      const Options& options, const PoolConfig& config,
                      bool& initial_authorize_attempted,
                      bool& ever_authorized, NetworkCanary& canary,
                      bool allow_new_work = true) {
  const bool submission_guard_tripped = std::any_of(
      dispatch.events.begin(), dispatch.events.end(), [](const auto& event) {
        const auto* suspended = event.if_contains("submissions_suspended");
        return suspended && suspended->is_bool() && suspended->as_bool();
      });
  emit_all(dispatch.events);
  for (const auto& outbound : dispatch.outbound) {
    if (outbound.purpose == "authorize") {
      if (initial_authorize_attempted && !ever_authorized)
        throw FatalNetworkError("authorize retry blocked before first success");
      initial_authorize_attempted = true;
    }
    if (!send_all(socket, outbound)) throw std::runtime_error("pool send failed");
  }
  if (session.authorized()) ever_authorized = true;
  if (session.fatal())
    throw FatalNetworkError(submission_guard_tripped
        ? "pool rejected share; submission circuit opened"
        : "pool authorization/protocol failure");
  if (canary.enabled() &&
      session.status_event("protocol_status").at("errors").to_number<std::uint64_t>() != 0U)
    throw FatalNetworkError("canary_protocol_or_submission_error");
  if (dispatch.invalidate_current_work)
    canary.invalidate_queued(
        session.status_event("protocol_status").at("clean_epoch").to_number<std::uint64_t>(),
        [](const boost::json::object& receipt) { emit(receipt); });
  if (!allow_new_work) {
    // A clean notify still invalidates computation, never its in-flight ACKs.
    if (dispatch.invalidate_current_work && stage.running())
      if (auto cancelled = stage.cancel("pool_work_invalidated_during_drain"))
        emit(std::move(*cancelled));
    return;
  }
  switch (stage_dispatch_action(dispatch, session.authorized(),
                                session.has_template(), stage.running(),
                                canary.allows_stage_start())) {
    case StageDispatchAction::start:
      start_next_batch(session, ledger, stage, options, config, canary);
      break;
    case StageDispatchAction::replace: {
      for (auto& progress : stage.drain_progress_events()) emit(std::move(progress));
      const auto cancelled = stage.cancel("pool_work_invalidated", canary.enabled());
      if (!cancelled || stage.running())
        throw std::runtime_error("stage remained active after invalidation");
      emit(*cancelled);  // Durable evidence precedes a fresh nonce reservation.
      canary.stage_invalidated(*cancelled);
      start_next_batch(session, ledger, stage, options, config, canary);
      break;
    }
    case StageDispatchAction::none:
      break;
  }
}

int fixture_stage(int argc, char** argv) {
  std::map<std::string, std::string> values;
  bool network_batch = false;
  for (int i = 2; i < argc; ++i) {
    const std::string key(argv[i]);
    if (key == "--network-batch") { network_batch = true; continue; }
    if (++i >= argc) return 2;
    values[key] = argv[i];
  }
  const auto required = [&](const char* key) -> const std::string& {
    const auto found = values.find(key);
    if (found == values.end()) throw std::runtime_error("fixture stage argument missing");
    return found->second;
  };
  const auto& received_uuid = required("--expect-uuid");
  const auto& received_pci = required("--expect-pci");
  if ((values.count("--fixture-expected-uuid") != 0U &&
       received_uuid != required("--fixture-expected-uuid")) ||
      (values.count("--fixture-expected-pci") != 0U &&
       received_pci != required("--fixture-expected-pci")))
    throw std::runtime_error("fixture GPU identity argument mismatch");
  const bool production_fixture = values.count("--production-session-seconds") != 0U;
  if (!network_batch && !production_fixture)
    throw std::runtime_error("fixture requires a bounded stage mode");
  const auto factor = parse_u64(required("--factor-origin"), "fixture factor");
  const auto factor_max = parse_u64(required("--factor-max"), "fixture factor max");
  const auto positions = parse_u64(required("--candidates"), "fixture positions");
  const auto primorial_number = parse_u64(required("--primorial-number"), "fixture primorial");
  const auto primorial_offset = parse_u64(required("--primorial-offset"), "fixture offset");
  const auto difficulty_offset = parse_u64(required("--difficulty-offset"), "fixture difficulty");
  std::uint32_t fixture_target_bits = 0U;
  for (const std::uint32_t bits : {1154U, 2565U, 3326U, 4096U})
    if (required("--target-hex") == power_of_two_target(bits))
      fixture_target_bits = bits;
  const bool high_width_fixture = fixture_target_bits != 0U;
  if (factor_max != factor + positions || positions != 1U ||
      primorial_number != 8U || primorial_offset != 5639U ||
      difficulty_offset != 0U ||
      (!high_width_fixture && required("--target-hex") != "3039"))
    throw std::runtime_error("fixture geometry mismatch");
  if (!high_width_fixture && factor != 0U)
    throw std::runtime_error("exact fixture factor mismatch");
  const auto mode_it = values.find("--fixture-mode");
  const std::string mode = mode_it == values.end() ? "" : mode_it->second;
  const auto publish_ready = [&]() {
    const auto ready = values.find("--fixture-ready");
    if (ready != values.end())
      atomic_write(ready->second, boost::json::serialize(boost::json::object{
          {"pid", static_cast<std::uint64_t>(GetCurrentProcessId())}}) + "\n");
  };
  if (mode == "crash") {
    publish_ready();
    return 17;
  }
  if (mode == "wait" || mode == "guard_failure_wait" || mode == "journal_error_wait") {
    std::cout << "phase=fixture_guard mismatches=" << (mode == "guard_failure_wait" ? 1 : 0)
              << " terminal=" << (mode == "guard_failure_wait" ? "FAIL" : "PASS") << std::endl;
    if (mode == "journal_error_wait")
      atomic_write(required("--results-jsonl"), boost::json::serialize(boost::json::object{
          {"work_id", required("--work-id")}, {"template_id", required("--template-id")},
          {"schema", "riecoin-terminal-v1"}, {"terminal_status", "error"}, {"errors", 1U}}) + "\n");
    publish_ready();
    Sleep(5000U);  // Closed child fixture: the owning test cancels it after ready.
    return 18;
  }
  const std::string nonce = riecoin::network::make_nonce_v1_hex(8U, 0U, 5639U, 0U);
  boost::json::object result{
      {"schema", "riecoin-exact-result-v1"},
      {"event", "exact_constellation"}, {"coin", "riecoin"},
      {"work_id", required("--work-id")},
      {"template_id", required("--template-id")},
      {"gpu_identity_sha256", required("--gpu-identity-sha256")},
      {"runtime_sha256", required("--runtime-sha256")},
      {"factor", "0"}, {"nonce_v1_uint256_hex", nonce},
      {"candidate_hex", "941771"}, {"pattern", 0},
      {"primorial_number", 8}, {"primorial_offset", "5639"},
      {"target_hex", "3039"}, {"prime_count", 5},
      {"proof_state", "riecoin_v1_min5_exact_32_rounds"},
      {"terminal_status", "proof_complete"},
      {"submission_status", "not_attempted"},
      {"accepted", false}, {"rejected", false}, {"stale", false}};
  if (mode == "stream_wait" || mode == "stream_crash") {
    atomic_write(required("--results-jsonl"), boost::json::serialize(result) + "\n");
    std::cout << "phase=q0_measure_progress elapsed_s=1 positions=1 q0_entries=1 "
                 "q0_passes_total=1 q0_candidates_per_s=1 q0_positions_per_s=1 "
                 "q0_prp_per_s=1 tuple_counts=1,1,1,1,1,1,0,0 "
                 "exact_results_journaled=1 factor_origin_begin=0 factor_origin_next=1"
              << std::endl;
    publish_ready();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    const auto release = values.find("--fixture-release");
    while (std::chrono::steady_clock::now() < deadline &&
           (release == values.end() || !fs::exists(release->second))) Sleep(5U);
    return mode == "stream_crash" ? 17 : 18;
  }
  boost::json::object terminal{
      {"schema", "riecoin-terminal-v1"}, {"event", "network_batch_terminal"},
      {"coin", "riecoin"}, {"work_id", required("--work-id")},
      {"template_id", required("--template-id")},
      {"gpu_identity_sha256", required("--gpu-identity-sha256")},
      {"runtime_sha256", required("--runtime-sha256")},
      {"proof_state", "exact_pass"}, {"terminal_status", "completed"},
      {"submission_status", "not_attempted"},
      {"accepted", 0}, {"rejected", 0}, {"stale", 0}, {"errors", 0},
      {"interesting_results", high_width_fixture ? 0 : 1},
      {"results_journaled", high_width_fixture ? 0 : 1},
      {"pattern", 0}, {"primorial_number", 8},
      {"primorial_offset", "5639"},
      {"target_hex", required("--target-hex")}};
  const std::string journal = high_width_fixture
      ? boost::json::serialize(terminal) + "\n"
      : boost::json::serialize(result) + "\n" +
        boost::json::serialize(terminal) + "\n";
  atomic_write(required("--results-jsonl"), journal);
  boost::json::object exactness{
      {"sieve_mismatch_words", 0}, {"q0_mismatches", 0},
      {"dynamic_bit_parity_mismatches", 0},
      {"dynamic_bit_prime_false_negatives", 0},
      {"replay_mismatch_words", 0}, {"replay_verdict_mismatches", 0},
      {"nonce_mismatches", 0}, {"prime_false_negatives", 0},
      {"drops", 0}, {"duplicates", 0}};
  boost::json::object geometry{
      {"target_bits", high_width_fixture ? fixture_target_bits : 14}, {"pattern", 0},
      {"primorial_number", 8}, {"primorial_offset", "5639"},
      {"factor_origin_begin", factor}, {"factor_origin_end", factor + positions},
      {"positions", 1}, {"batch_positions", 1}, {"batches", 1}};
  boost::json::object rates{
      {"positions_s", 1.0},
      {"q0_candidates_s", high_width_fixture ? 0.0 : 1.0},
      {"prp_s_secondary", high_width_fixture ? 0.0 : 1.0},
      {"prp_per_candidate", 1.0},
      {"r_emp", high_width_fixture ? 0.0 : 1.0},
      {"r_emp_defined", !high_width_fixture}};
  boost::json::object counts{
      {"survivors", high_width_fixture ? 0 : 1},
      {"q0_entries", high_width_fixture ? 0 : 1},
      {"q0_passed", high_width_fixture ? 0 : 1},
      {"tuple_counts", boost::json::array{1, 1, 1, 1, 1, 1, 0, 0}},
      {"proofs", high_width_fixture ? 0 : 1},
      {"accepted", 0}, {"rejected", 0}, {"stale", 0}, {"errors", 0}};
  boost::json::object summary{
      {"schema", "riecoin-q0-benchmark-v1"},
      {"work_id", required("--work-id")},
      {"template_id", required("--template-id")},
      {"gpu", boost::json::object{{"uuid", received_uuid},
                                   {"pci", received_pci},
                                   {"runtime_sha256", required("--runtime-sha256")}}},
      {"geometry", std::move(geometry)}, {"rates", std::move(rates)},
      {"counts", std::move(counts)}, {"exactness", std::move(exactness)},
      {"window", boost::json::object{{"warmup_s", 0.0}, {"measured_s", 1.0}}},
      {"terminal_status", "pass"}};
  atomic_write(required("--q0-summary-json"), boost::json::serialize(summary) + "\n");
  std::cout << "phase=network_batch_terminal q0_candidates_per_s=1 "
               "q0_positions_per_s=1 proofs=1 exactness=pass\n";
  publish_ready();
  return 0;
}

std::uint32_t stage_identity_commandline_self_tests(const StageConfig& base_config,
    const WorkAssignment& base_work, const fs::path& fixture_root) {
  std::uint32_t checks = 0U;
  const auto check = [&checks](bool condition, const char* name) {
    if (!condition) throw std::runtime_error(std::string("stage identity fixture: ") + name);
    ++checks;
  };
  struct Identity { const char* name; const char* uuid; const char* pci; };
  const std::array<Identity, 2> identities{{
      {"fixture-a", "GPU-11111111-1111-4111-8111-111111111111", "00000000:03:00.0"},
      {"fixture-b", "GPU-22222222-2222-4222-8222-222222222222", "00000000:04:00.0"}}};
  for (std::size_t index = 0U; index < identities.size(); ++index) {
    const auto& expected = identities[index];
    const auto& other = identities[1U - index];
    for (unsigned mutation = 0U; mutation < 3U; ++mutation) {
      StageConfig config = base_config;
      config.gpu_uuid = mutation == 2U ? other.uuid : expected.uuid;
      config.gpu_pci = mutation == 1U ? other.pci : expected.pci;
      // The independent expectations use separate fixture-only switches.
      // --expect-uuid/--expect-pci must arrive through the real bridge command.
      config.prefix_arguments = {"--fixture-stage",
          "--fixture-expected-uuid", expected.uuid,
          "--fixture-expected-pci", expected.pci};
      WorkAssignment work = base_work;
      work.work_id = std::string("identity-commandline-") + expected.name + "-" +
                     std::to_string(mutation);
      StageBridge child(config);
      std::optional<riecoin::network::StageOutcome> outcome;
      bool blocked = false;
      try {
        child.start(work);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!outcome && std::chrono::steady_clock::now() < deadline) {
          outcome = child.poll();
          if (!outcome) Sleep(5U);
        }
      } catch (const std::exception&) { blocked = true; }
      const auto run = fixture_root / "runs" / work.work_id;
      if (mutation == 0U) {
        check(!blocked && outcome && outcome->shares.size() == 1U,
              "real child command accepts the complete UUID/PCI pair");
        const auto summary = read_json(run / "q0-summary.json");
        const auto& gpu = summary.as_object().at("gpu").as_object();
        check(gpu.at("uuid").as_string() == expected.uuid &&
              gpu.at("pci").as_string() == expected.pci,
              "received command-line identity survives strict summary validation");
      } else {
        check(blocked && !outcome, "crossed UUID or PCI fails closed");
        std::ifstream log(run / "stage.log");
        std::ostringstream text;
        text << log.rdbuf();
        check(text.str().find("fixture GPU identity argument mismatch") != std::string::npos &&
              !fs::exists(run / "results.jsonl") && !fs::exists(run / "q0-summary.json"),
              "identity mismatch fails before any proof or summary is produced");
      }
    }
  }
  return checks;
}

std::uint32_t ack_deadline_self_tests(const fs::path& fixture_root,
                                      const boost::json::object& notify) {
  using Clock = StratumSession::Clock;
  const Clock::time_point now{std::chrono::seconds(1000)};
  std::uint32_t checks = 0U;
  const auto check = [&](bool pass, const char* name) {
    if (!pass) throw std::runtime_error(std::string("ACK deadline fixture failed: ") + name);
    ++checks;
  };
  const auto ready = [&]() {
    auto session = std::make_unique<StratumSession>("ack-fixture", "fixture-only", 0U);
    (void)session->start();
    (void)session->ingest(
        R"({"id":0,"result":[[["mining.notify","00"]],"a1b2",2],"error":null})", now);
    (void)session->ingest(R"({"id":1,"result":true,"error":null})", now);
    (void)session->ingest(boost::json::serialize(notify), now);
    return session;
  };
  const auto work_for = [](StratumSession& session) {
    auto work = session.allocate_work({0U, 1U}, 0U, 65536U);
    work.primorial_number = 8U;
    return work;
  };
  const auto send = [](StratumSession& session, const WorkAssignment& work,
                       std::uint64_t factor, Clock::time_point time) {
    return session.submit(work, riecoin::network::make_nonce_v1_hex(8U, factor, 5639U, 0U),
                          5U, time);
  };
  {
    auto session = ready();
    check(session->reconnect_allowed() &&
          !session->submissions_expired(now + std::chrono::hours(1)), "zero pending can reconnect");
    const auto work = work_for(*session);
    (void)send(*session, work, 0U, now);
    check(!session->reconnect_allowed(), "pending prohibits reconnect");
    auto refresh = notify;
    refresh.at("params").as_array()[8] = false;
    (void)session->ingest(boost::json::serialize(refresh), now + std::chrono::seconds(29));
    check(!session->submissions_expired(now + std::chrono::seconds(30) - std::chrono::nanoseconds(1)) &&
          session->submissions_expired(now + std::chrono::seconds(30)), "notify cannot renew ACK deadline");
    const auto timed_out_notify = session->ingest(boost::json::serialize(refresh),
                                                 now + std::chrono::seconds(30));
    check(session->fatal() && timed_out_notify.events.at(0).at("error_class").as_string() ==
          "submission_ack_deadline_exceeded" && session->pending_submissions() == 1U,
          "notify at deadline exposes timeout without erasing ID");
    const auto unknown = session->unknown_submission_outcomes("ACK timeout", now + std::chrono::seconds(30));
    check(unknown.size() == 1U && unknown[0].at("request_id").to_number<unsigned>() == 2U &&
          unknown[0].at("work_id").as_string() == work.work_id &&
          unknown[0].at("accepted").to_number<unsigned>() == 0U &&
          unknown[0].at("rejected").to_number<unsigned>() == 0U &&
          unknown[0].at("stale").to_number<unsigned>() == 0U &&
          unknown[0].at("ack_deadline_expired").as_bool(), "unknown does not invent reject or stale");
  }
  {
    auto session = ready();
    const auto work = work_for(*session);
    (void)send(*session, work, 0U, now);
    (void)session->ingest(R"({"id":2,"result":true,"error":null})",
                          now + std::chrono::seconds(30) - std::chrono::nanoseconds(1));
    check(!session->fatal() && session->reconnect_allowed() &&
          session->status_event("fixture").at("accepted").to_number<unsigned>() == 1U,
          "ACK immediately before deadline is accepted");
  }
  {
    auto session = ready();
    const auto work = work_for(*session);
    (void)send(*session, work, 0U, now);
    (void)session->ingest(R"({"id":2,"result":true,"error":null})", now + std::chrono::seconds(30));
    check(session->fatal() && session->pending_submissions() == 1U &&
          session->status_event("fixture").at("accepted").to_number<unsigned>() == 0U,
          "ACK exactly at exclusive deadline remains unknown");
  }
  {
    auto session = ready();
    const auto work = work_for(*session);
    (void)send(*session, work, 0U, now);
    (void)send(*session, work, 1U, now + std::chrono::seconds(20));
    (void)session->ingest(R"({"id":2,"result":true,"error":null})", now + std::chrono::seconds(29));
    check(!session->submissions_expired(now + std::chrono::seconds(49)) &&
          session->submissions_expired(now + std::chrono::seconds(50)),
          "each share owns its deadline, independent of other ACKs");
    const auto blocked = send(*session, work, 2U, now + std::chrono::seconds(50));
    check(blocked.outbound.empty() && session->pending_submissions() == 1U &&
          session->status_event("fixture").at("submitted").to_number<unsigned>() == 2U,
          "expired pending prevents another burst submission");
  }
  const fs::path state = fixture_root / "ack-terminal-fixture";
  {
    auto session = ready();
    const auto work = work_for(*session);
    (void)send(*session, work, 0U, now);
    (void)send(*session, work, 1U, now);
    (void)send(*session, work, 2U, now);
    (void)session->ingest(R"({"id":2,"result":true,"error":null})", now + std::chrono::seconds(1));
    (void)session->ingest(R"({"id":3,"result":false,"error":[21,"Job not found",null]})",
                          now + std::chrono::seconds(2));
    const auto receipt = persist_session_before_reset(state, "transport-pending", *session,
        "pool receive failed", true, now + std::chrono::seconds(3));
    const auto active = read_json(state / "session-active.json").as_object();
    check(!receipt.reconnect_allowed && receipt.unknown_outcomes.size() == 1U &&
          session->pending_submissions() == 1U &&
          active.at("accepted").to_number<unsigned>() == 1U &&
          active.at("stale").to_number<unsigned>() == 1U &&
          active.at("rejected").to_number<unsigned>() == 0U &&
          active.at("errors").to_number<unsigned>() == 0U &&
          active.at("pending_submissions").to_number<unsigned>() == 1U &&
          active.at("active_pending_submissions").to_number<unsigned>() == 0U,
          "durable active snapshot exists before destroying session with counters intact");
    check(receipt.unknown_outcomes[0].at("request_id").to_number<unsigned>() == 4U &&
          receipt.unknown_outcomes[0].at("work_id").as_string() == work.work_id &&
          !receipt.unknown_outcomes[0].at("ack_deadline_expired").as_bool() &&
          durable_protocol_event(receipt.unknown_outcomes[0]),
          "transport failure journals each outstanding request as unknown");
    session.reset();
    const auto archived = read_json(state / "session-terminals" / "transport-pending.json").as_object();
    check(archived.at("outcomes_unknown").to_number<unsigned>() == 1U &&
          archived.at("submitted").to_number<unsigned>() == 3U,
          "reset cannot erase unanswered outcome receipt");
  }
  {
    auto session = ready();
    const auto work = work_for(*session);
    (void)send(*session, work, 0U, now);
    (void)session->ingest(R"({"id":2,"result":true,"error":null})", now + std::chrono::seconds(1));
    const auto receipt = persist_session_before_reset(state, "transport-drained", *session,
        "pool connection closed", true, now + std::chrono::seconds(2));
    check(receipt.reconnect_allowed && receipt.unknown_outcomes.empty() &&
          receipt.snapshot.at("accepted").to_number<unsigned>() == 1U,
          "zero-pending reconnect preserves old accepted count");
    check(receipt.snapshot.at("backend_errors").to_number<unsigned>() == 1U,
          "unexpected transport closure remains a backend error");
    const auto graceful = persist_session_before_reset(state, "operator-drained", *session,
        "operator_graceful_stop", false, now + std::chrono::seconds(2));
    check(graceful.snapshot.at("backend_errors").to_number<unsigned>() == 0U &&
          graceful.snapshot.at("accepted").to_number<unsigned>() == 1U &&
          !graceful.reconnect_allowed && graceful.unknown_outcomes.empty(),
          "intentional completed drain preserves counters without inventing an error");
    session.reset();
    auto replacement = ready();
    check(replacement->reconnect_allowed() &&
          read_json(state / "session-active.json").as_object().at("accepted").to_number<unsigned>() == 1U &&
          read_json(state / "session-terminals" / "transport-pending.json").as_object()
              .at("outcomes_unknown").to_number<unsigned>() == 1U,
          "new session does not overwrite prior unknown archive");
  }
  {
    auto session = ready();
    const auto work = work_for(*session);
    (void)send(*session, work, 0U, now);
    const fs::path blocked_path = fixture_root / "not-a-state-directory";
    atomic_write(blocked_path, "fixture\n");
    bool blocked = false;
    try {
      (void)persist_session_before_reset(blocked_path, "write-failure", *session,
          "pool connection closed", true, now);
    } catch (const std::exception&) { blocked = true; }
    check(blocked && session->pending_submissions() == 1U && !session->reconnect_allowed(),
          "persistence failure cannot authorize reset/reconnect");
  }
  return checks;
}

std::uint32_t canary_self_tests() {
  std::uint32_t checks = 0U;
  const auto check = [&](bool pass, const char* name) {
    if (!pass) throw std::runtime_error(std::string("canary fixture failed: ") + name);
    ++checks;
  };
  {
    Options options;
    options.positions = 524288U;
    options.production_session_seconds = 30U;
    options.production_max_batches = 16384U;
    options.live_stage_limit = 1U;
    PoolConfig config;
    config.gpu_uuid = "GPU-fixture-3090";
    const std::string sha(64U, 'a');
    const boost::json::object rule{{"gpu_uuid", "GPU-fixture-3090"},
        {"positions", 524288U}, {"measured_seconds", 30U}, {"max_batches", 65536U}};
    check(canary_reserved_batches(options, config, sha) == 16384U,
          "absent budget preserves explicit CLI");
    config.canary_reservations[sha] = rule;
    check(canary_reserved_batches(options, config, sha) == 65536U &&
          canary_reserved_batches(options, config, sha) * options.positions == 34359738368ULL,
          "explicit larger reservation keeps 64 bit whole window");
    check(canary_reserved_batches(options, config, std::string(64U, 'b')) == 16384U,
          "other executable does not inherit reservation");
    config.gpu_uuid = "GPU-fixture-3060";
    check(canary_reserved_batches(options, config, sha) == 16384U,
          "other GPU does not inherit reservation");
    config.gpu_uuid = "GPU-fixture-3090";
    options.live_stage_limit = 0U;
    check(canary_reserved_batches(options, config, sha) == 16384U,
          "continuous Silver retains exact CLI budget");
    options.live_stage_limit = 1U;
    options.production_session_seconds = 0U;
    check(canary_reserved_batches(options, config, sha) == 16384U,
          "single batch retains exact CLI budget");
    options.production_session_seconds = 30U;
    const auto rejected = [&](const char* key, boost::json::value value) {
      auto changed = rule;
      changed[key] = std::move(value);
      config.canary_reservations[sha] = std::move(changed);
      bool blocked = false;
      try { (void)canary_reserved_batches(options, config, sha); }
      catch (const std::exception&) { blocked = true; }
      check(blocked, "malformed or unbound reservation rejected");
    };
    rejected("positions", 65536U);
    rejected("measured_seconds", 31U);
    rejected("max_batches", 0U);
    rejected("max_batches", 17U);
    rejected("max_batches", -16);
    rejected("max_batches", 65536.5);
    rejected("max_batches", "65536");
    rejected("max_batches", std::numeric_limits<std::uint64_t>::max() - 15U);
    options.factor_origin = std::numeric_limits<std::uint64_t>::max() - 524288U;
    rejected("max_batches", 65536U);
  }
  const auto now = NetworkCanary::Clock::now();
  std::vector<std::uint8_t> coinbase(50U, 0U);
  coinbase[42] = 3U; coinbase[43] = 0x34U; coinbase[44] = 0x12U; coinbase[45] = 1U;
  boost::json::object notify{{"id", nullptr}, {"method", "mining.notify"},
      {"params", boost::json::array{"canary-fixture", std::string(64U, '0'),
          riecoin::network::hex_encode(coinbase), "", boost::json::array{},
          "20000000", "00035b00", "0000000068ad0000", true, 1,
          boost::json::array{boost::json::array{0, 2, 4, 2, 4, 6, 2}}}}};
  const auto new_session = [&]() {
    auto session = std::make_unique<StratumSession>("canary-fixture", "fixture-only", 0U);
    (void)session->start();
    if (session->pending_submissions() != 0U)
      throw std::runtime_error("subscribe counted as pending share");
    (void)session->ingest(
        R"({"id":0,"result":[[["mining.notify","00"]],"a1b2",2],"error":null})");
    if (session->pending_submissions() != 0U)
      throw std::runtime_error("authorize counted as pending share");
    (void)session->ingest(R"({"id":1,"result":true,"error":null})");
    (void)session->ingest(boost::json::serialize(notify));
    return session;
  };
  const auto outcome_for = [](const WorkAssignment& work, unsigned proofs) {
    riecoin::network::StageOutcome outcome;
    outcome.work = work;
    for (unsigned i = 0; i < proofs; ++i)
      outcome.shares.push_back({riecoin::network::make_nonce_v1_hex(
          8U, work.factor_origin + i, 5639U, 0U), 5U});
    outcome.terminal_event = {{"phase", "stage_complete"}, {"work_id", work.work_id},
        {"terminal_status", "completed"}, {"exactness", "pass"},
        {"proofs", proofs}, {"exact_results", proofs}, {"q0_entered", 1000U},
        {"conservation", boost::json::object{{"pass", true}}}};
    return outcome;
  };
  const auto cancellation_for = [](const WorkAssignment& work, double wall_s) {
    return boost::json::object{{"phase", "work_cancelled"}, {"work_id", work.work_id},
        {"reason", "pool_work_invalidated"}, {"terminal_status", "interrupted"},
        {"stop_confirmed", true}, {"retry_safe", true}, {"failure_evidence_checked", true},
        {"stage_wall_s", wall_s}};
  };
  const auto finish_stage = [&](NetworkCanary& canary, StratumSession& session,
                                 unsigned proofs, std::uint8_t nonce = 1U) {
    auto work = session.allocate_work({0U, nonce}, 0U, 65536U);
    work.primorial_number = 8U;
    canary.started(work.work_id);
    canary.stage_completed(outcome_for(work, proofs), now);
    return work;
  };
  const auto status = [](const StratumSession& session) {
    return session.status_event("fixture_status");
  };
  const auto limit_option = [](const std::string& limit) {
    std::vector<std::string> values{"fixture", "--live", "--live-stage-limit", limit};
    std::vector<char*> argv;
    for (auto& value : values) argv.push_back(value.data());
    return parse_options(static_cast<int>(argv.size()), argv.data()).live_stage_limit;
  };
  check(limit_option("0") == 0U && limit_option("1") == 1U && limit_option("2") == 2U,
        "CLI limit semantics");
  bool negative_blocked = false;
  try { (void)limit_option("-1"); } catch (const std::exception&) { negative_blocked = true; }
  check(negative_blocked, "negative limit rejected");
  NetworkCanary continuous(0U, now);
  check(continuous.allows_stage_start() && !continuous.poll({}, now), "continuous mode unchanged");
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    const auto work = finish_stage(canary, *session, 2U);
    check(!canary.allows_stage_start() && !canary.poll(status(*session), now) &&
          canary.queued_submissions() == 2U, "local queue prevents premature completion");
    auto first = canary.next_submission(*session);
    check(first && first->outbound.size() == 1U && session->pending_submissions() == 1U &&
          canary.queued_submissions() == 1U && !canary.next_submission(*session),
          "at most one submission before first ACK");
    auto refresh = notify;
    refresh.at("params").as_array()[8] = false;
    const auto dispatch = session->ingest(boost::json::serialize(refresh));
    check(stage_dispatch_action(dispatch, true, true, false,
          canary.allows_stage_start()) == StageDispatchAction::none,
          "non-clean notify cannot restart during drain");
    check(!canary.poll(status(*session), now + std::chrono::seconds(20)), "pending ACK waits");
    (void)session->ingest(R"({"id":2,"result":true,"error":null})");
    check(!canary.poll(status(*session), now + std::chrono::seconds(21)), "queue still needs draining");
    check(canary.next_submission(*session).has_value() && session->pending_submissions() == 1U,
          "correlated ACK releases exactly next share");
    (void)session->ingest(R"({"id":3,"result":true,"error":null})");
    const auto terminal = canary.poll(status(*session), now + std::chrono::seconds(29));
    check(terminal && terminal->at("terminal_status").as_string() == "completed" &&
          terminal->at("work_id").as_string() == work.work_id &&
          terminal->at("submitted").to_number<unsigned>() == 2U &&
          terminal->at("accepted").to_number<unsigned>() == 2U &&
          terminal->at("pending_submissions").to_number<unsigned>() == 0U &&
          terminal->at("pool_verified").as_bool() && terminal->at("conservation_pass").as_bool() &&
          terminal->at("canary_wall_s").to_number<double>() == 29.0 &&
          terminal->at("canary_e2e_c_s").to_number<double>() == 1000.0 / 29.0,
          "late ACK completes exact drain and wall rate includes its wait");
    check(!canary.poll(status(*session), now + std::chrono::seconds(31)) &&
          !canary.allows_stage_start(), "terminal stays sealed");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    (void)finish_stage(canary, *session, 2U);
    (void)canary.next_submission(*session);
    const auto terminal = canary.poll(status(*session), now + std::chrono::seconds(30));
    check(terminal && terminal->at("terminal_status").as_string() == "failed" &&
          terminal->at("error_class").as_string() == "canary_submission_drain_timeout" &&
          terminal->at("pending_submissions").to_number<unsigned>() == 1U &&
          terminal->at("queued_submissions").to_number<unsigned>() == 1U &&
          terminal->at("pending_submission_requests").as_array().size() == 1U &&
          !terminal->at("pool_verified").as_bool(), "no ACK preserves pending and queued proofs");
    (void)session->ingest(R"({"id":2,"result":true,"error":null})");
    check(!canary.next_submission(*session) &&
          !canary.poll(status(*session), now + std::chrono::seconds(31)),
          "post-timeout ACK never repairs failure into success");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    (void)finish_stage(canary, *session, 2U);
    (void)canary.next_submission(*session);
    (void)session->ingest(R"({"id":2,"result":false,"error":[20,"invalid share",null]})");
    check(session->fatal() && !canary.next_submission(*session), "first rejection blocks second share");
    const auto terminal = canary.poll(status(*session), now);
    check(terminal && terminal->at("terminal_status").as_string() == "failed" &&
          terminal->at("submitted").to_number<unsigned>() == 1U &&
          terminal->at("rejected").to_number<unsigned>() == 1U &&
          terminal->at("queued_submissions").to_number<unsigned>() == 1U,
          "rejection preserves circuit and evidence");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    (void)finish_stage(canary, *session, 1U);
    (void)canary.next_submission(*session);
    (void)session->ingest(R"({"id":2,"result":true,"error":null})");
    const auto terminal = canary.poll(status(*session), now + std::chrono::seconds(31));
    check(terminal && terminal->at("terminal_status").as_string() == "failed" &&
          terminal->at("error_class").as_string() == "canary_submission_drain_timeout",
          "ACK first observed after deadline does not complete");
    auto other_session = new_session();
    NetworkCanary other(1U, now);
    (void)finish_stage(other, *other_session, 2U);
    (void)other.next_submission(*other_session);
    (void)other_session->ingest(R"({"id":2,"result":true,"error":null})");
    check(!other.next_submission(*other_session, now + std::chrono::seconds(30)) &&
          other_session->status_event("fixture").at("submitted").to_number<unsigned>() == 1U,
          "deadline blocks next queued submission even after an ACK");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    (void)finish_stage(canary, *session, 0U);
    const auto terminal = canary.poll(status(*session), now);
    check(terminal && terminal->at("terminal_status").as_string() == "completed" &&
          !terminal->at("pool_verified").as_bool() &&
          terminal->at("submitted").to_number<unsigned>() == 0U,
          "zero-share exact stage completed but not pool verified");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    (void)finish_stage(canary, *session, 2U);
    (void)canary.next_submission(*session);
    const auto dispatch = session->ingest(boost::json::serialize(notify));
    check(stage_dispatch_action(dispatch, true, true, false,
          canary.allows_stage_start()) == StageDispatchAction::none &&
          session->pending_submissions() == 1U, "clean notify preserves pending correlation");
    (void)session->ingest(R"({"id":2,"result":true,"error":null})");
    const auto local_stale = canary.next_submission(*session);
    const auto terminal = canary.poll(status(*session), now);
    check(local_stale && local_stale->outbound.empty() && terminal &&
          terminal->at("terminal_status").as_string() == "completed" &&
          terminal->at("local_stale").to_number<unsigned>() == 1U &&
          terminal->at("submitted").to_number<unsigned>() == 1U,
          "unsent stale conserved separately from pool responses");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    (void)finish_stage(canary, *session, 1U);
    (void)canary.next_submission(*session);
    (void)session->ingest(R"({"id":2,"result":false,"error":[21,"Job not found",null]})");
    const auto terminal = canary.poll(status(*session), now);
    check(terminal && terminal->at("terminal_status").as_string() == "completed" &&
          terminal->at("stale").to_number<unsigned>() == 1U &&
          !terminal->at("pool_verified").as_bool(), "pool stale drains exact request ID");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    (void)finish_stage(canary, *session, 2U);
    (void)canary.next_submission(*session);
    const auto terminal = canary.failure(status(*session), "pool_connection_closed", now);
    check(terminal.at("terminal_status").as_string() == "failed" &&
          terminal.at("pending_submissions").to_number<unsigned>() == 1U &&
          terminal.at("queued_submissions").to_number<unsigned>() == 1U &&
          !canary.allows_stage_start() && !canary.next_submission(*session),
          "disconnect seals rather than silently reconnects");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    auto work = session->allocate_work({0U, 1U}, 0U, 65536U);
    canary.started(work.work_id);
    const auto terminal = canary.failure(status(*session), "stage_process_failed_closed", now);
    bool blocked = false;
    try { canary.stage_completed(outcome_for(work, 0U), now); }
    catch (const FatalNetworkError&) { blocked = true; }
    check(blocked && terminal.at("terminal_status").as_string() == "failed" &&
          terminal.at("stages_completed").to_number<unsigned>() == 0U &&
          !terminal.at("canary_e2e_c_s_defined").as_bool(), "kill/crash cannot become success");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    auto work = session->allocate_work({0U, 1U}, 0U, 65536U);
    canary.started(work.work_id);
    auto outcome = outcome_for(work, 0U);
    outcome.terminal_event.at("conservation").as_object()["pass"] = false;
    bool blocked = false;
    try { canary.stage_completed(outcome, now); }
    catch (const FatalNetworkError&) { blocked = true; }
    check(blocked && !canary.poll(status(*session), now), "stage conservation mandatory");
  }
  {
    auto session = new_session();
    NetworkCanary canary(2U, now);
    (void)finish_stage(canary, *session, 0U, 1U);
    check(canary.allows_stage_start() && !canary.poll(status(*session), now), "limit N not first stage");
    const auto last = finish_stage(canary, *session, 0U, 2U);
    const auto terminal = canary.poll(status(*session), now + std::chrono::seconds(10));
    check(terminal && terminal->at("stages_completed").to_number<unsigned>() == 2U &&
          terminal->at("work_id").as_string() == last.work_id &&
          terminal->at("q0_entered").to_number<unsigned>() == 2000U &&
          terminal->at("canary_e2e_c_s").to_number<double>() == 200.0,
          "N-stage terminal binds last work and sums useful numerator");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    auto old = session->allocate_work({0U, 1U}, 0U, 65536U);
    old.primorial_number = 8U;
    canary.started(old.work_id);
    auto refresh = notify;
    refresh.at("params").as_array()[8] = false;
    auto dispatch = session->ingest(boost::json::serialize(refresh), now);
    check(stage_dispatch_action(dispatch, true, true, true) == StageDispatchAction::none,
          "non-invalidating notify leaves canary running");
    refresh.at("params").as_array()[1] = std::string(63U, '0') + "1";
    dispatch = session->ingest(boost::json::serialize(refresh), now + std::chrono::milliseconds(4096));
    check(dispatch.invalidate_current_work &&
          stage_dispatch_action(dispatch, true, true, true) == StageDispatchAction::replace,
          "real prevhash change is retryable even when clean_jobs is false");
    auto cancellation = cancellation_for(old, 4.096);
    cancellation["q0_entered"] = 999999U;  // Observed partial work earns no numerator credit.
    cancellation["proofs"] = 9U;
    canary.stage_invalidated(cancellation);
    check(!canary.poll(status(*session), now + std::chrono::seconds(30)),
          "interruption alone never satisfies stage limit or duration");
    bool reused = false;
    try { canary.started(old.work_id); } catch (const FatalNetworkError&) { reused = true; }
    check(reused, "invalidated work identity cannot restart");
    auto fresh = session->allocate_work({0U, 2U}, 0U, 65536U);
    fresh.primorial_number = 8U;
    canary.started(fresh.work_id);
    bool old_result = false;
    try { canary.stage_completed(outcome_for(old, 9U), now); }
    catch (const FatalNetworkError&) { old_result = true; }
    check(old_result && canary.queued_submissions() == 0U &&
          fresh.extra_nonce2_hex != old.extra_nonce2_hex && fresh.clean_epoch > old.clean_epoch,
          "late old-job result cannot enter fresh queue");
    const auto completed_at = now + std::chrono::milliseconds(34096);
    canary.stage_completed(outcome_for(fresh, 1U), completed_at);
    auto submitted = canary.next_submission(*session, completed_at);
    check(submitted && submitted->outbound.size() == 1U &&
          submitted->events.front().at("work_id").as_string() == fresh.work_id,
          "only fresh stage submits after its full measurement window");
    const auto ack_at = now + std::chrono::milliseconds(36096);
    (void)session->ingest(R"({"id":2,"result":true,"error":null})", ack_at);
    const auto terminal = canary.poll(status(*session), ack_at);
    check(terminal && terminal->at("terminal_status").as_string() == "completed" &&
          terminal->at("stages_completed").to_number<unsigned>() == 1U &&
          terminal->at("stages_interrupted").to_number<unsigned>() == 1U &&
          terminal->at("q0_entered").to_number<unsigned>() == 1000U &&
          terminal->at("exact_results").to_number<unsigned>() == 1U &&
          terminal->at("last_work_id").as_string() == fresh.work_id &&
          terminal->at("last_interrupted_work_id").as_string() == old.work_id &&
          terminal->at("accepted").to_number<unsigned>() == 1U &&
          terminal->at("stale").to_number<unsigned>() == 0U &&
          terminal->at("errors").to_number<unsigned>() == 0U,
          "retry preserves honest work binding and submission counters");
    check(std::abs(terminal->at("canary_wall_s").to_number<double>() - 36.096) < 1e-12 &&
          std::abs(terminal->at("interrupted_stage_wall_s").to_number<double>() - 4.096) < 1e-12 &&
          std::abs(terminal->at("canary_e2e_c_s").to_number<double>() - 1000.0 / 36.096) < 1e-12,
          "lost attempt plus new thirty seconds plus ACK are all in E2E denominator");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    for (std::uint8_t nonce = 1U; nonce <= 2U; ++nonce) {
      const auto work = session->allocate_work({0U, nonce}, 0U, 65536U);
      canary.started(work.work_id);
      (void)session->ingest(boost::json::serialize(notify), now);
      canary.stage_invalidated(cancellation_for(work, static_cast<double>(nonce)));
    }
    const auto last = finish_stage(canary, *session, 0U, 3U);
    const auto terminal = canary.poll(status(*session), now + std::chrono::seconds(29));
    check(terminal && terminal->at("stages_interrupted").to_number<unsigned>() == 2U &&
          terminal->at("stages_completed").to_number<unsigned>() == 1U &&
          terminal->at("interrupted_stage_wall_s").to_number<double>() == 3.0 &&
          terminal->at("q0_entered").to_number<unsigned>() == 1000U &&
          terminal->at("work_id").as_string() == last.work_id,
          "repeated clean jobs keep one canary and never credit partial stages");
  }
  {
    auto session = new_session();
    NetworkCanary canary(1U, now);
    const auto work = session->allocate_work({0U, 1U}, 0U, 65536U);
    canary.started(work.work_id);
    const auto valid = cancellation_for(work, 1.0);
    for (const char* key : {"stop_confirmed", "retry_safe", "failure_evidence_checked"}) {
      auto invalid = valid;
      invalid[key] = false;
      bool blocked = false;
      try { canary.stage_invalidated(invalid); } catch (const std::exception&) { blocked = true; }
      check(blocked, "unproved interruption cannot reopen canary");
    }
    for (const char* key : {"work_id", "reason", "phase", "terminal_status"}) {
      auto invalid = valid;
      invalid[key] = "not-a-pool-invalidation";
      bool blocked = false;
      try { canary.stage_invalidated(invalid); } catch (const std::exception&) { blocked = true; }
      check(blocked, "interruption binding and cause mandatory");
    }
    canary.stage_invalidated(valid);
    bool duplicate = false;
    try { canary.stage_invalidated(valid); } catch (const std::exception&) { duplicate = true; }
    check(duplicate, "same interruption cannot be counted twice");
  }
  {
    auto session = new_session();
    NetworkCanary canary(2U, now);
    const auto first = finish_stage(canary, *session, 1U);
    (void)canary.next_submission(*session, now);
    const auto old = session->allocate_work({0U, 2U}, 0U, 65536U);
    canary.started(old.work_id);
    const auto changed = session->ingest(boost::json::serialize(notify),
                                        now + std::chrono::seconds(4));
    canary.stage_invalidated(cancellation_for(old, 4.0));
    check(session->pending_submissions() == 1U &&
          !session->submissions_expired(now + std::chrono::seconds(29)) &&
          session->submissions_expired(now + std::chrono::seconds(30)),
          "invalidation does not move an earlier share's ACK deadline");
    const auto requests = status(*session).at("pending_submission_requests").as_array();
    check(requests.size() == 1U && requests.front().as_object().at("work_id").as_string() == first.work_id,
          "invalidation keeps prior correlated pending work identity");
    check(stage_dispatch_action(changed, true, true, false, false) == StageDispatchAction::none,
          "operator drain never launches replacement");
    (void)session->ingest(R"({"id":2,"result":true,"error":null})", now + std::chrono::seconds(5));
    const auto fresh = finish_stage(canary, *session, 0U, 3U);
    const auto terminal = canary.poll(status(*session), now + std::chrono::seconds(29));
    check(terminal && terminal->at("accepted").to_number<unsigned>() == 1U &&
          terminal->at("q0_entered").to_number<unsigned>() == 2000U &&
          terminal->at("stages_completed").to_number<unsigned>() == 2U &&
          terminal->at("stages_interrupted").to_number<unsigned>() == 1U &&
          terminal->at("work_id").as_string() == fresh.work_id,
          "N-stage retry keeps earlier completed work and ACK counters");
    bool sealed = false;
    try { canary.stage_invalidated(cancellation_for(fresh, 1.0)); }
    catch (const std::exception&) { sealed = true; }
    check(sealed && !canary.allows_stage_start(), "completed drain cannot reopen on clean notify");
  }
  return checks;
}

std::uint32_t invalidation_self_tests(const StageConfig& base_config,
    const WorkAssignment& base_work, const fs::path& fixture_root) {
  std::uint32_t checks = 0U;
  const auto check = [&checks](bool condition, const char* name) {
    if (!condition) throw std::runtime_error(std::string("invalidation fixture: ") + name);
    ++checks;
  };
  using riecoin::network::stage_retry_disposition;
  using riecoin::network::StageRetryDisposition;
  check(stage_retry_disposition(true, true, 0xC000013AU) == StageRetryDisposition::cancelled,
        "owned confirmed cancellation");
  check(stage_retry_disposition(true, false, 0U) == StageRetryDisposition::completed,
        "completed child requires full journal validation");
  for (const auto& observation : std::vector<std::array<std::uint32_t, 3>>{
           {0U, 1U, 0xC000013AU}, {0U, 0U, 0U}, {1U, 0U, 0xC000013AU},
           {1U, 1U, 17U}, {1U, 0U, 17U}, {1U, 1U, STILL_ACTIVE}}) {
    bool blocked = false;
    try { (void)stage_retry_disposition(observation[0] != 0U,
                                        observation[1] != 0U, observation[2]); }
    catch (const std::exception&) { blocked = true; }
    check(blocked, "unconfirmed stop or independent crash cannot authorize retry");
  }
  for (const std::string& line : std::vector<std::string>{
           "phase=rlow_q1_tail_cold_pack checked=54 mismatches=0 terminal=PASS",
           "phase=dynamic_bit_parity_complete mismatches=0 prime_false_negatives=0",
           "phase=lazy_base2_guard mismatches=0 used_window=83 fallback=17",
           R"({"counts":{"errors":0},"conservation":{"pass":true},"member_unknown":[0,99,99,99,99,99]})"}) {
    riecoin::network::require_no_stage_failure_evidence(line);
    check(true, "successful or censored evidence is not an error");
  }
  for (const std::string& line : std::vector<std::string>{
           "phase=fixture_guard mismatches=1 terminal=FAIL",
           "phase=dynamic_bit_parity_complete mismatches=0 prime_false_negatives=1",
           "nonce_roundtrip_mismatches=1", "result_journal_errors=1", "verdict=FAIL",
           "RIECOIN_CUDA_VERTICAL_V1 error=guard_failure",
           R"({"counts":{"errors":1}})", R"({"conservation":{"pass":false}})",
           R"({"terminal_status":"error","errors":1})", R"({"terminal_status":"failed_closed"})",
           R"({"work_id":"truncated")", "mismatches="}) {
    bool blocked = false;
    try { riecoin::network::require_no_stage_failure_evidence(line); }
    catch (const std::exception&) { blocked = true; }
    check(blocked, "written guard failure or malformed evidence cannot disappear on clean notify");
  }
  struct Scenario {
    const char* name;
    const char* mode;
    bool await_exit;
    bool corrupt_terminal;
    bool retry;
    bool completed;
  };
  for (const auto& test : std::array<Scenario, 6>{{
           {"running", "wait", false, false, true, false},
           {"guard-failed", "guard_failure_wait", false, false, false, false},
           {"journal-failed", "journal_error_wait", false, false, false, false},
           {"already-crashed", "crash", true, false, false, false},
           {"already-completed", "", true, false, true, true},
           {"bad-completed", "", true, true, false, false}}}) {
    StageConfig config = base_config;
    const auto ready_path = fixture_root / (std::string(test.name) + "-ready.json");
    config.prefix_arguments = {"--fixture-stage", "--fixture-mode", test.mode,
                               "--fixture-ready", ready_path.string()};
    WorkAssignment work = base_work;
    work.work_id = std::string("invalidation-") + test.name;
    StageBridge child(config);
    child.start(work);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!fs::exists(ready_path) && std::chrono::steady_clock::now() < deadline)
      Sleep(5U);
    check(fs::exists(ready_path), "closed CPU child reached fixture checkpoint");
    if (test.await_exit) {
      const auto pid = read_json(ready_path).as_object().at("pid").to_number<DWORD>();
      HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
      if (!process) throw std::runtime_error("fixture child observation handle unavailable");
      const DWORD waited = WaitForSingleObject(process, 5000U);
      CloseHandle(process);
      check(waited == WAIT_OBJECT_0, "fixture child really exited before pool invalidation");
    }
    const auto run = fixture_root / "runs" / work.work_id;
    if (test.corrupt_terminal) atomic_write(run / "results.jsonl", "");
    bool retry = false;
    std::optional<boost::json::object> cancellation;
    try {
      cancellation = child.cancel("pool_work_invalidated", true);
      retry = cancellation.has_value();
    } catch (const std::exception&) {}
    check(retry == test.retry, "only proven benign child interruption may retry");
    check(fs::is_regular_file(run / "stage.log"), "interrupted evidence stays on disk");
    if (retry) {
      check(!child.running() && cancellation->at("stop_confirmed").as_bool() &&
            cancellation->at("failure_evidence_checked").as_bool() &&
            cancellation->at("completed_before_invalidation").as_bool() == test.completed &&
            cancellation->at("partial_results_status").as_string() ==
                "retained_not_admitted_not_submitted" &&
            cancellation->at("stage_wall_s").to_number<double>() >= 0.0,
            "cancellation receipt is bound, stopped, timed and never a completed stage");
      check(!child.poll() && !child.cancel("pool_work_invalidated", true),
            "retired child cannot yield a late outcome or second cancellation");
    }
  }
  return checks;
}

std::uint32_t streaming_canary_self_tests(const boost::json::object& notify) {
  using Clock = NetworkCanary::Clock;
  const Clock::time_point now{std::chrono::seconds(1000)};
  std::uint32_t checks = 0U;
  const auto check = [&](bool pass, const char* name) {
    if (!pass) throw std::runtime_error(std::string("stream canary fixture: ") + name);
    ++checks;
  };
  const auto rejects = [&](auto&& operation, const char* name) {
    bool rejected = false;
    try { operation(); } catch (const std::exception&) { rejected = true; }
    check(rejected, name);
  };
  const auto ready = [&]() {
    auto session = std::make_unique<StratumSession>("stream-fixture", "fixture-only", 0U);
    (void)session->start();
    (void)session->ingest(R"({"id":0,"result":[[["mining.notify","00"]],"a1b2",2],"error":null})", now);
    (void)session->ingest(R"({"id":1,"result":true,"error":null})", now);
    (void)session->ingest(boost::json::serialize(notify), now);
    return session;
  };
  const auto allocate = [](StratumSession& session, std::uint8_t nonce) {
    auto work = session.allocate_work({0U, nonce}, 0U, 65536U);
    work.primorial_number = 8U;
    return work;
  };
  // Protocol-only inputs. The reader fixtures below independently exercise
  // actual GMP/binding validation; no CPU fixture contacts a real pool.
  const auto proof_for = [](const WorkAssignment& work, std::uint64_t factor) {
    return riecoin::network::StageProof{work,
        {riecoin::network::make_nonce_v1_hex(8U, factor, 5639U, 0U), 5U, true}, {}};
  };
  const auto outcome_for = [](const WorkAssignment& work,
                              std::vector<riecoin::network::ExactShare> shares) {
    riecoin::network::StageOutcome outcome{work, std::move(shares), {}};
    outcome.terminal_event = {{"phase", "stage_complete"}, {"work_id", work.work_id},
        {"terminal_status", "completed"}, {"exactness", "pass"},
        {"proofs", outcome.shares.size()}, {"exact_results", outcome.shares.size()},
        {"q0_entered", 1000U}, {"conservation", boost::json::object{{"pass", true}}}};
    return outcome;
  };
  const auto status = [](const StratumSession& session) { return session.status_event("fixture"); };
  {
    auto session = ready();
    const auto work = allocate(*session, 1U);
    NetworkCanary canary(1U, now);
    canary.started(work.work_id);
    const auto proof = proof_for(work, 0U);
    canary.proof_admitted(proof);
    const auto sent = canary.next_submission(*session, now + std::chrono::seconds(1));
    check(sent && sent->outbound.size() == 1U && session->pending_submissions() == 1U &&
          !canary.draining() && !canary.poll(status(*session), now + std::chrono::seconds(1)),
          "individually admitted share submits before stage completion");
    const auto wire = boost::json::parse(sent->outbound.front().wire).as_object();
    check(wire.at("params").as_array()[4].as_string() == proof.share.nonce_v1_uint256_hex &&
          sent->events[0].at("work_id").as_string() == work.work_id &&
          sent->events[0].at("nonce_v1_uint256_hex").as_string() == proof.share.nonce_v1_uint256_hex &&
          sent->events[0].at("request_id").to_number<unsigned>() == 2U,
          "early wire preserves exact work and nonce");
    (void)session->ingest(R"({"id":2,"result":true,"error":null})", now + std::chrono::seconds(2));
    check(!canary.poll(status(*session), now + std::chrono::seconds(29)),
          "early ACK never substitutes for full stage proof/duration");
    canary.stage_completed(outcome_for(work, {proof.share}), now + std::chrono::seconds(30));
    check(!canary.next_submission(*session, now + std::chrono::seconds(30)),
          "terminal does not resubmit already admitted proof");
    const auto terminal = canary.poll(status(*session), now + std::chrono::seconds(30));
    check(terminal && terminal->at("terminal_status").as_string() == "completed" &&
          terminal->at("submitted").to_number<unsigned>() == 1U &&
          terminal->at("accepted").to_number<unsigned>() == 1U &&
          terminal->at("exact_results").to_number<unsigned>() == 1U &&
          terminal->at("canary_wall_s").to_number<double>() == 30.0,
          "early ACK and final exact set conserve once with full wall time");
  }
  {
    auto session = ready();
    const auto work = allocate(*session, 1U);
    NetworkCanary canary(1U, now);
    canary.started(work.work_id);
    canary.proof_admitted(proof_for(work, 0U));
    (void)canary.next_submission(*session, now + std::chrono::seconds(1));
    check(!session->submissions_expired(now + std::chrono::seconds(30)) &&
          session->submissions_expired(now + std::chrono::seconds(31)),
          "early pending share keeps independent exact 30-second deadline");
    const auto failed = canary.failure(status(*session), "submission_ack_deadline_exceeded",
                                       now + std::chrono::seconds(31));
    check(failed.at("terminal_status").as_string() == "failed" &&
          failed.at("pending_submissions").to_number<unsigned>() == 1U &&
          failed.at("exact_results").to_number<unsigned>() == 1U &&
          failed.at("pending_submission_requests").as_array().size() == 1U &&
          !canary.next_submission(*session, now + std::chrono::seconds(31)),
          "missing early ACK seals canary with request evidence intact");
  }
  {
    auto session = ready();
    const auto old = allocate(*session, 1U);
    NetworkCanary canary(1U, now);
    canary.started(old.work_id);
    const auto first = proof_for(old, 0U), unsent = proof_for(old, 1U);
    canary.proof_admitted(first);
    canary.proof_admitted(unsent);
    (void)canary.next_submission(*session, now + std::chrono::seconds(1));
    const auto refresh = session->ingest(boost::json::serialize(notify), now + std::chrono::seconds(2));
    check(refresh.invalidate_current_work && session->pending_submissions() == 1U,
          "clean notify leaves first request in flight");
    const auto epoch = status(*session).at("clean_epoch").to_number<std::uint64_t>();
    rejects([&] { canary.invalidate_queued(epoch, [](const auto&) {
      throw std::runtime_error("fixture durable sink unavailable");
    }); }, "failed obsolete receipt cannot erase queue");
    check(canary.queued_submissions() == 1U, "unsent identity remains until durable archive succeeds");
    unsigned archived = 0U;
    canary.invalidate_queued(epoch, [&](const auto& receipt) {
      check(canary.queued_submissions() == 1U &&
            receipt.at("phase").as_string() == "share_obsolete_unsubmitted" &&
            receipt.at("work_id").as_string() == old.work_id &&
            receipt.at("nonce_v1_uint256_hex").as_string() == unsent.share.nonce_v1_uint256_hex,
            "obsolete exact identity archived before queue removal");
      ++archived;
    });
    canary.invalidate_queued(epoch, [&](const auto&) { ++archived; });
    check(archived == 1U && canary.queued_submissions() == 0U,
          "repeated clean processing neither drops nor duplicates archive");
    canary.stage_invalidated({{"phase", "work_cancelled"}, {"work_id", old.work_id},
        {"reason", "pool_work_invalidated"}, {"terminal_status", "interrupted"},
        {"stop_confirmed", true}, {"retry_safe", true}, {"failure_evidence_checked", true},
        {"stage_wall_s", 2.0}});
    const auto fresh = allocate(*session, 2U);
    canary.started(fresh.work_id);
    const auto new_proof = proof_for(fresh, 0U);  // Same nonce bytes, DIFFERENT header/work.
    canary.proof_admitted(new_proof);
    rejects([&] { canary.proof_admitted(first); }, "old-work proof cannot enter new active queue");
    check(!canary.next_submission(*session, now + std::chrono::seconds(3)) &&
          session->submissions_expired(now + std::chrono::seconds(31)),
          "clean/new work cannot reset old per-request ACK deadline");
    const auto old_ack = session->ingest(R"({"id":2,"result":true,"error":null})",
                                          now + std::chrono::seconds(29));
    check(old_ack.events[0].at("work_id").as_string() == old.work_id &&
          old_ack.events[0].at("phase").as_string() == "share_accepted",
          "late ACK remains bound to interrupted work");
    check(canary.next_submission(*session, now + std::chrono::seconds(29)).has_value(),
          "late old ACK releases only fresh queued proof");
    (void)session->ingest(R"({"id":3,"result":true,"error":null})", now + std::chrono::seconds(31));
    canary.stage_completed(outcome_for(fresh, {new_proof.share}), now + std::chrono::seconds(32));
    const auto terminal = canary.poll(status(*session), now + std::chrono::seconds(32));
    check(terminal && terminal->at("terminal_status").as_string() == "completed" &&
          terminal->at("submitted").to_number<unsigned>() == 2U &&
          terminal->at("accepted").to_number<unsigned>() == 2U &&
          terminal->at("stale").to_number<unsigned>() == 0U &&
          terminal->at("exact_results").to_number<unsigned>() == 3U &&
          terminal->at("invalidated_unsubmitted").to_number<unsigned>() == 1U &&
          terminal->at("interrupted_stage_exact_results").to_number<unsigned>() == 2U &&
          terminal->at("completed_stage_exact_results").to_number<unsigned>() == 1U &&
          terminal->at("q0_entered").to_number<unsigned>() == 1000U &&
          terminal->at("canary_e2e_c_s").to_number<double>() == 1000.0 / 32.0,
          "accepted/obsolete/interrupted proof conservation and useful E2E numerator");
  }
  {
    auto session = ready();
    const auto work = allocate(*session, 1U);
    NetworkCanary canary(1U, now);
    canary.started(work.work_id);
    const auto proof = proof_for(work, 0U);
    canary.proof_admitted(proof);
    (void)canary.next_submission(*session, now + std::chrono::seconds(1));
    (void)session->ingest(R"({"id":2,"result":true,"error":null})", now + std::chrono::seconds(2));
    auto bad = outcome_for(work, {proof.share});
    bad.terminal_event.at("conservation").as_object()["pass"] = false;
    rejects([&] { canary.stage_completed(bad, now + std::chrono::seconds(30)); },
            "global exactness failure still rejects a stage after pool acceptance");
    const auto terminal = canary.failure(status(*session), "stage_global_exactness_failed",
                                         now + std::chrono::seconds(30));
    check(terminal.at("terminal_status").as_string() == "failed" &&
          terminal.at("accepted").to_number<unsigned>() == 1U &&
          terminal.at("submitted").to_number<unsigned>() == 1U &&
          terminal.at("exact_results").to_number<unsigned>() == 1U &&
          terminal.at("stages_completed").to_number<unsigned>() == 0U &&
          terminal.at("q0_entered").to_number<unsigned>() == 0U &&
          terminal.at("errors").to_number<unsigned>() == 1U &&
          !terminal.at("drain_complete").as_bool() && !canary.allows_stage_start(),
          "ACK preserved but global failure can never become canary PASS");
  }
  {
    auto session = ready();
    const auto work = allocate(*session, 1U);
    NetworkCanary canary(1U, now);
    canary.started(work.work_id);
    const auto proof = proof_for(work, 0U);
    canary.proof_admitted(proof);
    rejects([&] { canary.proof_admitted(proof); }, "duplicate live admission rejected");
    rejects([&] { canary.stage_completed(outcome_for(work, {}), now); },
            "terminal cannot omit an admitted nonce");
    auto changed = proof.share;
    changed.prime_count = 6U;
    rejects([&] { canary.stage_completed(outcome_for(work, {changed}), now); },
            "terminal cannot alter admitted proof count");
    check(canary.queued_submissions() == 1U, "failed reconciliation cannot add another queue entry");
  }
  {
    auto session = ready();
    const auto work = allocate(*session, 1U);
    NetworkCanary canary(1U, now);
    canary.started(work.work_id);
    canary.proof_admitted(proof_for(work, 0U));
    canary.proof_admitted(proof_for(work, 1U));
    (void)canary.next_submission(*session, now + std::chrono::seconds(1));
    (void)session->ingest(R"({"id":2,"result":false,"error":[20,"invalid share",null]})",
                          now + std::chrono::seconds(2));
    check(session->fatal() && !canary.next_submission(*session, now + std::chrono::seconds(2)),
          "early non-stale rejection prevents second share before stage finishes");
    const auto failed = canary.failure(status(*session), "pool_rejected_share", now + std::chrono::seconds(2));
    check(failed.at("submitted").to_number<unsigned>() == 1U &&
          failed.at("rejected").to_number<unsigned>() == 1U &&
          failed.at("queued_proof_identities").as_array().size() == 1U,
          "early rejection keeps exact unsent evidence");
  }
  return checks;
}

std::uint32_t streaming_reader_self_tests(const StageConfig& config,
    const WorkAssignment& work, const fs::path& fixture_root) {
  using riecoin::network::StageJournalReader;
  std::uint32_t checks = 0U;
  const auto check = [&](bool pass, const char* name) {
    if (!pass) throw std::runtime_error(std::string("stream proof fixture: ") + name);
    ++checks;
  };
  const auto rejects = [&](auto&& operation, const char* name) {
    bool rejected = false;
    try { operation(); } catch (const std::exception&) { rejected = true; }
    check(rejected, name);
  };
  const auto golden_run = fixture_root / "runs" / work.work_id;
  std::ifstream golden_input(golden_run / "results.jsonl", std::ios::binary);
  std::string result_line, terminal_line;
  std::getline(golden_input, result_line);
  std::getline(golden_input, terminal_line);
  const auto result = boost::json::parse(result_line).as_object();
  const auto terminal = boost::json::parse(terminal_line).as_object();
  const auto summary = read_json(golden_run / "q0-summary.json").as_object();
  struct Paths { fs::path journal, summary, admissions; };
  unsigned next_case = 0U;
  const auto paths = [&]() {
    const auto directory = fixture_root / ("stream-reader-" + std::to_string(next_case++));
    fs::create_directories(directory);
    Paths value{directory / "results.jsonl", directory / "summary.json",
                directory / "admissions.jsonl"};
    atomic_write(value.summary, boost::json::serialize(summary) + "\n");
    return value;
  };
  const auto full_journal = result_line + "\n" + terminal_line + "\n";
  // RC3:OPERATOR-DRAIN: short exposure is accepted only after our own drain,
  // with every original proof, count and exactness condition still enforced.
  for (unsigned mode = 0; mode < 5; ++mode) {
    const auto p = paths();
    auto production = config;
    production.production_session_seconds = 30;
    production.production_max_batches = 2;
    auto drained = summary;
    drained["measurement_layer"] = "production_multibatch_pre_submit";
    drained.at("window").as_object()["completion_reason"] =
        mode == 4 ? "duration" : "cancelled_consumed_prefix";
    drained.at("exactness").as_object()["rejected_audit"] = boost::json::object{
        {"bound_per_stage", production.rejected_audit_per_stage},
        {"detected_exact_share_false_negatives", 0}, {"nonce_mismatches", 0},
        {"global_false_negative_claim", false}};
    const auto& dc = drained.at("counts").as_object();
    drained["conservation"] = boost::json::object{{"pass", true},
        {"range_positions", drained.at("geometry").as_object().at("positions")},
        {"exact_results", dc.at("proofs")}};
    drained["funnel"] = boost::json::object{{"q0_entered", dc.at("q0_entries")},
        {"q0_passed", dc.at("q0_passed")}, {"exact_shares", dc.at("proofs")}};
    if (mode == 2) drained.at("exactness").as_object()["drops"] = 1;
    if (mode == 3) drained.at("window").as_object()["measured_s"] = 0;
    atomic_write(p.journal, full_journal);
    atomic_write(p.summary, boost::json::serialize(drained) + "\n");
    StageJournalReader reader(production, work, p.journal, p.admissions);
    if (mode == 1) {
      const auto outcome = reader.complete(p.summary, true, true);
      check(outcome.shares.size() == 1, "authorized exact short prefix retained");
    } else {
      rejects([&] { (void)reader.complete(p.summary, true, mode != 0); },
              "unauthorized, corrupt or falsely completed short prefix rejected");
    }
  }
  {
    const auto p = paths();
    StageJournalReader reader(config, work, p.journal, p.admissions);
    check(!reader.admit_next(0U) && !fs::exists(p.admissions), "no watermark invents no proof");
    atomic_write(p.journal, result_line.substr(0U, result_line.size() / 2U));
    check(!reader.admit_next(1U) && reader.replay_count() == 0U, "partial JSON withheld");
    atomic_write(p.journal, result_line);
    check(!reader.admit_next(1U) && !fs::exists(p.admissions), "complete JSON without LF withheld");
    atomic_write(p.journal, full_journal);
    const auto share = reader.admit_next(1U);
    check(share && share->previously_admitted && share->prime_count == 5U &&
          reader.admitted_count() == 1U && reader.replay_count() == 1U,
          "first complete committed proof independently GMP verified");
    const auto durable = read_json(p.admissions).as_object();
    check(durable.at("work_id").as_string() == work.work_id &&
          durable.at("nonce_v1_uint256_hex").as_string() == share->nonce_v1_uint256_hex &&
          durable.at("submission_status").as_string() == "not_sent" &&
          !durable.at("stage_complete").as_bool(), "work/nonce receipt durable before return");
    const auto receipt_size = fs::file_size(p.admissions);
    reader.verify_admitted_prefix();
    check(reader.replay_count() == 1U, "retained-prefix integrity check needs no extra GMP");
    check(!reader.admit_next(1U), "watermark prevents consuming terminal as another proof");
    const auto outcome = reader.complete(p.summary);
    check(outcome.shares.size() == 1U && outcome.shares[0].previously_admitted &&
          reader.replay_count() == 1U && fs::file_size(p.admissions) == receipt_size,
          "terminal exact prefix reconciled with no duplicate GMP/admission");
    rejects([&] { (void)reader.complete(p.summary); }, "terminal cannot be returned twice");
    rejects([&] { StageJournalReader duplicate(config, work, p.journal, p.admissions); },
            "restart never blindly replays a prior admission identity");
  }
  {
    const auto p = paths();
    atomic_write(p.journal, full_journal);
    StageJournalReader reader(config, work, p.journal, p.admissions);
    check(!reader.admit_next(0U), "complete file still obeys committed count zero");
    const auto outcome = reader.complete(p.summary);
    check(outcome.shares.size() == 1U && !outcome.shares[0].previously_admitted &&
          reader.replay_count() == 1U && read_json(p.admissions).as_object().at("stage_complete").as_bool(),
          "legacy no-watermark path validates and durably admits at terminal");
  }
  {
    const auto p = paths();
    auto wide_work = work;
    wide_work.positions = 128U;
    auto second = result;
    second["factor"] = "110";
    second["candidate_hex"] = "402cb2fd";
    second["nonce_v1_uint256_hex"] = riecoin::network::make_nonce_v1_hex(8U, 110U, 5639U, 0U);
    auto two_terminal = terminal;
    two_terminal["interesting_results"] = 2U;
    two_terminal["results_journaled"] = 2U;
    auto two_summary = summary;
    auto& geometry = two_summary.at("geometry").as_object();
    geometry["factor_origin_end"] = 128U;
    geometry["positions"] = 128U;
    geometry["batch_positions"] = 128U;
    two_summary.at("counts").as_object()["proofs"] = 2U;
    two_summary.at("counts").as_object()["survivors"] = 2U;
    two_summary.at("counts").as_object()["q0_entries"] = 2U;
    two_summary.at("counts").as_object()["q0_passed"] = 2U;
    atomic_write(p.summary, boost::json::serialize(two_summary) + "\n");
    atomic_write(p.journal, result_line + "\n" + boost::json::serialize(second) + "\n" +
        boost::json::serialize(two_terminal) + "\n");
    StageJournalReader reader(config, wide_work, p.journal, p.admissions);
    check(reader.admit_next(1U).has_value() && !reader.admit_next(1U),
          "new complete record above watermark remains unadmitted");
    const auto outcome = reader.complete(p.summary);
    check(outcome.shares.size() == 2U && outcome.shares[0].previously_admitted &&
          !outcome.shares[1].previously_admitted && reader.replay_count() == 2U,
          "mixed live/terminal path replays each of two real min5 fixtures once");
  }
  for (const auto& replacement : boost::json::object{
           {"work_id", "wrong-work"}, {"template_id", "wrong-template"},
           {"runtime_sha256", "wrong-runtime"}, {"gpu_identity_sha256", "wrong-gpu"},
           {"target_hex", "3038"}, {"pattern", 1U}, {"primorial_number", 7U},
           {"primorial_offset", "5638"}, {"factor", "1"},
           {"candidate_hex", "941773"}, {"nonce_v1_uint256_hex", std::string(64U, '0')},
           {"prime_count", 7U}, {"proof_state", "exact_pass"},
           {"terminal_status", "completed"}, {"submission_status", "accepted"},
           {"errors", 1U}}) {
    const auto p = paths();
    auto bad = result;
    bad[replacement.key()] = replacement.value();
    atomic_write(p.journal, boost::json::serialize(bad) + "\n");
    StageJournalReader reader(config, work, p.journal, p.admissions);
    rejects([&] { (void)reader.admit_next(1U); }, "individual binding/nonce/claim guard required");
    check(!fs::exists(p.admissions) && reader.admitted_count() == 0U,
          "bad proof is not durably admitted");
  }
  for (const std::uint64_t factor : {1U, 2U, 5U}) {
    const auto p = paths();
    auto wider = work;
    wider.positions = 16U;
    auto composite = result;
    composite["factor"] = std::to_string(factor);
    composite["candidate_hex"] = riecoin::network::reconstruct_candidate_hex("3039", 8U, factor, 5639U);
    composite["nonce_v1_uint256_hex"] = riecoin::network::make_nonce_v1_hex(8U, factor, 5639U, 0U);
    atomic_write(p.journal, boost::json::serialize(composite) + "\n");
    StageJournalReader reader(config, wider, p.journal, p.admissions);
    rejects([&] { (void)reader.admit_next(1U); }, "correctly bound nonce still requires GMP Q0/Q1/min5");
  }
  {
    const auto p = paths();
    auto wider = work;
    wider.positions = 2U;
    atomic_write(p.journal, result_line + "\n" + result_line + "\n");
    StageJournalReader reader(config, wider, p.journal, p.admissions);
    check(reader.admit_next(2U).has_value(), "first duplicate-list element valid");
    rejects([&] { (void)reader.admit_next(2U); }, "duplicate nonce rejected before another replay");
    check(reader.admitted_count() == 1U && reader.replay_count() == 1U, "duplicate not counted twice");
  }
  for (unsigned scenario = 0U; scenario < 5U; ++scenario) {
    const auto p = paths();
    atomic_write(p.journal, full_journal);
    StageJournalReader reader(config, work, p.journal, p.admissions);
    (void)reader.admit_next(1U);
    if (scenario == 0U) {
      auto changed = result;
      changed["added_after_admission"] = true;
      atomic_write(p.journal, boost::json::serialize(changed) + "\n" + terminal_line + "\n");
      rejects([&] { reader.verify_admitted_prefix(); }, "clean invalidation cannot hide admitted-record mutation");
    } else if (scenario == 1U) atomic_write(p.journal, terminal_line + "\n");
    else if (scenario == 2U) atomic_write(p.journal, result_line + "\n" + full_journal);
    else if (scenario == 3U) {
      auto bad_summary = summary;
      bad_summary.at("exactness").as_object()["drops"] = 1U;
      atomic_write(p.summary, boost::json::serialize(bad_summary) + "\n");
    } else {
      auto bad_terminal = terminal;
      bad_terminal["errors"] = 1U;
      atomic_write(p.journal, result_line + "\n" + boost::json::serialize(bad_terminal) + "\n");
    }
    rejects([&] { (void)reader.complete(p.summary); }, "global error or changed/missing/duplicate admitted set fails");
    check(reader.admitted_count() == 1U && reader.replay_count() == 1U && fs::exists(p.admissions),
          "global failure retains individual proof evidence without another GMP");
  }
  {
    const auto p = paths();
    atomic_write(p.journal, full_journal);
    StageJournalReader reader(config, work, p.journal, p.admissions);
    (void)reader.admit_next(1U);
    rejects([&] { (void)reader.admit_next(0U); }, "committed watermark cannot rewind");
  }
  {
    const auto p = paths();
    atomic_write(p.journal, "{broken-json}\n");
    StageJournalReader reader(config, work, p.journal, p.admissions);
    rejects([&] { (void)reader.admit_next(1U); }, "malformed complete line fails closed");
    atomic_write(p.journal, full_journal);
    rejects([&] { (void)reader.admit_next(1U); }, "later rewrite cannot silently repair poisoned reader");
  }
  {
    const auto p = paths();
    atomic_write(p.journal, full_journal);
    StageJournalReader reader(config, work, p.journal, p.admissions / "missing-parent.jsonl");
    rejects([&] { (void)reader.admit_next(1U); }, "admission cannot cross failed durable publication");
    check(reader.admitted_count() == 0U, "failed publication yields no ready proof");
  }
  {
    const auto p = paths();
    atomic_write(p.journal, "");
    fs::resize_file(p.journal, 16U * 1024U * 1024U + 1U);
    StageJournalReader reader(config, work, p.journal, p.admissions);
    rejects([&] { (void)reader.admit_next(1U); }, "file cap checked before content read");
  }
  {
    const auto p = paths();
    atomic_write(p.journal, result_line + "\n" + std::string(1024U * 1024U + 1U, 'x'));
    StageJournalReader reader(config, work, p.journal, p.admissions);
    check(reader.admit_next(1U).has_value(), "admitted prefix precedes unrelated suffix");
    reader.verify_admitted_prefix();
    check(reader.admitted_count() == 1U && reader.replay_count() == 1U,
          "prefix integrity reads only admitted records, not an oversized suffix");
  }
  for (const std::string mode : {"stream_wait", "stream_crash"}) {
    auto child_config = config;
    child_config.production_session_seconds = 30U;
    const auto ready = fixture_root / (mode + "-ready.json");
    const auto release = fixture_root / (mode + "-release.json");
    child_config.prefix_arguments = {"--fixture-stage", "--fixture-mode", mode,
        "--fixture-ready", ready.string(), "--fixture-release", release.string()};
    auto child_work = work;
    child_work.work_id = mode;
    StageBridge child(child_config);
    child.start(child_work);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!fs::exists(ready) && std::chrono::steady_clock::now() < deadline) Sleep(5U);
    check(fs::exists(ready), "streaming CPU child published durable checkpoint");
    const auto progress = child.drain_progress_events();
    const auto proof = child.poll_exact_proof();
    check(!progress.empty() && proof && proof->share.prime_count == 5U &&
          proof->share.previously_admitted && child.running() && !child.poll(),
          "real bridge exposes proof while child has no terminal");
    check(!child.poll_exact_proof(), "real bridge never exposes same nonce twice");
    if (mode == "stream_wait") {
      const auto cancelled = child.cancel("pool_work_invalidated", true);
      check(cancelled && cancelled->at("retry_safe").as_bool() &&
            cancelled->at("individually_admitted_results").to_number<unsigned>() == 1U &&
            cancelled->at("partial_results_status").as_string() ==
                "individual_proofs_admitted_stage_coverage_not_credited",
            "clean cancellation preserves admitted proof without stage credit");
    } else {
      atomic_write(release, "{}\n");
      const auto pid = read_json(ready).as_object().at("pid").to_number<DWORD>();
      HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
      if (!process) throw std::runtime_error("stream child observation handle unavailable");
      const DWORD waited = WaitForSingleObject(process, 5000U);
      CloseHandle(process);
      check(waited == WAIT_OBJECT_0, "stream child independently crashed after admission");
      rejects([&] { (void)child.poll(); }, "post-admission child crash is never completed");
    }
  }
  enum class TailMutation {
    partial_tail, valid_tail, malformed_line, malformed_tail, error_line, error_tail,
    changed_prefix, truncated_prefix, prefix_without_lf, partial_only, missing_prefix,
    malformed_summary, erroneous_summary, wrong_summary_count,
    partial_error, partial_nested_error, partial_escaped_error, partial_status_error,
    partial_zero_error
  };
  struct TailCase {
    const char* name;
    const char* mode;
    bool admit;
    TailMutation mutation;
    bool retry;
  };
  const auto fixture_bytes = [](const fs::path& path) {
    if (!fs::exists(path)) return std::string{};
    const auto size = fs::file_size(path);
    if (size > 65536U) throw std::runtime_error("tail fixture exceeds bounded read");
    std::ifstream input(path, std::ios::binary);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!input.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
      throw std::runtime_error("tail fixture read failed");
    return bytes;
  };
  for (const auto& test : std::array<TailCase, 23>{{
           {"partial-tail", "stream_wait", true, TailMutation::partial_tail, true},
           {"valid-no-lf", "stream_wait", true, TailMutation::valid_tail, true},
           {"malformed-lf", "stream_wait", true, TailMutation::malformed_line, false},
           {"malformed-no-lf", "stream_wait", true, TailMutation::malformed_tail, false},
           {"error-lf", "stream_wait", true, TailMutation::error_line, false},
           {"error-no-lf", "stream_wait", true, TailMutation::error_tail, false},
           {"partial-error", "stream_wait", true, TailMutation::partial_error, false},
           {"partial-nested-error", "stream_wait", true, TailMutation::partial_nested_error, false},
           {"partial-escaped-error", "stream_wait", true, TailMutation::partial_escaped_error, false},
           {"partial-status-error", "stream_wait", true, TailMutation::partial_status_error, false},
           {"partial-zero-error", "stream_wait", true, TailMutation::partial_zero_error, true},
           {"changed-prefix", "stream_wait", true, TailMutation::changed_prefix, false},
           {"truncated-prefix", "stream_wait", true, TailMutation::truncated_prefix, false},
           {"prefix-no-lf", "stream_wait", true, TailMutation::prefix_without_lf, false},
           {"no-admission-partial", "wait", false, TailMutation::partial_only, true},
           {"no-admission-no-lf", "wait", false, TailMutation::valid_tail, true},
           {"watermarked-partial", "stream_wait", false, TailMutation::partial_only, false},
           {"watermarked-no-lf", "stream_wait", false, TailMutation::prefix_without_lf, false},
           {"watermarked-missing", "stream_wait", false, TailMutation::missing_prefix, false},
           {"interrupted-summary-json", "stream_wait", true, TailMutation::malformed_summary, false},
           {"interrupted-summary-error", "stream_wait", true, TailMutation::erroneous_summary, false},
           {"completed-tail", "", false, TailMutation::partial_tail, false},
           {"completed-summary-count", "", false, TailMutation::wrong_summary_count, false}}}) {
    auto child_config = config;
    const bool completed = std::string(test.mode).empty();
    child_config.production_session_seconds = completed ? 0U : 30U;
    const auto ready = fixture_root / (std::string("tail-") + test.name + "-ready.json");
    child_config.prefix_arguments = {"--fixture-stage", "--fixture-mode", test.mode,
                                    "--fixture-ready", ready.string()};
    auto child_work = work;
    child_work.work_id = std::string("tail-") + test.name;
    StageBridge child(child_config);
    child.start(child_work);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!fs::exists(ready) && std::chrono::steady_clock::now() < deadline) Sleep(5U);
    check(fs::exists(ready), "interrupted-tail child reached checkpoint");
    if (completed) {
      const auto pid = read_json(ready).as_object().at("pid").to_number<DWORD>();
      HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
      if (!process) throw std::runtime_error("tail fixture process observation failed");
      const auto waited = WaitForSingleObject(process, 5000U);
      CloseHandle(process);
      check(waited == WAIT_OBJECT_0, "strict-summary fixture really completed");
    }
    (void)child.drain_progress_events();
    if (test.admit)
      check(child.poll_exact_proof().has_value(), "tail test has one independent admitted proof");
    const auto run = fixture_root / "runs" / child_work.work_id;
    const auto journal = run / "results.jsonl";
    const auto admissions = run / "proof-admissions.jsonl";
    const auto admitted_bytes = fixture_bytes(admissions);
    std::string bytes = fixture_bytes(journal);
    std::string suffix;
    auto bound_result = result;
    bound_result["work_id"] = child_work.work_id;
    switch (test.mutation) {
      case TailMutation::partial_tail:
        suffix = "{\"schema\":\"riecoin-terminal-v1\",\"event\":";
        bytes += suffix;
        break;
      case TailMutation::valid_tail:
        suffix = boost::json::serialize(bound_result);
        bytes += suffix;
        break;
      case TailMutation::malformed_line: bytes += "{broken-json}\n"; break;
      case TailMutation::malformed_tail: bytes += "{broken-json}"; break;
      case TailMutation::error_line:
      case TailMutation::error_tail:
        bound_result["errors"] = 1U;
        bytes += boost::json::serialize(bound_result);
        if (test.mutation == TailMutation::error_line) bytes += '\n';
        break;
      case TailMutation::changed_prefix:
        bound_result["factor"] = "1";
        bytes = boost::json::serialize(bound_result) + "\n";
        break;
      case TailMutation::truncated_prefix: bytes.resize(bytes.size() / 2U); break;
      case TailMutation::prefix_without_lf: bytes.pop_back(); break;
      case TailMutation::partial_only: suffix = "{\"schema\":"; bytes = suffix; break;
      case TailMutation::missing_prefix: bytes.clear(); break;
      case TailMutation::malformed_summary: atomic_write(run / "q0-summary.json", "{\"schema\":"); break;
      case TailMutation::erroneous_summary:
        bound_result["errors"] = 1U;
        atomic_write(run / "q0-summary.json", boost::json::serialize(bound_result) + "\n");
        break;
      case TailMutation::wrong_summary_count: {
        auto bad_summary = read_json(run / "q0-summary.json").as_object();
        bad_summary.at("counts").as_object()["proofs"] = 2U;
        atomic_write(run / "q0-summary.json", boost::json::serialize(bad_summary) + "\n");
        break;
      }
      case TailMutation::partial_error: bytes += "{\"errors\":1,\"pending\":"; break;
      case TailMutation::partial_nested_error:
        bytes += "{\"counts\":{\"errors\":1},\"pending\":";
        break;
      case TailMutation::partial_escaped_error: bytes += "{\"\\u0065rrors\":1,\"pending\":"; break;
      case TailMutation::partial_status_error:
        bytes += "{\"terminal_status\":\"failed_closed\",\"pending\":";
        break;
      case TailMutation::partial_zero_error:
        suffix = "{\"errors\":0,\"pending\":";
        bytes += suffix;
        break;
    }
    atomic_write(journal, bytes);
    std::optional<boost::json::object> cancellation;
    try { cancellation = child.cancel("pool_work_invalidated", true); }
    catch (const std::exception&) {}
    check(cancellation.has_value() == test.retry, test.name);
    check(fixture_bytes(journal) == bytes && fixture_bytes(admissions) == admitted_bytes,
          "invalidation preserves journal bytes and never admits an uncommitted suffix");
    if (cancellation) {
      check(cancellation->at("retry_safe").as_bool() &&
            !cancellation->at("completed_before_invalidation").as_bool() &&
            cancellation->at("individually_admitted_results").to_number<unsigned>() ==
                (test.admit ? 1U : 0U) &&
            cancellation->at("uncommitted_journal_tail_bytes").to_number<std::uint64_t>() == suffix.size() &&
            cancellation->at("uncommitted_journal_tail_offset").to_number<std::uint64_t>() ==
                bytes.size() - suffix.size() &&
            cancellation->at("uncommitted_journal_tail_sha256").as_string().size() == 64U &&
            cancellation->at("uncommitted_journal_tail_status").as_string() ==
                "retained_not_admitted_not_submitted",
            "only uncommitted suffix is retained, identified and never stage-credited");
    }
  }
  return checks;
}

std::uint32_t member_telemetry_self_tests() {
  std::uint32_t checks = 0U;
  const auto check = [&checks](bool condition, const char* message) {
    if (!condition) throw std::runtime_error(std::string("member telemetry fixture: ") + message);
    ++checks;
  };
  const auto rejects = [&check](auto&& operation, const char* message) {
    bool rejected = false;
    try { operation(); } catch (const std::exception&) { rejected = true; }
    check(rejected, message);
  };
  using Fields = std::map<std::string, std::string>;
  const Fields r12{{"q0_passes_total", "100"},
      {"tuple_operator", "mandatory_q1_then_queued_optional5"},
      {"member_tested", "100,4,4,4,4,4"},
      {"member_prp_passed", "6,2,1,0,1,1"}, {"tuple_pending", "2"}};
  const auto live = [](const Fields& fields) {
    boost::json::object event;
    riecoin::network::append_live_member_observability(event, fields);
    return event;
  };
  const auto censored = live(r12);
  check(censored.at("member_tested").as_array()[1].to_number<unsigned>() == 4U &&
        censored.at("member_unknown").as_array()[1].to_number<unsigned>() == 96U &&
        censored.at("member_unknown").as_array()[0].to_number<unsigned>() == 0U,
        "unknown members must not become physical tests");
  check(censored.at("member_prp_passed").as_array()[1].to_number<unsigned>() == 2U &&
        censored.at("member_r_emp").as_array()[1].to_number<double>() == 2.0 &&
        censored.at("member_r_emp").as_array()[3].is_null(),
        "physical ratios must use tested rather than Q0 counts");
  check(censored.at("tuple_pending").to_number<unsigned>() == 2U &&
        censored.at("tuple_operator").as_string() == "mandatory_q1_then_queued_optional5" &&
        censored.at("member_pass_scope").as_string() == "observed_conditionally_tested_not_all_q0_passes" &&
        censored.at("member_unknown_scope").as_string() == "not_tested_not_classified_composite",
        "operator/pending/censored scope relay");
  const auto legacy = live(Fields{{"q0_passes_total", "100"}});
  check(legacy.at("member_tested").as_array()[5].to_number<unsigned>() == 100U &&
        legacy.at("member_tested_scope").as_string() == "all_six_per_q0_pass_current_stage_v1" &&
        !legacy.contains("member_prp_passed") && !legacy.contains("member_unknown"),
        "legacy progress ABI changed");
  auto zero_fields = r12;
  zero_fields["q0_passes_total"] = "0"; zero_fields["tuple_pending"] = "0";
  zero_fields["member_tested"] = zero_fields["member_prp_passed"] = "0,0,0,0,0,0";
  const auto zero = live(zero_fields);
  check(zero.at("member_unknown").as_array()[5].to_number<unsigned>() == 0U &&
        zero.at("member_r_emp").as_array()[0].is_null(), "empty censored progress");
  auto maximum = r12;
  maximum["q0_passes_total"] = "18446744073709551615";
  maximum["member_tested"] = "18446744073709551615,4,4,4,4,4";
  const auto maximum_event = live(maximum);
  check(maximum_event.at("member_tested").as_array()[0].to_number<std::uint64_t>() ==
            (std::numeric_limits<std::uint64_t>::max)(), "uint64 precision lost to double");
  for (const char* missing : {"member_tested", "member_prp_passed", "tuple_pending", "q0_passes_total"}) {
    auto invalid = r12; invalid.erase(missing);
    rejects([&] { (void)live(invalid); }, "R12 missing field used legacy fallback");
  }
  auto absent = r12; absent.erase("member_tested"); absent.erase("member_prp_passed");
  rejects([&] { (void)live(absent); }, "R12 missing both CSVs used legacy fallback");
  for (const char* bad : {"", "1,2,3,4,5", "1,2,3,4,5,6,7", "1,2,3,4,5,",
                         "1,2,,4,5,6", "-1,2,3,4,5,6", "+1,2,3,4,5,6",
                         "1.0,2,3,4,5,6", "1e2,2,3,4,5,6", "0x10,2,3,4,5,6",
                         "1,2,3,4,5,6junk", "1,2,3,4,5, 6", "18446744073709551616,0,0,0,0,0"}) {
    auto invalid = r12; invalid["member_tested"] = bad;
    rejects([&] { (void)live(invalid); }, "malformed CSV was accepted");
  }
  for (const auto& malformed : Fields{{"member_prp_passed", "6,5,1,0,1,1"},
      {"member_tested", "101,4,4,4,4,4"}, {"tuple_pending", "101"},
      {"q0_passes_total", "-1"}}) {
    auto invalid = r12; invalid[malformed.first] = malformed.second;
    rejects([&] { (void)live(invalid); }, "live count conservation was not enforced");
  }
  for (const char* bad_pending : {"-1", "+1", "2.5", "18446744073709551616"}) {
    auto invalid = r12; invalid["tuple_pending"] = bad_pending;
    rejects([&] { (void)live(invalid); }, "malformed pending counter accepted");
  }
  const auto terminal = boost::json::parse(R"({
    "counts":{"q0_passed":100},
    "tuple_operator":{"name":"mandatory_q1_then_queued_optional5","pending":0},
    "funnel":{"member_tested":[100,6,6,6,6,6],"member_prp_passed":[6,2,1,0,1,1]}
  })").as_object();
  const auto observed = [](const boost::json::object& summary) {
    boost::json::object event;
    riecoin::network::append_stage_observability(event, summary);
    return event;
  };
  const auto terminal_event = observed(terminal);
  check(terminal_event.at("member_tested").as_array()[1].to_number<unsigned>() == 6U &&
        terminal_event.at("member_unknown").as_array()[1].to_number<unsigned>() == 94U &&
        terminal_event.at("member_r_emp").as_array()[1].to_number<double>() == 3.0 &&
        terminal_event.at("tuple_pending").to_number<unsigned>() == 0U,
        "terminal explicit counts/pending not relayed");
  for (const char* missing : {"member_tested", "member_prp_passed"}) {
    auto invalid = terminal; invalid.at("funnel").as_object().erase(missing);
    rejects([&] { (void)observed(invalid); }, "terminal R12 used legacy fallback");
  }
  auto no_funnel = terminal; no_funnel.erase("funnel");
  rejects([&] { (void)observed(no_funnel); }, "terminal R12 lost all member counters");
  for (const boost::json::value& invalid_value : {boost::json::value(-1), boost::json::value(6.5),
                                                boost::json::value(101), boost::json::value("6")}) {
    auto invalid = terminal;
    invalid.at("funnel").as_object().at("member_tested").as_array()[1] = invalid_value;
    rejects([&] { (void)observed(invalid); }, "terminal malformed tested count accepted");
  }
  auto too_many_passes = terminal;
  too_many_passes.at("funnel").as_object().at("member_prp_passed").as_array()[1] = 7U;
  rejects([&] { (void)observed(too_many_passes); }, "terminal pass exceeds tested");
  auto short_array = terminal;
  short_array.at("funnel").as_object().at("member_tested").as_array().pop_back();
  rejects([&] { (void)observed(short_array); }, "terminal malformed width accepted");
  auto pending_terminal = terminal;
  pending_terminal.at("tuple_operator").as_object().at("pending") = 1U;
  rejects([&] { (void)observed(pending_terminal); }, "terminal accepted undrained R12 queue");
  return checks;
}

std::uint32_t pool_ingress_self_tests(const boost::json::object& notify) {
  using riecoin::network::PoolIngress;
  std::uint32_t checks = 0U;
  const auto check = [&](bool pass, const char* name) {
    if (!pass) throw std::runtime_error(std::string("pool ingress fixture: ") + name);
    ++checks;
  };
  struct Reader {
    std::deque<std::string> chunks;
    bool closed{false};
    std::ptrdiff_t operator()(char* output, std::size_t capacity) {
      if (chunks.empty()) return closed ? 0 : -1;
      auto& chunk = chunks.front();
      const auto count = std::min(capacity, chunk.size());
      std::copy_n(chunk.data(), count, output);
      chunk.erase(0U, count);
      if (chunk.empty()) chunks.pop_front();
      return static_cast<std::ptrdiff_t>(count);
    }
  };
  {
    PoolIngress ingress;
    Reader reader;
    std::vector<std::string> frames;
    const auto consume = [&](std::string line) { frames.push_back(std::move(line)); };
    check(ingress.drain(reader, consume), "empty receive releases submission");
    reader.chunks = {"one\r\n\n", "two\nthree"};
    check(!ingress.drain(reader, consume) && frames == std::vector<std::string>{"one", "two"} &&
          ingress.buffered_bytes() == 5U, "drains all chunks, preserves partial and CRLF");
    check(!ingress.drain(reader, consume) && frames.size() == 2U,
          "would-block cannot release a fragmented notification");
    reader.chunks = {"\n"};
    check(ingress.drain(reader, consume) && frames.back() == "three" && frames.size() == 3U,
          "partial resumes exactly once");
    reader.chunks = {"four\nfive\n"};
    check(!ingress.drain(reader, consume, 5U) && frames.back() == "four",
          "receive budget does not authorize a submission over unread frames");
    check(ingress.drain(reader, consume) && frames.back() == "five" && frames.size() == 5U,
          "budget resumes without duplicate or loss");
    reader.closed = true;
    bool rejected = false;
    try { (void)ingress.drain(reader, consume); } catch (const std::exception&) { rejected = true; }
    check(rejected, "closed connection never releases submission");
  }
  {
    PoolIngress ingress;
    Reader reader;
    reader.chunks.emplace_back(PoolIngress::max_frame_bytes + 1U, 'x');
    bool rejected = false;
    try {
      while (!ingress.drain(reader, [](std::string) {})) {}
    } catch (const std::exception&) { rejected = true; }
    check(rejected, "unterminated oversized frame is bounded");
  }
  // Inject a notify DURING proof verification, after the previous receive turn.
  // Exercise the real session and canary queue, both clean and compatible jobs.
  for (const bool clean : {false, true}) {
    for (const bool canary_enabled : {false, true}) {
      StratumSession session("ingress-fixture", "fixture-only", 0U);
      (void)session.start();
      (void)session.ingest(R"({"id":0,"result":[[["mining.notify","00"]],"a1b2",2],"error":null})");
      (void)session.ingest(R"({"id":1,"result":true,"error":null})");
      (void)session.ingest(boost::json::serialize(notify));
      auto work = session.allocate_work({0U, 1U}, 0U, 65536U);
      work.primorial_number = 8U;
      NetworkCanary canary(canary_enabled ? 1U : 0U, NetworkCanary::Clock::now());
      canary.started(work.work_id);
      riecoin::network::StageProof proof{work,
          {riecoin::network::make_nonce_v1_hex(8U, 0U, 5639U, 0U), 5U, true}, {}};
      canary.proof_admitted(proof);
      auto refresh = notify;
      refresh.at("params").as_array()[0] = "ingress-new-job";
      refresh.at("params").as_array()[8] = clean;
      const std::string wire = boost::json::serialize(refresh) + "\n";
      PoolIngress ingress;
      Reader reader;
      std::uint32_t cancellations = 0U;
      const auto consume = [&](const std::string& line) {
        const auto dispatch = session.ingest(line);
        if (dispatch.invalidate_current_work)
          canary.invalidate_queued(
              session.status_event("fixture").at("clean_epoch").to_number<std::uint64_t>(),
              [&](const boost::json::object&) { ++cancellations; });
      };
      reader.chunks.push_back(wire.substr(0U, wire.size() / 2U));
      check(!ingress.drain(reader, consume) && session.pending_submissions() == 0U,
            "fragment arriving during verification keeps proof unsubmitted");
      reader.chunks.push_back(wire.substr(wire.size() / 2U));
      check(ingress.drain(reader, consume), "complete notify consumed before submission registration");
      const auto submission = canary_enabled ? canary.next_submission(session) :
          std::optional<Dispatch>{submit_validated_proof(session, work, proof.share)};
      if (clean) {
        check((!submission || submission->outbound.empty()) && session.pending_submissions() == 0U,
              "obsolete proof never reaches pool after preflight clean");
        check(!canary_enabled || (cancellations == 1U && canary.queued_submissions() == 0U),
              "canary obsolete queued proof has one durable cancellation");
      } else {
        check(submission && submission->outbound.size() == 1U && session.pending_submissions() == 1U,
              "compatible notify does not discard still-valid work");
        const auto sent = boost::json::parse(submission->outbound.front().wire).as_object();
        check(sent.at("params").as_array()[4].as_string() == proof.share.nonce_v1_uint256_hex,
              "preflight preserves exact nonce and original work");
        reader.chunks.push_back(boost::json::serialize(boost::json::object{
            {"id", sent.at("id")}, {"result", true}, {"error", nullptr}}) + "\n");
        check(ingress.drain(reader, consume) && session.pending_submissions() == 0U &&
              session.status_event("fixture").at("accepted").to_number<unsigned>() == 1U,
              "correlated ACK drained once, no duplicate submission");
      }
    }
  }
  return checks;
}

int self_test() {
  const auto member_telemetry_checks = member_telemetry_self_tests();
  const auto canary_checks = canary_self_tests();
  std::uint32_t graceful_checks = 0U;
  const auto graceful_check = [&graceful_checks](bool passed) {
    if (!passed) throw std::runtime_error("graceful stop identity/drain fixture failed");
    ++graceful_checks;
  };
  const std::string stop_wire = R"({"schema":"riecoin-graceful-stop-v1","action":"drain","backend_pid":123,"control_token":"run-unique","request_id":"handoff-1"})";
  const auto stop_now = GracefulStop::Clock::time_point(std::chrono::seconds(100));
  GracefulStop stop_fixture;
  graceful_check(!stop_fixture.ready(false, 0U));
  graceful_check(!stop_fixture.observe(stop_wire, 124U, "run-unique", stop_now));
  graceful_check(!stop_fixture.observe(stop_wire, 123U, "old-run", stop_now));
  graceful_check(!stop_fixture.observe(stop_wire, 123U, "", stop_now));
  graceful_check(!stop_fixture.observe("{}", 123U, "run-unique", stop_now));
  graceful_check(!stop_fixture.observe(std::string(4097U, 'x'), 123U, "run-unique", stop_now));
  graceful_check(stop_fixture.observe(stop_wire, 123U, "run-unique", stop_now));
  graceful_check(!stop_fixture.ready(true, 0U));
  graceful_check(!stop_fixture.ready(false, 1U));
  graceful_check(stop_fixture.ready(false, 0U));
  graceful_check(!stop_fixture.expired(stop_now + std::chrono::seconds(119)));
  graceful_check(stop_fixture.expired(stop_now + std::chrono::seconds(120)));
  graceful_check(!stop_fixture.observe(stop_wire, 123U, "run-unique", stop_now));
  std::uint32_t consensus_checks = 0U;
  const std::string secret = "self-test-secret-never-emit";
  StratumSession session("self-test-worker", secret, 0U);
  auto start = session.start();
  if (start.outbound.size() != 1U ||
      start.outbound[0].wire.find("mining.subscribe") == std::string::npos)
    throw std::runtime_error("subscribe fixture failed");
  auto subscribed = session.ingest(
      R"({"id":0,"result":[[["mining.notify","00"]],"a1b2",2],"error":null})");
  if (subscribed.outbound.size() != 1U || !subscribed.outbound[0].contains_secret ||
      subscribed.outbound[0].wire.find(secret) == std::string::npos)
    throw std::runtime_error("authorize fixture failed");
  auto authorized = session.ingest(R"({"id":1,"result":true,"error":null})");
  if (!session.authorized()) throw std::runtime_error("authorization fixture failed");
  StratumSession legacy_session("legacy-worker", secret, 0U);
  (void)legacy_session.start();
  (void)legacy_session.ingest(
      R"({"id":0,"result":[[["mining.notify","00"]],"a1b2",2],"error":null})");
  (void)legacy_session.ingest(R"({"id":0,"result":true,"error":null})");
  if (!legacy_session.authorized())
    throw std::runtime_error("upstream TestServer authorize-id fixture failed");

  std::vector<std::uint8_t> coinbase1(50U, 0U);
  coinbase1[42] = 3U; coinbase1[43] = 0x34U;
  coinbase1[44] = 0x12U; coinbase1[45] = 0x01U;
  boost::json::array patterns{boost::json::array{0, 2, 4, 2, 4, 6, 2}};
  boost::json::object notify{
      {"id", nullptr}, {"method", "mining.notify"},
      {"params", boost::json::array{
          "fixture-job", std::string(64U, '0'),
          riecoin::network::hex_encode(coinbase1), "", boost::json::array{},
          "20000000", "00035b00", "0000000068ad0000", true, 1,
          std::move(patterns)}}};
  auto work_ready = session.ingest(boost::json::serialize(notify));
  if (!work_ready.work_available || !work_ready.invalidate_current_work)
    throw std::runtime_error("initial clean notify fixture failed");
  const auto work0 = session.allocate_work({0, 1}, 0U, 65536U);
  const auto work1 = session.allocate_work({0, 2}, 65536U, 65536U);
  const auto fresh_target_same_factor = session.allocate_work({0, 3}, 0U, 65536U);
  if (fresh_target_same_factor.work_id == work0.work_id ||
      fresh_target_same_factor.target_hex == work0.target_hex ||
      work0.work_id.find("-0001-") == std::string::npos ||
      fresh_target_same_factor.work_id.find("-0003-") == std::string::npos)
    throw std::runtime_error("fresh target reused work/artifact identity");
  auto non_clean_notify = notify;
  auto& non_clean_params = non_clean_notify.at("params").as_array();
  non_clean_params[0] = "fixture-job-non-clean";
  non_clean_params[7] = "0000000068ad0001";
  non_clean_params[8] = false;
  auto non_clean_ready = session.ingest(boost::json::serialize(non_clean_notify));
  if (!non_clean_ready.work_available ||
      non_clean_ready.invalidate_current_work ||
      stage_dispatch_action(non_clean_ready, true, true, true) !=
          StageDispatchAction::none)
    throw std::runtime_error("non-clean notify invalidated valid work");
  const std::string target_golden =
      "80155078b9b566acf1c62a56de26fdae7e47fff4575561723ba1accd3906fd76648" +
      std::string(148U, '0');
  if (work0.target_hex != target_golden)
    throw std::runtime_error("target golden mismatch");
  if (riecoin::network::reconstruct_candidate_hex("3039", 8U, 0U, 5639U) !=
          "941771" ||
      riecoin::network::reconstruct_candidate_hex("94016a", 8U, 0U, 9389U) !=
          "1282781")
    throw std::runtime_error("Riecoin primorial alignment golden mismatch");
  if (work0.target_hex == work1.target_hex || work0.pattern != 0U ||
      work0.height != 0x011234U || work0.factor_origin == work1.factor_origin)
    throw std::runtime_error("work uniqueness/target fixture failed");
  auto submit = session.submit(work0,
      riecoin::network::make_nonce_v1_hex(8U, work0.factor_origin, 5639U, 0U), 5U);
  if (submit.outbound.size() != 1U ||
      submit.outbound[0].wire.find("mining.submit") == std::string::npos ||
      submit.events.size() != 1U ||
      !submit.events[0].contains("request_id"))
    throw std::runtime_error("submit fixture failed");
  auto accepted = session.ingest(R"({"id":2,"result":true,"error":null})");
  if (accepted.events.size() != 1U ||
      !accepted.events[0].contains("request_id") ||
      accepted.events[0].at("request_id").to_number<std::uint64_t>() != 2U)
    throw std::runtime_error("submit response correlation fixture failed");
  auto submit_stale = session.submit(work1,
      riecoin::network::make_nonce_v1_hex(8U, work1.factor_origin, 5639U, 0U), 6U);
  auto stale = session.ingest(
      R"({"id":3,"result":false,"error":[21,"Job not found",null]})");
  auto submit_reject = session.submit(work1,
      riecoin::network::make_nonce_v1_hex(8U, work1.factor_origin + 1U, 5639U, 0U), 5U);
  auto rejected = session.ingest(
      R"({"id":4,"result":false,"error":[20,"low difficulty share",null]})");
  if (rejected.events.at(0).at("pool_error_code").to_number<int>() != 20 ||
      rejected.events.at(0).at("pool_error_message").as_string() != "low difficulty share" ||
      !rejected.events.at(0).at("submissions_suspended").as_bool() || !session.fatal())
    throw std::runtime_error("pool rejection detail/fail-closed fixture failed");
  boost::json::object pool_message{{"method", "client.show_message"},
      {"params", boost::json::array{"never expose " + secret}}};
  auto redacted_message = session.ingest(boost::json::serialize(pool_message));
  if (boost::json::serialize(redacted_message.events.at(0)).find(secret) != std::string::npos ||
      boost::json::serialize(redacted_message.events.at(0)).find("[redacted]") == std::string::npos)
    throw std::runtime_error("pool message secret redaction fixture failed");
  auto malformed = session.ingest("{not-json");
  const auto status = session.status_event("fixture_status");
  if (status.at("accepted").to_number<std::uint64_t>() != 1U ||
      status.at("rejected").to_number<std::uint64_t>() != 1U ||
      status.at("stale").to_number<std::uint64_t>() != 1U ||
      status.at("errors").to_number<std::uint64_t>() != 1U)
    throw std::runtime_error("terminal counter fixture failed");

#ifdef _WIN32
  std::array<wchar_t, 32768> module_path{};
  const DWORD module_length = GetModuleFileNameW(
      nullptr, module_path.data(), static_cast<DWORD>(module_path.size()));
#else
  std::array<char,32768> module_path{};
  const auto module_length=readlink("/proc/self/exe",module_path.data(),module_path.size()-1);
#endif
  if (module_length == 0U || module_length >= module_path.size())
    throw std::runtime_error("fixture executable identity unavailable");
  const fs::path fixture_root = fs::temp_directory_path() /
      ("riecoin-network-fixture-" + std::to_string(GetCurrentProcessId()) + "-" +
       std::to_string(GetTickCount64()));
  const auto ack_deadline_checks = ack_deadline_self_tests(fixture_root, notify);
  const auto ingress_checks = pool_ingress_self_tests(notify);
  StageConfig fixture_config;
  fixture_config.executable = fs::path(module_path.data());
  fixture_config.live_state = fixture_root;
  fixture_config.gpu_uuid = "fixture-gpu";
  fixture_config.gpu_pci = "fixture-pci";
  fixture_config.primorial_number = 8U;
  fixture_config.primorial_offset = 5639U;
  fixture_config.difficulty_offset = 0U;
  fixture_config.prefix_arguments = {"--fixture-stage"};
  StageBridge fixture_bridge(fixture_config);
  WorkAssignment fixture_work = work0;
  fixture_work.work_id = "fixture-work";
  fixture_work.template_id = "fixture-template";
  fixture_work.target_hex = "3039";
  fixture_work.target_bits = 14U;
  fixture_work.target_offset_bits = 0U;  // Explicit non-consensus local fixture.
  fixture_work.factor_origin = 0U;
  fixture_work.positions = 1U;
  fixture_bridge.start(fixture_work);
  std::optional<riecoin::network::StageOutcome> fixture_outcome;
  const auto fixture_deadline = std::chrono::steady_clock::now() +
                                std::chrono::seconds(5);
  while (!fixture_outcome && std::chrono::steady_clock::now() < fixture_deadline) {
    fixture_outcome = fixture_bridge.poll();
    if (!fixture_outcome) Sleep(10U);
  }
  if (!fixture_outcome || fixture_outcome->shares.size() != 1U)
    throw std::runtime_error("spawn/monitor/result fixture failed");
  const auto stage_identity_checks = stage_identity_commandline_self_tests(
      fixture_config, fixture_work, fixture_root);
  const auto invalidation_checks = invalidation_self_tests(fixture_config, fixture_work, fixture_root);
  const auto streaming_checks = streaming_reader_self_tests(fixture_config, fixture_work, fixture_root) +
                                streaming_canary_self_tests(notify);
  if (!fixture_outcome->terminal_event.contains("component_q0_candidates_s") ||
      !fixture_outcome->terminal_event.contains("e2e_c_s") ||
      !fixture_outcome->terminal_event.contains("b_d") ||
      fixture_outcome->terminal_event.at("q0_entered").to_number<std::uint64_t>() != 1U ||
      fixture_outcome->terminal_event.at("q0_passed").to_number<std::uint64_t>() != 1U)
    throw std::runtime_error("component/e2e summary fixture failed");
  E2eWindow window_fixture;
  auto synthetic_batch = fixture_outcome->terminal_event;
  synthetic_batch["batch_wall_s"] = 30.0;
  const auto synthetic_summary = window_fixture.add(
      synthetic_batch, session.status_event("fixture_protocol_status"));
  if (!synthetic_summary ||
      synthetic_summary->at("measurement_layer").as_string() != "completed_stage_wall_pre_submit" ||
      std::abs(synthetic_summary->at("e2e_c_s").to_number<double>() -
               1.0 / 30.0) > 1e-15 ||
      std::abs(synthetic_summary->at("r").to_number<double>() - 1.0) > 1e-15 ||
      std::abs(synthetic_summary->at("b_d").to_number<double>() - 2880.0) > 1e-9)
    throw std::runtime_error("30-second e2e metric fixture failed");
  auto fixture_submit = session.submit(
      fixture_outcome->work, fixture_outcome->shares[0].nonce_v1_uint256_hex,
      fixture_outcome->shares[0].prime_count);
  if (!fixture_submit.outbound.empty() ||
      fixture_submit.events.size() != 1U ||
      fixture_submit.events[0].at("reason").as_string() != "local_fixture_cannot_be_submitted")
    throw std::runtime_error("offline fixture crossed network submission boundary");
  for (const std::uint32_t width : {1154U, 2565U, 3326U, 4096U}) {
    WorkAssignment high_width_work = fixture_work;
    high_width_work.work_id = "fixture-width" + std::to_string(width);
    high_width_work.target_hex = power_of_two_target(width);
    high_width_work.target_bits = width;
    high_width_work.factor_origin = static_cast<std::uint64_t>(width) * 1000U;
    fixture_bridge.start(high_width_work);
    std::optional<riecoin::network::StageOutcome> high_width_outcome;
    const auto width_deadline = std::chrono::steady_clock::now() +
                                std::chrono::seconds(5);
    while (!high_width_outcome &&
           std::chrono::steady_clock::now() < width_deadline) {
      high_width_outcome = fixture_bridge.poll();
      if (!high_width_outcome) Sleep(10U);
    }
    if (!high_width_outcome || !high_width_outcome->shares.empty() ||
        high_width_outcome->work.target_bits != width ||
        high_width_outcome->work.target_hex != high_width_work.target_hex ||
        high_width_outcome->work.factor_origin != high_width_work.factor_origin ||
        !high_width_outcome->terminal_event.at("r").is_null() ||
        high_width_outcome->terminal_event.at("r_defined").as_bool() ||
        !high_width_outcome->terminal_event.at("b_d").is_null())
      throw std::runtime_error("high-width stage transport fixture failed");
  }
  WorkAssignment unsupported_work = fixture_work;
  unsupported_work.work_id = "fixture-width4097";
  unsupported_work.target_hex = power_of_two_target(4097U);
  unsupported_work.target_bits = 4097U;
  bool width_blocked = false;
  try { fixture_bridge.start(unsupported_work); }
  catch (const std::runtime_error&) { width_blocked = true; }
  if (!width_blocked || fixture_bridge.running())
    throw std::runtime_error("unsupported target width did not fail closed");
  {
    RangeLedger fixture_ledger(fixture_root / "range-ledger.json");
    const auto first = fixture_ledger.reserve(2U, 10U);
    const auto second = fixture_ledger.reserve(2U, 10U);
    if (first.second != 0U || second.second != 0U || first.first == second.first)
      throw std::runtime_error("range ledger target-local/nonce uniqueness fixture failed");
  }
  {
    RangeLedger reopened_ledger(fixture_root / "range-ledger.json");
    const auto third = reopened_ledger.reserve(2U, 10U);
    if (third.second != 0U)
      throw std::runtime_error("range ledger restart fixture failed");
  }
  {
    const auto legacy_path = fixture_root / "range-ledger-v1.json";
    atomic_write(legacy_path,
        R"({"schema":"riecoin-live-range-ledger-v1","nonce_width":2,"next_extra_nonce2":"1234","next_factor_origin":1282047737856})");
    RangeLedger migrated(legacy_path);
    const auto first = migrated.reserve(2U, 10U);
    const auto next = migrated.reserve(2U, 10U);
    if (riecoin::network::hex_encode(first.first) != "04d2" ||
        riecoin::network::hex_encode(next.first) != "04d3" ||
        first.second != 0U || next.second != 0U ||
        read_json(legacy_path).as_object().at("schema").as_string() !=
            "riecoin-live-range-ledger-v2")
      throw std::runtime_error("legacy ledger migration reused nonce or invalid origin");
  }
  auto clean_notify = non_clean_notify;
  auto& clean_params = clean_notify.at("params").as_array();
  clean_params[0] = "fixture-job-clean";
  clean_params[8] = true;
  auto clean_ready = session.ingest(boost::json::serialize(clean_notify));
  if (!clean_ready.work_available || !clean_ready.invalidate_current_work ||
      stage_dispatch_action(clean_ready, true, true, true) !=
          StageDispatchAction::replace ||
      stage_dispatch_action(clean_ready, true, true, false) !=
          StageDispatchAction::start)
    throw std::runtime_error("clean notify did not invalidate current work");
  auto locally_invalidated = session.submit(work1, std::string(64U, '3'), 5U);
  if (!locally_invalidated.outbound.empty() ||
      locally_invalidated.events.size() != 1U ||
      locally_invalidated.events[0].at("phase").as_string() != "share_stale")
    throw std::runtime_error("clean notify did not block old-work submission");
  auto changed_prevhash_notify = clean_notify;
  auto& changed_prevhash_params = changed_prevhash_notify.at("params").as_array();
  changed_prevhash_params[0] = "fixture-job-prevhash";
  changed_prevhash_params[1] = std::string(63U, '0') + "1";
  changed_prevhash_params[8] = false;
  auto changed_prevhash_ready =
      session.ingest(boost::json::serialize(changed_prevhash_notify));
  if (!changed_prevhash_ready.work_available ||
      !changed_prevhash_ready.invalidate_current_work ||
      stage_dispatch_action(changed_prevhash_ready, true, true, true) !=
          StageDispatchAction::replace)
    throw std::runtime_error("changed prevhash did not invalidate current work");
  fs::remove_all(fixture_root);
  for (const auto* group : {&start.events, &subscribed.events, &authorized.events,
                            &work_ready.events, &non_clean_ready.events,
                            &submit.events, &accepted.events,
                            &submit_stale.events, &stale.events,
                            &submit_reject.events, &rejected.events,
                            &malformed.events, &fixture_submit.events,
                            &clean_ready.events, &locally_invalidated.events,
                            &changed_prevhash_ready.events})
    for (const auto& event : *group)
      if (boost::json::serialize(event).find(secret) != std::string::npos)
        throw std::runtime_error("secret appeared in structured event");
  auto observed_summary = boost::json::parse(R"({
    "counts":{"q0_passed":10},
    "funnel":{"member_prp_passed":[5,4,3,2,1,0]},
    "rlow":{"strict_prefix_counts":[100,10,5,1,0,0,0,0],
            "r_vector":[10,2,5,null,null,null,null],"r_global":null,
            "q7_exact":0,"q7_exact_s":0}
  })").as_object();
  boost::json::object observed_event;
  riecoin::network::append_stage_observability(observed_event, observed_summary);
  if (observed_event.at("member_tested").as_array().size() != 6U ||
      observed_event.at("member_tested").as_array()[5].to_number<std::uint64_t>() != 10U ||
      observed_event.at("q7_exact").to_number<std::uint64_t>() != 0U ||
      !observed_event.at("r_vector").as_array()[6].is_null())
    throw std::runtime_error("RLOW measured observability relay fixture failed");
  auto invalid_observed_summary = observed_summary;
  invalid_observed_summary.at("rlow").as_object().at("q7_exact") = 1U;
  bool invalid_q7_rejected = false;
  try {
    riecoin::network::append_stage_observability(observed_event, invalid_observed_summary);
  } catch (const std::exception&) { invalid_q7_rejected = true; }
  if (!invalid_q7_rejected)
    throw std::runtime_error("RLOW invented Q7 observability was not rejected");
  boost::json::object live_rate;
  riecoin::network::append_live_wall_rate(live_rate, 1000U, 100.0, 20.0);
  if (live_rate.at("e2e_c_s").to_number<double>() != 50.0 ||
      live_rate.at("component_q0_candidates_s").to_number<double>() != 100.0 ||
      live_rate.at("bridge_elapsed_s").to_number<double>() != 20.0)
    throw std::runtime_error("live component rate leaked into E2E wall rate");
  bool invalid_wall_rejected = false;
  try {
    riecoin::network::append_live_wall_rate(live_rate, 1000U, 100.0, 0.0);
  } catch (const std::exception&) { invalid_wall_rejected = true; }
  if (!invalid_wall_rejected)
    throw std::runtime_error("undefined live wall rate was not rejected");
  // Reproduce the real rejected canary's header target and consensus boundary.
  WorkAssignment consensus_work;
  consensus_work.target_hex =
      "de52e882bbc01bb1b99d268b542ad91ee845d6c6520b97606f9c1a0f02dddc031e8" +
      std::string(222U, '0');
  consensus_work.target_bits = 1156U;
  consensus_work.target_offset_bits = 891U;
  consensus_work.factor_origin = 0U;
  consensus_work.positions = 524288U;
  consensus_work.primorial_number = 114U;
  constexpr std::uint64_t offset = 114023297140211ULL;
  riecoin::network::require_consensus_factor_window(
      consensus_work, 114U, offset, 6118332304ULL);
  ++consensus_checks;
  auto oversized_primorial_work = consensus_work;
  const cpp_int oversized_target = (cpp_int(1) << 1155U) + (cpp_int(14) << 891U);
  oversized_primorial_work.target_hex = oversized_target.str(0, std::ios_base::hex);
  bool oversized_primorial_blocked = false;
  try {
    riecoin::network::require_consensus_factor_window(
        oversized_primorial_work, 118U, offset, 1U);
  } catch (const std::exception&) { oversized_primorial_blocked = true; }
  if (!oversized_primorial_blocked)
    throw std::runtime_error("oversized primorial escaped Core consensus guard");
  const auto single_factor_count = riecoin::network::select_consensus_primorial(
      oversized_primorial_work, 65535U, offset, 1U);
  if (single_factor_count >= 118U)
    throw std::runtime_error("selector admitted oversized primorial");
  riecoin::network::require_consensus_factor_window(
      oversized_primorial_work, single_factor_count, offset, 1U);
  ++consensus_checks;
  bool first_outside_blocked = false;
  try {
    riecoin::network::require_consensus_factor_window(
        consensus_work, 114U, offset, 6118332305ULL);
  } catch (const std::exception&) { first_outside_blocked = true; }
  if (!first_outside_blocked)
    throw std::runtime_error("consensus Fmax+1 was not blocked");
  ++consensus_checks;
  for (const std::uint64_t factor : {
      1282186755875ULL, 1282223400605ULL, 1283446379849ULL, 1284006410036ULL,
      1284545091248ULL, 1285239789998ULL, 1285666300302ULL, 1286276517260ULL,
      1286621057469ULL, 1287495749362ULL}) {
    bool blocked = false;
    try {
      riecoin::network::require_consensus_nonce(consensus_work,
          riecoin::network::make_nonce_v1_hex(114U, factor, offset, 0U), 0U);
    } catch (const std::exception&) { blocked = true; }
    if (!blocked) throw std::runtime_error("known invalid canary nonce escaped guard");
    ++consensus_checks;
  }
  // Fit the WHOLE maximum session, rather than reset origin and overflow again.
  constexpr std::uint64_t session_span = 34359738368ULL;
  for (const std::uint32_t width :
       {799U, 800U, 832U, 940U, 1024U, 1100U, 1152U, 1156U, 1200U, 1280U,
        1600U, 2048U, 4096U}) {
    auto geometry = consensus_work;
    geometry.target_hex = power_of_two_target(width);
    geometry.target_bits = width;
    geometry.target_offset_bits = width - 265U;
    const auto count = riecoin::network::select_consensus_primorial(
        geometry, 114U, offset, session_span);
    riecoin::network::require_consensus_factor_window(
        geometry, count, offset, session_span);
    if (count < 114U) {
      bool larger_blocked = false;
      try {
        riecoin::network::require_consensus_factor_window(
            geometry, count + 1U, offset, session_span);
      } catch (const std::exception&) { larger_blocked = true; }
      if (!larger_blocked) throw std::runtime_error("selected primorial is not maximal");
    }
    ++consensus_checks;
  }
  // At exact divisibility the alignment remains one full primorial, not zero.
  auto aligned_work = consensus_work;
  const cpp_int aligned_target = cpp_int(9699690U) << (891U + 241U);
  aligned_work.target_hex = aligned_target.str(0, std::ios_base::hex);
  aligned_work.primorial_number = 8U;
  riecoin::network::require_consensus_factor_window(aligned_work, 8U, 5639U, 10U);
  const cpp_int aligned_candidate("0x" +
      riecoin::network::reconstruct_candidate_hex(aligned_work.target_hex, 8U, 0U, 5639U));
  if (aligned_candidate - aligned_target != 9699690U + 5639U)
    throw std::runtime_error("divisible-target consensus alignment regressed");
  ++consensus_checks;
  boost::json::object pass{{"schema", riecoin::network::kEventSchema},
                           {"phase", "self_test"}, {"terminal_status", "PASS"},
                           {"tests", 41U + consensus_checks + canary_checks + ack_deadline_checks + ingress_checks + graceful_checks + member_telemetry_checks + invalidation_checks + streaming_checks + stage_identity_checks},
                           {"pool_ingress_checks", ingress_checks},
                           {"stage_identity_checks", stage_identity_checks},
                           {"streaming_checks", streaming_checks},
                           {"invalidation_checks", invalidation_checks},
                           {"member_telemetry_checks", member_telemetry_checks},
                           {"graceful_stop_checks", graceful_checks},
                           {"ack_deadline_checks", ack_deadline_checks},
                           {"canary_checks", canary_checks},
                           {"consensus_checks", consensus_checks},
                           {"network_used", false},
                           {"gpu_used", false}};
  emit(std::move(pass));
  return 0;
}

int stage_fixture(const Options& options) {
  const PoolConfig config = load_pool_config(options.config);
  if (!stage_supports_network_batch(options.stage_exe))
    throw std::runtime_error("stage fixture lacks network-batch capability");
  StageConfig stage_config;
  stage_config.executable = options.stage_exe;
  stage_config.live_state = options.live_state;
  stage_config.gpu_uuid = config.gpu_uuid;
  stage_config.gpu_pci = config.gpu_pci;
  stage_config.device_index = options.device_index;
  stage_config.primorial_number = options.primorial_number;
  stage_config.primorial_offset = options.primorial_offset;
  stage_config.difficulty_offset = options.difficulty_offset;
  stage_config.production_session_seconds = options.production_session_seconds;
  stage_config.production_max_batches = options.production_max_batches;
  stage_config.rejected_audit_per_stage = options.rejected_audit_per_stage;
  StageBridge bridge(std::move(stage_config));
  WorkAssignment work;
  work.work_id = "local-width1154-" + std::to_string(GetTickCount64());
  work.template_id = "local-network-batch-fixture";
  work.pool_job_id = "offline";
  work.extra_nonce2_hex = "00";
  work.ntime_submit_hex = "0000000000000000";
  work.target_hex = power_of_two_target(1154U);
  work.target_bits = 1154U;
  work.pattern = 0U;
  work.factor_origin = options.factor_origin;
  work.positions = options.positions;
  bridge.start(work);
  std::optional<riecoin::network::StageOutcome> outcome;
  const auto deadline = std::chrono::steady_clock::now() +
      (options.production_session_seconds == 0U
           ? std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                 std::chrono::minutes(5))
           : std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                 std::chrono::seconds(options.production_session_seconds + 120U)));
  while (!outcome && std::chrono::steady_clock::now() < deadline) {
    for (auto& progress : bridge.drain_progress_events()) emit(std::move(progress));
    outcome = bridge.poll();
    if (!outcome) Sleep(50U);
  }
  if (!outcome) {
    (void)bridge.cancel("local_fixture_timeout");
    throw std::runtime_error("network-batch fixture timed out");
  }
  auto event = std::move(outcome->terminal_event);
  event["phase"] = "local_stage_fixture";
  event["network_used"] = false;
  event["gpu_used"] = true;
  emit(std::move(event));
  return 0;
}

int config_check(const Options& options) {
  const PoolConfig config = load_pool_config(options.config);
  Credentials credentials = load_credentials(config.credential_source, config);
  emit({{"schema", riecoin::network::kEventSchema}, {"phase", "config_check"},
        {"endpoint_bound", true}, {"credential_present", true},
        {"payout_locally_bound", true},
        {"remote_account_payout_attested", false},
        {"network_mining_enabled", config.network_enabled},
        {"minimum_prime_count", config.minimum_prime_count},
        {"observability_gate", config.observability_gate},
        {"terminal_status", "PASS"}, {"network_used", false},
        {"gpu_used", false}});
  return 0;
}

SOCKET connect_pool(const PoolConfig& config) {
#ifdef _WIN32
  WSADATA data{};
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
    throw std::runtime_error("Winsock initialization failed");
#endif
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_protocol = IPPROTO_TCP;
  addrinfo* addresses = nullptr;
  const std::string port = std::to_string(config.port);
  if (getaddrinfo(config.host.c_str(), port.c_str(), &hints, &addresses) != 0)
    throw std::runtime_error("pool DNS resolution failed");
  SOCKET result = INVALID_SOCKET;
  for (auto* address = addresses; address; address = address->ai_next) {
    result = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    if (result != INVALID_SOCKET &&
        connect(result, address->ai_addr, static_cast<int>(address->ai_addrlen)) == 0)
      break;
    if (result != INVALID_SOCKET) closesocket(result);
    result = INVALID_SOCKET;
  }
  freeaddrinfo(addresses);
  if (result == INVALID_SOCKET) throw std::runtime_error("pool connection failed");
#ifndef _WIN32
  if(result>=FD_SETSIZE||fcntl(result,F_SETFD,FD_CLOEXEC)!=0){
    close(result);throw std::runtime_error("pool descriptor not usable");
  }
#endif
  return result;
}

int live(const Options& requested_options) {
  Options options = requested_options;
  const PoolConfig config = load_pool_config(options.config);
  if (!config.network_enabled ||
      config.observability_gate != "ready-full-horizon-network-runtime")
    throw std::runtime_error("live network gate is closed");
  if (!stage_supports_network_batch(options.stage_exe))
    throw std::runtime_error("stage lacks mandatory --network-batch/--factor-origin contract");
  g_protocol_event_journal = options.live_state / "protocol-events.jsonl";
  if (options.live_stage_limit != 0U && !config.canary_reservations.empty()) {
    const auto stage_sha = riecoin::network::stage_executable_sha256(options.stage_exe);
    options.production_max_batches = canary_reserved_batches(options, config, stage_sha);
    if (options.production_max_batches != requested_options.production_max_batches)
      emit({{"schema", riecoin::network::kEventSchema},
            {"phase", "canary_reservation_configured"}, {"runtime_sha256", stage_sha},
            {"gpu_uuid", config.gpu_uuid}, {"positions", options.positions},
            {"measured_seconds", options.production_session_seconds},
            {"requested_batches", requested_options.production_max_batches},
            {"effective_batches", options.production_max_batches},
            {"terminal_status", "configured"}});
  }
  Credentials credentials = load_credentials(config.credential_source, config);
  RangeLedger ledger(options.live_state / "range-ledger.json",
                     options.factor_origin);
  E2eWindow e2e_window;
  std::uint32_t backoff_seconds = 1U;
  bool initial_authorize_attempted = false;
  bool ever_authorized = false;
  NetworkCanary canary(options.live_stage_limit);
  GracefulStop stop;
  std::uint64_t connection_number = 0U;
  for (;;) {
    SOCKET socket = INVALID_SOCKET;
    std::unique_ptr<StageBridge> stage;
    std::unique_ptr<StratumSession> protocol;
    const auto connection_begin = std::chrono::steady_clock::now();
    const std::string connection_id = std::to_string(GetCurrentProcessId()) + "-" +
        std::to_string(GetTickCount64()) + "-" + std::to_string(connection_number++);
    try {
      protocol = std::make_unique<StratumSession>(credentials.username,
          credentials.password, options.difficulty_offset, config.minimum_prime_count);
      auto& session = *protocol;
      StageConfig stage_config;
      stage_config.executable = options.stage_exe;
      stage_config.live_state = options.live_state;
      stage_config.gpu_uuid = config.gpu_uuid;
      stage_config.gpu_pci = config.gpu_pci;
      stage_config.device_index = options.device_index;
      stage_config.primorial_number = options.primorial_number;
      stage_config.primorial_offset = options.primorial_offset;
      stage_config.difficulty_offset = options.difficulty_offset;
      stage_config.production_session_seconds = options.production_session_seconds;
      stage_config.production_max_batches = options.production_max_batches;
      stage_config.rejected_audit_per_stage = options.rejected_audit_per_stage;
      stage = std::make_unique<StageBridge>(std::move(stage_config));
      socket = connect_pool(config);
      u_long nonblocking = 1UL;
      if (ioctlsocket(socket, FIONBIO, &nonblocking) != 0)
        throw std::runtime_error("pool nonblocking mode failed");
      emit({{"schema", riecoin::network::kEventSchema}, {"phase", "connected"},
            {"host", config.host}, {"port", config.port},
            {"accepted", 0}, {"rejected", 0}, {"stale", 0}, {"errors", 0},
            {"terminal_status", "running"}});
      handle_dispatch(socket, session.start(), session, ledger, *stage,
                      options, config, initial_authorize_attempted,
                      ever_authorized, canary);
      riecoin::network::PoolIngress ingress;
      struct PendingLiveProof {
        WorkAssignment work;
        riecoin::network::ExactShare share;
      };
      std::deque<PendingLiveProof> pending_live_proofs;
      const auto handshake_begin = std::chrono::steady_clock::now();
      auto last_pool_message = handshake_begin;
      std::optional<std::chrono::steady_clock::time_point> subscribed_at;
      std::optional<std::chrono::steady_clock::time_point> authorized_at;
      const auto receive_pool = [&]() {
        return ingress.drain(
            [&](char* data, std::size_t capacity) -> std::ptrdiff_t {
              const int bytes = recv(socket, data, static_cast<int>(capacity), 0);
              if (bytes == SOCKET_ERROR) {
                const int error = WSAGetLastError();
                if (error == WSAEWOULDBLOCK) return -1;
                throw std::runtime_error("pool receive failed; winsock=" + std::to_string(error));
              }
              if (bytes > 0) last_pool_message = std::chrono::steady_clock::now();
              return bytes;
            },
            [&](const std::string& line) {
              handle_dispatch(socket, session.ingest(line), session, ledger,
                  *stage, options, config, initial_authorize_attempted,
                  ever_authorized, canary, !stop.requested());
            });
      };
      const auto flush_submissions = [&]() {
        for (unsigned i = 0U; i < 8U; ++i) {
          // Verification/receipt writes can outlast the preceding socket poll.
          // Consume clean_jobs before constructing/registering ANY submission.
          // On a partial frame or receive-budget boundary, proofs stay queued.
          if (!receive_pool()) return;
          std::optional<Dispatch> submission;
          if (canary.enabled()) {
            submission = canary.next_submission(session);
          } else if (!pending_live_proofs.empty()) {
            const auto& proof = pending_live_proofs.front();
            submission = submit_validated_proof(session, proof.work, proof.share);
            pending_live_proofs.pop_front();
          }
          if (!submission) return;
          handle_dispatch(socket, std::move(*submission), session, ledger, *stage,
              options, config, initial_authorize_attempted, ever_authorized,
              canary, !stop.requested());
        }
      };
      for (;;) {
        if (stop.poll_file(options.live_state / "stop-request.json", options.control_token)) {
          stage->request_operator_drain();
          auto draining = session.status_event("graceful_draining");
          draining["control_request_id"] = stop.request_id();
          draining["terminal_status"] = "finishing_stage_and_pending_acks";
          emit(std::move(draining));
        }
        if (stop.expired(GracefulStop::Clock::now()))
          throw FatalNetworkError("graceful_stop_deadline_exceeded");
        if (session.submissions_expired())
          throw FatalNetworkError("submission_ack_deadline_exceeded");
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(socket, &readable);
        timeval timeout{0, 200000};
        const int ready = select(static_cast<int>(socket)+1, &readable, nullptr, nullptr, &timeout);
        if (ready == SOCKET_ERROR) throw std::runtime_error("pool select failed");
        if (ready > 0 && FD_ISSET(socket, &readable)) (void)receive_pool();
        flush_submissions();
        for (auto& progress : stage->drain_progress_events()) emit(std::move(progress));
        // Bounded replay quantum keeps notify/ACK reception live. Only complete
        // records below the child's fsync watermark may cross this boundary.
        const auto proof_turn_started = std::chrono::steady_clock::now();
        for (unsigned proof_index = 0U; proof_index < 8U; ++proof_index) {
          if (!pending_live_proofs.empty()) break;
          if (proof_index != 0U && std::chrono::steady_clock::now() - proof_turn_started >=
                                      std::chrono::milliseconds(50)) break;
          auto proof = stage->poll_exact_proof();
          if (!proof) break;
          emit(proof->admission_event);  // Per-work receipt already flushed as well.
          canary.proof_admitted(*proof);
          if (!canary.enabled())
            pending_live_proofs.push_back({std::move(proof->work), std::move(proof->share)});
          flush_submissions();
        }
        if (auto outcome = pending_live_proofs.empty() ? stage->poll() : std::nullopt) {
          emit(outcome->terminal_event);
          for (const auto& share : outcome->shares)
            if (!share.previously_admitted)
              emit(riecoin::network::scientific_proof_event(outcome->work, share));
          canary.stage_completed(*outcome, NetworkCanary::Clock::now());
          if (!canary.enabled()) {
            if (auto summary = e2e_window.add(
                    outcome->terminal_event,
                    session.status_event("protocol_status")))
              emit(std::move(*summary));
            for (const auto& share : outcome->shares) {
              if (share.previously_admitted) continue;
              pending_live_proofs.push_back({outcome->work, share});
            }
            flush_submissions();
          }
          if (canary.draining()) {
            auto draining = session.status_event("network_canary_draining");
            draining["work_id"] = outcome->work.work_id;
            draining["live_stage_limit"] = options.live_stage_limit;
            draining["queued_submissions"] = canary.queued_submissions();
            draining["drain_timeout_s"] = NetworkCanary::drain_timeout.count();
            draining["terminal_status"] = "waiting_for_correlated_submissions";
            emit(std::move(draining));
          }
          if (!stop.requested() && canary.allows_stage_start() && session.authorized() &&
              session.has_template() && !stage->running())
            start_next_batch(session, ledger, *stage, options, config, canary);
        }
        flush_submissions();
        const auto now = std::chrono::steady_clock::now();
        if (canary.enabled())
          if (auto terminal = canary.poll(session.status_event("protocol_status"), now)) {
            const bool completed = terminal->at("terminal_status").as_string() == "completed";
            if (!completed && !session.reconnect_allowed()) {
              auto receipt = persist_session_before_reset(options.live_state, connection_id,
                  session, std::string(terminal->at("error_class").as_string().c_str()), false, now);
              emit_session_terminal(receipt);
            }
            emit_closed_session_status(std::move(*terminal));
            closesocket(socket);
            return completed ? 0 : 1;
          }
        if (session.submissions_expired(now))
          throw FatalNetworkError("submission_ack_deadline_exceeded");
        if (stop.ready(stage->running(), session.pending_submissions()) &&
            canary.queued_submissions() == 0U && pending_live_proofs.empty()) {
          auto receipt = persist_session_before_reset(options.live_state, connection_id,
              session, "operator_graceful_stop", false, now);
          emit_session_terminal(receipt);
          auto stopped = receipt.snapshot;
          stopped["phase"] = "stopped";
          stopped["control_request_id"] = stop.request_id();
          stopped["terminal_status"] = "graceful_stopped";
          emit_closed_session_status(std::move(stopped));
          closesocket(socket);
          return 0;
        }
        if (session.subscribed() && !subscribed_at) subscribed_at = now;
        if (session.authorized() && !authorized_at) authorized_at = now;
        if (!session.subscribed() && now - handshake_begin > std::chrono::seconds(20))
          throw std::runtime_error("pool subscribe deadline exceeded");
        if (session.subscribed() && !session.authorized() && subscribed_at &&
            now - *subscribed_at > std::chrono::seconds(20))
          throw FatalNetworkError("pool authorize deadline exceeded");
        if (session.authorized() && !session.has_template() && authorized_at &&
            now - *authorized_at > std::chrono::seconds(60))
          throw std::runtime_error("pool first-notify deadline exceeded");
        if (now - last_pool_message > std::chrono::seconds(120))
          throw std::runtime_error("pool inactivity deadline exceeded");
      }
    } catch (const FatalNetworkError& error) {
      if (protocol) {
        auto receipt = persist_session_before_reset(options.live_state, connection_id,
            *protocol, error.what(), false);
        emit_session_terminal(receipt);
      }
      if (stage) {
        if (auto cancelled = stage->cancel("fatal_pool_error"))
          emit(std::move(*cancelled));
      }
      if (socket != INVALID_SOCKET) closesocket(socket);
      if (canary.enabled()) {
        emit_closed_session_status(canary.failure(protocol ? protocol->status_event("protocol_status")
                                     : boost::json::object{}, error.what()));
        return 1;
      }
      auto stopped = protocol ? protocol->status_event("stopped") : boost::json::object{
          {"schema", riecoin::network::kEventSchema}, {"phase", "stopped"},
          {"submitted", 0}, {"accepted", 0}, {"rejected", 0}, {"stale", 0},
          {"errors", 0}, {"pending_submissions", 0}};
      stopped["error_class"] = error.what();
      stopped["backend_errors"] = 1U;
      if (stopped.at("errors").to_number<std::uint64_t>() == 0U) stopped["errors"] = 1U;
      stopped["terminal_status"] = "operator_relaunch_required";
      emit_closed_session_status(std::move(stopped));
      return 1;
    } catch (const std::exception& error) {
      std::optional<SessionTerminalReceipt> receipt;
      if (protocol) {
        receipt = persist_session_before_reset(options.live_state, connection_id,
            *protocol, error.what(), !canary.enabled() && !stop.requested());
        emit_session_terminal(*receipt);
      }
      if (stage) {
        if (auto cancelled = stage->cancel("connection_or_stage_error"))
          emit(std::move(*cancelled));
      }
      if (socket != INVALID_SOCKET) closesocket(socket);
      if (canary.enabled()) {
        // A new connection cannot recover this session's correlated pending IDs.
        // Never silently rerun a canary or erase its unanswered submissions.
        emit_closed_session_status(canary.failure(protocol ? protocol->status_event("protocol_status")
                                     : boost::json::object{}, error.what()));
        return 1;
      }
      if (receipt && (!receipt->reconnect_allowed || stop.requested())) {
        auto stopped = receipt->snapshot;
        stopped["phase"] = "stopped";
        stopped["terminal_status"] = receipt->unknown_outcomes.empty()
            ? "operator_stop_interrupted" : "outcomes_unknown";
        if (stopped.at("errors").to_number<std::uint64_t>() == 0U) stopped["errors"] = 1U;
        emit_closed_session_status(std::move(stopped));
        return 1;
      }
      const auto stable_seconds = std::chrono::duration_cast<std::chrono::seconds>(
          std::chrono::steady_clock::now() - connection_begin).count();
      if (stable_seconds >= 60) backoff_seconds = 1U;
      auto reconnecting = receipt ? receipt->snapshot : boost::json::object{
          {"schema", riecoin::network::kEventSchema}, {"submitted", 0},
          {"accepted", 0}, {"rejected", 0}, {"stale", 0}, {"errors", 0},
          {"pending_submissions", 0}};
      reconnecting["phase"] = "reconnecting";
      reconnecting["error_class"] = error.what();
      reconnecting["backoff_s"] = backoff_seconds;
      reconnecting["backend_errors"] = 1U;
      if (reconnecting.at("errors").to_number<std::uint64_t>() == 0U) reconnecting["errors"] = 1U;
      reconnecting["terminal_status"] = "retrying";
      emit_closed_session_status(std::move(reconnecting));
      Sleep(backoff_seconds * 1000U);
      backoff_seconds = std::min<std::uint32_t>(30U, backoff_seconds * 2U);
    }
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc > 1 && std::string(argv[1]) == "--fixture-stage")
      return fixture_stage(argc, argv);
    const Options options = parse_options(argc, argv);
    if (options.self_test) return self_test();
    if (options.config_check) return config_check(options);
    if (options.stage_fixture) return stage_fixture(options);
    return live(options);
  } catch (const std::exception& error) {
    // All credential-bearing wire messages are deliberately excluded from
    // exceptions and logs. Only bounded local error classes reach this sink.
    emit({{"schema", riecoin::network::kEventSchema}, {"phase", "error"},
          {"error_class", error.what()}, {"accepted", 0}, {"rejected", 0},
          {"stale", 0}, {"errors", 1}, {"terminal_status", "FAIL"}});
    return 1;
  }
}
