#pragma once
#include "native_affine_roots.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>

// Historical distinct-member predicate, now a native bit-sliced mapping.
inline uint64_t nativeMin5Rejected(uint64_t mandatory,const std::array<uint64_t,5>& bad){
 const auto a=bad[0],b=bad[1],c=bad[2],d=bad[3],e=bad[4];
 return mandatory|(a&b&(c|d|e))|((a|b)&c&(d|e))|((a|b|c)&d&e);
}
inline uint8_t nativeMin5Certificate(const std::array<const uint64_t*,5>& bad,uint32_t position){
 uint8_t mask=0;
 for(unsigned member=0;member<5;++member)
  mask|=static_cast<uint8_t>(((bad[member][position>>6]>>(position&63))&1)<<(member+2));
 return mask;
}
constexpr uint32_t nativeMin5PositionMask=(1U<<25)-1;
inline uint32_t nativeMin5Pack(uint32_t position,uint8_t certificate){
 if(position>nativeMin5PositionMask || (certificate&0x83) || __builtin_popcount(unsigned(certificate))>2)
  throw std::runtime_error("Invalid admitted min5 position/certificate");
 return position|(uint32_t(certificate>>2)<<27);
}
inline uint8_t nativeMin5Unpack(uint32_t& position){
 if(position&((1U<<25)|(1U<<26)))throw std::runtime_error("Reserved min5 task bits nonzero");
 const auto mask=static_cast<uint8_t>((position>>27)<<2);
 if(__builtin_popcount(unsigned(mask))>2)throw std::runtime_error("Ineligible min5 task certificate");
 position&=nativeMin5PositionMask;return mask;
}
inline void nativeMin5CompactCertificate(uint8_t* masks,uint32_t destination,uint32_t source){
 masks[destination]=masks[source];
}

// One128-byte delayed cache, not six separate rings. Channel0 is mandatory
// members0/1; channels1..5 are optional2..6. Explicit validity keeps factor0.
template<unsigned Capacity=32> class NativeMin5StrikeCache {
 static_assert(Capacity&&(Capacity&(Capacity-1))==0,"Power-of-two hit cache");
 std::array<uint32_t,Capacity> entries_{};
 unsigned index_=0;
 inline void mark(const std::array<uint64_t*,6>& planes,uint32_t value){
  if(value){const auto position=value&nativeMin5PositionMask;
   planes[value>>29][position>>6]|=1ULL<<(position&63);
  }
 }
public:
 // Precondition: gated S<=2^25, position<S, member in[0,6].
 inline void add(const std::array<uint64_t*,6>& planes,uint32_t position,unsigned member){
  const unsigned channel=member<2?0:member-1;
  __builtin_prefetch(planes[channel]+(position>>6));
  mark(planes,entries_[index_]);
  entries_[index_]=(channel<<29)|(1U<<28)|position;
  index_=(index_+1)&(Capacity-1);
 }
 inline void finish(const std::array<uint64_t*,6>& planes){
  for(auto& value:entries_){mark(planes,value);value=0;}
 }
};

// Closed production mapping shared with the semantic oracle. planes[0] is
// initially the mandatory union (normally zero); optional planes are reset.
// One call covers the entire dense-prime range, not independently folded chunks.
// Caller supplies ceil(size/64) words/plane and all cache/root preconditions.
inline void nativeMin5Sieve7(const std::array<uint64_t*,6>& planes,uint32_t* roots,
 const uint32_t* primes,const uint32_t* inverses,uint64_t begin,uint64_t end,uint64_t size){
 const uint64_t words=(size+63)/64;
 for(unsigned member=1;member<6;++member)std::fill_n(planes[member],words,0ULL);
 NativeMin5StrikeCache<32> cache;
 for(uint64_t i=begin;i<end;++i)
  roots[i]=nativeAffineSieve7(roots[i],primes[i],inverses[i],size,
   [&](uint64_t at,unsigned member){cache.add(planes,uint32_t(at),member);});
 cache.finish(planes);
 for(uint64_t word=0;word<words;++word){
  const std::array<uint64_t,5> bad{planes[1][word],planes[2][word],planes[3][word],planes[4][word],planes[5][word]};
  planes[0][word]=nativeMin5Rejected(planes[0][word],bad);
 }
}
