#pragma once
// GLOBAL include, after r294/r297 dispatch declarations and before stage code.
#include "DeviceCountView.cuh"
#include "CountedGridPolicy.cuh"
extern "C" cudaError_t riecoin_r294_launch_counted(const void*,std::uint8_t*,
    std::uint32_t*,m157_device_count::CountView,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_r297_launch_counted(const void*,std::uint8_t*,
    std::uint32_t*,m157_device_count::CountView,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_a99b_launch_counted(const void*,std::uint8_t*,
    std::uint32_t*,m157_device_count::CountView,std::uint32_t,cudaStream_t);

// This preserves R298's existing scalar dispatch choices, not a new arithmetic
// backend. R347-wide is explicitly refused; this bridge's qualification target
// has that compile option OFF. The legacy ABI is untouched in all cases.
inline cudaError_t r298_member_dispatch_counted(const void* candidates,
    std::uint8_t* verdicts,std::uint32_t* residues,
    m157_device_count::CountView view,std::uint32_t capacity,cudaStream_t stream) {
#ifdef RIECOIN_R347_WIDTH_LAB
  if (r347::members_wide) return cudaErrorNotSupported;
#endif
  if (r298::small_blocks)
    return riecoin_r297_launch_counted(candidates,verdicts,residues,view,capacity,stream);
  return r294::enabled
    ? riecoin_r294_launch_counted(candidates,verdicts,residues,view,capacity,stream)
    : riecoin_a99b_launch_counted(candidates,verdicts,residues,view,capacity,stream);
}
