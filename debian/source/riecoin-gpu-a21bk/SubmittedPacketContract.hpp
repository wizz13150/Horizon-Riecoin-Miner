#pragma once
#include <cstdint>
#ifdef __CUDACC__
#define R96_HD __host__ __device__
#else
#define R96_HD
#endif
namespace riecoin_continuous {
R96_HD constexpr bool submitted_admission_ok(std::uint32_t count,
    std::uint32_t overflow,std::uint32_t bad_prime,std::uint32_t base_overflow,
    std::uint32_t capacity) {
  return count<=capacity && !overflow && !bad_prime && !base_overflow;
}
}
#undef R96_HD
