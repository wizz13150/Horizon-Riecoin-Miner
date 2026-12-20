#pragma once
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
namespace riecoin_r213 {
// A completed-page effort stop is not a negative primality verdict. The native
// consumer still owes original Euler for every row without a proper factor.
inline std::uint64_t parse_effort_ms(const char* value){
 if(!value)return 0;
 if(!*value||(value[0]=='0'&&value[1]))throw std::runtime_error("R213 canonical effort integer");
 std::uint64_t out=0;
 for(const char* p=value;*p;++p){if(*p<'0'||*p>'9')throw std::runtime_error("R213 effort digits");
  out=out*10+unsigned(*p-'0');if(out>3600000ull)throw std::runtime_error("R213 effort maximum");}
 return out;
}
class PageEffort {
 std::uint64_t limit_{},pages_{},high_{},next_{};double elapsed_{};
public:
 explicit PageEffort(std::uint64_t limit):limit_(limit){if(limit>3600000ull)throw std::runtime_error("R213 effort maximum");}
 void begin_range(std::uint64_t first){if(!first||!(first&1))throw std::runtime_error("R213 odd range start");next_=first;}
 bool completed(std::uint64_t first,unsigned odds,double actual_elapsed_ms){
  if(!odds||!(first&1)||!std::isfinite(actual_elapsed_ms)||actual_elapsed_ms<elapsed_||
     (next_&&first!=next_)||std::uint64_t(odds-1)>(std::numeric_limits<std::uint64_t>::max()-first)/2||
     pages_==std::numeric_limits<std::uint64_t>::max())throw std::runtime_error("R213 completed page contract");
  high_=first+2*std::uint64_t(odds-1);next_=high_>std::numeric_limits<std::uint64_t>::max()-2?0:high_+2;++pages_;elapsed_=actual_elapsed_ms;
  return limit_&&actual_elapsed_ms>=double(limit_);
 }
 std::uint64_t pages()const{return pages_;}std::uint64_t high()const{return high_;}
};
}
