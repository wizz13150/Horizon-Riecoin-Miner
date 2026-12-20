#pragma once
#include "WideMemberProposal.cuh"
#include "BloomFirstExactLookup.hpp"
namespace riecoin_r254_bloom {
using Binding=riecoin_r168_members::Binding;
// Two separate original-stream nodes; no in-kernel global barrier and no host
// publication shortcut. Counter0=actual rows checked, counter1=missing keys.
__global__ void audit_source_membership(const u64* factors,u64 rows,
 const unsigned* bits,u64 mask,u64 seed,Binding expected,const Binding* current,
 unsigned long long* counts,unsigned* error){
 if(!current||!riecoin_r168_members::same(expected,*current)||!factors||!bits||
    !rows||rows>(u64(1)<<25)){atomicOr(error,1u);return;}
 const u64 i=u64(blockIdx.x)*blockDim.x+threadIdx.x;if(i>=rows)return;
 const u64 f=factors[i];
 if(f<expected.domain.begin||f>=expected.domain.end){atomicOr(error,2u);return;}
 const bool found=riecoin_r168::possible_member(bits,riecoin_r168::membership_key(f,seed,mask));
 atomicAdd(counts,1ull);if(!found)atomicAdd(counts+1,1ull);
}
__global__ void finalize_source_membership(const u64* factors,u64 rows,
 const unsigned* bits,u64 mask,u64 seed,Binding expected,const Binding* current,
 const u64* index_generation,const unsigned long long* counts,Coverage* out,unsigned* error){
 if(blockIdx.x||threadIdx.x)return;
 *out=Coverage{};
 if(!current||!riecoin_r168_members::same(expected,*current)||*error||
    !index_generation||!*index_generation||!rows||counts[0]!=rows||counts[1]){atomicOr(error,4u);return;}
 Coverage c;c.factors=factors;c.bits=bits;c.rows=rows;c.block_mask=mask;c.seed=seed;
 c.generation=*index_generation;c.source_generation=expected.generation;
 c.checked=counts[0];c.domain=expected.domain;
 c.published=published_tag;*out=c;
}
}
