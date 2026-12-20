#pragma once
#include <cstdint>
#ifdef __CUDACC__
#define R61_HD __host__ __device__
#else
#define R61_HD
#endif
namespace riecoin_affine_carrier {
constexpr std::uint64_t span=std::uint64_t(1)<<28;
constexpr std::uint64_t mask=span-1;
constexpr std::uint64_t maximum_prime=8000000000ull;
struct Payload {std::uint64_t lo{},hi{};};
static_assert(sizeof(Payload)==16,"One seven-member carrier replaces seven 8-byte events");
struct View {std::uint64_t prime{},inverse{},hit{};unsigned member{},tag{};};
struct Step {Payload next{};std::uint64_t hits[7]{};unsigned mask{},delay{};};
R61_HD inline std::uint64_t add(std::uint64_t a,std::uint64_t b,std::uint64_t p){
  const auto s=a+b;return s>=p?s-p:s;
}
R61_HD inline std::uint64_t sub(std::uint64_t a,std::uint64_t b,std::uint64_t p){return a>=b?a-b:a+p-b;}
R61_HD inline unsigned gap(unsigned member){
  return member==1 || member==3 || member==6 ? 2 : member==5 ? 6 : 4;
}
R61_HD inline std::uint64_t gap_step(unsigned member,std::uint64_t iv,std::uint64_t p){
  const auto d2=add(iv,iv,p);if(gap(member)==2)return d2;
  const auto d4=add(d2,d2,p);return gap(member)==4?d4:add(d2,d4,p);
}
R61_HD inline bool pack(std::uint64_t p,std::uint64_t iv,std::uint64_t hit,
    unsigned member,unsigned tag,Payload& out){
  if(p<=span || p>maximum_prime || !(p&1) || !iv || iv>=p ||
     hit>=span || member>=7 || tag>0x7fffffffu)return false;
  Payload v;
  v.lo=p|((iv&0x7fffffffull)<<33);
  v.hi=(iv>>31)|(hit<<2)|(std::uint64_t(member)<<30)|(std::uint64_t(tag)<<33);
  out=v;return true;
}
R61_HD inline bool unpack(Payload v,unsigned tag,View& out){
  View a;
  a.prime=v.lo&0x1ffffffffull;
  a.inverse=(v.lo>>33)|((v.hi&3ull)<<31);
  a.hit=(v.hi>>2)&mask;a.member=unsigned((v.hi>>30)&7);a.tag=unsigned(v.hi>>33);
  Payload canonical;
  if(a.tag!=tag || !pack(a.prime,a.inverse,a.hit,a.member,a.tag,canonical) ||
     canonical.lo!=v.lo || canonical.hi!=v.hi)return false;
  out=a;return true;
}
R61_HD inline bool seed(std::uint64_t p,std::uint64_t iv,std::uint64_t phase0,
    unsigned tag,Payload& out,unsigned& delay){
  if(phase0>=p)return false;
  Payload probe;if(!pack(p,iv,0,0,tag,probe))return false;
  auto phase=phase0,nearest=phase0;unsigned selected=0;
  for(unsigned j=1;j<7;++j){phase=sub(phase,gap_step(j,iv,p),p);if(phase<nearest){nearest=phase;selected=j;}}
  Payload next;if(!pack(p,iv,nearest&mask,selected,tag,next))return false;
  const auto skip=unsigned(nearest>>28);
  if(skip>=30)return false;
  out=next;delay=skip;return true;
}
R61_HD inline bool advance(Payload payload,unsigned expected_tag,Step& out){
  View v;if(!unpack(payload,expected_tag,v))return false;
  // Reconstruct member-zero from the selected nearest member. No immutable
  // root table or per-member phase survives in the carrier's 16-byte payload.
  auto phase0=v.hit;
  for(unsigned j=v.member;j>0;--j)phase0=add(phase0,gap_step(j,v.inverse,v.prime),v.prime);
  Step result;
  auto phase=phase0;
  for(unsigned j=0;j<7;++j){
    if(j)phase=sub(phase,gap_step(j,v.inverse,v.prime),v.prime);
    result.hits[j]=phase;
    if(phase<span)result.mask|=1u<<j;
  }
  unsigned skip=0;
  if(!seed(v.prime,v.inverse,sub(phase0,span,v.prime),expected_tag,result.next,skip))return false;
  result.delay=1+skip; // 1..30, fits the existing 31 future-bucket discipline.
  if(!result.mask || result.delay>30)return false;
  out=result;return true;
}
}
#undef R61_HD
