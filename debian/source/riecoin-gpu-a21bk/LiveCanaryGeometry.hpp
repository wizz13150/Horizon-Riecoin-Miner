#pragma once
#include <cstdint>
#include <stdexcept>
namespace riecoin_r217_live {
// Consensus v1 target = (265-bit mantissa/hash) << core_bits.
// Endpoint divisibility and both affine extrema are checked with GMP by caller.
inline unsigned core_bits(unsigned target_bits) {
  if(target_bits<=265u || target_bits>1280u)
    throw std::runtime_error("R217 live target outside bounded1280-bit route");
  return target_bits-265u;
}
inline void require_options(bool production30,bool identity_bound,bool qualify,
                            unsigned prime_limit,unsigned pn,unsigned pattern,
                            unsigned difficulty_offset) {
  if(!production30||!identity_bound||!qualify||prime_limit!=1000000000u||
     !pn||pn>113u||pattern>1u||difficulty_offset)
    throw std::runtime_error("R217 explicit bound live original32 qualification required");
}
inline void require_range(unsigned target_bits,bool positive,bool aligned,
                          bool whole_reservation_inside_core,
                          unsigned pn,unsigned pattern) {
  (void)core_bits(target_bits);
  if(!positive||!aligned||!whole_reservation_inside_core||!pn||pn>113||pattern>1)
    throw std::runtime_error("R217 real-job affine reservation outside consensus core");
}
// Mapping/storage admission is separate from optional optimized arithmetic.
// The explicit live route has already sealed its full consensus-core range,
// and retains the original capture-only N40 guards and generic Euler oracle.
inline bool dense_mapping(bool production,unsigned seconds,bool optimized,
                          bool live,bool detached,bool range_derived,bool tail) {
  return production&&seconds>=30u&&
      (optimized||(live&&detached&&range_derived&&tail));
}
// Sieve-bank scheduling does not select Euler arithmetic. Only the explicit
// closed live original32 route may use style1 outside arithmetic qualification.
inline bool prefetch(bool wide,bool arithmetic_qualified,unsigned style,
                     bool closed,bool explicit_live) {
  return wide&&(style==1u||style==2u)&&
      (arithmetic_qualified||(closed&&explicit_live&&style==1u));
}
inline bool wide_frontiers(bool supported,bool baseline,unsigned pn,
                           bool origin_safe,bool explicit_live) {
  return supported&&!baseline&&origin_safe&&
      ((pn>=109u&&pn<=114u)||(explicit_live&&pn>=1u&&pn<=113u));
}
inline unsigned endpoint_bits(const std::uint32_t* words) {
  if(!words)return 0;
  for(unsigned i=40;i;--i)if(words[i-1]){
    unsigned bits=0;auto word=words[i-1];while(word){++bits;word>>=1;}
    return (i-1)*32+bits;
  }
  return 0;
}
inline bool fixed_native1153(const std::uint32_t* lower,const std::uint32_t* upper) {
  return lower&&upper&&(lower[0]&1u)&&(upper[0]&1u)&&
      endpoint_bits(lower)==1153u&&endpoint_bits(upper)==1153u;
}
inline bool original_dense38(const std::uint32_t* lower,const std::uint32_t* upper) {
  return lower&&upper&&(lower[0]&1u)&&(upper[0]&1u)&&
      endpoint_bits(lower)>=3u&&endpoint_bits(upper)<=1184u;
}
}
