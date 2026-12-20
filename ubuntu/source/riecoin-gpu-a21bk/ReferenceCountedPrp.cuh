#pragma once
// Included inside the SAME existing stage namespace as the parent wrapper.
#ifndef M157_DEVICE_COUNT_VIEW_GLOBAL
#error "DeviceCountView.cuh must already have been included at GLOBAL scope"
#endif
#ifndef M157_COUNTED_GRID_POLICY_GLOBAL
#error "CountedGridPolicy.cuh must already have been included at GLOBAL scope"
#endif
// CountedGridPolicy.cuh is deliberately included globally by the child patch
// in MemberCountedDispatch.cuh, never first under this stage namespace.
namespace m157_counted_reference {
__global__ void prp8(const cgbn_mem_t<1280u>* candidates,std::uint8_t* verdicts,
    ::m157_device_count::CountView view,std::uint32_t capacity) {
  const auto thread=blockIdx.x*blockDim.x+threadIdx.x;
  std::uint32_t instance=thread/8u;
  // Exactly ONE full-warp snapshot, executed by ALL launched lanes before any
  // group exits. Repeating this FULLmask helper inside the loop is invalid.
  const auto admit=::m157_device_count::group8(view,capacity,instance);
  if(!admit.active)return;
  const auto lane=threadIdx.x&31u;
  const auto leader=lane&~7u;
  const std::uint32_t group_mask=0xffu<<leader;
  const std::uint32_t stride=(gridDim.x*blockDim.x)/8u;
  while(instance<admit.count) {
    if((lane&7u)==0u)verdicts[instance]=::m157_device_count::NoVerdict;
    const bool probable=riecoin_cuda::evaluate_euler_jacobi_dynamic_1280_tpi8(
        candidates,instance);
    if((lane&7u)==0u)verdicts[instance]=probable?1u:0u;
    if(admit.count-instance<=stride)break;
    instance+=stride;
    // Initial group8 already checked the first candidate's fatal words. Only
    // subsequent candidates need another group-local check, not a duplicate
    // first-iteration atomic read. Other groups may already have finished.
    std::uint32_t ok=0u;
    if((lane&7u)==0u)ok=::m157_device_count::healthy(view)?1u:0u;
    ok=__shfl_sync(group_mask,ok,leader);
    if(!ok)return;
  }
}
inline cudaError_t launch(const cgbn_mem_t<1280u>* candidates,std::uint8_t* verdicts,
    ::m157_device_count::CountView view,std::uint32_t capacity,cudaStream_t stream) {
  static_assert(riecoin_cuda::kPrpBlockThreads==128u,"inherited TPI8 geometry");
  if(!candidates || !verdicts ||
      !::m157_device_count::host_valid(view,capacity,stream))return cudaErrorInvalidValue;
  const auto blocks=::m157_counted_grid::physical_blocks(
      static_cast<std::uint64_t>(capacity)*8u,128u,
      ::m157_counted_grid::ReferenceMaxBlocks);
  prp8<<<blocks,128u,0,stream>>>(candidates,verdicts,view,capacity);
  return cudaGetLastError();
}
}
