#pragma once
#include "WideSparseDivisor.hpp"

// Research extension. Not a GPU qualification or an activated native route.
// Member numbers are ORIGINAL pattern indices, never cyclic event positions.
// Proper-factor certificates are distinct from Euler verdicts and counters.
namespace riecoin_r168_members {
using riecoin_r168::u64;
using riecoin_r168::Domain;
#ifdef __CUDACC__
#define R168M_HD __host__ __device__
#else
#define R168M_HD
#endif
struct Binding {
 Domain domain;
 u64 generation;
 unsigned offsets[7];
 unsigned minimum;
};
R168M_HD inline bool valid(const Binding& b) {
 if(!b.domain.job||!b.domain.epoch||b.domain.begin>=b.domain.end||
    !b.generation||b.minimum<5||b.minimum>7||b.offsets[0]!=0)return false;
 for(unsigned m=1;m<7;++m)
  if(b.offsets[m]<=b.offsets[m-1])return false;
 return true;
}
R168M_HD inline bool same(const Binding& a,const Binding& b) {
 if(!valid(a)||!valid(b)||!riecoin_r168::same(a.domain,b.domain)||
    a.generation!=b.generation||a.minimum!=b.minimum)return false;
 for(unsigned m=0;m<7;++m)if(a.offsets[m]!=b.offsets[m])return false;
 return true;
}
struct Witnesses {u64 divisor[7];};
// Odd divisor delta: 36 bits + 3 ORIGINAL member bits + 25 row bits = u64.
// Retain only nonzero proposals, rather than seven dense u64s for every row.
// Container job/epoch/generation remain mandatory; this is not a bearer token.
struct DecodedWitness {unsigned row,member;u64 divisor;};
R168M_HD inline bool pack_witness(unsigned row,unsigned member,u64 divisor,u64& out) {
 if(row>=(1u<<25)||member>=7||divisor<=1000000000ull||divisor>128000000000ull||!(divisor&1u))return false;
 out=((divisor-1000000001ull)>>1)|(u64(member)<<36)|(u64(row)<<39);return true;
}
R168M_HD inline bool unpack_witness(u64 raw,unsigned rows,DecodedWitness& out) {
 const DecodedWitness w{unsigned(raw>>39),unsigned((raw>>36)&7u),
  1000000001ull+2*(raw&((u64(1)<<36)-1))};
 u64 canonical=0;
 if(w.row>=rows||!pack_witness(w.row,w.member,w.divisor,canonical)||canonical!=raw)return false;
 out=w;return true;
}
struct Verdict {unsigned known,passed;};
struct Plan {
 unsigned certified;   // Seven original member bits, proper factors only.
 unsigned todo;        // Actual Euler work, NOT the input row count.
 bool reject;          // Cannot meet minimum even if EVERY unknown is prime.
 bool fallback;        // Provenance absent/mismatched: use the original path.
};
R168M_HD inline unsigned pop7(unsigned x) {
 unsigned n=0;for(unsigned m=0;m<7;++m)n+=(x>>m)&1u;return n;
}
R168M_HD inline Plan plan(unsigned certified,unsigned minimum,bool licensed) {
 if(!licensed||minimum<5||minimum>7||(certified&~127u))
  return {0,127,false,true};
 // Q0 and Q1 are mandatory in the unchanged native acceptance policy.
 const bool reject=(certified&3u)||7u-pop7(certified)<minimum;
 return {certified,reject?0u:(127u&~certified),reject,false};
}
// Stage0=Q0, stage1=Q1, stage2=Q2..Q6. Preserve the original funnel: the
// optional batch exists ONLY after both mandatory physical Euler passes.
// Unknown mandatory verdicts must not accidentally admit downstream work.
R168M_HD inline bool stage_members(Plan p,unsigned stage,Verdict v,unsigned& todo) {
 todo=0;
 if(stage>2||(v.known&~127u)||(v.passed&~v.known)||
    (v.passed&p.certified))return false;
 if(p.reject)return true;
 if(stage==0){todo=p.todo&1u;return true;}
 if(!(v.known&1u))return false;
 if(!(v.passed&1u))return true;
 if(stage==1){todo=p.todo&2u;return true;}
 if(!(v.known&2u))return false;
 if(!(v.passed&2u))return true;
 todo=p.todo&124u;return true;
}
// Reuse the phase/inverse ALREADY paid for by the prime producer. No second
// inverse, no new reciprocal, no CUDA-specific arithmetic implementation.
R168M_HD inline bool member_phase(u64 prime,u64 phase0,u64 inverse,
 unsigned offset,riecoin_r168::Phase& out) {
 if(prime<=1000000000ull||prime>128000000000ull||phase0>=prime||
    !inverse||inverse>=prime)return false;
 const u64 shift=riecoin_r168::product37(offset%prime,inverse,prime,~u64(0)/prime);
 out={prime,phase0>=shift?phase0-shift:prime-(shift-phase0)};
 return true;
}
// Independent acceptance on the ACTUAL original candidate + actual member
// offset. No affine-root/reciprocal producer is consulted here. Small-offset
// carry is represented without a per-thread 40-word local array.
R168M_HD inline bool proper_member_divisor(const std::uint32_t* n,unsigned words,
 unsigned offset,u64 divisor) {
 if(!n||!words||divisor<2)return false;
 const u64 first=u64(n[0])+offset;
 unsigned stop=0;
 if(first>>32) {
  stop=1;while(stop<words&&n[stop]==0xffffffffu)++stop;
  if(stop==words)return false; // Unlicensed overflow is never a certificate.
 }
 u64 remainder=0,low=0;bool larger=false;
 for(unsigned j=words;j;--j) {
  const unsigned i=j-1;
  std::uint32_t word=n[i];
  if(i==0)word=std::uint32_t(first);
  else if(stop&&i<stop)word=0;
  else if(stop&&i==stop)++word;
  if(i>=2)larger=larger||word!=0;
  else low|=u64(word)<<(i*32);
  for(unsigned k=32;k;--k) {
   remainder=riecoin_r168::addmod(remainder,remainder,divisor);
   if((word>>(k-1))&1u)remainder=riecoin_r168::addmod(remainder,1,divisor);
  }
 }
 return (larger||low>divisor)&&remainder==0;
}
// Exact input count conservation must include quorum-rejected rows separately:
// input = rejected_rows + admitted_rows. For each admitted row:
// seven members = certified_members + PHYSICAL Euler members.
// No producer hit count is ever reported as an Euler test.
struct Counts {
 u64 input_rows,admitted_rows,rejected_rows;
 u64 divisions[7],certified[7],physical_euler[7],observed_pass[7];
 u64 qualification_reference_divisions[7]; // Separate, real oracle cost; never a productive Euler test.
};
#undef R168M_HD
} // namespace riecoin_r168_members

// Preload the portable plan in the same GLOBAL scope as the original binding.
#include "DeferredMemberProofPlan.hpp"
// OptionalCertificateTail is parsed in the ORIGINAL stage scope before M129.
// Preload only its arithmetic dependencies here, in global scope, rather than
// relying on the later M129/WideMemberAcceptance include order.
#include "AdaptiveDivisorCertificate.hpp"
#include "WideDivisorEnvelope.hpp"
