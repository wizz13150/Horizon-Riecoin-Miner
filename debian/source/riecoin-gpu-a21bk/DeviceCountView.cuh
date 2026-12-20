#pragma once
#include <cuda_runtime.h>
#include <cstdint>

// Include at GLOBAL scope before any stage namespace. No dependency on the
// transaction State. count is immutable for the duration of each kernel;
// both fatal words are monotone and may be atomically poisoned by its peers.
#define M157_DEVICE_COUNT_VIEW_GLOBAL 1
namespace m157_device_count {
struct CountView {
  const std::uint32_t* count;
  std::uint32_t* error;
  const std::uint32_t* upstream_error;  // nullptr means no distinct upstream word
};
enum : std::uint32_t {
  CountOutsideAllocation = 0x20000000u,
  UnknownVerdict = 0x40000000u,
  BadBridgeArgument = 0x80000000u
};
constexpr std::uint8_t NoVerdict = 2u;

inline bool host_valid(CountView v, std::uint32_t capacity, cudaStream_t stream) {
  // Explicit non-default stream; cudaStreamPerThread is allowed.
  return v.count && v.error && v.count != v.error &&
      v.count != v.upstream_error && capacity && stream != nullptr &&
      stream != cudaStreamLegacy;
}
__device__ __forceinline__ void poison(CountView v, std::uint32_t bit) {
  atomicOr(v.error, bit);
}
__device__ __forceinline__ bool healthy(CountView v) {
  // A plain read races concurrent atomicOr from a different row. Only active
  // rows/groups pay these atomic reads; padding never calls an evaluator.
  const auto e = atomicAdd(v.error, 0u);
  const auto u = v.upstream_error && v.upstream_error != v.error
      ? atomicAdd(const_cast<std::uint32_t*>(v.upstream_error), 0u) : 0u;
  return (e | u) == 0u;
}
__device__ __forceinline__ bool bounded_count(CountView v,
    std::uint32_t capacity, std::uint32_t& count) {
  count = *v.count;
  if (count > capacity) { poison(v, CountOutsideAllocation); return false; }
  return true;
}
__device__ __forceinline__ bool scalar_active(CountView v,
    std::uint32_t capacity, std::uint32_t index) {
  std::uint32_t count;
  if (!bounded_count(v, capacity, count) || index >= count) return false;
  return healthy(v);
}
struct Group8Admission { std::uint32_t count, active; };
__device__ __forceinline__ Group8Admission group8(CountView v,
    std::uint32_t capacity, std::uint32_t instance) {
  // Called by EVERY lane of a full warp, before a CGBN call or divergent exit.
  // One leader snapshots count/fatal; all 8 lanes take exactly the same branch.
  const auto lane = threadIdx.x & 31u;
  const auto leader = lane & ~7u;
  std::uint32_t count = 0u, active = 0u;
  if ((lane & 7u) == 0u) {
    const bool bounded = bounded_count(v, capacity, count);
    active = bounded && instance < count && healthy(v) ? 1u : 0u;
  }
  count = __shfl_sync(0xffffffffu, count, leader);
  active = __shfl_sync(0xffffffffu, active, leader);
  return {count, active};
}
}  // namespace m157_device_count
