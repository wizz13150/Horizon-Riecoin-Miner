#pragma once
// GUARDED HOST-WIRED SOURCE PROTOTYPE; not compiled or GPU-qualified.
// Reuse the pinned r209 owner/page/ring/advance machinery, without R62/R64.
// The existing r212 certificate must establish the supplied RELATIVE phases.
#include "r209_calendar.cuh"

namespace m193_lowband_calendar {
constexpr std::uint64_t lower=1000000000ull,upper=4000000000ull;
constexpr unsigned shift=28;
static_assert(upper<=(std::uint64_t(30)<<shift),"existing ring delay licence");
static_assert(lower>(std::uint64_t(1)<<shift),"at most one hit/event/frontier");

// No extra p/inverse host copies: directly consume r212::Band device arrays.
// relative_phase[i] is already rebased to the SAME origin as the full frontier.
// begin/end partition [0,2*count) exactly once; begin==0 initializes owners.
// Caller owns one independent, bounded Device per admitted band; no allocation
// or transfer occurs here. Advance uses unchanged r209cal::advance at shift28.
// Host integration must prove disjoint bank/ring generations, one owner, full
// frontiers, sufficient pages, all counters/errors, EOF drain, and cold oracle.
__global__ void initialize_lowband(
 r209cal::Device d,const std::uint32_t* primes,
 const std::uint32_t* relative_phase,const std::uint32_t* inverse,
 std::uint32_t count,std::uint64_t remaining,
 std::uint64_t begin,std::uint64_t end) {
 __shared__ r209cal::Shared s;
 const std::uint32_t tid=threadIdx.x,owner=blockIdx.x,base=owner*d.pages;
 if(begin==0){
  for(std::uint32_t page=tid;page<d.pages;page+=r209cal::lanes){
   d.next[base+page]=page+1<d.pages?base+page+1:r209cal::nil;
   d.used[base+page]=0;
  }
  if(tid<r209cal::buckets){s.heads[tid]=r209cal::nil;s.tails[tid]=r209cal::nil;}
  if(tid==0){s.free=base;d.stats[owner]=r209cal::Stats{};}
 }else{
  if(tid<r209cal::buckets){
   s.heads[tid]=d.heads[owner*r209cal::buckets+tid];
   s.tails[tid]=d.tails[owner*r209cal::buckets+tid];
  }
  if(tid==0)s.free=d.free[owner];
 }
 __syncthreads();
 const std::uint64_t records=std::uint64_t(count)*2<end?std::uint64_t(count)*2:end;
 const std::uint64_t stride=std::uint64_t(d.owners)*r209cal::lanes;
 for(std::uint64_t tile=begin+std::uint64_t(owner)*r209cal::lanes;tile<records;tile+=stride){
  const std::uint64_t eid=tile+tid;
  std::uint32_t key=r209cal::buckets;std::uint64_t value=0;
  if(eid<records){
   const auto i=std::uint32_t(eid/2);
   const std::uint64_t p=primes[i],iv=inverse[i],first=relative_phase[i];
   if(p<=lower||p>upper||!(p&1)||!iv||iv>=p||first>=p){
    atomicOr(d.error,2u);
   }else{
    std::uint64_t hit=first;
    if(eid&1){const std::uint64_t delta=(2*iv)%p;hit=hit>=delta?hit-delta:hit+p-delta;}
    if(hit<remaining){key=std::uint32_t(hit>>shift);value=r209_event::encode(p,hit);}
   }
  }
  // All lanes reach both the collective and append; never return from a lane
  // predicate around the CUB/barrier machinery.
  const auto live=__syncthreads_count(key<r209cal::buckets);
  if(tid==0)d.stats[owner].admitted+=live;
  if(!r209cal::append(d,s,0,key,value))break;
 }
 if(tid<r209cal::buckets){
  d.heads[owner*r209cal::buckets+tid]=s.heads[tid];
  d.tails[owner*r209cal::buckets+tid]=s.tails[tid];
 }
 if(tid==0)d.free[owner]=s.free;
}
} // namespace m193_lowband_calendar
