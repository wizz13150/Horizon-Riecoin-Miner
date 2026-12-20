#pragma once
#include <cstdint>
#define M157_COUNTED_GRID_POLICY_GLOBAL 1

// Fixed SOURCE profile, not a count-driven host decision. Future changes need
// a new image/receipt and the same-input qualification; these are not measured
// optimal values. All launchers still receive the actual allocation capacity.
namespace m157_counted_grid {
constexpr std::uint32_t ScalarMaxBlocks=128u;
constexpr std::uint32_t ReferenceMaxBlocks=256u;
constexpr char Profile[]="M157_COUNTED_GRID_V2_SCALAR128_REFERENCE256";
static_assert(ScalarMaxBlocks>0 && ScalarMaxBlocks<=4096u,"finite scalar grid");
static_assert(ReferenceMaxBlocks>0 && ReferenceMaxBlocks<=4096u,"finite TPI8 grid");
inline std::uint32_t physical_blocks(std::uint64_t logical_threads,
    std::uint32_t block_threads,std::uint32_t ceiling) {
  const auto covering=(logical_threads+block_threads-1u)/block_threads;
  return static_cast<std::uint32_t>(covering<ceiling?covering:ceiling);
}
}
