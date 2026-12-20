#pragma once
// A32 operation-level experiment, NOT promoted or wired into live mining.
// Adapted from Gapcoin square_reduce_symmetric_768_tpi4; exact 1280/TPI4 geometry.
#if defined(__CUDA_ARCH__)
template <class Env, class Bn>
__device__ __forceinline__ void square_reduce_symmetric_1280_tpi4_a32(
    Env &,
    Bn &value,
    const Bn &modulus,
    const uint32_t inverse) {
  constexpr uint32_t kThreadsPerInstance = 4u;
  constexpr uint32_t kLimbsPerThread = 10u;
  constexpr uint32_t kInputLimbs = 40u;
  constexpr uint32_t kOutputLimbs = 80u;

  static_assert(
      Env::BITS == 1280u && Env::TPI == kThreadsPerInstance &&
          Env::LIMBS == kLimbsPerThread,
      "symmetric 1280-bit square requires CGBN TPI=4/LIMBS=10");
  const uint32_t warp_lane = threadIdx.x & 31u;
  const uint32_t group_lane = warp_lane & 3u;
  const uint32_t first_group_lane = warp_lane - group_lane;
  const uint32_t group_mask = 0x0fu << first_group_lane;
  // Separate candidate: fixed 128-thread CTAs, 40 limbs per instance.
  // Square product uses symmetry; REDC and all lazy headroom obligations remain.
  constexpr uint32_t kInstancesPerBlock = 128u / kThreadsPerInstance;
  __shared__ uint32_t cached_limbs[
      kInstancesPerBlock * kInputLimbs];
  uint32_t *const instance_limbs = cached_limbs +
      (threadIdx.x / kThreadsPerInstance) * kInputLimbs;
#pragma unroll
  for (uint32_t i=0; i<kLimbsPerThread; ++i)
    instance_limbs[group_lane*kLimbsPerThread+i]=value._limbs[i];
  __syncwarp(group_mask);
  uint32_t high[kLimbsPerThread];
  uint64_t carry = 0u;
#pragma nounroll
  for (uint32_t batch = 0u;
       batch < kOutputLimbs / kThreadsPerInstance;
       ++batch) {
    const uint32_t coefficient =
        batch * kThreadsPerInstance + group_lane;
    uint32_t raw_low = 0u;
    uint32_t raw_middle = 0u;
    uint32_t raw_high = 0u;
    const bool coefficient_live =
        coefficient < (2u * kInputLimbs - 1u);
    const uint32_t first_i =
        coefficient >= kInputLimbs
            ? coefficient - (kInputLimbs - 1u)
            : 0u;
    const uint32_t last_i = coefficient_live
                                ? min(coefficient / 2u,
                                      kInputLimbs - 1u)
                                : 0u;
    const uint32_t pair_count =
        coefficient_live && last_i >= first_i
            ? last_i - first_i + 1u
            : 0u;

#pragma nounroll
    for (uint32_t pair = 0u; pair < pair_count; ++pair) {
      const uint32_t i = first_i + pair;
      const uint32_t j = coefficient - i;
      const uint64_t product =
          static_cast<uint64_t>(instance_limbs[i]) *
          instance_limbs[j];
      const bool diagonal = i == j;
      const uint64_t scaled = diagonal ? product : product << 1u;
      const uint32_t scaled_top =
          diagonal ? 0u : static_cast<uint32_t>(product >> 63u);
      uint64_t sum =
          static_cast<uint64_t>(raw_low) +
          static_cast<uint32_t>(scaled);
      raw_low = static_cast<uint32_t>(sum);
      sum = static_cast<uint64_t>(raw_middle) +
            static_cast<uint32_t>(scaled >> 32u) +
            (sum >> 32u);
      raw_middle = static_cast<uint32_t>(sum);
      raw_high += scaled_top + static_cast<uint32_t>(sum >> 32u);
    }

#pragma unroll
    for (uint32_t slot = 0u; slot < kThreadsPerInstance; ++slot) {
      const uint32_t source_lane = first_group_lane + slot;
      const uint32_t coefficient_low = __shfl_sync(
          group_mask, raw_low, source_lane);
      const uint32_t coefficient_middle = __shfl_sync(
          group_mask, raw_middle, source_lane);
      const uint32_t coefficient_high = __shfl_sync(
          group_mask, raw_high, source_lane);
      uint64_t sum =
          static_cast<uint64_t>(coefficient_low) +
          static_cast<uint32_t>(carry);
      const uint32_t digit = static_cast<uint32_t>(sum);
      sum = static_cast<uint64_t>(coefficient_middle) +
            (carry >> 32u) + (sum >> 32u);
      carry = sum +
              (static_cast<uint64_t>(coefficient_high) << 32u);

      const uint32_t output_index =
          batch * kThreadsPerInstance + slot;
      // A32: constant-index destinations. Dynamic limb subscripts in A31
      // materialized value/high arrays on the thread stack. Preserve digits,
      // change only their register placement; oracle is inherited.
#pragma unroll
      for (uint32_t limb=0;limb<kLimbsPerThread;++limb) {
        if (output_index==group_lane*kLimbsPerThread+limb)
          value._limbs[limb]=digit;
        if (output_index==kInputLimbs+group_lane*kLimbsPerThread+limb)
          high[limb]=digit;
      }
    }
  }

  // In-place CIOS REDC. Input square must be < modulus * 2^1280.
  // The differential oracle explicitly includes noncanonical lazy operands.
  using core = cgbn::core_t<Env>;
  const uint32_t sync = core::sync_mask();
  const uint32_t group_thread = threadIdx.x & (kThreadsPerInstance - 1u);
  uint32_t reduction_carry = 0u;
  uint32_t t = 0u;
  uint32_t q = 0u;
  uint32_t top = 0u;
#pragma nounroll
  for (int32_t thread = 0;
       thread < static_cast<int32_t>(kThreadsPerInstance);
       ++thread) {
#pragma unroll
    for (int32_t word = 0;
         word < static_cast<int32_t>(kLimbsPerThread);
         ++word) {
      q = __shfl_sync(
              sync, value._limbs[0], 0, kThreadsPerInstance) *
          inverse;
      cgbn::chain_t<kLimbsPerThread + 1u> low_chain;
#pragma unroll
      for (int32_t index = 0;
           index < static_cast<int32_t>(kLimbsPerThread);
           ++index) {
        value._limbs[index] = low_chain.madlo(
            modulus._limbs[index], q, value._limbs[index]);
      }
      reduction_carry = low_chain.add(reduction_carry, 0u);

      top = __shfl_sync(
          sync, high[word], thread, kThreadsPerInstance);
      t = __shfl_sync(
          sync,
          value._limbs[0],
          threadIdx.x + 1u,
          kThreadsPerInstance);
      t = group_thread == kThreadsPerInstance - 1u ? top : t;

      cgbn::chain_t<kLimbsPerThread + 1u> high_chain;
#pragma unroll
      for (int32_t index = 0;
           index < static_cast<int32_t>(kLimbsPerThread) - 1;
           ++index) {
        value._limbs[index] = high_chain.madhi(
            modulus._limbs[index], q, value._limbs[index + 1]);
      }
      value._limbs[kLimbsPerThread - 1u] = high_chain.madhi(
          modulus._limbs[kLimbsPerThread - 1u],
          q,
          reduction_carry);
      reduction_carry = high_chain.add(0u, 0u);
      value._limbs[kLimbsPerThread - 1u] = cgbn::add_cc(
          value._limbs[kLimbsPerThread - 1u], t);
      reduction_carry = cgbn::addc(reduction_carry, 0u);
    }
  }

  reduction_carry =
      core::fast_propagate_add(reduction_carry, value._limbs);
  if (reduction_carry != 0u) {
    t = modulus._limbs[0] - (group_thread == 0u);
    cgbn::chain_t<kLimbsPerThread + 1u> subtract_chain;
    value._limbs[0] = subtract_chain.add(value._limbs[0], ~t);
#pragma unroll
    for (uint32_t index = 1u;
         index < kLimbsPerThread;
         ++index) {
      value._limbs[index] = subtract_chain.add(
          value._limbs[index], ~modulus._limbs[index]);
    }
    reduction_carry = subtract_chain.add(0u, 0u);
    core::fast_propagate_add(reduction_carry, value._limbs);
  }
  if (core::equals(value._limbs, modulus._limbs))
    cgbn::mpzero<kLimbsPerThread>(value._limbs);
}
#endif
