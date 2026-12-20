#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace riecoin_mapped_prime_plan_view_r162 {

struct PrimeInverseRecord {
  std::uint32_t prime = 0U;
  std::uint32_t inverse = 0U;
};

inline std::uint32_t load_le32(const std::uint8_t* input) noexcept {
  std::uint32_t value = 0U;
  for (unsigned byte = 0U; byte < 4U; ++byte)
    value |= static_cast<std::uint32_t>(input[byte]) << (8U * byte);
  return value;
}

inline std::uint64_t load_le64(const std::uint8_t* input) noexcept {
  std::uint64_t value = 0U;
  for (unsigned byte = 0U; byte < 8U; ++byte)
    value |= static_cast<std::uint64_t>(input[byte]) << (8U * byte);
  return value;
}

class SplitPrimePlanView {
 public:
  SplitPrimePlanView(std::span<const std::uint32_t> primes,
                     std::span<const std::uint32_t> inverses)
      : primes_(primes), inverses_(inverses) {
    if (primes_.size() != inverses_.size())
      throw std::invalid_argument("R162 split prime-plan size mismatch");
  }

  [[nodiscard]] bool empty() const noexcept { return primes_.empty(); }
  [[nodiscard]] std::size_t size() const noexcept { return primes_.size(); }

  [[nodiscard]] PrimeInverseRecord record(std::size_t index) const {
    if (index >= size())
      throw std::out_of_range("R162 split prime-plan index");
    return record_unchecked(index);
  }

  [[nodiscard]] PrimeInverseRecord record_unchecked(
      std::size_t index) const noexcept {
    return {primes_[index], inverses_[index]};
  }

  [[nodiscard]] std::uint32_t prime(std::size_t index) const {
    return record(index).prime;
  }

  [[nodiscard]] std::uint32_t inverse(std::size_t index) const {
    return record(index).inverse;
  }

 private:
  std::span<const std::uint32_t> primes_;
  std::span<const std::uint32_t> inverses_;
};

class InterleavedLePrimePlanView {
 public:
  explicit InterleavedLePrimePlanView(
      std::span<const std::uint8_t> records = {})
      : records_(records) {
    if ((records_.size() & 7U) != 0U)
      throw std::invalid_argument("R162 interleaved record byte mismatch");
  }

  [[nodiscard]] bool empty() const noexcept { return records_.empty(); }
  [[nodiscard]] std::size_t size() const noexcept {
    return records_.size() / 8U;
  }

  [[nodiscard]] PrimeInverseRecord record(std::size_t index) const {
    if (index >= size())
      throw std::out_of_range("R162 mapped prime-plan index");
    return record_unchecked(index);
  }

  [[nodiscard]] PrimeInverseRecord record_unchecked(
      std::size_t index) const noexcept {
    const std::uint8_t* bytes = records_.data() + 8U * index;
    return {load_le32(bytes), load_le32(bytes + 4U)};
  }

  [[nodiscard]] std::uint32_t prime(std::size_t index) const {
    return record(index).prime;
  }

  [[nodiscard]] std::uint32_t inverse(std::size_t index) const {
    return record(index).inverse;
  }

  [[nodiscard]] std::span<const std::uint8_t> bytes() const noexcept {
    return records_;
  }

 private:
  std::span<const std::uint8_t> records_;
};

struct CacheLayoutV1 {
  static constexpr std::size_t kHeaderBytes = 64U;

  std::span<const std::uint8_t> image;
  std::uint32_t prime_limit = 0U;
  std::uint32_t primorial_number = 0U;
  std::uint64_t prime_count = 0U;
  std::uint64_t suffix_count = 0U;
  std::uint64_t payload_bytes = 0U;
  std::size_t suffix_offset = 0U;

  [[nodiscard]] std::uint32_t prefix_prime(std::size_t index) const {
    if (index >= primorial_number)
      throw std::out_of_range("R162 prefix-prime index");
    return load_le32(image.data() + kHeaderBytes + 4U * index);
  }

  [[nodiscard]] InterleavedLePrimePlanView suffix_view() const {
    return InterleavedLePrimePlanView(
        image.subspan(suffix_offset, static_cast<std::size_t>(8U * suffix_count)));
  }
};

inline CacheLayoutV1 parse_cache_layout_v1(
    std::span<const std::uint8_t> image) {
  constexpr std::array<std::uint8_t, 8> magic{
      {'R', 'C', 'P', 'P', 'L', 'N', '1', 0U}};
  if (image.size() < CacheLayoutV1::kHeaderBytes ||
      !std::equal(magic.begin(), magic.end(), image.begin()) ||
      load_le32(image.data() + 8U) != 1U ||
      load_le32(image.data() + 12U) != CacheLayoutV1::kHeaderBytes)
    throw std::runtime_error("R162 invalid prime-plan cache header");

  CacheLayoutV1 layout;
  layout.image = image;
  layout.prime_limit = load_le32(image.data() + 16U);
  layout.primorial_number = load_le32(image.data() + 20U);
  layout.prime_count = load_le64(image.data() + 24U);
  layout.suffix_count = load_le64(image.data() + 32U);
  layout.payload_bytes = load_le64(image.data() + 40U);
  const std::uint32_t flags = load_le32(image.data() + 48U);
  const std::uint32_t encoding = load_le32(image.data() + 52U);
  if (flags != 0U || encoding != 1U ||
      std::any_of(image.begin() + 56, image.begin() + 64,
                  [](std::uint8_t value) { return value != 0U; }))
    throw std::runtime_error("R162 prime-plan cache binding mismatch");
  if (layout.prime_count < layout.primorial_number ||
      layout.suffix_count != layout.prime_count - layout.primorial_number)
    throw std::runtime_error("R162 invalid prime-plan cache counts");
  if (layout.primorial_number >
          (std::numeric_limits<std::uint64_t>::max() / 4U) ||
      layout.suffix_count >
          (std::numeric_limits<std::uint64_t>::max() / 8U))
    throw std::overflow_error("R162 prime-plan cache byte count overflow");
  const std::uint64_t prefix_bytes = 4U * layout.primorial_number;
  const std::uint64_t suffix_bytes = 8U * layout.suffix_count;
  if (prefix_bytes >
      std::numeric_limits<std::uint64_t>::max() - suffix_bytes)
    throw std::overflow_error("R162 prime-plan cache payload overflow");
  if (layout.payload_bytes != prefix_bytes + suffix_bytes ||
      layout.payload_bytes >
          std::numeric_limits<std::uint64_t>::max() -
              CacheLayoutV1::kHeaderBytes ||
      image.size() != CacheLayoutV1::kHeaderBytes + layout.payload_bytes ||
      layout.payload_bytes > std::numeric_limits<std::size_t>::max())
    throw std::runtime_error("R162 prime-plan cache length mismatch");
  layout.suffix_offset = CacheLayoutV1::kHeaderBytes +
                         static_cast<std::size_t>(prefix_bytes);
  return layout;
}

class MappedFileLease {
 public:
  MappedFileLease() = default;
  MappedFileLease(const MappedFileLease&) = delete;
  MappedFileLease& operator=(const MappedFileLease&) = delete;

  MappedFileLease(MappedFileLease&& other) noexcept { take(other); }

  MappedFileLease& operator=(MappedFileLease&& other) noexcept {
    if (this != &other) {
      release();
      take(other);
    }
    return *this;
  }

  ~MappedFileLease() { release(); }

  static MappedFileLease open_read_only(const std::filesystem::path& path) {
#ifdef _WIN32
    MappedFileLease lease;
    lease.file_ = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (lease.file_ == INVALID_HANDLE_VALUE)
      throw std::runtime_error("R162 CreateFileW failed: " +
                               std::to_string(GetLastError()));
    LARGE_INTEGER wide_size{};
    if (GetFileSizeEx(lease.file_, &wide_size) == 0 ||
        wide_size.QuadPart <= 0 ||
        static_cast<unsigned long long>(wide_size.QuadPart) >
            std::numeric_limits<std::size_t>::max())
      throw std::runtime_error("R162 invalid mapped file size");
    lease.size_ = static_cast<std::size_t>(wide_size.QuadPart);
    lease.mapping_ = CreateFileMappingW(lease.file_, nullptr, PAGE_READONLY,
                                        0U, 0U, nullptr);
    if (lease.mapping_ == nullptr)
      throw std::runtime_error("R162 CreateFileMappingW failed: " +
                               std::to_string(GetLastError()));
    lease.data_ = static_cast<const std::uint8_t*>(
        MapViewOfFile(lease.mapping_, FILE_MAP_READ, 0U, 0U, 0U));
    if (lease.data_ == nullptr)
      throw std::runtime_error("R162 MapViewOfFile failed: " +
                               std::to_string(GetLastError()));
    return lease;
#else
    (void)path;
    throw std::runtime_error("R162 mapped cache requires Windows");
#endif
  }

  [[nodiscard]] std::span<const std::uint8_t> bytes() const noexcept {
    return {data_, size_};
  }

  [[nodiscard]] bool valid() const noexcept { return data_ != nullptr; }

 private:
  void take(MappedFileLease& other) noexcept {
#ifdef _WIN32
    file_ = std::exchange(other.file_, INVALID_HANDLE_VALUE);
    mapping_ = std::exchange(other.mapping_, nullptr);
#endif
    data_ = std::exchange(other.data_, nullptr);
    size_ = std::exchange(other.size_, 0U);
  }

  void release() noexcept {
#ifdef _WIN32
    if (data_ != nullptr) UnmapViewOfFile(data_);
    if (mapping_ != nullptr) CloseHandle(mapping_);
    if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
    file_ = INVALID_HANDLE_VALUE;
    mapping_ = nullptr;
#endif
    data_ = nullptr;
    size_ = 0U;
  }

#ifdef _WIN32
  HANDLE file_ = INVALID_HANDLE_VALUE;
  HANDLE mapping_ = nullptr;
#endif
  const std::uint8_t* data_ = nullptr;
  std::size_t size_ = 0U;
};

}  // namespace riecoin_mapped_prime_plan_view_r162
