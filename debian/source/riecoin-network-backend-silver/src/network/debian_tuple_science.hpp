#pragma once
#if defined(_WIN32) || !defined(HORIZON_DEBIAN_CLI_SCIENCE)
#error "This scientific overlay is only for explicitly built Debian CLI targets"
#endif
#include "riecoin_strict_science_q9.hpp"
#include <limits>
#include <vector>

namespace DebianScience {
struct Pattern {
  bool supported = false;
  uint32_t id = 0;
  std::array<uint32_t, 7> offsets{};
};
struct Evaluation {
  bool qualified = false;
  riecoin_strict_science_q9::Result result{};
};

inline Pattern absolute_pattern(const std::array<uint32_t, 7>& offsets) {
  Pattern pattern;
  pattern.offsets = offsets;
  if (offsets == riecoin_strict_science_q9::kPattern0Q7) pattern.supported = true;
  else if (offsets == riecoin_strict_science_q9::kPattern1Q7) {
    pattern.supported = true;
    pattern.id = 1;
  }
  return pattern;
}
inline Pattern incremental_pattern(const std::vector<uint64_t>& increments) {
  if (increments.size() != 7) return {};
  std::array<uint32_t, 7> offsets{};
  uint64_t sum = 0;
  for (size_t i = 0; i < offsets.size(); ++i) {
    if (increments[i] > std::numeric_limits<uint32_t>::max() - sum) return {};
    sum += increments[i];
    offsets[i] = static_cast<uint32_t>(sum);
  }
  return absolute_pattern(offsets);
}
inline Evaluation evaluate(mpz_srcptr first, uint32_t exact_count, const Pattern& pattern) {
  Evaluation evaluation;
  if (!pattern.supported || exact_count > 7) return evaluation;
  if (exact_count < 7) {
    evaluation.qualified = true; // No seven-member base, therefore no extension.
    return evaluation;
  }
  evaluation.result = riecoin_strict_science_q9::verify(first, pattern.id, pattern.offsets, 64);
  evaluation.qualified = evaluation.result.q7_replayed;
  return evaluation;
}
inline std::string fields(const Evaluation& evaluation) {
  std::ostringstream out;
  out << ",\"science_qualified\":" << (evaluation.qualified ? "true" : "false")
      << ",\"science_length\":" << evaluation.result.length
      << ",\"science_scope\":\"gmp64_extended_tuple_not_certificate\""
      << ",\"science_offsets\":[";
  for (uint32_t i = 0; i < evaluation.result.offset_count; ++i)
    out << (i ? "," : "") << evaluation.result.offsets[i];
  out << "],\"science_q7_replayed\":" << (evaluation.result.q7_replayed ? "true" : "false")
      << ",\"science_verifier\":\"gmp_probab_prime_64_rare_tail\"";
  return out.str();
}
} // namespace DebianScience
