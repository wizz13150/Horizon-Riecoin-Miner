#pragma once
#include "WideSparseDivisor.hpp"
#ifdef __CUDACC__
#define R214_HD __host__ __device__
#else
#define R214_HD
#endif
namespace riecoin_r214 {
using u64=std::uint64_t;
R214_HD inline bool canonical(const unsigned* offsets){
 return offsets&&offsets[0]==0&&offsets[1]==2&&offsets[2]==6&&offsets[3]==8&&
   offsets[4]==12&&offsets[5]==18&&offsets[6]==20;
}
R214_HD inline u64 subtract(u64 a,u64 b,u64 p){return a>=b?a-b:p-(b-a);}
struct Steps {u64 two,four,six;};
R214_HD inline Steps make_steps(u64 inverse,u64 p){
 const u64 two=riecoin_r168::addmod(inverse,inverse,p);
 const u64 four=riecoin_r168::addmod(two,two,p);
 return {two,four,riecoin_r168::addmod(four,two,p)};
}
// Successive constellation differences are 2,4,2,4,6,2. The optional-only
// low band starts at member2 (offset6), not at a silently shifted member0.
R214_HD inline u64 first_root(u64 root,unsigned first,Steps s,u64 p){
 return first==2?subtract(root,s.six,p):root;
}
R214_HD inline u64 next_root(u64 root,unsigned member,Steps s,u64 p){
 const u64 delta=member==2||member==4?s.four:member==5?s.six:s.two;
 return subtract(root,delta,p);
}
}
#undef R214_HD
