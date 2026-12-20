#pragma once
#include "native_affine_roots.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>

inline uint32_t nativeAffineWordPrimeLimit(const char* value,bool affineRoots){
 if(!value||!*value)return 0;
 uint32_t limit=0;
 for(const char* c=value;*c;++c){
  if(*c<'0'||*c>'9')throw std::runtime_error("Word sieve limit must be an integer in0..65535");
  limit=limit*10+static_cast<unsigned>(*c-'0');
  if(limit>65535)throw std::runtime_error("Word sieve limit exceeds65535");
 }
 if(limit&&!affineRoots)throw std::runtime_error("Word sieve requires affine roots");
 return limit;
}

// Exact strict-seven bitmap operator. Only small-prime emission order changes:
// one period at a time instead of seven complete plane walks. Not min5 policy.
template<class EmitWord> inline uint32_t nativeAffineWords7(uint32_t root0,
 uint32_t prime,uint32_t inverse,uint64_t size,EmitWord&& emit){
 auto roots=nativeAffineRoots7(root0,prime,inverse);
 std::sort(roots.begin(),roots.end());
 uint64_t base=0,word=UINT64_MAX,bits=0;
 for(;base<size;base+=prime){
  for(auto root:roots){
   const uint64_t at=base+root;if(at>=size)break;
   const uint64_t index=at>>6,bit=1ULL<<(at&63);
   if(index!=word){if(bits)emit(word,bits);word=index;bits=bit;}else bits|=bit;
  }
 }
 if(bits)emit(word,bits);
 // base is ceil(size/prime)*prime. The first outside original-root hit
 // is either base+root0 or base-prime+root0; retain the original root ABI.
 uint64_t next=base+root0-size;if(next>=prime)next-=prime;
 return static_cast<uint32_t>(next);
}

// Prefetch delay is preserved. A nonzero mask is the occupancy sentinel,
// so factor/word zero is never confused with an unused cache entry.
template<unsigned Capacity=32> class NativeWordStrikeCache {
 static_assert(Capacity&&(Capacity&(Capacity-1))==0,"Power-of-two cache");
 std::array<uint32_t,Capacity> words_{};
 std::array<uint64_t,Capacity> masks_{};
 unsigned position_=0;
public:
 inline void add(uint64_t* plane,uint32_t word,uint64_t mask){
  __builtin_prefetch(plane+word);
  if(masks_[position_])plane[words_[position_]]|=masks_[position_];
  words_[position_]=word;masks_[position_]=mask;position_=(position_+1)&(Capacity-1);
 }
 inline void finish(uint64_t* plane){
  for(unsigned i=0;i<Capacity;++i)if(masks_[i]){plane[words_[i]]|=masks_[i];masks_[i]=0;}
 }
};
