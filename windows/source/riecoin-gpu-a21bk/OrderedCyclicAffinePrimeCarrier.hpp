#pragma once
#include "CyclicAffinePrimeCarrier.hpp"
// Calendar output is a set of factor positions, not an array requiring member
// identity. Emit in cyclic order so all seven stores have static indices after
// unrolling; the unused member-indexed scatter required an 80B stack in v2.
namespace riecoin_ordered_cyclic_carrier {
using namespace riecoin_cyclic_affine_carrier;
struct OrderedStep{Payload next{};std::uint64_t hits[7]{};unsigned mask{},delay{};};
using Step=OrderedStep;
#ifdef __CUDACC__
__host__ __device__ __forceinline__
#else
inline
#endif
bool advance(Payload payload,unsigned expected_tag,OrderedStep&out){
 View v;if(!unpack(payload,expected_tag,v))return false;
 OrderedStep r;unsigned member=v.member,nextMember=v.member;std::uint64_t at=v.hit,nextAt=0;bool found=false;
#ifdef __CUDACC__
 #pragma unroll
#endif
 for(unsigned k=0;k<7;++k){
  r.hits[k]=at;if(at<span)r.mask|=1u<<k;else if(!found){found=true;nextAt=at;nextMember=member;}
  const unsigned next=successor(v.cell,member,v.direction!=0);
  const int delta=v.direction?int(coefficient(next))-int(coefficient(member)):int(coefficient(member))-int(coefficient(next));
  const unsigned magnitude=unsigned(delta<0?-delta:delta);
  if(!magnitude||magnitude>10)return false;
  const auto product=std::uint64_t(magnitude)*v.step,q=std::uint64_t(quotient(v.cell,magnitude))*v.prime;
  if(product<=q||product-q>=v.prime)return false;
  const auto positive=product-q,spacing=delta<0?v.prime-positive:positive;
  at+=spacing;member=next;if(k<6&&at>=v.prime)return false;
 }
 if(member!=v.member||at!=v.hit+v.prime||!r.mask)return false;
 if(!found){nextAt=at;nextMember=v.member;}
 r.delay=unsigned(nextAt>>28);if(!r.delay||r.delay>30)return false;
 r.next=payload;r.next.hi=(payload.hi&~std::uint64_t(0x7fffffffu))|(nextAt&mask)|(std::uint64_t(nextMember)<<28);out=r;return true;
}
}
