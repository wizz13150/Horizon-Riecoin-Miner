#pragma once
#include "native_affine_roots.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <vector>

// A forbidden-residue bitmap has period p bits, hence also p complete64-bit
// words. Replace hit enumeration by contiguous ORs over a p-word mask table.
// Restrict is valid only with independent mask storage and a single plane writer.
inline void nativePeriodicWordOr(uint64_t* __restrict__ plane,
 const uint64_t* __restrict__ masks,uint64_t words,uint32_t prime){
 uint64_t base=0;
 for(;base+prime<=words;base+=prime)
  for(uint32_t j=0;j<prime;++j)plane[base+j]|=masks[j];
 for(uint32_t j=0;base+j<words;++j)plane[base+j]|=masks[j];
}

inline void nativePeriodicMasks7(uint32_t root0,uint32_t prime,uint32_t inverse,
 std::array<uint64_t,1024>& masks){
 // Extend the p-bit pattern by63bits so every cyclic64-bit extraction has
 // two defined source words. Duplicate tuple residues are intentionally ORed.
 std::array<uint64_t,17> period{};
 const auto roots=nativeAffineRoots7(root0,prime,inverse);
 for(auto root:roots)for(uint32_t at=root;at<prime+63;at+=prime)
  period[at>>6]|=1ULL<<(at&63);
 const uint32_t step=64%prime;
 uint32_t phase=0;
 for(uint32_t j=0;j<prime;++j){
  const auto shift=phase&63,index=phase>>6;
  masks[j]=period[index]>>shift;
  if(shift)masks[j]|=period[index+1]<<(64-shift);
  phase+=step;if(phase>=prime)phase-=prime;
 }
}

inline uint32_t nativePeriodicWords7(uint32_t root0,uint32_t prime,uint32_t inverse,
 uint64_t size,uint64_t* plane,std::array<uint64_t,1024>& masks){
 if(prime<2||prime>masks.size()||root0>=prime||inverse>=prime)
  throw std::runtime_error("Periodic-word operator requires normalized p2..1024 roots");
 if(!size)return root0;
 nativePeriodicMasks7(root0,prime,inverse,masks);
 const uint64_t words=size>>6;
 nativePeriodicWordOr(plane,masks.data(),words,prime);
 if(size&63)plane[words]|=masks[words%prime]&((1ULL<<(size&63))-1);
 const uint32_t move=static_cast<uint32_t>(size%prime);
 return root0>=move?root0-move:root0+prime-move;
}

// Immutable canonical-root table shared by all workers. Only the caller's
// original root0 mutates. No per-worker phase state or table rebuild per segment.
class NativePeriodicTable7 {
 uint32_t prime_,inverse64_=0,move_,wordMove_;
 uint64_t size_;
 std::vector<uint64_t> masks_;
public:
 NativePeriodicTable7(uint32_t prime,uint32_t inverse,uint64_t size):
  prime_(prime),move_(0),wordMove_(0),size_(size){
  if(prime<3||prime>1024||!(prime&1)||inverse>=prime)
   throw std::runtime_error("Canonical periodic table requires odd p3..1024");
  for(uint32_t m=0;m<64;++m)if(((1+m*prime)&63)==0){inverse64_=(1+m*prime)>>6;break;}
  if(!inverse64_||uint64_t(inverse64_)*64%prime!=1)throw std::runtime_error("Inverse64 construction failed");
  move_=static_cast<uint32_t>(size%prime);
  wordMove_=static_cast<uint32_t>((size>>6)%prime);
  std::array<uint64_t,1024> scratch;
  nativePeriodicMasks7(0,prime,inverse,scratch);
  masks_.assign(scratch.begin(),scratch.begin()+prime);
 }
 uint32_t apply(uint32_t root0,uint64_t* plane)const{
  if(root0>=prime_)throw std::runtime_error("Canonical periodic root not normalized");
  if(!size_)return root0;
  // Pattern b(x-root0) starts at canonical word d with64*d=-root0 mod p.
  const uint32_t phase=static_cast<uint32_t>(uint64_t(prime_-root0)*inverse64_%prime_);
  const uint64_t words=size_>>6,first=std::min<uint64_t>(words,prime_-phase);
  for(uint32_t j=0;j<first;++j)plane[j]|=masks_[phase+j];
  if(first<words)nativePeriodicWordOr(plane+first,masks_.data(),words-first,prime_);
  if(size_&63){uint32_t tail=phase+wordMove_;if(tail>=prime_)tail-=prime_;
   plane[words]|=masks_[tail]&((1ULL<<(size_&63))-1);
  }
  return root0>=move_?root0-move_:root0+prime_-move_;
 }
 uint32_t prime()const{return prime_;}
 uint64_t tableWords()const{return masks_.size();}
};
