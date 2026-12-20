#pragma once
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace riecoin_r223_canonical {
// At most 114 uint32 factors need at most 57 uint64 product groups. This is
// a bounded kernel-parameter value, never a mutable shared-cache allocation.
constexpr unsigned kMaxFactors = 114;
constexpr unsigned kMaxGroups = (kMaxFactors + 1) / 2;
struct Quotient {
  std::uint64_t groups[kMaxGroups]{};
  std::uint32_t count = 0;
};
static_assert(std::is_trivially_copyable<Quotient>::value, "kernel ABI value");
static_assert(sizeof(Quotient) < 512, "bounded kernel parameter");

template<class PrimeAt>
inline Quotient make(unsigned requested, unsigned canonical, PrimeAt prime_at) {
  if (!requested || requested > canonical || canonical > kMaxFactors)
    throw std::invalid_argument("factored canonical prefix range");
  Quotient out;
  for (unsigned i = requested; i < canonical; ++i) {
    const std::uint32_t factor = prime_at(i);
    if (factor < 2) throw std::invalid_argument("invalid quotient factor");
    if (!out.count || out.groups[out.count-1] > UINT64_MAX / factor) {
      if (out.count == kMaxGroups)
        throw std::overflow_error("factored quotient capacity");
      out.groups[out.count++] = factor;
    } else {
      out.groups[out.count-1] *= factor;
    }
  }
  return out;
}

inline std::uint32_t apply(std::uint32_t value, std::uint32_t p,
                           const Quotient& q) {
  if (p < 2 || value >= p || q.count > kMaxGroups)
    throw std::invalid_argument("factored inverse residue");
  for (unsigned i = 0; i < q.count; ++i) {
    if (!q.groups[i]) throw std::invalid_argument("zero quotient group");
    value = static_cast<std::uint32_t>(
        std::uint64_t(value) * (q.groups[i] % p) % p);
  }
  return value;
}
} // namespace riecoin_r223_canonical
