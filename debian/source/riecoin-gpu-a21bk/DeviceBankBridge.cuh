#pragma once
#include "DeviceBankBridge.hpp"
#include <cuda_runtime.h>

// UNCOMPILED CUDA bridge. No promoted image includes this file.
// All launch errors and final stream errors invalidate the entire bank at host
// acceptance. trap is an invariant failure, NOT a mixed-domain fallback.
namespace riecoin_owned_bank {
__device__ inline void require(Header*,bool ok) {
  // No concurrent non-atomic header mutation from failing gather CTAs. The
  // actual CUDA failure invalidates the entire host admission/lease token.
  if(!ok)asm volatile("trap;");
}
__global__ void stamp_source_generation(std::uint64_t* stamp,std::uint64_t generation) {
  if(!blockIdx.x&&!threadIdx.x) {
    if(!generation)asm volatile("trap;");
    *stamp=generation;
  }
}
__global__ void begin_device(Header* h,std::uint64_t generation,
                              std::uint64_t lease,std::uint32_t capacity) {
  if(!blockIdx.x&&!threadIdx.x)require(h,begin(*h,generation,lease,capacity));
}
__global__ void reserve_device(Header* h,Ticket* t,SourceTag source,
    const std::uint64_t* stamp,const std::uint32_t* count,
    const std::uint32_t* guard,const std::uint32_t* base_guard) {
  if(!blockIdx.x&&!threadIdx.x)
    require(h,reserve(*h,*t,source,*stamp,*count,guard[0],guard[1],*base_guard));
}
template<class N40>
__global__ void gather_device(Header* h,const Ticket* t,
                               SourceView<N40> source,BankView<N40> bank) {
  const std::uint64_t stride=static_cast<std::uint64_t>(gridDim.x)*blockDim.x;
  for(std::uint64_t word=static_cast<std::uint64_t>(blockIdx.x)*blockDim.x+threadIdx.x;
      word/40u<t->count;word+=stride)
    require(h,gather_word(*h,*t,source,bank,word));
}
__global__ void commit_device(Header* h,Ticket* t) {
  if(!blockIdx.x&&!threadIdx.x)require(h,commit_after_all_gather_readers(*h,*t));
}
__global__ void seal_device(Header* h) {
  if(!blockIdx.x&&!threadIdx.x)require(h,seal(*h));
}
template<class N40>
__global__ void scatter_device(Header* h,const Ticket* t,
                                SourceView<N40> source,BankView<N40> bank) {
  const std::uint64_t stride=static_cast<std::uint64_t>(gridDim.x)*blockDim.x;
  for(std::uint64_t row=static_cast<std::uint64_t>(blockIdx.x)*blockDim.x+threadIdx.x;
      row<t->count;row+=stride)
    require(h,scatter_row(*h,*t,source,bank,static_cast<std::uint32_t>(row)));
}
__global__ void retire_device(Header* h,std::uint64_t generation,std::uint64_t lease) {
  if(!blockIdx.x&&!threadIdx.x)
    require(h,retire_after_last_bank_reader(*h,generation,lease));
}
// Required submission order for one member:
// bankStream.wait(source.ready) -> original prepare_owned_q0_slots (unique sparse
// map and old zero-prefill) -> reserve -> gather -> commit. No host count read.
// For the group: seal -> native5args(count=&Header.published) -> all scatters ->
// member prp_end records -> bank last-reader event -> retire. Record ALL member
// completions before publishing handles. Retire is not permission to overwrite
// source: original downstream read_done is still required. Different banks have
// independent streams/storage, but immutable modules can be shared.
}
