#pragma once
#include <cstdint>
// Research operator shared by CPU tests and a future device wrapper. No native
// activation. Caller MUST retain original job/epoch/row/generation validation,
// original WideWitness envelope checks and the full qualification audit of ALL
// proposals, including unused ones. A proposal is never a verified certificate.
namespace riecoin_r225 {
#ifdef __CUDACC__
#define R225_HD __host__ __device__
#else
#define R225_HD
#endif
using u64=std::uint64_t;
constexpr u64 MaximumDivisor=16000000000000ull;
struct PendingPair {u64 word[2]{};};
static_assert(sizeof(PendingPair)==16,"Two bounded optional proposals per row");
enum class Error:unsigned {none,metadata,arithmetic};
struct Plan {
 unsigned verified{};PendingPair pending{};unsigned checks{};
 bool reject{};Error error{Error::none};
};
R225_HD inline unsigned pop7(unsigned mask){unsigned n=0;for(;mask;mask&=mask-1)++n;return n;}
R225_HD inline bool impossible(unsigned verified,unsigned minimum){
 return (verified&3u)||7u-pop7(verified)<minimum;
}
R225_HD inline bool pack_optional(unsigned member,u64 divisor,u64& word){
 if(member<2||member>6||divisor<2||divisor>MaximumDivisor)return false;
 word=(divisor<<3)|member;return true;
}
R225_HD inline bool unpack_optional(u64 word,unsigned& member,u64& divisor){
 member=unsigned(word&7u);divisor=word>>3;u64 canonical=0;
 return pack_optional(member,divisor,canonical)&&canonical==word;
}
// Verify must execute the independent ACTUAL-N40 proper-factor checker. A
// failed used proposal remains a fatal arithmetic error, like the old path.
template<class Verify> R225_HD Plan early(unsigned proposed,const u64* divisors,
 unsigned minimum,Verify& verify){
 Plan out{};
 if(!divisors||(proposed&~127u)||minimum<5||minimum>7){out.error=Error::metadata;return out;}
 for(unsigned member=0;member<7;++member){
  const auto d=divisors[member];
  if(bool(proposed&(1u<<member))!=bool(d)||(d&&(d<2||d>MaximumDivisor))){out.error=Error::metadata;return out;}
 }
 for(unsigned member=0;member<2;++member)if(proposed&(1u<<member)){
  ++out.checks;if(!verify(member,divisors[member])){out.error=Error::arithmetic;return out;}
  out.verified|=1u<<member;
 }
 if(out.verified&3u){out.reject=true;return out;}
 const unsigned optional=proposed&124u,needed=8u-minimum;
 if(pop7(optional)>=needed){
  for(unsigned member=2;member<7;++member)if(optional&(1u<<member)){
   ++out.checks;if(!verify(member,divisors[member])){out.error=Error::arithmetic;return out;}
   out.verified|=1u<<member;
   if(pop7(out.verified)==needed){out.reject=true;return out;}
  }
  out.error=Error::metadata;return out;
 }
 // minimum>=5 implies at most two optional proposals remain. No factor has
 // been trusted here: these words are pending work, not published mask bits.
 unsigned at=0;
 for(unsigned member=2;member<7;++member)if(optional&(1u<<member)){
  if(at==2||!pack_optional(member,divisors[member],out.pending.word[at])){out.error=Error::metadata;return out;}
  ++at;
 }
 return out;
}
template<class Verify> R225_HD Plan late(PendingPair pending,Verify& verify){
 Plan out{};unsigned members[2]{};u64 divisors[2]{};
 if(!pending.word[0]&&pending.word[1]){out.error=Error::metadata;return out;}
 for(unsigned at=0;at<2;++at)if(pending.word[at]){
  if(!unpack_optional(pending.word[at],members[at],divisors[at])||
     (at&&members[at]<=members[0])){out.error=Error::metadata;return out;}
 }
 for(unsigned at=0;at<2;++at)if(pending.word[at]){
  ++out.checks;if(!verify(members[at],divisors[at])){out.error=Error::arithmetic;return out;}
  out.verified|=1u<<members[at];
 }
 return out;
}
#undef R225_HD
}
