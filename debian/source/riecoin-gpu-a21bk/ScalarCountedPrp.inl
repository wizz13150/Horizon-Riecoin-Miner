// Intentionally NO pragma once: appended to the three parent arithmetic TUs.
// Existing evaluate(), Parameters, block size and external counted ABI survive.
#ifndef M157_COUNTED_ENTRY
#error "Define the TU-specific exported counted entry before this include"
#endif
#include "DeviceCountView.cuh"
#include "CountedGridPolicy.cuh"
namespace {
__global__ void m157_scalar_counted_prp(
    const cgbn_mem_t<1280u>* candidates,std::uint8_t* verdicts,
    std::uint32_t* normal_residues,m157_device_count::CountView view,
    std::uint32_t capacity) {
  std::uint32_t count;
  if(!m157_device_count::bounded_count(view,capacity,count))return;
  std::uint32_t index=blockIdx.x*blockDim.x+threadIdx.x;
  const std::uint32_t stride=gridDim.x*blockDim.x;
  while(index<count) {
    if(!m157_device_count::healthy(view))return;
    verdicts[index]=m157_device_count::NoVerdict;
    const bool probable=evaluate(candidates,index,normal_residues);
    verdicts[index]=probable?1u:0u;
    // Difference-before-add prevents U32 wrap at the last live index. This is
    // bounded traversal of a fixed device snapshot, not a persistent wait loop.
    if(count-index<=stride)break;
    index+=stride;
  }
}
}
extern "C" cudaError_t M157_COUNTED_ENTRY(const void* candidates,
    std::uint8_t* verdicts,std::uint32_t* normal_residues,
    m157_device_count::CountView view,std::uint32_t capacity,
    cudaStream_t stream) {
  if(!candidates || !verdicts ||
      !m157_device_count::host_valid(view,capacity,stream))return cudaErrorInvalidValue;
  static_assert(kBlockThreads==32u || kBlockThreads==128u,"parent scalar geometry");
  const auto blocks=m157_counted_grid::physical_blocks(capacity,kBlockThreads,
      m157_counted_grid::ScalarMaxBlocks);
  m157_scalar_counted_prp<<<blocks,kBlockThreads,0,stream>>>(
      static_cast<const cgbn_mem_t<1280u>*>(candidates),verdicts,
      normal_residues,view,capacity);
  return cudaGetLastError();
}
#undef M157_COUNTED_ENTRY
