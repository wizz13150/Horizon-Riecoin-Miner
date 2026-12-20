#pragma once
#include <array>
#include <cstdint>

// Exact affine family for cumulative offsets 0,2,6,8,12,18,20.
// Only root0 is mutable. inverse is the immutable inverse of P modulo prime.
// Subtraction/doubling avoid uint32 overflow even near UINT32_MAX.
inline uint32_t nativeSubMod32(uint32_t a,uint32_t b,uint32_t prime) {
 return a>=b ? a-b : prime-(b-a);
}
inline uint32_t nativeDoubleMod32(uint32_t a,uint32_t prime) {
 return a>=prime-a ? a-(prime-a) : a+a;
}
inline std::array<uint32_t,7> nativeAffineRoots7(
 uint32_t root0,uint32_t prime,uint32_t inverse) {
 const uint32_t d2=nativeDoubleMod32(inverse,prime);
 const uint32_t d4=nativeDoubleMod32(d2,prime);
 const uint32_t d6=prime-d2<=d4 ? d4-(prime-d2) : d4+d2;
 std::array<uint32_t,7> roots{};roots[0]=root0;
 roots[1]=nativeSubMod32(roots[0],d2,prime);
 roots[2]=nativeSubMod32(roots[1],d4,prime);
 roots[3]=nativeSubMod32(roots[2],d2,prime);
 roots[4]=nativeSubMod32(roots[3],d4,prime);
 roots[5]=nativeSubMod32(roots[4],d6,prime);
 roots[6]=nativeSubMod32(roots[5],d2,prime);
 return roots;
}
template<class Emit> inline uint32_t nativeAffineSieve7(
 uint32_t root0,uint32_t prime,uint32_t inverse,uint64_t size,Emit&& emit) {
 const auto roots=nativeAffineRoots7(root0,prime,inverse);
 uint32_t nextRoot0=0;
 for(unsigned member=0;member<roots.size();++member) {
  uint64_t root=roots[member];
  while(root<size) { emit(root,member);root+=prime; }
  if(member==0)nextRoot0=uint32_t(root-size);
 }
 return nextRoot0;
}
