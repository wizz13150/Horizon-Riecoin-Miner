#pragma once
#include "SparseRootStrike.cuh"
namespace riecoin_sparse_root {
// Execution markers are NOT bitmap-correctness or primality certificates.
// Original complete bitmap/prime-set and downstream N40/Euler/GMP stay required.
__global__ void step_counted(const unsigned*small,unsigned*root,unsigned count,
 unsigned split,std::uint64_t first_odd,unsigned odds,unsigned*bitmap,
 unsigned*error,unsigned long long*execution){
 if(!execution||split>count){if(error)atomicOr(error,1024u);return;}
 if(!blockIdx.x&&!threadIdx.x){atomicAdd(execution,1ull);atomicAdd(execution+1,static_cast<unsigned long long>(count-split));}
 step_body(small,root,count,split,first_odd,odds,bitmap,error,
  blockIdx.x*blockDim.x+threadIdx.x,gridDim.x*blockDim.x);
}
}
