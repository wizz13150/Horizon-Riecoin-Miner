#pragma once
#include <cstdint>
#include <stdexcept>
namespace riecoin_filter_depth {
constexpr std::uint64_t lower=8000000000ull,maximum=128000000000ull;
struct Control {
 unsigned percent;
 constexpr bool enabled()const{return percent!=0;}
 constexpr std::uint64_t upper()const{return lower+(maximum-lower)*percent/100u;}
};
inline Control parse(const char* value){
 if(!value||!*value)return {100}; // Preserve current full-depth default.
 if(value[0]=='0'&&value[1])throw std::runtime_error("Filter depth requires canonical0..100 percent");
 unsigned p=0;
 for(const char* s=value;*s;++s){
  if(*s<'0'||*s>'9')throw std::runtime_error("Filter depth requires integer0..100 percent");
  p=p*10u+unsigned(*s-'0');if(p>100)throw std::runtime_error("Filter depth above100 percent");
 }
 return {p};
}
// The slider budgets the divisor range, NOT the fraction of candidates kept.
// No factor found means original Euler fallback. Missing evidence never
// rejects a candidate. There is no assumption of linear runtime or R gains.
}
