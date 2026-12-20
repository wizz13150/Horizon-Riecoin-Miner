#pragma once
#include <cstdint>
#ifdef __CUDACC__
#define R220_HD __host__ __device__
#else
#define R220_HD
#endif
namespace riecoin_r220 {
enum class Decision:unsigned {invalid=0,keep_for_Euler=1,unreachable_constellation=2};
// Input bits MUST already be proper-divisor proofs for the actual N40,
// current row, job, lease and generation. This is NOT a primality verdict.
R220_HD constexpr unsigned composite_count(unsigned mask){
 return(mask&1)+((mask>>1)&1)+((mask>>2)&1)+((mask>>3)&1)+
       ((mask>>4)&1)+((mask>>5)&1)+((mask>>6)&1);
}
R220_HD constexpr Decision decide(unsigned verified_composites,unsigned minimum){
 if((verified_composites&~127u)||minimum<1||minimum>7)return Decision::invalid;
 return 7-composite_count(verified_composites)<minimum?
  Decision::unreachable_constellation:Decision::keep_for_Euler;
}
// Disjoint physical-work partition. Tuple rejection is NOT a direct Q0 proof.
R220_HD constexpr bool valid_work_partition(std::uint64_t input,std::uint64_t euler,
 std::uint64_t direct,std::uint64_t divisions,std::uint64_t early,
 std::uint64_t early_raw_positive,bool qualification){
 if(euler>input||direct>input||early>input||divisions!=direct||
    early_raw_positive>early||(!qualification&&early_raw_positive))return false;
 return direct<=input-euler&&early==input-euler-direct;
}
R220_HD constexpr bool valid_q0_funnel(std::uint64_t input,std::uint64_t passed,
 std::uint64_t q0_rejected,std::uint64_t tuple_infeasible){
 if(passed>input||q0_rejected>input-passed)return false;
 return tuple_infeasible==input-passed-q0_rejected;
}
}
#undef R220_HD
