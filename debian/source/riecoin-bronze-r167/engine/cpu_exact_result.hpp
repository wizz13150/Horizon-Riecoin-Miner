#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace riecoin::cpu {

struct ExactResult {
  std::uint32_t job_index{0};
  std::uint32_t request{0};
  std::uint64_t segment_origin{0};
  std::uint64_t factor{0};
  std::uint32_t prime_count{0};
  std::array<std::uint8_t, 32> nonce{};
  std::string target_hex;
  std::string candidate_hex;
};

inline bool operator<(const ExactResult& left, const ExactResult& right) {
  if (left.job_index != right.job_index)
    return left.job_index < right.job_index;
  if (left.request != right.request) return left.request < right.request;
  if (left.segment_origin != right.segment_origin)
    return left.segment_origin < right.segment_origin;
  if (left.factor != right.factor) return left.factor < right.factor;
  if (left.prime_count != right.prime_count)
    return left.prime_count < right.prime_count;
  if (left.nonce != right.nonce) return left.nonce < right.nonce;
  if (left.target_hex != right.target_hex)
    return left.target_hex < right.target_hex;
  return left.candidate_hex < right.candidate_hex;
}

inline bool operator==(const ExactResult& left, const ExactResult& right) {
  return left.job_index == right.job_index && left.request == right.request &&
      left.segment_origin == right.segment_origin &&
      left.factor == right.factor && left.prime_count == right.prime_count &&
      left.nonce == right.nonce && left.target_hex == right.target_hex &&
      left.candidate_hex == right.candidate_hex;
}

}  // namespace riecoin::cpu
