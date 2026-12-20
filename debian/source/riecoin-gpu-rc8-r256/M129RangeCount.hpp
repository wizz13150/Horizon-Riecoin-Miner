#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
namespace m129_range_count {
// LAB ONLY: no pool/solo authority and no relaxation of production Core888.
struct TimedConfig {
  unsigned seconds{},qualification_sources{},fixed_sources{};
  bool enabled()const{return seconds||qualification_sources;}
};
inline TimedConfig timed_config(){
 TimedConfig c{};const char* s=std::getenv("ASTRA_M187_TIMED_SECONDS");
 const char* q=std::getenv("ASTRA_M187_QUALIFICATION_PREFIX");
 if(s&&*s&&std::strcmp(s,"0")){if(std::strcmp(s,"600")&&std::strcmp(s,"120"))throw std::runtime_error("M194 duration accepts only explicit120or600 lab seconds");c.seconds=std::strcmp(s,"120")==0?120u:600u;}
 if(q&&*q&&std::strcmp(q,"0")){if(std::strcmp(q,"32"))throw std::runtime_error("M187 qualification prefix accepts only32");c.qualification_sources=32;}
 if(c.seconds&&c.qualification_sources)throw std::runtime_error("M187 timer and qualification prefix are exclusive");
 const char* f=std::getenv("ASTRA_R86_FIXED_SOURCES");
 if(f&&*f&&std::strcmp(f,"0")){
   if(f[0]=='0')throw std::runtime_error("R86 fixed sources canonical decimal");
   std::uint64_t n=0;
   for(const char* p=f;*p;++p){
     if(*p<'0'||*p>'9')throw std::runtime_error("R86 fixed sources decimal only");
     n=n*10u+unsigned(*p-'0');
     if(n>65512u)throw std::runtime_error("R86 fixed sources bound");
   }
   if(n<32u||n%8u||c.seconds!=120u||c.qualification_sources)
     throw std::runtime_error("R86 fixed sources requires full8-source frontiers and explicit120 lab mode, no qualification work");
   c.fixed_sources=unsigned(n);
 }
 return c;
}
enum class Error : unsigned { Ok, BadSpan, Empty, PartialSpan, LegacyCount, TooSmall, TooLarge, PartialFrontier };
struct Plan {
  Error error{Error::Empty};
  std::uint64_t sources{},groups{},positions{},macro_loops{};
  std::size_t probe_records{};
  constexpr bool valid()const{return error==Error::Ok;}
};
constexpr std::uint64_t LegacySources=256,MinimumSources=32,MaximumSources=65520;
// Pure coordinate/buffer licence only. Does NOT claim a Core nonce window or
// owner reservation licence; caller must independently prove those before run.
constexpr Plan derive(std::uint64_t first,std::uint64_t end,std::uint64_t span,bool enabled){
  if(!span || span>UINT32_MAX)return {Error::BadSpan};
  if(first>=end)return {Error::Empty};
  const auto delta=end-first; // subtraction only AFTER ordering, no wrap
  if(delta%span)return {Error::PartialSpan};
  const auto n=delta/span;
  if(!enabled && n!=LegacySources)return {Error::LegacyCount};
  if(enabled && n<MinimumSources)return {Error::TooSmall};
  if(n>MaximumSources)return {Error::TooLarge};
  if(n%8)return {Error::PartialFrontier}; // groups4 and full future-frontiers8
  const auto records=n*4+64; // bounded n<=65520 => <=262144, below explicit Probe262144
  return {Error::Ok,n,n/4,delta,n*64,
          static_cast<std::size_t>(records<4096?4096:records)};
}
constexpr bool fixed_work_admissible(const TimedConfig& c,const Plan& p){
  return !c.fixed_sources || (p.valid() && c.fixed_sources<p.sources);
}
inline bool admission_stop(const TimedConfig& c,std::uint64_t group,double elapsed){
  if(group<8u||group%2u)return false;
  if(c.fixed_sources)return group>=c.fixed_sources/4u;
  return (c.seconds&&elapsed>=c.seconds)||
         (c.qualification_sources&&group>=c.qualification_sources/4u);
}
} // namespace m129_range_count
