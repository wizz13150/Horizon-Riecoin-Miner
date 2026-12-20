#pragma once

// Include AFTER private_macro + queue_host. No second CGBN include.
// Integration: setup(words) after rlow_queue::setup(words); replace only fill;
// cleanup() before wall_end. Counts/segments/cold GMP gate remain queue-owned.
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#ifdef RIECOIN_RLOW_COMPRESSED_ROOTS
#include "riecoin_compressed_root_storage.cuh"
#endif
#ifdef RIECOIN_RLOW_SPARSE_EVENT_SIEVE
#include "riecoin_rlow_sparse_event_sieve.cuh"
#endif

#if defined(__CUDACC__)
#define RLOW_BATCH_HD __host__ __device__
#else
#define RLOW_BATCH_HD
#endif

namespace rlow_batch_producer {
#ifdef RIECOIN_RLOW_QUEUE_MACROS
constexpr uint32_t kMacros = RIECOIN_RLOW_QUEUE_MACROS;
#else
constexpr uint32_t kMacros = 16u;
#endif
constexpr uint32_t kMacroCapacity = 4096u;
constexpr uint32_t kCapacity = kMacros * kMacroCapacity;
static_assert(kMacros >= 16u && kMacros <= 64u && kMacros % 16u == 0u,
              "unsupported batch macro geometry");
constexpr uint32_t kMaximumPositions = 8u * 65536u;

inline void validate_geometry(uint32_t words, uint32_t positions, uint64_t origin) {
  if (positions == 0u || positions > kMaximumPositions ||
      words != (positions + 31u) / 32u)
    throw std::runtime_error("RLOW batch unsupported macro geometry");
  const uint64_t span = static_cast<uint64_t>(kMacros) * positions;
  // The caller advances the base by this full half-open reservation.
  if (origin > UINT64_MAX - span || span - 1u > UINT32_MAX)
    throw std::runtime_error("RLOW batch factor reservation overflow");
}

RLOW_BATCH_HD inline size_t word_index(uint32_t macro, uint32_t word, uint32_t words) {
  return static_cast<size_t>(macro) * words + word;
}

// Inputs are reduced modulo p. The widened add handles p near 2^32 exactly.
RLOW_BATCH_HD inline uint32_t advance_remainder(uint32_t current, uint32_t step,
                                               uint32_t p) {
  const uint64_t sum = static_cast<uint64_t>(current) + step;
  return static_cast<uint32_t>(sum >= p ? sum - p : sum);
}

// This mapping is shared by CUDA packing and the CPU oracle tests. Arithmetic
// construction itself deliberately remains the existing bridge pack atom.
RLOW_BATCH_HD inline bool map_output(uint64_t origin, uint32_t positions,
    uint32_t macro, uint32_t word, uint32_t bit, uint32_t rank,
    uint32_t& slot, uint64_t& relative, uint64_t& factor) {
  if (macro >= kMacros || rank >= kMacroCapacity || bit >= 32u) return false;
  const uint64_t local = static_cast<uint64_t>(word) * 32u + bit;
  if (local >= positions) return false;
  relative = static_cast<uint64_t>(macro) * positions + local;
  if (relative > UINT32_MAX || origin > UINT64_MAX - relative) return false;
  slot = macro * kMacroCapacity + rank;
  factor = origin + relative;
  return true;
}

#if defined(__CUDACC__)
static_assert(kMacros == rlow_queue::kMacros &&
              kMacroCapacity == rlow_queue::kMacroCapacity,
              "RLOW batch/consumer segment geometry mismatch");
static_assert(riecoin_rlow_bridge::kBlockThreads == 256u, "scan block mismatch");

uint32_t* bitmap_words = nullptr;
uint32_t* private_planes = nullptr;
uint32_t* word_prefix = nullptr;
uint32_t* chunk_counts = nullptr;
uint32_t* chunk_offsets = nullptr;
uint32_t* origin_remainders = nullptr;
uint8_t* overflow_flags = nullptr;
uint32_t* terminal_status = nullptr;  // [pack overflow count, invalid prime]
uint32_t configured_words = 0u, configured_chunks = 0u;
uint32_t maximum_planes = 0u, allocated_primes = 0u;
std::array<cudaEvent_t, 6u> events{};
double remainder_gpu_ms = 0.0;
double cold_reference_ms = 0.0;
bool cold_reference_checked = false;

// Resource cleanup on both normal completion and partial setup failure.
inline void cleanup() {
  cudaError_t first = cudaSuccess;
  auto release = [&first](auto*& pointer) {
    if (pointer != nullptr) {
      const cudaError_t result = cudaFree(pointer);
      if (first == cudaSuccess && result != cudaSuccess) first = result;
      pointer = nullptr;
    }
  };
  release(bitmap_words); release(private_planes); release(word_prefix);
  release(chunk_counts); release(chunk_offsets); release(origin_remainders);
  release(overflow_flags); release(terminal_status);
  for (auto& event : events) {
    if (event != nullptr) {
      const cudaError_t result = cudaEventDestroy(event);
      if (first == cudaSuccess && result != cudaSuccess) first = result;
      event = nullptr;
    }
  }
  configured_words = configured_chunks = maximum_planes = allocated_primes = 0u;
  cold_reference_checked = false;
  cuda_check(first, "RLOW batch cleanup");
}

__global__ void prepare_remainders(const uint32_t* primes, uint32_t prime_count,
    uint64_t origin, uint32_t positions, uint32_t* remainders, uint32_t* error) {
  const uint32_t index = blockIdx.x * blockDim.x + threadIdx.x;
  if (index >= prime_count) return;
  const uint32_t p = primes[index];
  if (p < 2u) { atomicOr(error, 1u); return; }
  uint32_t current = static_cast<uint32_t>(origin % p);
  const uint32_t step = positions % p;
  for (uint32_t macro = 0u; macro < kMacros; ++macro) {
    remainders[static_cast<size_t>(macro) * prime_count + index] = current;
    if (macro + 1u != kMacros) current = advance_remainder(current, step, p);
  }
}

// Identical private-plane strike ownership to rlow_private_root_planes.
// grid.y is a disjoint macro; only origin%p has been hoisted to the kernel above.
__global__ void root_planes(uint32_t* planes, uint32_t positions,
    const uint32_t* primes, const uint32_t* roots, uint32_t pair_count,
    const uint32_t* remainders, uint32_t prime_count) {
  extern __shared__ uint32_t composite[];
  const uint32_t words = (positions + 31u) / 32u;
  const uint32_t macro = blockIdx.y;
  for (uint32_t word = threadIdx.x; word < words; word += blockDim.x)
    composite[word] = 0u;
  __syncthreads();
  for (uint64_t pair = static_cast<uint64_t>(blockIdx.x) * blockDim.x + threadIdx.x;
       pair < pair_count; pair += static_cast<uint64_t>(blockDim.x) * gridDim.x) {
    const uint32_t prime_index = static_cast<uint32_t>(pair / 7u);
    const uint32_t p = primes[prime_index];
#ifdef RIECOIN_A54_OPTIONAL_PRIME_LIMIT
    if (p > RIECOIN_A54_OPTIONAL_PRIME_LIMIT && pair % 7u >= 2u) continue;
#endif
    if (p < 2u) continue;  // prepare_remainders already makes this fatal.
    const uint32_t origin_mod = remainders[static_cast<size_t>(macro) * prime_count + prime_index];
#ifdef RIECOIN_RLOW_COMPRESSED_ROOTS
    const uint32_t root = riecoin_compressed_root_storage::dense_root_at(
        roots, prime_index, static_cast<uint32_t>(pair % 7u));
#else
    const uint32_t root = roots[pair];
#endif
    uint64_t hit = root >= origin_mod ? root - origin_mod
        : static_cast<uint64_t>(root) + p - origin_mod;
    for (; hit < positions; hit += p)
      atomicOr(composite + (hit >> 5u), 1u << (hit & 31u));
  }
  __syncthreads();
  const size_t plane = static_cast<size_t>(macro) * gridDim.x + blockIdx.x;
  for (uint32_t word = threadIdx.x; word < words; word += blockDim.x)
    planes[plane * words + word] = composite[word];
}

__global__ void word_owner(uint32_t* survivors, const uint32_t* planes,
    uint32_t words, uint32_t plane_count, uint32_t positions) {
  const uint32_t word = blockIdx.x * blockDim.x + threadIdx.x;
  if (word >= words) return;
  const uint32_t macro = blockIdx.y;
  uint32_t composite_word = 0u;
  for (uint32_t plane = 0u; plane < plane_count; ++plane)
    composite_word |= planes[(static_cast<size_t>(macro) * plane_count + plane) * words + word];
  survivors[word_index(macro, word, words)] = ~composite_word &
      riecoin_rlow_bridge::valid_word_mask(word, positions);
}

__global__ void compare_reference_words(const uint32_t* batch,
    const uint32_t* reference, uint32_t words, uint32_t macro, uint32_t* mismatches) {
  const uint32_t word = blockIdx.x * blockDim.x + threadIdx.x;
  if (word < words && batch[word_index(macro, word, words)] != reference[word])
    atomicAdd(mismatches, 1u);
}

__global__ void scan_words(const uint32_t* words, uint32_t word_count,
    uint32_t positions, uint32_t chunks, uint32_t* prefixes, uint32_t* counts) {
  using Scan = cub::BlockScan<uint32_t, 256u>;
  __shared__ typename Scan::TempStorage storage;
  const uint32_t word = blockIdx.x * 256u + threadIdx.x;
  uint32_t mask = 0u;
  if (word < word_count)
    mask = words[word_index(blockIdx.y, word, word_count)] &
        riecoin_rlow_bridge::valid_word_mask(word, positions);
  uint32_t prefix = 0u, population = 0u;
  const uint32_t value = static_cast<uint32_t>(__popc(mask));
  Scan(storage).ExclusiveSum(value, prefix, population);
  if (word < word_count) prefixes[word_index(blockIdx.y, word, word_count)] = prefix;
  if (threadIdx.x == 0u)
    counts[static_cast<size_t>(blockIdx.y) * chunks + blockIdx.x] = population;
}

// At most 64 chunks under the original private-macro geometry: one CUB block
// per macro, no host prefix, no cross-macro dependency or append atomic.
__global__ void scan_chunks(const uint32_t* counts, uint32_t chunks,
    uint32_t* offsets, uint32_t* macro_counts) {
  using Scan = cub::BlockScan<uint32_t, 256u>;
  __shared__ typename Scan::TempStorage storage;
  const size_t base = static_cast<size_t>(blockIdx.y) * chunks;
  const uint32_t value = threadIdx.x < chunks ? counts[base + threadIdx.x] : 0u;
  uint32_t prefix = 0u, total = 0u;
  Scan(storage).ExclusiveSum(value, prefix, total);
  if (threadIdx.x < chunks) offsets[base + threadIdx.x] = prefix;
  if (threadIdx.x == 0u) macro_counts[blockIdx.y] = total;
}

__global__ void pack_segments(const uint32_t* words, uint32_t word_count,
    uint32_t positions, uint32_t chunks, const uint32_t* prefixes,
    const uint32_t* offsets, const cgbn_mem_t<1280u>* base_origin,
    const cgbn_mem_t<1280u>* primorial, cgbn_mem_t<1280u>* candidates,
    uint64_t* factors, uint64_t origin, uint8_t* errors) {
  const uint32_t word = blockIdx.x * 256u + threadIdx.x;
  if (word >= word_count) return;
  const uint32_t macro = blockIdx.y;
  const size_t index = word_index(macro, word, word_count);
  const uint32_t original = words[index] & riecoin_rlow_bridge::valid_word_mask(word, positions);
  uint32_t mask = original;
  const uint32_t rank_base = offsets[static_cast<size_t>(macro) * chunks + word / 256u] + prefixes[index];
  while (mask != 0u) {
    const uint32_t bit = static_cast<uint32_t>(__ffs(mask) - 1);
    const uint32_t rank = rank_base + __popc(original & ((1u << bit) - 1u));
    uint32_t slot = 0u;
    uint64_t relative = 0u, factor = 0u;
    if (!map_output(origin, positions, macro, word, bit, rank, slot, relative, factor)) {
      errors[index] = 1u;
    } else {
      factors[slot] = factor;
      if (riecoin_rlow_bridge::rlow_pack_candidate(candidates + slot, base_origin,
                                                  primorial, relative))
        errors[index] = 1u;
    }
    mask &= mask - 1u;
  }
}

inline void setup(uint32_t words) {
  if (configured_words != 0u || words == 0u || words > kMaximumPositions / 32u ||
      rlow_queue::macro_counts == nullptr || rlow_queue::macro_offsets == nullptr)
    throw std::runtime_error("RLOW batch setup requires fresh state and queue setup");
  // Per-epoch accounting: no attribution of previous-target work to this job.
  remainder_gpu_ms = cold_reference_ms = 0.0;
  cold_reference_checked = false;
#ifdef RIECOIN_RLOW_SPARSE_EVENT_SIEVE
  rlow_sparse_event_sieve::reset();
#endif
  try {
    int ordinal = 0;
    cudaDeviceProp properties{};
    cuda_check(cudaGetDevice(&ordinal), "RLOW batch device");
    cuda_check(cudaGetDeviceProperties(&properties, ordinal), "RLOW batch properties");
    maximum_planes = static_cast<uint32_t>(properties.multiProcessorCount) * 2u;
    if (maximum_planes == 0u) throw std::runtime_error("RLOW batch no multiprocessors");
    configured_words = words;
    configured_chunks = (words + 255u) / 256u;
    const size_t all_words = static_cast<size_t>(kMacros) * words;
    const size_t all_chunks = static_cast<size_t>(kMacros) * configured_chunks;
    const size_t plane_bytes = all_words * maximum_planes * sizeof(uint32_t);
    cuda_check(cudaMalloc(&bitmap_words, all_words * 4u), "RLOW batch bitmaps");
    cuda_check(cudaMalloc(&private_planes, plane_bytes), "RLOW batch private planes");
    cuda_check(cudaMalloc(&word_prefix, all_words * 4u), "RLOW batch word prefixes");
    cuda_check(cudaMalloc(&chunk_counts, all_chunks * 4u), "RLOW batch chunk counts");
    cuda_check(cudaMalloc(&chunk_offsets, all_chunks * 4u), "RLOW batch chunk offsets");
    cuda_check(cudaMalloc(&overflow_flags, all_words), "RLOW batch overflow flags");
    cuda_check(cudaMalloc(&terminal_status, 2u * sizeof(uint32_t)), "RLOW batch terminal status");
    for (auto& event : events) cuda_check(cudaEventCreate(&event), "RLOW batch phase event");
    cuda_check(cudaFuncSetAttribute(root_planes, cudaFuncAttributeMaxDynamicSharedMemorySize,
                                   static_cast<int>(words * 4u)), "RLOW batch shared opt-in");
    std::cout << "phase=rlow_batch_ready macros=" << kMacros
              << " words_per_macro=" << words << " maximum_planes=" << maximum_planes
              << " plane_bytes=" << plane_bytes
              << " other_bytes=" << all_words * 9u + all_chunks * 8u + 8u
              << " remainder_bytes=deferred_to_first_fill" << std::endl;
  } catch (...) {
    try { cleanup(); } catch (...) {}
    throw;
  }
}

inline void fill(uint32_t* words, uint32_t word_count, uint32_t macro_positions,
    const uint32_t* primes, const uint32_t* roots, uint32_t pair_count,
    uint64_t origin, const cgbn_mem_t<1280u>* base_origin,
    const cgbn_mem_t<1280u>* primorial, cgbn_mem_t<1280u>* candidates,
    uint64_t* factors, uint32_t* count, unsigned long long* total_count) {
  const auto host_begin = std::chrono::steady_clock::now();
  // Legacy one-macro scratch is used only for the one-time exact reference gate.
  validate_geometry(word_count, macro_positions, origin);
  if (configured_words != word_count || pair_count == 0u || pair_count % 7u != 0u ||
      words == nullptr || primes == nullptr || roots == nullptr || base_origin == nullptr || primorial == nullptr ||
      candidates == nullptr || factors == nullptr || count == nullptr || total_count == nullptr)
    throw std::runtime_error("RLOW batch fill binding/shape mismatch");
  const uint32_t prime_count = pair_count / 7u;
  uint32_t remainder_prime_count = prime_count;
#ifdef RIECOIN_RLOW_SPARSE_EVENT_SIEVE
  const uint32_t dense_count = rlow_sparse_event_sieve::partition(
      primes, prime_count, macro_positions, terminal_status);
  const bool use_sparse_events = dense_count != 0u && dense_count < prime_count &&
      (macro_positions & 31u) == 0u;
  if (use_sparse_events) {
    rlow_sparse_event_sieve::validate_interval(origin, macro_positions, kMacros);
    remainder_prime_count = dense_count;
  }
#endif
  if (origin_remainders == nullptr) {
    const size_t bytes = static_cast<size_t>(kMacros) * remainder_prime_count * 4u;
    cuda_check(cudaMalloc(&origin_remainders, bytes), "RLOW batch origin remainders");
    allocated_primes = remainder_prime_count;
    std::cout << "phase=rlow_batch_remainders_ready primes=" << remainder_prime_count
              << " bytes=" << bytes << " origin_div64_per_prime=1"
              << " timing_scope=first_fill_wall" << std::endl;
  }
  if (allocated_primes != remainder_prime_count)
    throw std::runtime_error("RLOW batch prime geometry changed without setup reset");
  const uint32_t dense_pair_count = remainder_prime_count * 7u;
  const uint32_t planes_needed = static_cast<uint32_t>((static_cast<uint64_t>(dense_pair_count) + 255u) / 256u);
  const uint32_t planes = maximum_planes < planes_needed ? maximum_planes : planes_needed;
  const uint32_t all_words = kMacros * word_count;
  cuda_check(cudaMemset(overflow_flags, 0, all_words), "RLOW batch overflow reset");
  cuda_check(cudaMemset(terminal_status, 0, 8u), "RLOW batch status reset");
  cuda_check(cudaEventRecord(events[0]), "RLOW batch begin");
  prepare_remainders<<<(remainder_prime_count + 255u) / 256u, 256u>>>(
      primes, remainder_prime_count, origin, macro_positions, origin_remainders, terminal_status + 1u);
  cuda_check(cudaEventRecord(events[1]), "RLOW batch remainders complete");
  root_planes<<<dim3(planes, kMacros), 256u, word_count * 4u>>>(
      private_planes, macro_positions, primes, roots, dense_pair_count, origin_remainders, remainder_prime_count);
  word_owner<<<dim3(configured_chunks, kMacros), 256u>>>(
      bitmap_words, private_planes, word_count, planes, macro_positions);
#ifdef RIECOIN_RLOW_SPARSE_EVENT_SIEVE
  if (use_sparse_events) {
    rlow_sparse_event_sieve::scatter_sparse<<<(prime_count - dense_count + 255u) / 256u, 256u>>>(
        bitmap_words, primes, roots, dense_count, prime_count, macro_positions,
        kMacros, origin, terminal_status + 1u);
    ++rlow_sparse_event_sieve::scatter_launches;
  }
#endif
  cuda_check(cudaEventRecord(events[2]), "RLOW batch sieve complete");
  scan_words<<<dim3(configured_chunks, kMacros), 256u>>>(
      bitmap_words, word_count, macro_positions, configured_chunks, word_prefix, chunk_counts);
  scan_chunks<<<dim3(1u, kMacros), 256u>>>(chunk_counts, configured_chunks,
                                        chunk_offsets, rlow_queue::macro_counts);
  cuda_check(cudaEventRecord(events[3]), "RLOW batch scan complete");
  pack_segments<<<dim3(configured_chunks, kMacros), 256u>>>(
      bitmap_words, word_count, macro_positions, configured_chunks, word_prefix, chunk_offsets,
      base_origin, primorial, candidates, factors, origin, overflow_flags);
  cuda_check(cudaEventRecord(events[4]), "RLOW batch pack complete");
  riecoin_rlow_bridge::rlow_scan_macro_counts<<<1u, 1u>>>(
      rlow_queue::macro_counts, kMacros, rlow_queue::macro_offsets, count);
  riecoin_rlow_bridge::rlow_reduce_u8_flags<<<1u, 256u>>>(
      overflow_flags, all_words, terminal_status);
  cuda_check(cudaEventRecord(events[5]), "RLOW batch metadata complete");
  cuda_check(cudaGetLastError(), "RLOW batch fill kernels");
  uint32_t status[2]{};
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
  if (!cold_reference_checked) {
#endif
  const auto guard_begin = std::chrono::steady_clock::now();
  cuda_check(cudaMemcpy(status, terminal_status, sizeof(status), cudaMemcpyDeviceToHost),
             "RLOW batch terminal guard");
  rlow_queue::safety_guard_host_ms += std::chrono::duration<double, std::milli>(
      std::chrono::steady_clock::now() - guard_begin).count();
  rlow_queue::added_d2h_bytes += sizeof(status);
  if (status[0] != 0u || status[1] != 0u)
    throw std::runtime_error("RLOW batch overflow/invalid prime: no PRP or result claim allowed");
#ifdef RIECOIN_RLOW_ASYNC_FRONTIER
  }
#endif
  if (!cold_reference_checked) {
    const auto reference_begin = std::chrono::steady_clock::now();
    cuda_check(cudaMemset(terminal_status, 0, 4u), "RLOW batch reference reset");
    for (uint32_t macro = 0u; macro < kMacros; ++macro) {
      const uint64_t macro_origin = origin + static_cast<uint64_t>(macro) * macro_positions;
      rlow_sieve_launch(words, macro_positions, primes, roots, pair_count, macro_origin);
      compare_reference_words<<<configured_chunks, 256u>>>(
          bitmap_words, words, word_count, macro, terminal_status);
    }
    cuda_check(cudaGetLastError(), "RLOW batch reference kernels");
    uint32_t mismatches = 0u;
    cuda_check(cudaMemcpy(&mismatches, terminal_status, sizeof(mismatches), cudaMemcpyDeviceToHost),
               "RLOW batch complete bitmap comparison");
    rlow_queue::added_d2h_bytes += sizeof(mismatches);
    cold_reference_ms += std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - reference_begin).count();
    std::cout << "phase=rlow_batch_cold_reference macros=" << kMacros
              << " words=" << all_words << " mismatches=" << mismatches
              << " cold_reference_ms=" << cold_reference_ms
              << " terminal=" << (mismatches == 0u ? "PASS" : "FAIL") << std::endl;
    if (mismatches != 0u)
      throw std::runtime_error("RLOW batch bitmap differs from original sieve: no PRP admitted");
    cold_reference_checked = true;
  }
  rlow_queue::add_entered_count<<<1u, 1u>>>(count, total_count);
  cuda_check(cudaGetLastError(), "RLOW batch entered accounting");
#ifndef RIECOIN_RLOW_ASYNC_FRONTIER
  double* timings[] = {&remainder_gpu_ms, &rlow_queue::sieve_gpu_ms,
      &rlow_queue::scan_gpu_ms, &rlow_queue::pack_gpu_ms, &rlow_queue::metadata_gpu_ms};
  for (uint32_t phase = 0u; phase < 5u; ++phase) {
    float elapsed = 0.0f;
    cuda_check(cudaEventElapsedTime(&elapsed, events[phase], events[phase + 1u]),
               "RLOW batch phase timing");
    *timings[phase] += elapsed;
  }
#endif
  ++rlow_queue::fill_calls;
  rlow_queue::fill_host_ms += std::chrono::duration<double, std::milli>(
      std::chrono::steady_clock::now() - host_begin).count();
}
#endif  // __CUDACC__
}  // namespace rlow_batch_producer
#undef RLOW_BATCH_HD
