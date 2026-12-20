#pragma once
// SOURCE ONLY. One invocation per NEW host worker, never creates or destroys a
// CUDA context. The parent supplies the current, already owned Runtime context.
#include <cuda.h>
#include <stdexcept>
namespace m129_capture_cut {
class SharedContextLease {
  CUcontext expected_{};
  bool pushed_{};
  int* cleanup_error_{};
  static void check(CUresult r,const char* p) { if(r!=CUDA_SUCCESS)throw std::runtime_error(p); }
public:
  SharedContextLease(CUcontext expected,int expected_device,int& cleanup_error)
      :expected_(expected),cleanup_error_(&cleanup_error) {
    if(!expected)throw std::runtime_error("missing parent-owned CUDA context");
    check(cuCtxPushCurrent(expected),"push parent CUDA context");pushed_=true;
    try {
      CUcontext actual{};CUdevice device{};
      check(cuCtxGetCurrent(&actual),"query current CUDA context");
      check(cuCtxGetDevice(&device),"query current CUDA context device");
      if(actual!=expected || static_cast<int>(device)!=expected_device)
        throw std::runtime_error("submitter not in the exact parent context/device");
    }catch(...) { CUcontext popped{};const auto r=cuCtxPopCurrent(&popped);
      if(r!=CUDA_SUCCESS || popped!=expected_)*cleanup_error_=1;
      pushed_=false;throw; }
  }
  SharedContextLease(const SharedContextLease&)=delete;
  // Caller joins/drains explicit worker streams BEFORE close and before module
  // unload. A successful pop is NOT evidence that GPU work completed.
  void close_after_drain() {
    if(!pushed_)throw std::runtime_error("context lease closed twice");
    CUcontext popped{};const auto r=cuCtxPopCurrent(&popped);pushed_=false;
    if(r!=CUDA_SUCCESS || popped!=expected_) {
      *cleanup_error_=1;throw std::runtime_error("CUDA context pop/binding error");
    }
  }
  ~SharedContextLease() noexcept {
    if(pushed_) {CUcontext popped{};const auto r=cuCtxPopCurrent(&popped);
      if(r!=CUDA_SUCCESS || popped!=expected_)*cleanup_error_=1;}
  }
};
} // namespace m129_capture_cut
