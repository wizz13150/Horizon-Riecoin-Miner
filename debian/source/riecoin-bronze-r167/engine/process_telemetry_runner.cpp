#define NOMINMAX
#include <windows.h>
#include <powrprof.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

struct Options {
  bool probe = false;
  std::uint64_t affinity_mask = 0U;
  std::uint32_t sample_ms = 250U;
  std::uint32_t probe_samples = 4U;
  std::uint32_t timeout_seconds = 300U;
  std::string workdir;
  std::string stdout_path;
  std::string stderr_path;
  std::string samples_path;
  std::string receipt_path;
  std::vector<std::string> command;
};

struct ProcessorTimes {
  LARGE_INTEGER idle;
  LARGE_INTEGER kernel;
  LARGE_INTEGER user;
  LARGE_INTEGER dpc;
  LARGE_INTEGER interrupt;
  ULONG interrupt_count;
};

struct CpuSnapshot {
  std::vector<ProcessorTimes> times;
};

struct ProcessorPowerInformation {
  ULONG number;
  ULONG max_mhz;
  ULONG current_mhz;
  ULONG mhz_limit;
  ULONG max_idle_state;
  ULONG current_idle_state;
};

struct FrequencySnapshot {
  std::vector<ProcessorPowerInformation> processors;
  bool available = false;
};

struct RunningStat {
  std::uint64_t count = 0U;
  double weight_sum = 0.0;
  double sum = 0.0;
  double square_sum = 0.0;
  double minimum = std::numeric_limits<double>::infinity();
  double maximum = -std::numeric_limits<double>::infinity();

  void add(double value, double weight = 1.0) {
    if (!std::isfinite(value) || !std::isfinite(weight) || weight <= 0.0) return;
    ++count;
    weight_sum += weight;
    sum += value * weight;
    square_sum += value * value * weight;
    minimum = (std::min)(minimum, value);
    maximum = (std::max)(maximum, value);
  }

  double mean() const {
    return weight_sum == 0.0 ? 0.0 : sum / weight_sum;
  }
  double stddev() const {
    if (count < 2U || weight_sum == 0.0) return 0.0;
    const double variance = square_sum / weight_sum - mean() * mean();
    return std::sqrt((std::max)(0.0, variance));
  }
};

std::string json_escape(const std::string& text) {
  std::ostringstream out;
  for (const unsigned char c : text) {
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

std::uint64_t parse_u64(const char* text, const char* name) {
  char* end = nullptr;
  const auto value = std::strtoull(text, &end, 0);
  if (end == text || *end != '\0')
    throw std::runtime_error(std::string("invalid ") + name);
  return static_cast<std::uint64_t>(value);
}

std::uint32_t parse_u32(const char* text, const char* name) {
  const auto value = parse_u64(text, name);
  if (value > std::numeric_limits<std::uint32_t>::max())
    throw std::runtime_error(std::string("invalid ") + name);
  return static_cast<std::uint32_t>(value);
}

Options parse_options(int argc, char** argv) {
  Options options;
  for (int index = 1; index < argc; ++index) {
    const std::string arg(argv[index]);
    const auto need = [&](const char* name) -> const char* {
      if (++index >= argc)
        throw std::runtime_error(std::string("missing value for ") + name);
      return argv[index];
    };
    if (arg == "--probe") options.probe = true;
    else if (arg == "--affinity-mask")
      options.affinity_mask = parse_u64(need("--affinity-mask"), "affinity mask");
    else if (arg == "--sample-ms")
      options.sample_ms = parse_u32(need("--sample-ms"), "sample interval");
    else if (arg == "--probe-samples")
      options.probe_samples = parse_u32(need("--probe-samples"), "probe samples");
    else if (arg == "--timeout-seconds")
      options.timeout_seconds = parse_u32(need("--timeout-seconds"), "timeout");
    else if (arg == "--workdir") options.workdir = need("--workdir");
    else if (arg == "--stdout") options.stdout_path = need("--stdout");
    else if (arg == "--stderr") options.stderr_path = need("--stderr");
    else if (arg == "--samples") options.samples_path = need("--samples");
    else if (arg == "--receipt") options.receipt_path = need("--receipt");
    else if (arg == "--") {
      for (++index; index < argc; ++index) options.command.emplace_back(argv[index]);
      break;
    } else if (arg == "--help") {
      std::cout
          << "process-telemetry-runner --probe [--sample-ms N] [--probe-samples N]\n"
             "process-telemetry-runner --affinity-mask MASK --stdout PATH "
             "--stderr PATH --samples PATH --receipt PATH [--workdir PATH] "
             "[--sample-ms N] [--timeout-seconds N] -- PROGRAM [ARGS...]\n";
      std::exit(0);
    } else {
      throw std::runtime_error("unknown option: " + arg);
    }
  }
  if (options.sample_ms < 50U || options.sample_ms > 10'000U ||
      options.probe_samples == 0U || options.probe_samples > 120U ||
      options.timeout_seconds == 0U)
    throw std::runtime_error("invalid bounded telemetry settings");
  if (!options.probe && (options.command.empty() || options.stdout_path.empty() ||
      options.stderr_path.empty() || options.samples_path.empty() ||
      options.receipt_path.empty()))
    throw std::runtime_error("runner paths and command are required");
  return options;
}

std::wstring widen(const std::string& text) {
  if (text.empty()) return {};
  const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                         text.data(), static_cast<int>(text.size()),
                                         nullptr, 0);
  if (count <= 0) throw std::runtime_error("invalid UTF-8 path or argument");
  std::wstring result(static_cast<std::size_t>(count), L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                          static_cast<int>(text.size()), result.data(), count) != count)
    throw std::runtime_error("unable to convert UTF-8 argument");
  return result;
}

std::wstring quote_windows_argument(const std::wstring& argument) {
  if (argument.empty()) return L"\"\"";
  if (argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) return argument;
  std::wstring result = L"\"";
  std::size_t backslashes = 0U;
  for (const wchar_t c : argument) {
    if (c == L'\\') {
      ++backslashes;
    } else if (c == L'\"') {
      result.append(backslashes * 2U + 1U, L'\\');
      result.push_back(L'\"');
      backslashes = 0U;
    } else {
      result.append(backslashes, L'\\');
      backslashes = 0U;
      result.push_back(c);
    }
  }
  result.append(backslashes * 2U, L'\\');
  result.push_back(L'\"');
  return result;
}

std::wstring command_line(const std::vector<std::string>& command) {
  std::wstring result;
  for (std::size_t index = 0U; index < command.size(); ++index) {
    if (index != 0U) result.push_back(L' ');
    result += quote_windows_argument(widen(command[index]));
  }
  return result;
}

std::vector<std::uint64_t> physical_core_masks() {
  DWORD bytes = 0U;
  GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &bytes);
  if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || bytes == 0U)
    throw std::runtime_error("unable to size processor topology");
  std::vector<std::uint8_t> buffer(bytes);
  if (!GetLogicalProcessorInformationEx(
          RelationProcessorCore,
          reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()),
          &bytes))
    throw std::runtime_error("unable to read processor topology");
  std::vector<std::uint64_t> masks;
  DWORD offset = 0U;
  while (offset < bytes) {
    const auto* item = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(
        buffer.data() + offset);
    if (item->Relationship == RelationProcessorCore) {
      for (WORD group = 0U; group < item->Processor.GroupCount; ++group) {
        if (item->Processor.GroupMask[group].Group == 0U)
          masks.push_back(static_cast<std::uint64_t>(
              item->Processor.GroupMask[group].Mask));
      }
    }
    if (item->Size == 0U) throw std::runtime_error("invalid processor topology");
    offset += item->Size;
  }
  return masks;
}

CpuSnapshot cpu_snapshot() {
  using NtQuerySystemInformationFn = LONG(WINAPI*)(ULONG, PVOID, ULONG, PULONG);
  static const auto function = []() {
    const FARPROC address =
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"),
                       "NtQuerySystemInformation");
    NtQuerySystemInformationFn typed = nullptr;
    static_assert(sizeof(typed) == sizeof(address));
    std::memcpy(&typed, &address, sizeof(typed));
    return typed;
  }();
  if (function == nullptr)
    throw std::runtime_error("NtQuerySystemInformation unavailable");
  const DWORD count = GetActiveProcessorCount(0U);
  if (count == 0U || count > 64U)
    throw std::runtime_error("runner requires one processor group with at most 64 CPUs");
  CpuSnapshot result;
  result.times.resize(count);
  ULONG returned = 0U;
  const LONG status = function(8U, result.times.data(),
      static_cast<ULONG>(result.times.size() * sizeof(ProcessorTimes)), &returned);
  if (status < 0 || returned < result.times.size() * sizeof(ProcessorTimes))
    throw std::runtime_error("unable to read per-processor cumulative times");
  return result;
}

FrequencySnapshot frequency_snapshot(std::size_t processor_count) {
  FrequencySnapshot result;
  result.processors.resize(processor_count);
  const LONG status = CallNtPowerInformation(
      ProcessorInformation, nullptr, 0U, result.processors.data(),
      static_cast<ULONG>(result.processors.size() *
                         sizeof(ProcessorPowerInformation)));
  result.available = status == ERROR_SUCCESS;
  if (!result.available) result.processors.clear();
  return result;
}

double filetime_100ns(const FILETIME& value) {
  ULARGE_INTEGER converted{};
  converted.LowPart = value.dwLowDateTime;
  converted.HighPart = value.dwHighDateTime;
  return static_cast<double>(converted.QuadPart);
}

double process_cpu_100ns(HANDLE process) {
  FILETIME creation{}, exit{}, kernel{}, user{};
  if (!GetProcessTimes(process, &creation, &exit, &kernel, &user))
    throw std::runtime_error("unable to read child process CPU time");
  return filetime_100ns(kernel) + filetime_100ns(user);
}

double busy_percent(const ProcessorTimes& before, const ProcessorTimes& after) {
  const double idle = static_cast<double>(after.idle.QuadPart - before.idle.QuadPart);
  const double kernel = static_cast<double>(after.kernel.QuadPart - before.kernel.QuadPart);
  const double user = static_cast<double>(after.user.QuadPart - before.user.QuadPart);
  const double total = kernel + user;
  return total > 0.0 ? 100.0 * (total - idle) / total : 0.0;
}

std::size_t bit_count(std::uint64_t value) {
  std::size_t count = 0U;
  while (value != 0U) {
    value &= value - 1U;
    ++count;
  }
  return count;
}

std::string hex_mask(std::uint64_t mask) {
  std::ostringstream out;
  out << "0x" << std::hex << std::uppercase << mask;
  return out.str();
}

void ensure_parent(const std::string& path) {
  const std::filesystem::path parent = std::filesystem::path(path).parent_path();
  if (!parent.empty()) std::filesystem::create_directories(parent);
}

void write_text(const std::string& path, const std::string& text) {
  ensure_parent(path);
  const std::string temporary = path + ".tmp";
  {
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    if (!file) throw std::runtime_error("unable to create receipt temporary");
    file << text << '\n';
    file.flush();
    if (!file) throw std::runtime_error("unable to write receipt temporary");
  }
  std::error_code error;
  std::filesystem::remove(path, error);
  error.clear();
  std::filesystem::rename(temporary, path, error);
  if (error) throw std::runtime_error("unable to publish receipt: " + error.message());
}

int probe(const Options& options) {
  const auto masks = physical_core_masks();
  CpuSnapshot previous = cpu_snapshot();
  std::vector<RunningStat> per_cpu(previous.times.size());
  RunningStat total;
  for (std::uint32_t sample = 0U; sample < options.probe_samples; ++sample) {
    std::this_thread::sleep_for(std::chrono::milliseconds(options.sample_ms));
    const CpuSnapshot current = cpu_snapshot();
    double sample_total = 0.0;
    for (std::size_t cpu = 0U; cpu < current.times.size(); ++cpu) {
      const double busy = busy_percent(previous.times[cpu], current.times[cpu]);
      per_cpu[cpu].add(busy);
      sample_total += busy;
    }
    total.add(sample_total / static_cast<double>(current.times.size()));
    previous = current;
  }
  const FrequencySnapshot frequencies = frequency_snapshot(per_cpu.size());
  std::ostringstream out;
  out << std::fixed << std::setprecision(6)
      << "{\"schema\":\"riecoin-cpu-topology-probe-v1\""
      << ",\"logical_processors\":" << per_cpu.size()
      << ",\"physical_core_masks\":[";
  for (std::size_t index = 0U; index < masks.size(); ++index) {
    if (index != 0U) out << ',';
    out << '\"' << hex_mask(masks[index]) << '\"';
  }
  out << "],\"logical_busy_percent\":[";
  for (std::size_t index = 0U; index < per_cpu.size(); ++index) {
    if (index != 0U) out << ',';
    out << per_cpu[index].mean();
  }
  out << "],\"total_busy_percent\":" << total.mean()
      << ",\"frequency_available\":" << (frequencies.available ? "true" : "false")
      << ",\"current_mhz\":[";
  if (frequencies.available) {
    for (std::size_t index = 0U; index < frequencies.processors.size(); ++index) {
      if (index != 0U) out << ',';
      out << frequencies.processors[index].current_mhz;
    }
  }
  out << "],\"max_mhz\":[";
  if (frequencies.available) {
    for (std::size_t index = 0U; index < frequencies.processors.size(); ++index) {
      if (index != 0U) out << ',';
      out << frequencies.processors[index].max_mhz;
    }
  }
  out << "]}";
  std::cout << out.str() << std::endl;
  return 0;
}

std::string command_json(const std::vector<std::string>& command) {
  std::ostringstream out;
  out << '[';
  for (std::size_t index = 0U; index < command.size(); ++index) {
    if (index != 0U) out << ',';
    out << '\"' << json_escape(command[index]) << '\"';
  }
  out << ']';
  return out.str();
}

std::string stat_json(const RunningStat& stat) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(6)
      << "{\"count\":" << stat.count
      << ",\"weight_ms\":" << stat.weight_sum
      << ",\"mean\":" << stat.mean()
      << ",\"stddev\":" << stat.stddev()
      << ",\"min\":" << (stat.count == 0U ? 0.0 : stat.minimum)
      << ",\"max\":" << (stat.count == 0U ? 0.0 : stat.maximum) << '}';
  return out.str();
}

int run_child(const Options& options) {
  ensure_parent(options.stdout_path);
  ensure_parent(options.stderr_path);
  ensure_parent(options.samples_path);
  ensure_parent(options.receipt_path);

  const std::wstring stdout_path = widen(options.stdout_path);
  const std::wstring stderr_path = widen(options.stderr_path);
  HANDLE stdout_handle = CreateFileW(stdout_path.c_str(), GENERIC_WRITE,
      FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  HANDLE stderr_handle = CreateFileW(stderr_path.c_str(), GENERIC_WRITE,
      FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (stdout_handle == INVALID_HANDLE_VALUE || stderr_handle == INVALID_HANDLE_VALUE) {
    if (stdout_handle != INVALID_HANDLE_VALUE) CloseHandle(stdout_handle);
    if (stderr_handle != INVALID_HANDLE_VALUE) CloseHandle(stderr_handle);
    throw std::runtime_error("unable to create child output files");
  }
  SetHandleInformation(stdout_handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
  SetHandleInformation(stderr_handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);

  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  startup.hStdOutput = stdout_handle;
  startup.hStdError = stderr_handle;
  PROCESS_INFORMATION process{};
  std::wstring line = command_line(options.command);
  std::vector<wchar_t> mutable_line(line.begin(), line.end());
  mutable_line.push_back(L'\0');
  const std::wstring workdir = widen(options.workdir);
  const BOOL created = CreateProcessW(nullptr, mutable_line.data(), nullptr, nullptr,
      TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
      nullptr, workdir.empty() ? nullptr : workdir.c_str(), &startup, &process);
  CloseHandle(stdout_handle);
  CloseHandle(stderr_handle);
  if (!created) throw std::runtime_error("CreateProcessW failed: " +
      std::to_string(GetLastError()));

  bool child_resumed = false;
  try {
    DWORD_PTR process_mask = 0U, system_mask = 0U;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask))
      throw std::runtime_error("unable to query system affinity mask");
    const std::uint64_t requested = options.affinity_mask == 0U
        ? static_cast<std::uint64_t>(system_mask) : options.affinity_mask;
    if (requested == 0U || (requested & ~static_cast<std::uint64_t>(system_mask)) != 0U)
      throw std::runtime_error("requested affinity is outside the available processor mask");
    if (!SetProcessAffinityMask(process.hProcess, static_cast<DWORD_PTR>(requested)))
      throw std::runtime_error("unable to set child affinity mask");
    if (!SetPriorityClass(process.hProcess, BELOW_NORMAL_PRIORITY_CLASS))
      throw std::runtime_error("unable to set child priority class");

    std::ofstream samples(options.samples_path, std::ios::binary | std::ios::trunc);
    if (!samples) throw std::runtime_error("unable to create telemetry samples file");

    CpuSnapshot previous_cpu = cpu_snapshot();
    double previous_process_cpu = process_cpu_100ns(process.hProcess);
    auto previous_time = Clock::now();
    const auto run_begin = previous_time;
    if (ResumeThread(process.hThread) == std::numeric_limits<DWORD>::max())
      throw std::runtime_error("unable to resume child process");
    child_resumed = true;

    const std::size_t selected_count = bit_count(requested);
    RunningStat selected_busy, total_busy, process_selected, external_selected;
    RunningStat selected_current_mhz, selected_frequency_ratio;
    bool timed_out = false;
    bool telemetry_pass = true;
    std::string telemetry_error;
    DWORD wait_status = WAIT_TIMEOUT;
    while (wait_status == WAIT_TIMEOUT) {
      wait_status = WaitForSingleObject(process.hProcess, options.sample_ms);
      const auto now = Clock::now();
      const double elapsed_ms =
          std::chrono::duration<double, std::milli>(now - run_begin).count();
      if (wait_status == WAIT_FAILED)
        throw std::runtime_error("waiting for child failed");
      try {
        const CpuSnapshot current_cpu = cpu_snapshot();
        const double current_process_cpu = process_cpu_100ns(process.hProcess);
        const FrequencySnapshot frequencies = frequency_snapshot(current_cpu.times.size());
        const double interval_ms =
            std::chrono::duration<double, std::milli>(now - previous_time).count();
        double selected_sum = 0.0, total_sum = 0.0;
        std::vector<double> logical_busy(current_cpu.times.size());
        for (std::size_t cpu = 0U; cpu < current_cpu.times.size(); ++cpu) {
          logical_busy[cpu] = busy_percent(previous_cpu.times[cpu], current_cpu.times[cpu]);
          total_sum += logical_busy[cpu];
          if ((requested & (1ULL << cpu)) != 0U) selected_sum += logical_busy[cpu];
        }
        const double selected_value =
            selected_sum / static_cast<double>(selected_count);
        const double total_value =
            total_sum / static_cast<double>(current_cpu.times.size());
        const double process_value = interval_ms > 0.0
            ? (current_process_cpu - previous_process_cpu) / (interval_ms * 10'000.0) /
                  static_cast<double>(selected_count) * 100.0
            : 0.0;
        const double external_value = selected_value - process_value;
        double frequency_sum = 0.0, frequency_ratio_sum = 0.0;
        if (frequencies.available) {
          for (std::size_t cpu = 0U; cpu < frequencies.processors.size(); ++cpu) {
            if ((requested & (1ULL << cpu)) == 0U) continue;
            frequency_sum += frequencies.processors[cpu].current_mhz;
            if (frequencies.processors[cpu].max_mhz != 0U)
              frequency_ratio_sum +=
                  static_cast<double>(frequencies.processors[cpu].current_mhz) /
                  frequencies.processors[cpu].max_mhz;
          }
        }
        const double frequency_value = frequencies.available
            ? frequency_sum / static_cast<double>(selected_count) : 0.0;
        const double frequency_ratio_value = frequencies.available
            ? frequency_ratio_sum / static_cast<double>(selected_count) : 0.0;
        selected_busy.add(selected_value, interval_ms);
        total_busy.add(total_value, interval_ms);
        process_selected.add(process_value, interval_ms);
        external_selected.add(external_value, interval_ms);
        if (frequencies.available) {
          selected_current_mhz.add(frequency_value, interval_ms);
          selected_frequency_ratio.add(frequency_ratio_value, interval_ms);
        }
        samples << std::fixed << std::setprecision(6)
                << "{\"schema\":\"riecoin-cpu-telemetry-sample-v1\""
                << ",\"elapsed_ms\":" << elapsed_ms
                << ",\"interval_ms\":" << interval_ms
                << ",\"total_busy_percent\":" << total_value
                << ",\"selected_busy_percent\":" << selected_value
                << ",\"process_selected_percent\":" << process_value
                << ",\"external_selected_percent_raw\":" << external_value
                << ",\"selected_current_mhz\":" << frequency_value
                << ",\"selected_frequency_ratio\":" << frequency_ratio_value
                << ",\"logical_busy_percent\":[";
        for (std::size_t cpu = 0U; cpu < logical_busy.size(); ++cpu) {
          if (cpu != 0U) samples << ',';
          samples << logical_busy[cpu];
        }
        samples << "]}\n";
        samples.flush();
        if (!samples) throw std::runtime_error("unable to write telemetry sample");
        previous_cpu = current_cpu;
        previous_process_cpu = current_process_cpu;
        previous_time = now;
      } catch (const std::exception& error) {
        telemetry_pass = false;
        telemetry_error = error.what();
      }
      if (wait_status == WAIT_TIMEOUT &&
          elapsed_ms >= 1000.0 * options.timeout_seconds) {
        timed_out = true;
        TerminateProcess(process.hProcess, 124U);
        WaitForSingleObject(process.hProcess, 5'000U);
        break;
      }
    }
    samples.close();
    DWORD exit_code = 0U;
    if (!GetExitCodeProcess(process.hProcess, &exit_code))
      throw std::runtime_error("unable to read child exit code");
    const double wall_ms =
        std::chrono::duration<double, std::milli>(Clock::now() - run_begin).count();
    const double process_cpu_ms = process_cpu_100ns(process.hProcess) / 10'000.0;
    std::ostringstream receipt;
    receipt << std::fixed << std::setprecision(6)
            << "{\"schema\":\"riecoin-cpu-process-telemetry-v1\""
            << ",\"request_id\":\"R-20260827-001\""
            << ",\"terminal_status\":\""
            << ((!timed_out && exit_code == 0U && telemetry_pass) ? "pass" : "fail")
            << "\",\"command\":" << command_json(options.command)
            << ",\"affinity_mask\":\"" << hex_mask(requested) << "\""
            << ",\"selected_logical_processors\":" << selected_count
            << ",\"priority_class\":\"below_normal\""
            << ",\"sample_interval_ms\":" << options.sample_ms
            << ",\"timeout_seconds\":" << options.timeout_seconds
            << ",\"timed_out\":" << (timed_out ? "true" : "false")
            << ",\"exit_code\":" << exit_code
            << ",\"runner_wall_ms\":" << wall_ms
            << ",\"child_process_cpu_ms\":" << process_cpu_ms
            << ",\"telemetry_pass\":" << (telemetry_pass ? "true" : "false")
            << ",\"telemetry_error\":\"" << json_escape(telemetry_error) << "\""
            << ",\"total_busy_percent\":" << stat_json(total_busy)
            << ",\"selected_busy_percent\":" << stat_json(selected_busy)
            << ",\"process_selected_percent\":" << stat_json(process_selected)
            << ",\"external_selected_percent_raw\":" << stat_json(external_selected)
            << ",\"selected_current_mhz\":" << stat_json(selected_current_mhz)
            << ",\"selected_frequency_ratio\":" << stat_json(selected_frequency_ratio)
            << '}';
    write_text(options.receipt_path, receipt.str());
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (timed_out) return 124;
    return exit_code == 0U ? 0 : 1;
  } catch (...) {
    if (!child_resumed) {
      TerminateProcess(process.hProcess, 125U);
      ResumeThread(process.hThread);
    } else {
      TerminateProcess(process.hProcess, 125U);
    }
    WaitForSingleObject(process.hProcess, 5'000U);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    throw;
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const Options options = parse_options(argc, argv);
    return options.probe ? probe(options) : run_child(options);
  } catch (const std::exception& error) {
    std::cerr << "{\"schema\":\"riecoin-cpu-process-telemetry-error-v1\""
              << ",\"request_id\":\"R-20260827-001\""
              << ",\"terminal_status\":\"error\",\"message\":\""
              << json_escape(error.what()) << "\"}" << std::endl;
    return 1;
  }
}
