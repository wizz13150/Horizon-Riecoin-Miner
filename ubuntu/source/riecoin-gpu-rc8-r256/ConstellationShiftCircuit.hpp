#pragma once
#include <cstdint>

// Private research operator. A shift is not a compositeness certificate.
// License: fixed offsets {0,2,6,8,12,18,20}, 0 < inverse < modulus.
// With r = -B/P (mod p), member m has root r - offsets[m]/P (mod p).
// Unknown patterns MUST retain the original generic offset-product path.
#ifdef __CUDACC__
#define R240_SHIFT_HD __host__ __device__
#else
#define R240_SHIFT_HD
#endif
namespace riecoin_r240_shift {
using u64 = std::uint64_t;
R240_SHIFT_HD constexpr bool supported(const unsigned* offsets) {
 return offsets && offsets[0]==0 && offsets[1]==2 && offsets[2]==6 &&
  offsets[3]==8 && offsets[4]==12 && offsets[5]==18 && offsets[6]==20;
}
// Both operands are reduced. This form also avoids overflow near UINT64_MAX.
R240_SHIFT_HD constexpr u64 add(u64 a,u64 b,u64 p) {
 return a >= p-b ? a-(p-b) : a+b;
}
struct Cursor {
 u64 p=0,twice=0,six=0,shift=0;
 unsigned member=7;
 // Only the two actual native starts are licensed: all seven, or members 2..6.
 R240_SHIFT_HD static bool make(u64 p,u64 inverse,unsigned first,Cursor& out) {
  if(p<2 || !inverse || inverse>=p || (first!=0 && first!=2))return false;
  Cursor c;c.p=p;c.twice=add(inverse,inverse,p);
  c.six=add(add(c.twice,c.twice,p),c.twice,p);
  c.member=first;c.shift=first==2?c.six:0;out=c;return true;
 }
 R240_SHIFT_HD bool advance() {
  switch(member) {
   case 0: shift=twice;break;
   case 1: shift=six;break;
   case 2: shift=add(six,twice,p);break;
   case 3: shift=add(six,six,p);break;
   case 4: shift=add(shift,six,p);break;
   case 5: shift=add(shift,twice,p);break;
   default: member=7;return false;
  }
  ++member;return true;
 }
};
}
#undef R240_SHIFT_HD
