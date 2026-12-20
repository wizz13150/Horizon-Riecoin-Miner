#pragma once
// Optional, lossless replay witness. Inactive on normal runs, including A16.
// The same binary can observe RC8 and A13 by leaving ASTRA_A16 unset.
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace a16_audit {
using U = std::uint32_t;
using L = std::uint64_t;
using N = cgbn_mem_t<1280u>;
constexpr U macros = 64, segment = 4096, span = 1u << 25, capacity = macros * segment;
constexpr U slots = 8, records = 72, stride = capacity + 2;
struct Basis { U base[40], wheel[40]; };
static_assert(sizeof(Basis) == 320 && sizeof(N) == 160, "A16 audit requires N40");

// Independent affine check using TWO carry chains. The engine normally uses
// a 32-bit relative multiplier against a per-packet evolving base. Here f is
// absolute, B and P are job constants, and high(f) multiplies the preceding
// limb. Each multiply + summand + incoming carry fits a uint64_t exactly.
__device__ inline bool equal_number(const N& n, const Basis& b, L f) {
  const U lo = U(f), hi = U(f >> 32);
  U carry0 = 0, carry1 = 0, previous = 0;
  for (U i = 0; i < 40; ++i) {
    const L a = L(b.wheel[i]) * lo + b.base[i] + carry0;
    const L v = L(previous) * hi + U(a) + carry1;
    if (U(v) != n._limbs[i]) return false;
    carry0 = U(a >> 32);
    carry1 = U(v >> 32);
    previous = b.wheel[i];
  }
  return !carry0 && !carry1 && !(previous && hi);
}

// One CTA per macro, independent of the bank's own slot list. Invalid rows
// cannot be encoded as valid keys. Mapped output has one writer per word.
__global__ void export_packet(const N* numbers, const L* factors, const std::uint8_t* flags,
    const U* counts, const U* total, L origin, U sequence, Basis basis, U* output) {
  const U m = blockIdx.x;
  __shared__ U offset, count, valid;
  if (!threadIdx.x) {
    U sum = 0, ok = 1;
    for (U k = 0; k < macros; ++k) {
      if (k == m) offset = sum;
      const U size = counts[k];
      if (size > segment) ok = 0;
      sum += size;
    }
    count = counts[m];
    valid = ok && sum == *total;
    if (!m) {
      output[0] = sequence;
      output[1] = valid ? sum : 0xffffffffu;
    }
  }
  __syncthreads();
  if (!valid) return;
  for (U j = threadIdx.x; j < count; j += blockDim.x) {
    const U s = m * segment + j;
    const L f = factors[s];
    const bool ok = f >= origin && f - origin < span &&
      (f - origin) / (span / macros) == m && (!j || factors[s-1] < f) &&
      flags[s] <= 1u && equal_number(numbers[s], basis, f);
    output[2 + offset + j] = ok ? (U(f - origin) << 1) | U(flags[s]) : 0xffffffffu;
  }
}

class Writer {
  Basis basis_{};
  U *host_{}, *mapped_{};
  std::ofstream file_;
  L packets_{}, entries_{}, passed_{};
  void append(const void* data, std::size_t bytes) {
    file_.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(bytes));
    if (!file_) throw std::runtime_error("A16 Q0 audit write failed");
  }
public:
  void open(const N* base, const N* wheel) {
    const char* path = std::getenv("ASTRA_A16_Q0_AUDIT");
    if (!path || !*path) return;
    if (std::ifstream(path, std::ios::binary).good())
      throw std::runtime_error("A16 Q0 audit target already exists");
    file_.open(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!file_) throw std::runtime_error("A16 Q0 audit open failed");
    cuda_check(cudaMemcpy(basis_.base, base, 160, cudaMemcpyDeviceToHost), "A16 audit base");
    cuda_check(cudaMemcpy(basis_.wheel, wheel, 160, cudaMemcpyDeviceToHost), "A16 audit primorial");
    cuda_check(cudaHostAlloc(reinterpret_cast<void**>(&host_), records * stride * sizeof(U),
      cudaHostAllocMapped), "A16 audit per-generation pinned keys");
    cuda_check(cudaHostGetDevicePointer(reinterpret_cast<void**>(&mapped_), host_, 0),
      "A16 audit pinned mapping");
    append("AST16Q01", 8);
    append(&basis_, sizeof(basis_));
  }
  // Consumer thread, immediately after the Q0 completion dependency. No
  // observer writes to file here and no additional host wait is required.
  template<class Packet> void capture(const Packet& p) {
    if (!mapped_) return;
    if (p.slot >= slots || !p.sequence || p.sequence > 32768 ||
        p.origin != (p.sequence - 1) * L(span))
      throw std::runtime_error("A16 audit requires origin zero, 8 slots and 2^25 positions");
    export_packet<<<macros,128,0,cudaStreamPerThread>>>(p.candidates, p.factors,
      p.cohort_verdicts, p.macro_counts, p.count, p.origin, U(p.sequence),
      basis_, mapped_ + ((p.sequence - 1) % records) * stride);
    cuda_check(cudaGetLastError(), "A16 audit independent packet export");
  }
  // A single producer harvests after the real p.read_done fence, before the
  // witness window wraps. The main thread harvests any remainder after join.
  template<class Packet> void packet(const Packet& p) {
    if (!host_) return;
    if (p.slot >= slots || !p.returned)
      throw std::runtime_error("A16 audit source without a reader fence");
    const U* record = host_ + ((p.sequence - 1) % records) * stride;
    const U n = record[1];
    if (record[0] != p.sequence || n != p.receipt[0] || n > capacity)
      throw std::runtime_error("A16 audit count or sequence mismatch");
    for (U j = 0; j < n; ++j) {
      const U value = record[2+j];
      if ((value >> 1) >= span || (j && (record[1+j] >> 1) >= (value >> 1)))
        throw std::runtime_error("A16 audit invalid number, key, order or verdict");
      passed_ += value & 1u;
    }
    append(record, (2 + n) * sizeof(U));
    ++packets_;
    entries_ += n;
  }
  void finish() {
    if (!host_) return;
    file_.close();
    if (!file_ || !packets_) throw std::runtime_error("A16 incomplete audit");
    std::cout << "phase=a16_q0_audit packets=" << packets_ << " entries=" << entries_
              << " passed=" << passed_ << " limbs=40 errors=0" << std::endl;
  }
  ~Writer() { if (host_) cudaFreeHost(host_); }
};
} // namespace a16_audit
