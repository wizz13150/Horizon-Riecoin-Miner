#pragma once
#include "WideDivisorEnvelope.hpp"
#include "MemberCertificate.hpp"
#include <cuda_runtime.h>
namespace riecoin_r213 {
// Exact construction N=p*2^1109, not a producer-proposed divisibility claim.
// These synthetic qualification-only vectors are separate from miner work.
__global__ void cold_vectors(unsigned* error,unsigned long long* checked){
 const unsigned i=blockIdx.x*blockDim.x+threadIdx.x;if(i>=256)return;
 const u64 p=maximum_divisor-1-2*i;
 std::uint32_t n[40]{};n[34]=std::uint32_t(p<<21);n[35]=std::uint32_t(p>>11);n[36]=std::uint32_t(p>>43);
 bool ok=proper_member_divisor19(n,40,0,p)&&riecoin_r168_members::proper_member_divisor(n,40,0,p);
 ok=ok&&!proper_member_divisor19(n,40,1,p)&&!riecoin_r168_members::proper_member_divisor(n,40,1,p);
 if(p%17){const auto inverse=inverse_binary(17,p);ok=ok&&inverse&&riecoin_r168::mulmod(17,inverse,p)==1;}
 if(!ok)atomicOr(error,2097152u);else atomicAdd(checked,1ull);
}
}
