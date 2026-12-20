#pragma once
// UNCOMPILED isolated proposal. No production header is changed.
// Owner must bind the exact 522B8285 source and 96763724 cold table proof in
// the build manifest; this opt-in macro by itself is NOT a hash verifier.
#ifndef M101_R64_SOURCE_TABLE_LICENSE_96763724
#error "Source-bound complete cyclic table licence required before this proposal"
#endif
#include "OrderedCyclicAffinePrimeCarrier.hpp"
#ifdef __CUDACC__
#define M101_PREFIX_HD __host__ __device__ __forceinline__
#else
#define M101_PREFIX_HD inline
#endif
namespace riecoin_ordered_cyclic_carrier {
M101_PREFIX_HD bool m101_spacing(const View&v,unsigned from,unsigned to,
                               std::uint64_t&spacing) {
  const int delta=v.direction?int(coefficient(to))-int(coefficient(from))
                             :int(coefficient(from))-int(coefficient(to));
  const unsigned magnitude=unsigned(delta<0?-delta:delta);
  if(!magnitude||magnitude>10)return false;
  const auto product=std::uint64_t(magnitude)*v.step;
  const auto q=std::uint64_t(quotient(v.cell,magnitude))*v.prime;
  if(product<=q||product-q>=v.prime)return false;
  const auto positive=product-q;
  spacing=delta<0?v.prime-positive:positive;
  return true;
}
M101_PREFIX_HD bool m101_advance_prefix(Payload payload,unsigned expected_tag,
                                      OrderedStep&out) {
  View v;if(!unpack(payload,expected_tag,v))return false;
  const unsigned before=successor(v.cell,v.member,v.direction==0);
  std::uint64_t prev_gap=0;
  if(!m101_spacing(v,before,v.member,prev_gap)||v.hit>=prev_gap)return false;
  // This guard replaces old nonminimal wrap rejection on UNVISITED arcs.
  // Positive licensed gaps sum p, so hit<prev_gap proves all first6 at<p.
  OrderedStep r{};unsigned member=v.member;std::uint64_t at=v.hit;
#ifdef __CUDACC__
  #pragma unroll
#endif
  for(unsigned k=0;k<7;++k){
    r.hits[k]=at;r.mask|=1u<<k;
    const unsigned next=successor(v.cell,member,v.direction!=0);
    std::uint64_t gap=prev_gap;
    if(next!=v.member&&!m101_spacing(v,member,next,gap))return false;
    at+=gap;
    if(at>=span){
      r.delay=unsigned(at>>28);
      if(!r.delay||r.delay>30)return false;
      r.next=payload;
      r.next.hi=(payload.hi&~std::uint64_t(0x7fffffffu))|
                (at&mask)|(std::uint64_t(next)<<28);
      out=r;return true;
    }
    member=next;
  }
  return false; // Licensed complete positive cycle must have left the frame.
}
} // namespace riecoin_ordered_cyclic_carrier
#undef M101_PREFIX_HD
