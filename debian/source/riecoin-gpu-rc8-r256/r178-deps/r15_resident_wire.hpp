#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace riecoin::resident::wire {

inline constexpr std::uint32_t kMagic = 0x57353152u;  // "R15W" little endian.
inline constexpr std::uint16_t kVersion = 1u;
inline constexpr std::size_t kHeaderBytes = 16u;
inline constexpr std::uint32_t kMaximumPayloadBytes = 64u * 1024u;
inline constexpr std::size_t kMaximumIdentityBytes = 256u;
inline constexpr std::size_t kMaximumPathBytes = 4096u;
inline constexpr std::size_t kMaximumTargetHexBytes = 1024u;

enum class Kind : std::uint16_t {
  bind = 1u,
  cancel = 2u,
  shutdown = 3u,
  ready = 101u,
  epoch_bound = 102u,
  epoch_running = 103u,
  epoch_draining = 104u,
  epoch_drained = 105u,
  fallback_one_shot = 106u,
  fault = 107u,
  stopped = 108u,
};

inline bool known_kind(Kind kind) noexcept {
  switch (kind) {
    case Kind::bind:
    case Kind::cancel:
    case Kind::shutdown:
    case Kind::ready:
    case Kind::epoch_bound:
    case Kind::epoch_running:
    case Kind::epoch_draining:
    case Kind::epoch_drained:
    case Kind::fallback_one_shot:
    case Kind::fault:
    case Kind::stopped:
      return true;
  }
  return false;
}

struct Geometry {
  std::string sha256;
  std::uint32_t prime_limit{0u};
  std::uint32_t positions{0u};
  std::uint32_t pattern{0u};
  std::uint32_t accepted_pattern_mask{0u};
  std::uint32_t primorial_number{0u};
  std::uint64_t primorial_offset{0u};
  std::uint16_t difficulty_offset{0u};
  std::uint16_t storage_bits{0u};
  std::uint32_t queue_macros{0u};

  bool operator==(const Geometry& other) const noexcept {
    return sha256 == other.sha256 && prime_limit == other.prime_limit &&
        positions == other.positions && pattern == other.pattern &&
        accepted_pattern_mask == other.accepted_pattern_mask &&
        primorial_number == other.primorial_number &&
        primorial_offset == other.primorial_offset &&
        difficulty_offset == other.difficulty_offset &&
        storage_bits == other.storage_bits && queue_macros == other.queue_macros;
  }
};

struct Binding {
  std::uint64_t generation{0u};
  std::uint64_t clean_epoch{0u};
  std::string work_id;
  std::string template_id;
  std::string engine_profile;
  std::string runtime_sha256;
  Geometry geometry;
  std::string target_hex;
  std::uint32_t target_bits{0u};
  std::uint64_t factor_origin{0u};
  std::uint64_t factor_max{0u};
  std::string results_jsonl;
  std::string summary_json;
  std::string log_path;
};

struct Cancel {
  std::uint64_t generation{0u};
  std::string work_id;
  std::string reason;
};

struct Event {
  Kind kind{Kind::fault};
  std::uint64_t generation{0u};
  std::string work_id;
  std::string detail;
  std::uint32_t exit_code{0u};
  std::uint64_t emitted_results{0u};
  std::uint64_t committed_results{0u};
  std::uint64_t pending_results{0u};
  std::uint64_t last_factor_origin{0u};
  std::uintptr_t context_cookie{0u};
};

struct Header {
  Kind kind{Kind::fault};
  std::uint32_t payload_bytes{0u};
  std::uint32_t checksum{0u};
};

struct Frame {
  Kind kind{Kind::fault};
  std::vector<std::uint8_t> payload;
};

inline bool exact_hex(std::string_view value, std::size_t size = 0u) {
  return !value.empty() && (size == 0u || value.size() == size) &&
      std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return std::isxdigit(c) != 0;
      });
}

inline void require_geometry(const Geometry& value) {
  if (!exact_hex(value.sha256, 64u) || value.prime_limit < 23u ||
      value.positions == 0u || value.pattern > 1u ||
      (value.accepted_pattern_mask & (1u << value.pattern)) == 0u ||
      (value.accepted_pattern_mask & ~3u) != 0u ||
      value.primorial_number == 0u || value.difficulty_offset > 2047u ||
      (value.storage_bits != 1152u && value.storage_bits != 1280u) ||
      value.queue_macros == 0u)
    throw std::runtime_error("resident wire invalid geometry");
}

inline void require_binding(const Binding& value) {
  require_geometry(value.geometry);
  if (value.generation == 0u || value.work_id.empty() ||
      value.work_id.size() > kMaximumIdentityBytes || value.template_id.empty() ||
      value.template_id.size() > kMaximumIdentityBytes ||
      value.engine_profile.empty() || value.engine_profile.size() > kMaximumIdentityBytes ||
      !exact_hex(value.runtime_sha256, 64u) ||
      !exact_hex(value.target_hex) || value.target_hex.size() > kMaximumTargetHexBytes ||
      value.target_bits == 0u || value.target_bits > 4096u ||
      value.factor_max <= value.factor_origin || value.results_jsonl.empty() ||
      value.summary_json.empty() || value.log_path.empty() ||
      value.results_jsonl.size() > kMaximumPathBytes ||
      value.summary_json.size() > kMaximumPathBytes ||
      value.log_path.size() > kMaximumPathBytes ||
      value.results_jsonl == value.summary_json ||
      value.results_jsonl == value.log_path || value.summary_json == value.log_path)
    throw std::runtime_error("resident wire invalid binding");
}

class Writer {
 public:
  void u16(std::uint16_t value) {
    bytes_.push_back(static_cast<std::uint8_t>(value));
    bytes_.push_back(static_cast<std::uint8_t>(value >> 8u));
  }
  void u32(std::uint32_t value) {
    for (unsigned shift = 0u; shift != 32u; shift += 8u)
      bytes_.push_back(static_cast<std::uint8_t>(value >> shift));
  }
  void u64(std::uint64_t value) {
    for (unsigned shift = 0u; shift != 64u; shift += 8u)
      bytes_.push_back(static_cast<std::uint8_t>(value >> shift));
  }
  void text(std::string_view value, std::size_t maximum) {
    if (value.size() > maximum || value.size() > std::numeric_limits<std::uint32_t>::max())
      throw std::runtime_error("resident wire string exceeds bound");
    u32(static_cast<std::uint32_t>(value.size()));
    bytes_.insert(bytes_.end(), value.begin(), value.end());
  }
  std::vector<std::uint8_t> take() { return std::move(bytes_); }

 private:
  std::vector<std::uint8_t> bytes_;
};

class Reader {
 public:
  explicit Reader(const std::vector<std::uint8_t>& bytes)
      : begin_(bytes.data()), cursor_(bytes.data()), end_(bytes.data() + bytes.size()) {}

  std::uint16_t u16() {
    need(2u);
    const auto value = static_cast<std::uint16_t>(cursor_[0]) |
        static_cast<std::uint16_t>(cursor_[1] << 8u);
    cursor_ += 2u;
    return value;
  }
  std::uint32_t u32() {
    need(4u);
    std::uint32_t value = 0u;
    for (unsigned shift = 0u; shift != 32u; shift += 8u)
      value |= static_cast<std::uint32_t>(*cursor_++) << shift;
    return value;
  }
  std::uint64_t u64() {
    need(8u);
    std::uint64_t value = 0u;
    for (unsigned shift = 0u; shift != 64u; shift += 8u)
      value |= static_cast<std::uint64_t>(*cursor_++) << shift;
    return value;
  }
  std::string text(std::size_t maximum) {
    const auto size = u32();
    if (size > maximum) throw std::runtime_error("resident wire string bound invalid");
    need(size);
    std::string value(reinterpret_cast<const char*>(cursor_), size);
    cursor_ += size;
    return value;
  }
  void finish() const {
    if (cursor_ != end_) throw std::runtime_error("resident wire trailing payload");
  }
  std::size_t consumed() const noexcept {
    return static_cast<std::size_t>(cursor_ - begin_);
  }

 private:
  void need(std::size_t size) const {
    if (size > static_cast<std::size_t>(end_ - cursor_))
      throw std::runtime_error("resident wire truncated payload");
  }
  const std::uint8_t* begin_{nullptr};
  const std::uint8_t* cursor_{nullptr};
  const std::uint8_t* end_{nullptr};
};

inline std::uint32_t crc32(const std::uint8_t* bytes, std::size_t size) noexcept {
  std::uint32_t value = 0xffffffffu;
  for (std::size_t i = 0u; i != size; ++i) {
    value ^= bytes[i];
    for (unsigned bit = 0u; bit != 8u; ++bit)
      value = (value >> 1u) ^ (0xedb88320u &
          static_cast<std::uint32_t>(-static_cast<std::int32_t>(value & 1u)));
  }
  return ~value;
}

inline void append_u16(std::vector<std::uint8_t>& bytes, std::uint16_t value) {
  bytes.push_back(static_cast<std::uint8_t>(value));
  bytes.push_back(static_cast<std::uint8_t>(value >> 8u));
}

inline void append_u32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
  for (unsigned shift = 0u; shift != 32u; shift += 8u)
    bytes.push_back(static_cast<std::uint8_t>(value >> shift));
}

inline std::uint16_t read_u16(const std::uint8_t* bytes) noexcept {
  return static_cast<std::uint16_t>(bytes[0]) |
      static_cast<std::uint16_t>(bytes[1] << 8u);
}

inline std::uint32_t read_u32(const std::uint8_t* bytes) noexcept {
  std::uint32_t value = 0u;
  for (unsigned shift = 0u; shift != 32u; shift += 8u)
    value |= static_cast<std::uint32_t>(bytes[shift / 8u]) << shift;
  return value;
}

inline Header decode_header(const std::array<std::uint8_t, kHeaderBytes>& bytes) {
  if (read_u32(bytes.data()) != kMagic || read_u16(bytes.data() + 4u) != kVersion)
    throw std::runtime_error("resident wire header identity mismatch");
  const auto kind = static_cast<Kind>(read_u16(bytes.data() + 6u));
  const auto payload_bytes = read_u32(bytes.data() + 8u);
  if (!known_kind(kind) || payload_bytes > kMaximumPayloadBytes)
    throw std::runtime_error("resident wire header bound invalid");
  return {kind, payload_bytes, read_u32(bytes.data() + 12u)};
}

inline std::vector<std::uint8_t> encode_frame(
    Kind kind, const std::vector<std::uint8_t>& payload) {
  if (!known_kind(kind) || payload.size() > kMaximumPayloadBytes)
    throw std::runtime_error("resident wire frame bound invalid");
  std::vector<std::uint8_t> bytes;
  bytes.reserve(kHeaderBytes + payload.size());
  append_u32(bytes, kMagic);
  append_u16(bytes, kVersion);
  append_u16(bytes, static_cast<std::uint16_t>(kind));
  append_u32(bytes, static_cast<std::uint32_t>(payload.size()));
  append_u32(bytes, crc32(payload.data(), payload.size()));
  bytes.insert(bytes.end(), payload.begin(), payload.end());
  return bytes;
}

inline Frame decode_frame(const std::vector<std::uint8_t>& bytes) {
  if (bytes.size() < kHeaderBytes)
    throw std::runtime_error("resident wire truncated header");
  std::array<std::uint8_t, kHeaderBytes> raw{};
  std::copy_n(bytes.begin(), kHeaderBytes, raw.begin());
  const auto header = decode_header(raw);
  if (bytes.size() != kHeaderBytes + header.payload_bytes)
    throw std::runtime_error("resident wire frame length mismatch");
  std::vector<std::uint8_t> payload(bytes.begin() + kHeaderBytes, bytes.end());
  if (crc32(payload.data(), payload.size()) != header.checksum)
    throw std::runtime_error("resident wire checksum mismatch");
  return {header.kind, std::move(payload)};
}

inline void write_geometry(Writer& writer, const Geometry& value) {
  require_geometry(value);
  writer.text(value.sha256, 64u);
  writer.u32(value.prime_limit);
  writer.u32(value.positions);
  writer.u32(value.pattern);
  writer.u32(value.accepted_pattern_mask);
  writer.u32(value.primorial_number);
  writer.u64(value.primorial_offset);
  writer.u16(value.difficulty_offset);
  writer.u16(value.storage_bits);
  writer.u32(value.queue_macros);
}

inline Geometry read_geometry(Reader& reader) {
  Geometry value;
  value.sha256 = reader.text(64u);
  value.prime_limit = reader.u32();
  value.positions = reader.u32();
  value.pattern = reader.u32();
  value.accepted_pattern_mask = reader.u32();
  value.primorial_number = reader.u32();
  value.primorial_offset = reader.u64();
  value.difficulty_offset = reader.u16();
  value.storage_bits = reader.u16();
  value.queue_macros = reader.u32();
  require_geometry(value);
  return value;
}

inline std::vector<std::uint8_t> encode_bind(const Binding& value) {
  require_binding(value);
  Writer writer;
  writer.u64(value.generation);
  writer.u64(value.clean_epoch);
  writer.text(value.work_id, kMaximumIdentityBytes);
  writer.text(value.template_id, kMaximumIdentityBytes);
  writer.text(value.engine_profile, kMaximumIdentityBytes);
  writer.text(value.runtime_sha256, 64u);
  write_geometry(writer, value.geometry);
  writer.text(value.target_hex, kMaximumTargetHexBytes);
  writer.u32(value.target_bits);
  writer.u64(value.factor_origin);
  writer.u64(value.factor_max);
  writer.text(value.results_jsonl, kMaximumPathBytes);
  writer.text(value.summary_json, kMaximumPathBytes);
  writer.text(value.log_path, kMaximumPathBytes);
  return encode_frame(Kind::bind, writer.take());
}

inline Binding decode_bind(const Frame& frame) {
  if (frame.kind != Kind::bind) throw std::runtime_error("resident wire expected bind");
  Reader reader(frame.payload);
  Binding value;
  value.generation = reader.u64();
  value.clean_epoch = reader.u64();
  value.work_id = reader.text(kMaximumIdentityBytes);
  value.template_id = reader.text(kMaximumIdentityBytes);
  value.engine_profile = reader.text(kMaximumIdentityBytes);
  value.runtime_sha256 = reader.text(64u);
  value.geometry = read_geometry(reader);
  value.target_hex = reader.text(kMaximumTargetHexBytes);
  value.target_bits = reader.u32();
  value.factor_origin = reader.u64();
  value.factor_max = reader.u64();
  value.results_jsonl = reader.text(kMaximumPathBytes);
  value.summary_json = reader.text(kMaximumPathBytes);
  value.log_path = reader.text(kMaximumPathBytes);
  reader.finish();
  require_binding(value);
  return value;
}

inline std::vector<std::uint8_t> encode_cancel(const Cancel& value) {
  if (value.generation == 0u || value.work_id.empty() || value.reason.empty() ||
      value.work_id.size() > kMaximumIdentityBytes ||
      value.reason.size() > kMaximumIdentityBytes)
    throw std::runtime_error("resident wire invalid cancel");
  Writer writer;
  writer.u64(value.generation);
  writer.text(value.work_id, kMaximumIdentityBytes);
  writer.text(value.reason, kMaximumIdentityBytes);
  return encode_frame(Kind::cancel, writer.take());
}

inline Cancel decode_cancel(const Frame& frame) {
  if (frame.kind != Kind::cancel)
    throw std::runtime_error("resident wire expected cancel");
  Reader reader(frame.payload);
  Cancel value{reader.u64(), reader.text(kMaximumIdentityBytes),
               reader.text(kMaximumIdentityBytes)};
  reader.finish();
  if (value.generation == 0u || value.work_id.empty() || value.reason.empty())
    throw std::runtime_error("resident wire invalid cancel");
  return value;
}

inline std::vector<std::uint8_t> encode_shutdown() {
  return encode_frame(Kind::shutdown, {});
}

inline std::vector<std::uint8_t> encode_event(const Event& value) {
  if (value.kind == Kind::bind || value.kind == Kind::cancel ||
      value.kind == Kind::shutdown || !known_kind(value.kind) ||
      value.work_id.size() > kMaximumIdentityBytes ||
      value.detail.size() > kMaximumPathBytes)
    throw std::runtime_error("resident wire invalid event");
  Writer writer;
  writer.u64(value.generation);
  writer.text(value.work_id, kMaximumIdentityBytes);
  writer.text(value.detail, kMaximumPathBytes);
  writer.u32(value.exit_code);
  writer.u64(value.emitted_results);
  writer.u64(value.committed_results);
  writer.u64(value.pending_results);
  writer.u64(value.last_factor_origin);
  writer.u64(static_cast<std::uint64_t>(value.context_cookie));
  return encode_frame(value.kind, writer.take());
}

inline Event decode_event(const Frame& frame) {
  if (frame.kind == Kind::bind || frame.kind == Kind::cancel ||
      frame.kind == Kind::shutdown)
    throw std::runtime_error("resident wire expected event");
  Reader reader(frame.payload);
  Event value;
  value.kind = frame.kind;
  value.generation = reader.u64();
  value.work_id = reader.text(kMaximumIdentityBytes);
  value.detail = reader.text(kMaximumPathBytes);
  value.exit_code = reader.u32();
  value.emitted_results = reader.u64();
  value.committed_results = reader.u64();
  value.pending_results = reader.u64();
  value.last_factor_origin = reader.u64();
  const auto cookie = reader.u64();
  if (cookie > static_cast<std::uint64_t>(
          std::numeric_limits<std::uintptr_t>::max()))
    throw std::runtime_error("resident wire context cookie overflow");
  value.context_cookie = static_cast<std::uintptr_t>(cookie);
  reader.finish();
  return value;
}

}  // namespace riecoin::resident::wire
