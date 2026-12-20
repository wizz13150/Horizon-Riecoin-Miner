#pragma once
#include <cuda.h>
#include <cuda_runtime_api.h>
#include <cstdio>
#include <cstdlib>
// Host-only failure boundary: report integer code, no further CUDA error query
// or stack unwinding/RAII after an observed error at these central checks.
namespace m194_failure_fence {
[[noreturn]] inline void stop(int code,const char* kind,const char* where) noexcept {
 std::fprintf(stderr,"phase=m194_first_cuda_error kind=%s code=%d where=%s no_cleanup=1\n",kind,code,where);
 std::fflush(stderr);std::_Exit(70);
}
inline void runtime(cudaError_t e,const char* where) noexcept {
 if(e!=cudaSuccess)stop(int(e),"runtime",where);
}
inline void driver(CUresult e,const char* where) noexcept {
 if(e!=CUDA_SUCCESS)stop(int(e),"driver",where);
}
}
