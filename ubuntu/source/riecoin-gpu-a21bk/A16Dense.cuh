// Included at the end of each original claudeXX-kernel.cu translation unit.
// Explicit opt-in only. evaluate() and all width guards belong to that TU.
namespace {
template<unsigned Words>
__global__ void a16_grid_dense_kernel(const cgbn_mem_t<kStorageBits>* candidates,
    std::uint8_t* flags,const std::uint32_t* slots,const std::uint32_t* total,
    std::uint32_t capacity) {
  static_assert(Words==kWords && kBlockThreads==128,"A16 scalar width");
  const auto size=*total;
  if(size>capacity) asm volatile("trap;");
  // One independent scalar instance per thread. No block barrier, queue
  // atomics, mutable scheduling state or dependency on another CTA.
#pragma unroll 1
  for(std::uint32_t i=blockIdx.x*blockDim.x+threadIdx.x;
      i<size;i+=gridDim.x*blockDim.x) {
    const auto slot=slots[i];
    if(slot!=i || slot>=capacity) asm volatile("trap;");
    flags[slot]=evaluate(candidates,slot)?1u:0u;
  }
}
}
extern "C" cudaError_t A16_GRID_ENTRY(const void* candidates,std::uint8_t* flags,
    const std::uint32_t* slots,const std::uint32_t* total,std::uint32_t capacity,
    std::uint32_t blocks,cudaStream_t stream) {
  if(!blocks || blocks>4096 || capacity>(1u<<24)) return cudaErrorInvalidValue;
  a16_grid_dense_kernel<kWords><<<blocks,kBlockThreads,0,stream>>>(
    static_cast<const cgbn_mem_t<kStorageBits>*>(candidates),flags,slots,total,capacity);
  return cudaGetLastError();
}
#undef A16_GRID_ENTRY
