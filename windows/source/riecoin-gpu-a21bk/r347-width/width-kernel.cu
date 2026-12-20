// Experimental, isolated TPI1/1280 mapping. Not an officially supported CGBN TPI.
// gECC general-modulus SoS Montgomery core; 40-word radix, 40-word storage.
// Isolated falsifier, no production admission or performance claim.
#include "width-general.cuh"
#include "width-square.cuh"
#include <cuda_runtime.h>
#include <gmp.h>
#include <cgbn/cgbn.h>

#include "riecoin_r203_r1216_q0_launch.hpp"

#include <cstdint>

namespace {

template<class Bn>
__device__ __forceinline__ void sos_multiply(Bn& out, const Bn& a,
    const Bn& b, const Bn& n, uint32_t inverse) {
#if defined(__CUDA_ARCH__)
  static_assert(sizeof(out._limbs) == 40u * sizeof(uint32_t), "A99B TPI1 radix");
  riecoin_width_general::Sos<40>::multiply(out._limbs, a._limbs, b._limbs, n._limbs, inverse);
#endif
}

constexpr std::uint32_t kStorageBits = 1280u;
template<class Bn>
__device__ __forceinline__ void sos_square(Bn& out,const Bn& a,const Bn& n,uint32_t inverse){
#if defined(__CUDA_ARCH__)
 static_assert(sizeof(out._limbs)==40u*sizeof(uint32_t),"R283 radix");
 riecoin_width_square::Sos<40>::multiply(out._limbs,a._limbs,a._limbs,n._limbs,inverse);
#endif
}
constexpr std::uint32_t kRadixBits = 1280u;
constexpr std::uint32_t kMaximumInputBits = 1248u;
constexpr std::uint32_t kBlockThreads = 128u;

// One thread owns all 40 words. The exponent window is at most six bits,
// so its left shift is 0..63: no rotation, lane exchange or generic index.
// Descending writes preserve both in-place and distinct-output semantics.
template<class Bn>
__device__ __forceinline__ void local_window_shift(Bn& out,const Bn& a,uint32_t shift){
 static_assert(sizeof(out._limbs)==40u*sizeof(uint32_t),"R290 scalar radix");
 if(shift>=64u)asm volatile("trap;");
 const uint32_t bits=shift&31u;
 if(shift<32u){
  #pragma unroll
  for(int i=39;i>=1;--i)out._limbs[i]=__funnelshift_l(a._limbs[i-1],a._limbs[i],bits);
  out._limbs[0]=a._limbs[0]<<bits;
 }else{
  #pragma unroll
  for(int i=39;i>=2;--i)out._limbs[i]=__funnelshift_l(a._limbs[i-2],a._limbs[i-1],bits);
  out._limbs[1]=a._limbs[0]<<bits;
  out._limbs[0]=0u;
 }
}

struct Parameters {
  static constexpr std::uint32_t TPB = kBlockThreads;
  static constexpr std::uint32_t MAX_ROTATION = 4u;
  static constexpr std::uint32_t SHM_LIMIT = 0u;
  static constexpr bool CONSTANT_TIME = false;
};

template <class Env, class Bn>
__device__ __forceinline__ void double_modulo(
    Env& env, Bn& value, const Bn& modulus) {
  if (cgbn_compare(env, value, modulus) >= 0)
    cgbn_sub(env, value, value, modulus);
  const std::int32_t carry = cgbn_add(env, value, value, value);
  if (carry != 0 || cgbn_compare(env, value, modulus) >= 0)
    cgbn_sub(env, value, value, modulus);
}

template <class Env, class Bn>
__device__ __forceinline__ bool passes_euler_jacobi(
    Env& env, const Bn& residue, const Bn& modulus) {
  const std::uint32_t modulo_eight = cgbn_get_ui32(env, modulus) & 7u;
  if (modulo_eight == 1u || modulo_eight == 7u)
    return cgbn_equals_ui32(env, residue, 1u);
  Bn minus_one;
  cgbn_sub_ui32(env, minus_one, modulus, 1u);
  return cgbn_equals(env, residue, minus_one);
}

__device__ __forceinline__ std::uint32_t window_bits(
    std::uint32_t headroom_bits) {
  std::uint32_t selected = 0u;
  for (std::uint32_t width = 1u; width <= 6u; ++width)
    if (headroom_bits >= (1u << (width + 1u))) selected = width;
  return selected;
}

__device__ __forceinline__ bool evaluate(
    const cgbn_mem_t<kStorageBits>* candidates, std::uint32_t instance,
    std::uint32_t* normal_residues = nullptr) {
  using context = cgbn_context_t<1u, Parameters>;
  using environment = cgbn_env_t<context, kRadixBits>;
  using bn = typename environment::cgbn_t;
  context ctx(cgbn_no_checks, nullptr, instance);
  environment env(ctx);
  bn modulus, residue, normal_one;
  cgbn_load(env, modulus,
            reinterpret_cast<cgbn_mem_t<kRadixBits>*>(const_cast<cgbn_mem_t<kStorageBits>*>(candidates + instance)));
  const std::uint32_t bit_length = kRadixBits - cgbn_clz(env, modulus);

  // Admission is a host-proved invariant over the complete reservation.  A
  // violation is an execution fault, never a synthetic composite verdict.
  if ((cgbn_get_ui32(env, modulus) & 1u) == 0u || bit_length < 3u ||
      bit_length > kMaximumInputBits)
    asm volatile("trap;");

  cgbn_set_ui32(env, residue, 1u);
  cgbn_shift_left(env, residue, residue, bit_length - 1u);
  for (std::uint32_t exponent = bit_length - 1u; exponent < kRadixBits;
       ++exponent)
    double_modulo(env, residue, modulus);

  const std::uint32_t inverse = -cgbn_binary_inverse_ui32(
      env, cgbn_get_ui32(env, modulus));
  const std::uint32_t width = window_bits(kRadixBits - bit_length);
  if (width == 0u) asm volatile("trap;");

  std::uint32_t remaining = bit_length - 1u;
  bool first = true;
  while (remaining != 0u) {
    const std::uint32_t take = remaining < width ? remaining : width;
    if (!first)
      for (std::uint32_t index = 0u; index < take; ++index)
        sos_square(residue, residue, modulus, inverse);
    const std::uint32_t value = cgbn_extract_bits_ui32(
        env, modulus, remaining - take + 1u, take);
    local_window_shift(residue, residue, value);
    remaining -= take;
    first = false;
  }

  // Convert using the same generated40-word Montgomery reduction.
  cgbn_set_ui32(env, normal_one, 1u);
  sos_multiply(residue, residue, normal_one, modulus, inverse);
  if (normal_residues != nullptr) {
    cgbn_store(env, reinterpret_cast<cgbn_mem_t<kRadixBits>*>(normal_residues + instance * 40u), residue);
  }
  return passes_euler_jacobi(env, residue, modulus);
}

__global__ void segmented_kernel(
    const cgbn_mem_t<kStorageBits>* candidates, std::uint8_t* verdicts,
    const std::uint32_t* macro_counts, std::uint32_t macro_count,
    std::uint32_t macro_capacity) {
  const std::uint32_t thread = blockIdx.x * blockDim.x + threadIdx.x;
  const std::uint32_t instance = thread;
  const std::uint32_t macro = instance / macro_capacity;
  if (macro >= macro_count) return;
  const std::uint32_t local = instance - macro * macro_capacity;
  const bool probable =
      local < macro_counts[macro] && evaluate(candidates, instance);
  if (true) verdicts[instance] = probable ? 1u : 0u;
}

__global__ void oracle_kernel(
    const cgbn_mem_t<kStorageBits>* candidates, std::uint8_t* verdicts,
    std::uint32_t* normal_residues, std::uint32_t count) {
  const std::uint32_t thread = blockIdx.x * blockDim.x + threadIdx.x;
  const std::uint32_t instance = thread;
  if (instance >= count) return;
  const bool probable = evaluate(candidates, instance, normal_residues);
  if (true) verdicts[instance] = probable ? 1u : 0u;
}

}  // namespace

#include "r348_launch_policy.hpp"
namespace {
__global__ void r347_reference_dense(const cgbn_mem_t<kStorageBits>* candidates,
 std::uint8_t* verdicts,const std::uint32_t* slots,const std::uint32_t* total,
 std::uint32_t capacity){
 const auto index=blockIdx.x*blockDim.x+threadIdx.x;
 if(*total>capacity)asm volatile("trap;");
 if(index>=*total)return;
 const auto slot=slots[index];
 if(slot>=capacity)asm volatile("trap;");
 verdicts[slot]=evaluate(candidates,slot)?1u:0u;
}
__global__ void r348_resident_dense(const cgbn_mem_t<kStorageBits>* candidates,
 std::uint8_t* verdicts,const std::uint32_t* slots,const std::uint32_t* total,
 std::uint32_t capacity){
 if(*total>capacity)asm volatile("trap;");
 for(auto index=blockIdx.x*blockDim.x+threadIdx.x;index<*total;
     index+=blockDim.x*gridDim.x){
  const auto slot=slots[index];
  if(slot>=capacity)asm volatile("trap;");
  verdicts[slot]=evaluate(candidates,slot)?1u:0u;
 }
}
__global__ void r348_mark_active(std::uint8_t* verdicts,
 const std::uint32_t* slots,const std::uint32_t* total,std::uint32_t capacity){
 const auto index=blockIdx.x*blockDim.x+threadIdx.x;
 if(*total>capacity)asm volatile("trap;");
 if(index<*total){
  const auto slot=slots[index];
  if(slot>=capacity)asm volatile("trap;");
  verdicts[slot]=0xA5u;
 }
}
__global__ void r348_compare_dense(const std::uint8_t* result,
 const std::uint8_t* reference,const std::uint32_t* slots,
 const std::uint32_t* total,std::uint32_t* mismatches){
 const auto index=blockIdx.x*blockDim.x+threadIdx.x;
 if(index<*total&&result[slots[index]]!=reference[slots[index]])atomicAdd(mismatches,1u);
}
}
extern "C" cudaError_t riecoin_r347_launch_dense(const void* candidates,std::uint8_t* verdicts,
 const std::uint32_t* slots,const std::uint32_t* total,std::uint32_t capacity,cudaStream_t stream){
 static const r348::Launch launch=r348::choose(r348_resident_dense,"dense_q0");
 static bool real_frontier_checked=false;
 const auto* values=static_cast<const cgbn_mem_t<kStorageBits>*>(candidates);
 if(!launch.adaptive){
  r347_reference_dense<<<(capacity+127u)/128u,128u,0,stream>>>(values,verdicts,slots,total,capacity);
  return cudaGetLastError();
 }
 // Only active slots get a sentinel; inactive physical slots must remain zero
 // for the downstream compactor. This detects even omitted composite writes.
 if(!real_frontier_checked){
  r348_mark_active<<<(capacity+127u)/128u,128u,0,stream>>>(verdicts,slots,total,capacity);
  const auto mark_error=cudaGetLastError();if(mark_error!=cudaSuccess)return mark_error;
 }
 r348_resident_dense<<<r348::dense_grid(capacity,launch),launch.threads,0,stream>>>(values,verdicts,slots,total,capacity);
 auto error=cudaGetLastError();
 if(error!=cudaSuccess||real_frontier_checked)return error;
 // Exact shadow on the actual pool frontier. No synthetic/offline GPU run,
 // no duplicate proof/submission, and the extra work is charged to this stage.
 std::uint8_t* reference=nullptr;std::uint32_t* mismatch=nullptr;
 const auto finish=[&](cudaError_t e){if(mismatch)cudaFree(mismatch);if(reference)cudaFree(reference);return e;};
 error=cudaMalloc(reinterpret_cast<void**>(&reference),capacity);
 if(error!=cudaSuccess)return finish(error);
 error=cudaMalloc(reinterpret_cast<void**>(&mismatch),sizeof(std::uint32_t));
 if(error!=cudaSuccess)return finish(error);
 error=cudaMemsetAsync(mismatch,0,sizeof(std::uint32_t),stream);
 if(error!=cudaSuccess)return finish(error);
 r347_reference_dense<<<(capacity+127u)/128u,128u,0,stream>>>(values,reference,slots,total,capacity);
 error=cudaGetLastError();if(error!=cudaSuccess)return finish(error);
 r348_compare_dense<<<(capacity+127u)/128u,128u,0,stream>>>(verdicts,reference,slots,total,mismatch);
 error=cudaGetLastError();if(error!=cudaSuccess)return finish(error);
 std::uint32_t observed=0,differences=0;
 error=cudaMemcpyAsync(&observed,total,sizeof(observed),cudaMemcpyDeviceToHost,stream);
 if(error!=cudaSuccess)return finish(error);
 error=cudaMemcpyAsync(&differences,mismatch,sizeof(differences),cudaMemcpyDeviceToHost,stream);
 if(error!=cudaSuccess)return finish(error);
 error=cudaStreamSynchronize(stream);if(error!=cudaSuccess)return finish(error);
 std::fprintf(stdout,"phase=r348_shadow checked_candidates=%u mismatches=%u extra_prp_tests=%u diagnostic_only=1 source=actual_pool_frontier\n",observed,differences,observed);
 if(differences)return finish(cudaErrorUnknown);
 real_frontier_checked=observed>=1024u;
 return finish(cudaSuccess);
}
extern "C" cudaError_t riecoin_r347_launch_segmented(
 const void* candidates,std::uint8_t* verdicts,const std::uint32_t* macro_counts,
 std::uint32_t macro_count,std::uint32_t macro_capacity,cudaStream_t stream){
 const auto instances=static_cast<std::uint64_t>(macro_count)*macro_capacity;
 const auto blocks=static_cast<std::uint32_t>((instances+kBlockThreads-1u)/kBlockThreads);
 segmented_kernel<<<blocks,kBlockThreads,0u,stream>>>(static_cast<const cgbn_mem_t<kStorageBits>*>(candidates),verdicts,macro_counts,macro_count,macro_capacity);
 return cudaGetLastError();
}
extern "C" cudaError_t riecoin_r347_launch_oracle(
 const void* candidates,std::uint8_t* verdicts,std::uint32_t* normal_residues,
 std::uint32_t count,cudaStream_t stream){
 const auto blocks=(count+kBlockThreads-1u)/kBlockThreads;
 oracle_kernel<<<blocks,kBlockThreads,0u,stream>>>(static_cast<const cgbn_mem_t<kStorageBits>*>(candidates),verdicts,normal_residues,count);
 return cudaGetLastError();
}
