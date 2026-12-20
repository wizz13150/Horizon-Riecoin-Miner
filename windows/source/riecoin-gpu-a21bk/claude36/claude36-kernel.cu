// Claude, 10 decembre 2026 : test du premier membre sur 36 mots (base 2^1152) au lieu de 38.
// Meme algorithme que r294-sos.cu de Codex (r283_dense_kernel) : Fermat base 2 par fenetres decalees,
// Montgomery SoS, verdict Euler-Jacobi. Seule la largeur change : 10 % de produits en moins par carre.
// Valable pour des modules de 1148 bits au plus : fenetre de 3 bits jusqu'a 1136, 2 bits jusqu'a 1144, 1 bit jusqu'a 1148
// (regle de marge de Codex) ; au-dela le noyau s'arrete (trap). Verifie par outils/verifier-sos.py a 1132, 1136, 1137, 1144, 1148 bits.
// Arithmetique : claude36-*.cuh, generes par outils/gen-sos.py (qui redonne les fichiers 38 mots de Codex a l'identique).
#include "claude36-general.cuh"
#include "claude36-square.cuh"
#include <cuda_runtime.h>
#include <gmp.h>
#include <cgbn/cgbn.h>

#include <cstdint>

namespace {

constexpr std::uint32_t kStorageBits = 1280u;
constexpr std::uint32_t kWords = 36u;
constexpr std::uint32_t kRadixBits = 32u * kWords;
constexpr std::uint32_t kMaximumInputBits = 1148u;
constexpr std::uint32_t kBlockThreads = 128u;

template<class Bn>
__device__ __forceinline__ void sos_multiply(Bn& out, const Bn& a,
    const Bn& b, const Bn& n, uint32_t inverse) {
#if defined(__CUDA_ARCH__)
  static_assert(sizeof(out._limbs) == kWords * sizeof(uint32_t), "Claude36 radix");
  claude36_general::Sos::multiply(out._limbs, a._limbs, b._limbs, n._limbs, inverse);
#endif
}

template<class Bn>
__device__ __forceinline__ void sos_square(Bn& out,const Bn& a,const Bn& n,uint32_t inverse){
#if defined(__CUDA_ARCH__)
 static_assert(sizeof(out._limbs)==kWords*sizeof(uint32_t),"Claude36 radix");
 claude36_square::Sos::multiply(out._limbs,a._limbs,a._limbs,n._limbs,inverse);
#endif
}

// Decalage a gauche de 0..63 bits, un fil possede les 36 mots ; ecritures descendantes.
template<class Bn>
__device__ __forceinline__ void local_window_shift(Bn& out,const Bn& a,uint32_t shift){
 static_assert(sizeof(out._limbs)==kWords*sizeof(uint32_t),"Claude36 scalar radix");
 if(shift>=64u)asm volatile("trap;");
 const uint32_t bits=shift&31u;
 if(shift<32u){
  #pragma unroll
  for(int i=int(kWords)-1;i>=1;--i)out._limbs[i]=__funnelshift_l(a._limbs[i-1],a._limbs[i],bits);
  out._limbs[0]=a._limbs[0]<<bits;
 }else{
  #pragma unroll
  for(int i=int(kWords)-1;i>=2;--i)out._limbs[i]=__funnelshift_l(a._limbs[i-2],a._limbs[i-1],bits);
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

// Meme regle que Codex : la marge (base - taille du module) doit valoir au moins 2^(largeur+1) bits.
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
  // Les 4 mots au-dela de la base doivent etre nuls : sinon faute d'execution, jamais un verdict invente.
  if (candidates[instance]._limbs[36] != 0u || candidates[instance]._limbs[37] != 0u ||
      candidates[instance]._limbs[38] != 0u || candidates[instance]._limbs[39] != 0u)
    asm volatile("trap;");
  cgbn_load(env, modulus,
            reinterpret_cast<cgbn_mem_t<kRadixBits>*>(const_cast<cgbn_mem_t<kStorageBits>*>(candidates + instance)));
  const std::uint32_t bit_length = kRadixBits - cgbn_clz(env, modulus);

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

  cgbn_set_ui32(env, normal_one, 1u);
  sos_multiply(residue, residue, normal_one, modulus, inverse);
  // Residu en forme normale, au meme format que Codex : 40 mots par instance, mots au-dela de la base a zero.
  if (normal_residues != nullptr) {
    cgbn_store(env, reinterpret_cast<cgbn_mem_t<kRadixBits>*>(normal_residues + instance * 40u), residue);
    for (std::uint32_t word = kWords; word < 40u; ++word)
      normal_residues[instance * 40u + word] = 0u;
  }
  return passes_euler_jacobi(env, residue, modulus);
}

__global__ void claude36_dense_kernel(const cgbn_mem_t<kStorageBits>* candidates,
 std::uint8_t* verdicts,const std::uint32_t* slots,const std::uint32_t* total,
 std::uint32_t capacity){
 const auto index=blockIdx.x*blockDim.x+threadIdx.x;
 if(*total>capacity)asm volatile("trap;");
 if(index>=*total)return;
 const auto slot=slots[index];
 if(slot>=capacity)asm volatile("trap;");
 verdicts[slot]=evaluate(candidates,slot)?1u:0u;
}

// Tests des membres 2 a 7 : meme noyau que oracle_kernel de Codex, en 36 mots.
__global__ void claude36_oracle_kernel(
    const cgbn_mem_t<kStorageBits>* candidates, std::uint8_t* verdicts,
    std::uint32_t* normal_residues, std::uint32_t count) {
  const std::uint32_t instance = blockIdx.x * blockDim.x + threadIdx.x;
  if (instance >= count) return;
  const bool probable = evaluate(candidates, instance, normal_residues);
  verdicts[instance] = probable ? 1u : 0u;
}

}  // namespace

extern "C" cudaError_t riecoin_claude36_launch_oracle(
    const void* candidates, std::uint8_t* verdicts,
    std::uint32_t* normal_residues, std::uint32_t count,
    cudaStream_t stream) {
  const std::uint32_t blocks = (count + kBlockThreads - 1u) / kBlockThreads;
  claude36_oracle_kernel<<<blocks, kBlockThreads, 0u, stream>>>(
      static_cast<const cgbn_mem_t<kStorageBits>*>(candidates), verdicts,
      normal_residues, count);
  return cudaGetLastError();
}

// Meme signature et meme geometrie de lancement que riecoin_r294_launch_dense.
extern "C" cudaError_t riecoin_claude36_launch_dense(const void* candidates,std::uint8_t* verdicts,
 const std::uint32_t* slots,const std::uint32_t* total,std::uint32_t capacity,cudaStream_t stream){
 claude36_dense_kernel<<<(capacity+127u)/128u,128u,0,stream>>>(
  static_cast<const cgbn_mem_t<kStorageBits>*>(candidates),verdicts,slots,total,capacity);
 return cudaGetLastError();
}

#define A16_GRID_ENTRY a16_grid_36
#include "../A16Dense.cuh"
#define A20_ENTRY dense36
#include "../A20Dense.cuh"
