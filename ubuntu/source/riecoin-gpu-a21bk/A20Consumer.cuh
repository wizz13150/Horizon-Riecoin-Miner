#pragma once
// A16 packet -> private Rail slot. All arithmetic and both counters stay on
// the consumer PTDS. ready, recorded after consume, publishes one receipt.
namespace a20_consumer {
#if defined(__CUDACC__)
#define A20_INVALID() asm volatile("trap;")
#else
#define A20_INVALID() throw std::runtime_error("invalid packet")
#endif
using U=std::uint32_t;
using L=std::uint64_t;
using Count=unsigned long long;
struct Receipt { Count entered; U passes,overflow,invalid; };
struct Dest { L* factors; Receipt* receipt; };
static bool requested() {
  return a13_rows::a16_on() && a13_rows::a16_flag("ASTRA_A21") &&
         a13_rows::a16_flag("ASTRA_A21_FUSE",true);
}
static unsigned credits() {
  if(!requested())return 4;
  return (std::max)(4u,2u*a13_rows::shape.slots);
}
template<class Number>
__device__ __forceinline__ void advance(Number& base,const Number& wheel,U stride,U* overflow) {
  L carry=0;
#pragma unroll 4
  for(U j=0;j<sizeof(base._limbs)/sizeof(U);++j) {
    L v=L(wheel._limbs[j])*stride+base._limbs[j]+carry;
    base._limbs[j]=U(v);carry=v>>32;
  }
  if(carry)atomicAdd(overflow,1u);
}
template<class Number>
__global__ void consume(const U* count,const U* slots,const std::uint8_t* flags,
    const L* factors,U capacity,Dest dest,Count* total,U* last,Count* rejected,
    L* samples,U limit,Number* base,const Number* wheel,U stride,U* overflow) {
  __shared__ U passed;
  const U tid=threadIdx.x,n=count[0],lane=tid&31;
  if(n>capacity || (count[1]|count[2]|count[3]))A20_INVALID();
  if(!tid)passed=0;
  __syncthreads();
  // Only the first packets can still need a sample. Later the exact
  // rejected count follows from conservation, with no atomic per reject.
  const bool sampling=*rejected<limit;
  __syncthreads();
  for(U row=tid;row<n;row+=blockDim.x) {
    const U i=slots[row];
    if(i>=capacity || flags[i]>1)A20_INVALID();
    const bool pass=flags[i]!=0;
    const U active=__activemask(), yes=__ballot_sync(active,pass);
    if(pass) {
      U start=0;
      if(lane==U(__ffs(yes)-1))start=atomicAdd(&passed,U(__popc(yes)));
      start=__shfl_sync(yes,start,__ffs(yes)-1);
      dest.factors[start+__popc(yes&((1u<<lane)-1))]=factors[i];
    } else if(sampling) {
      Count j=atomicAdd(rejected,1ull);
      if(j<limit)samples[j]=factors[i];
    }
  }
  __syncthreads();
  if(!tid) {
    if(!sampling)*rejected+=n-passed;
    *last=passed;
    const Count after=*total+n;
    *total=after;
    advance(*base,*wheel,stride,overflow);
    *dest.receipt=Receipt{after,passed,count[1],count[2]};
    __threadfence_system();
  }
}
#undef A20_INVALID
}
