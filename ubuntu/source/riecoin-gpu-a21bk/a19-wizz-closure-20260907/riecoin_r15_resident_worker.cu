#include <atomic>

namespace riecoin_r15_worker_hook {
inline std::atomic_bool stop_requested{false};
}

#define RIECOIN_RLOW_RESIDENT_BUNDLE_STOP_REQUESTED() \
  (::riecoin_r15_worker_hook::stop_requested.load(std::memory_order_acquire))
#define main riecoin_rlow_resident_epoch_entry
#ifndef RIECOIN_RLOW_RESIDENT_ENGINE_SOURCE_PARENT
#define RIECOIN_RLOW_RESIDENT_ENGINE_SOURCE_PARENT "../riecoin-rlow-e2e-narrow1152.cu"
#endif
#ifndef RIECOIN_RLOW_RESIDENT_ENGINE_SOURCE_FLAT
#define RIECOIN_RLOW_RESIDENT_ENGINE_SOURCE_FLAT "riecoin-rlow-e2e-narrow1152.cu"
#endif
#if __has_include(RIECOIN_RLOW_RESIDENT_ENGINE_SOURCE_PARENT)
#include RIECOIN_RLOW_RESIDENT_ENGINE_SOURCE_PARENT
#else
#include RIECOIN_RLOW_RESIDENT_ENGINE_SOURCE_FLAT
#endif
#undef main
#undef RIECOIN_RLOW_RESIDENT_BUNDLE_STOP_REQUESTED

#include "r15_resident_wire.hpp"

#include <cuda_runtime.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32
#error "R161 resident worker currently requires inherited Windows pipes"
#endif

namespace {

namespace fs = std::filesystem;
namespace wire = riecoin::resident::wire;

constexpr std::uintmax_t kArtifactLimit = 16u * 1024u * 1024u;
constexpr std::size_t kRecordLimit = 1024u * 1024u;

struct WorkerConfig {
  int device{-1};
  std::string expected_uuid;
  std::string expected_pci;
  std::string gpu_identity_sha256;
  std::string runtime_sha256;
  std::string engine_profile{"R15-AD6598"};
  std::uint32_t production_session_seconds{86400u};
  std::uint32_t rejected_audit_per_stage{8u};
  bool self_test{false};
};

std::uint64_t parse_worker_u64(const char* text, const char* name) {
  char* end = nullptr;
  errno = 0;
  const auto value = std::strtoull(text, &end, 0);
  if (errno != 0 || end == text || *end != '\0')
    throw std::runtime_error(std::string("invalid worker ") + name);
  return static_cast<std::uint64_t>(value);
}

WorkerConfig parse_worker_config(int argc, char** argv) {
  WorkerConfig value;
  for (int i = 1; i < argc; ++i) {
    const std::string argument(argv[i]);
    auto need = [&](const char* name) -> const char* {
      if (++i >= argc) throw std::runtime_error(std::string("missing ") + name);
      return argv[i];
    };
    if (argument == "--worker-self-test") value.self_test = true;
    else if (argument == "--device")
      value.device = static_cast<int>(parse_worker_u64(need("--device"), "device"));
    else if (argument == "--expect-uuid") value.expected_uuid = need("--expect-uuid");
    else if (argument == "--expect-pci") value.expected_pci = need("--expect-pci");
    else if (argument == "--gpu-identity-sha256")
      value.gpu_identity_sha256 = need("--gpu-identity-sha256");
    else if (argument == "--runtime-sha256")
      value.runtime_sha256 = need("--runtime-sha256");
    else if (argument == "--engine-profile") value.engine_profile = need("--engine-profile");
    else if (argument == "--production-session-seconds") {
      const auto parsed = parse_worker_u64(need("--production-session-seconds"),
                                           "production session seconds");
      if (parsed > std::numeric_limits<std::uint32_t>::max())
        throw std::runtime_error("worker production session exceeds u32");
      value.production_session_seconds = static_cast<std::uint32_t>(parsed);
    } else if (argument == "--rejected-audit-per-stage") {
      const auto parsed = parse_worker_u64(need("--rejected-audit-per-stage"),
                                           "rejected audit count");
      if (parsed > std::numeric_limits<std::uint32_t>::max())
        throw std::runtime_error("worker rejected audit exceeds u32");
      value.rejected_audit_per_stage = static_cast<std::uint32_t>(parsed);
    } else {
      throw std::runtime_error("unknown resident worker option: " + argument);
    }
  }
  if (!value.self_test &&
      (value.device < 0 || value.expected_uuid.empty() || value.expected_pci.empty() ||
       !wire::exact_hex(value.gpu_identity_sha256, 64u) ||
       !wire::exact_hex(value.runtime_sha256, 64u) || value.engine_profile.empty() ||
       value.production_session_seconds < 30u ||
       value.rejected_audit_per_stage > 1024u))
    throw std::runtime_error("incomplete resident worker identity/configuration");
  return value;
}

void read_exact(HANDLE input, std::uint8_t* output, std::size_t size) {
  std::size_t consumed = 0u;
  while (consumed != size) {
    DWORD received = 0u;
    const DWORD request = static_cast<DWORD>((std::min)(
        size - consumed, static_cast<std::size_t>(std::numeric_limits<DWORD>::max())));
    if (!ReadFile(input, output + consumed, request, &received, nullptr) || received == 0u)
      throw std::runtime_error(consumed == 0u
          ? "resident control pipe closed" : "resident control frame truncated");
    consumed += received;
  }
}

std::optional<wire::Frame> read_frame(HANDLE input) {
  std::array<std::uint8_t, wire::kHeaderBytes> raw{};
  DWORD received = 0u;
  if (!ReadFile(input, raw.data(), static_cast<DWORD>(raw.size()), &received, nullptr)) {
    if (GetLastError() == ERROR_BROKEN_PIPE) return {};
    throw std::runtime_error("resident control header read failed");
  }
  if (received == 0u) return {};
  if (received < raw.size())
    read_exact(input, raw.data() + received, raw.size() - received);
  const auto header = wire::decode_header(raw);
  std::vector<std::uint8_t> encoded(raw.begin(), raw.end());
  encoded.resize(wire::kHeaderBytes + header.payload_bytes);
  if (header.payload_bytes != 0u)
    read_exact(input, encoded.data() + wire::kHeaderBytes, header.payload_bytes);
  return wire::decode_frame(encoded);
}

void write_frame(HANDLE output, const std::vector<std::uint8_t>& encoded) {
  std::size_t committed = 0u;
  while (committed != encoded.size()) {
    DWORD written = 0u;
    const DWORD request = static_cast<DWORD>((std::min)(
        encoded.size() - committed,
        static_cast<std::size_t>(std::numeric_limits<DWORD>::max())));
    if (!WriteFile(output, encoded.data() + committed, request, &written, nullptr) ||
        written == 0u)
      throw std::runtime_error("resident event pipe write failed");
    committed += written;
  }
  FlushFileBuffers(output);
}

std::string uuid_text(const cudaUUID_t& uuid) {
  std::ostringstream text;
  text << "GPU-" << std::hex << std::setfill('0');
  for (int i = 0; i != 16; ++i) {
    text << std::setw(2)
         << static_cast<unsigned>(static_cast<unsigned char>(uuid.bytes[i]));
    if (i == 3 || i == 5 || i == 7 || i == 9) text << '-';
  }
  auto result = text.str();
  std::transform(result.begin(), result.end(), result.begin(),
      [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return result;
}

std::string pci_text(const cudaDeviceProp& properties) {
  std::ostringstream text;
  text << std::hex << std::setfill('0') << std::setw(8) << properties.pciDomainID
       << ':' << std::setw(2) << properties.pciBusID << ':' << std::setw(2)
       << properties.pciDeviceID << ".0";
  return text.str();
}

void cuda_require(cudaError_t status, const char* operation) {
  if (status != cudaSuccess)
    throw std::runtime_error(std::string(operation) + ": " + cudaGetErrorString(status));
}

std::uint64_t extract_u64(const std::string& text, std::string_view marker) {
  const auto position = text.find(marker);
  if (position == std::string::npos)
    throw std::runtime_error("resident receipt field missing");
  const char* begin = text.c_str() + position + marker.size();
  char* end = nullptr;
  errno = 0;
  const auto value = std::strtoull(begin, &end, 10);
  if (errno != 0 || end == begin)
    throw std::runtime_error("resident receipt field invalid");
  return static_cast<std::uint64_t>(value);
}

std::string read_bounded(const fs::path& path, std::uintmax_t limit) {
  if (!fs::is_regular_file(path) || fs::file_size(path) > limit)
    throw std::runtime_error("resident artifact missing or oversized");
  std::ifstream input(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(input),
                     std::istreambuf_iterator<char>());
}

struct ArtifactReceipt {
  std::uint64_t proofs{0u};
  std::uint64_t last_factor_origin{0u};
};

ArtifactReceipt inspect_artifacts(const wire::Binding& binding) {
  const std::string summary = read_bounded(binding.summary_json, kRecordLimit);
  if (summary.find("\"terminal_status\":\"pass\"") == std::string::npos ||
      summary.find("\"conservation\"") == std::string::npos ||
      summary.find("\"pass\":true") == std::string::npos)
    throw std::runtime_error("resident epoch summary did not pass exact conservation");
  const auto positions = extract_u64(summary, "\"range_positions\":");
  if (positions > binding.factor_max - binding.factor_origin)
    throw std::runtime_error("resident epoch range receipt exceeds reservation");

  if (!fs::is_regular_file(binding.results_jsonl) ||
      fs::file_size(binding.results_jsonl) > kArtifactLimit)
    throw std::runtime_error("resident result journal missing or oversized");
  std::ifstream input(binding.results_jsonl, std::ios::binary);
  std::string line;
  std::uint64_t proofs = 0u;
  std::uint64_t terminal = 0u;
  std::uintmax_t consumed = 0u;
  while (std::getline(input, line)) {
    consumed += line.size() + 1u;
    if (line.empty() || line.size() > kRecordLimit || consumed > kArtifactLimit)
      throw std::runtime_error("resident result record invalid or oversized");
    if (line.find("\"nonce_v1_uint256_hex\"") != std::string::npos) ++proofs;
    if (line.find("\"event\":\"offline_benchmark_terminal\"") !=
        std::string::npos) {
      ++terminal;
      if (line.find("\"proof_state\":\"exact_pass\"") == std::string::npos ||
          line.find("\"terminal_status\":\"completed\"") == std::string::npos)
        throw std::runtime_error("resident terminal record did not pass");
    }
  }
  if (terminal != 1u)
    throw std::runtime_error("resident terminal record count invalid");
  return {proofs, binding.factor_origin + positions};
}

std::vector<std::string> epoch_arguments(
    const WorkerConfig& config, const wire::Binding& binding) {
  return {
      "riecoin-r15-resident-epoch",
      "--production-session-seconds", std::to_string(config.production_session_seconds),
      "--rejected-audit-per-stage", std::to_string(config.rejected_audit_per_stage),
      "--candidates", std::to_string(binding.geometry.positions),
      "--prime-limit", std::to_string(binding.geometry.prime_limit),
      "--factor-origin", std::to_string(binding.factor_origin),
      "--factor-max", std::to_string(binding.factor_max),
      "--device", std::to_string(config.device),
      "--pattern", std::to_string(binding.geometry.pattern),
      "--primorial-number", std::to_string(binding.geometry.primorial_number),
      "--primorial-offset", std::to_string(binding.geometry.primorial_offset),
      "--difficulty-offset", std::to_string(binding.geometry.difficulty_offset),
      "--target-bits", std::to_string(binding.target_bits),
      "--target-hex", binding.target_hex,
      "--results-jsonl", binding.results_jsonl,
      "--q0-summary-json", binding.summary_json,
      "--work-id", binding.work_id,
      "--template-id", binding.template_id,
      "--runtime-sha256", binding.runtime_sha256,
      "--gpu-identity-sha256", config.gpu_identity_sha256,
      "--expect-uuid", config.expected_uuid,
      "--expect-pci", config.expected_pci,
  };
}

class Worker {
 public:
  Worker(WorkerConfig config, HANDLE events)
      : config_(std::move(config)), events_(events) {
    cuda_require(cudaSetDevice(config_.device), "resident cudaSetDevice");
    cuda_require(cudaFree(nullptr), "resident CUDA context creation");
    cudaDeviceProp properties{};
    cuda_require(cudaGetDeviceProperties(&properties, config_.device),
                 "resident CUDA identity");
    auto expected_uuid = config_.expected_uuid;
    std::transform(expected_uuid.begin(), expected_uuid.end(), expected_uuid.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto observed_uuid = uuid_text(properties.uuid);
    const auto observed_pci = pci_text(properties);
    if (observed_uuid != expected_uuid || observed_pci != config_.expected_pci)
      throw std::runtime_error(
          "resident CUDA UUID/PCI identity mismatch expected_uuid=" + expected_uuid +
          " observed_uuid=" + observed_uuid + " expected_pci=" +
          config_.expected_pci + " observed_pci=" + observed_pci);
    cuda_require(cudaMalloc(reinterpret_cast<void**>(&context_anchor_),
                            sizeof(std::uint64_t)),
                 "resident CUDA context anchor allocation");
    context_cookie_ = reinterpret_cast<std::uintptr_t>(context_anchor_);
    validate_context_anchor(0u, true);
    emit({wire::Kind::ready, 0u, {}, "cuda_context_open", 0u, 0u, 0u, 0u,
          0u, context_cookie_});
  }

  ~Worker() {
    shutdown_noexcept();
    if (context_anchor_ != nullptr) {
      (void)cudaFree(context_anchor_);
      context_anchor_ = nullptr;
    }
  }

  bool handle(const wire::Frame& frame) {
    if (faulted_) throw std::runtime_error("resident worker already faulted");
    switch (frame.kind) {
      case wire::Kind::bind: bind(wire::decode_bind(frame)); return true;
      case wire::Kind::cancel: cancel(wire::decode_cancel(frame)); return true;
      case wire::Kind::shutdown:
        if (!frame.payload.empty())
          throw std::runtime_error("resident shutdown payload is not empty");
        shutdown();
        return false;
      default: throw std::runtime_error("resident worker received event as command");
    }
  }

  void fault(const std::string& detail) noexcept {
    faulted_ = true;
    shutdown_noexcept();
    try {
      emit({wire::Kind::fault, active_ ? active_->generation : 0u,
            active_ ? active_->work_id : std::string{}, detail, 1u, 0u, 0u,
            0u, active_ ? active_->factor_origin : 0u, context_cookie_});
    } catch (...) {}
  }

 private:
  void validate_context_anchor(std::uint64_t generation, bool initialize = false) {
    if (context_anchor_ == nullptr)
      throw std::runtime_error("resident CUDA context anchor missing");
    cudaPointerAttributes attributes{};
    cuda_require(cudaPointerGetAttributes(&attributes, context_anchor_),
                 "resident CUDA context anchor identity");
    if (attributes.type != cudaMemoryTypeDevice ||
        attributes.device != config_.device ||
        attributes.devicePointer != context_anchor_)
      throw std::runtime_error("resident CUDA context anchor changed");
    const std::uint64_t expected = initialize
        ? 0x52313637414e4348ull
        : (0x5231363745504f43ull ^ generation);
    if (initialize) {
      cuda_require(cudaMemcpy(context_anchor_, &expected, sizeof(expected),
                              cudaMemcpyHostToDevice),
                   "resident CUDA context anchor initialize");
      anchor_token_ = expected;
      return;
    }
    std::uint64_t observed = 0u;
    cuda_require(cudaMemcpy(&observed, context_anchor_, sizeof(observed),
                            cudaMemcpyDeviceToHost),
                 "resident CUDA context anchor read");
    if (observed != anchor_token_)
      throw std::runtime_error("resident CUDA context anchor token mismatch");
    cuda_require(cudaMemcpy(context_anchor_, &expected, sizeof(expected),
                            cudaMemcpyHostToDevice),
                 "resident CUDA context anchor rebind");
    anchor_token_ = expected;
  }

  void emit(const wire::Event& event) {
    write_frame(events_, wire::encode_event(event));
  }

  void bind(wire::Binding binding) {
    if (active_ || epoch_.joinable())
      throw std::runtime_error("resident bind requires READY");
    if (binding.engine_profile != config_.engine_profile ||
        binding.runtime_sha256 != config_.runtime_sha256)
      throw std::runtime_error("resident bind runtime/profile mismatch");
    validate_context_anchor(binding.generation);
    if (binding.generation <= last_generation_ ||
        binding.clean_epoch < last_clean_epoch_ ||
        seen_work_ids_.count(binding.work_id) != 0u)
      throw std::runtime_error("resident bind generation/work regression");
    if (binding.geometry.accepted_pattern_mask !=
        (1u << binding.geometry.pattern)) {
      emit({wire::Kind::fallback_one_shot, binding.generation, binding.work_id,
            "engine_pattern_set_not_supported", 0u, 0u, 0u, 0u,
            binding.factor_origin, context_cookie_});
      return;
    }
    if (geometry_ && !(*geometry_ == binding.geometry)) {
      emit({wire::Kind::fallback_one_shot, binding.generation, binding.work_id,
            "immutable_geometry_changed", 0u, 0u, 0u, 0u,
            binding.factor_origin, context_cookie_});
      return;
    }
    for (const auto& path : {binding.results_jsonl, binding.summary_json,
                             binding.log_path}) {
      const fs::path artifact(path);
      if (fs::exists(artifact))
        throw std::runtime_error("resident work artifact identity already exists");
      if (!artifact.parent_path().empty()) fs::create_directories(artifact.parent_path());
    }

    geometry_ = binding.geometry;
    last_generation_ = binding.generation;
    last_clean_epoch_ = binding.clean_epoch;
    seen_work_ids_.insert(binding.work_id);
    active_ = std::move(binding);
    epoch_exit_code_.store(-1, std::memory_order_release);
    riecoin_r15_worker_hook::stop_requested.store(false, std::memory_order_release);
    emit({wire::Kind::epoch_bound, active_->generation, active_->work_id,
          "fresh_target_bound", 0u, 0u, 0u, 0u, active_->factor_origin,
          context_cookie_});
    const auto epoch_binding = *active_;
    epoch_ = std::thread([this, epoch_binding] { run_epoch(epoch_binding); });
    emit({wire::Kind::epoch_running, active_->generation, active_->work_id,
          "exact_R15_epoch", 0u, 0u, 0u, 0u, active_->factor_origin,
          context_cookie_});
  }

  void run_epoch(const wire::Binding& binding) noexcept {
    int exit_code = 255;
    try {
      std::ofstream log(binding.log_path, std::ios::binary | std::ios::out);
      if (!log) throw std::runtime_error("resident stage log creation failed");
      auto* old_out = std::cout.rdbuf(log.rdbuf());
      auto* old_error = std::cerr.rdbuf(log.rdbuf());
      try {
        auto arguments = epoch_arguments(config_, binding);
        std::vector<char*> argv;
        argv.reserve(arguments.size());
        for (auto& argument : arguments) argv.push_back(argument.data());
        exit_code = riecoin_rlow_resident_epoch_entry(
            static_cast<int>(argv.size()), argv.data());
      } catch (const std::exception& error) {
        log << "R161_RESIDENT_WORKER epoch_exception=" << error.what() << '\n';
      } catch (...) {
        log << "R161_RESIDENT_WORKER epoch_exception=non_standard\n";
      }
      std::cout.flush();
      std::cerr.flush();
      std::cout.rdbuf(old_out);
      std::cerr.rdbuf(old_error);
      log.flush();
    } catch (...) {
      exit_code = 254;
    }
    epoch_exit_code_.store(exit_code, std::memory_order_release);
  }

  void cancel(const wire::Cancel& command) {
    if (!active_ || !epoch_.joinable() || command.generation != active_->generation ||
        command.work_id != active_->work_id)
      throw std::runtime_error("resident cancel binding mismatch");
    emit({wire::Kind::epoch_draining, active_->generation, active_->work_id,
          command.reason, 0u, 0u, 0u, 0u, active_->factor_origin,
          context_cookie_});
    riecoin_r15_worker_hook::stop_requested.store(true, std::memory_order_release);
    epoch_.join();
    cuda_require(cudaDeviceSynchronize(), "resident post-epoch synchronization");
    validate_context_anchor(active_->generation);
    const int exit_code = epoch_exit_code_.load(std::memory_order_acquire);
    if (exit_code != 0)
      throw std::runtime_error("resident epoch returned failure " +
                               std::to_string(exit_code));
    const auto receipt = inspect_artifacts(*active_);
    emit({wire::Kind::epoch_drained, active_->generation, active_->work_id,
          "q1_pending_zero", 0u, receipt.proofs, receipt.proofs, 0u,
          receipt.last_factor_origin, context_cookie_});
    active_.reset();
    riecoin_r15_worker_hook::stop_requested.store(false, std::memory_order_release);
    epoch_exit_code_.store(-1, std::memory_order_release);
  }

  void shutdown() {
    if (active_) cancel({active_->generation, active_->work_id, "shutdown"});
    emit({wire::Kind::stopped, 0u, {}, "resident_shutdown", 0u, 0u, 0u, 0u,
          0u, context_cookie_});
    stopped_ = true;
  }

  void shutdown_noexcept() noexcept {
    if (epoch_.joinable()) {
      riecoin_r15_worker_hook::stop_requested.store(true, std::memory_order_release);
      epoch_.join();
    }
    active_.reset();
  }

  WorkerConfig config_;
  HANDLE events_{INVALID_HANDLE_VALUE};
  std::optional<wire::Geometry> geometry_;
  std::optional<wire::Binding> active_;
  std::set<std::string> seen_work_ids_;
  std::thread epoch_;
  std::atomic_int epoch_exit_code_{-1};
  std::uint64_t last_generation_{0u};
  std::uint64_t last_clean_epoch_{0u};
  std::uint64_t* context_anchor_{nullptr};
  std::uint64_t anchor_token_{0u};
  std::uintptr_t context_cookie_{0u};
  bool faulted_{false};
  bool stopped_{false};
};

int run_self_test() {
  std::array<std::string, 4u> arguments{{
      "riecoin-r15-resident-self-test", "--codec-self-test",
      "--target-bits", "1152"}};
  std::array<char*, 4u> argv{};
  for (std::size_t i = 0u; i != arguments.size(); ++i) argv[i] = arguments[i].data();
  const int first = riecoin_rlow_resident_epoch_entry(
      static_cast<int>(argv.size()), argv.data());
  const int second = riecoin_rlow_resident_epoch_entry(
      static_cast<int>(argv.size()), argv.data());
  if (first != 0 || second != 0)
    throw std::runtime_error("resident same-PID codec epoch entry failed");
  std::cout << "r161_resident_worker_self_test PASS pid=" << GetCurrentProcessId()
            << " epoch_entries=2 cuda_initialized=0\n";
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  HANDLE events = GetStdHandle(STD_OUTPUT_HANDLE);
  try {
    const auto config = parse_worker_config(argc, argv);
    if (config.self_test) return run_self_test();
    HANDLE control = GetStdHandle(STD_INPUT_HANDLE);
    if (control == INVALID_HANDLE_VALUE || control == nullptr ||
        events == INVALID_HANDLE_VALUE || events == nullptr)
      throw std::runtime_error("resident inherited control/event handles unavailable");
    Worker worker(config, events);
    while (const auto frame = read_frame(control))
      if (!worker.handle(*frame)) return 0;
    worker.fault("resident control pipe closed without shutdown");
    return 3;
  } catch (const std::exception& error) {
    try {
      if (events != INVALID_HANDLE_VALUE && events != nullptr)
        write_frame(events, wire::encode_event(
            {wire::Kind::fault, 0u, {}, error.what(), 1u, 0u, 0u, 0u, 0u, 0u}));
    } catch (...) {}
    return 2;
  }
}
