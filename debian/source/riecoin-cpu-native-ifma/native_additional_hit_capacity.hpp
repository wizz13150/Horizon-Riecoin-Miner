#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>

inline uint64_t nativeAdditionalCheckedAdd(uint64_t a,uint64_t b){
  if(b>UINT64_MAX-a)throw std::overflow_error("Additional hit capacity addition overflow");
  return a+b;
}
inline uint64_t nativeAdditionalCheckedMultiply(uint64_t a,uint64_t b){
  if(a&&b>UINT64_MAX/a)throw std::overflow_error("Additional hit capacity multiplication overflow");
  return a*b;
}
inline void nativeAdditionalValidateSegment(uint64_t S){
  if(S<64||S>(uint64_t(1)<<32)||(S&63))
    throw std::invalid_argument("Additional hit capacity segment geometry");
}
inline void nativeAdditionalValidateMembers(uint64_t members){
  if(!members||members>UINT32_MAX)
    throw std::invalid_argument("Additional hit capacity member count");
}
inline uint64_t nativeAdditionalMembers(uint64_t p,uint64_t patternMembers,
    uint64_t optionalPrimeLimit,bool min5){
  if(p<2)throw std::invalid_argument("Additional hit capacity invalid period");
  nativeAdditionalValidateMembers(patternMembers);
  if((min5||optionalPrimeLimit)&&patternMembers<2)
    throw std::invalid_argument("Additional hit capacity mandatory pair absent");
  if(optionalPrimeLimit==1)
    throw std::invalid_argument("Additional hit capacity invalid optional cutoff");
  // Applies to EVERY additional prime, including p<=optional cutoff moved
  // into additional by even-index rounding. Never restore seven members there.
  return (min5||(optionalPrimeLimit&&p>optionalPrimeLimit))?2:patternMembers;
}
inline uint64_t nativeAdditionalSegmentHitBound(uint64_t S,uint64_t p,uint64_t members){
  nativeAdditionalValidateSegment(S);nativeAdditionalValidateMembers(members);
  if(p<2)throw std::invalid_argument("Additional hit capacity invalid period");
  // Any normalized progression has <=ceil(S/p) hits in ANY S-position segment.
  // Avoid (S+p-1): that expression can overflow for a valid uint64 period.
  const uint64_t perProgression=S/p+uint64_t(S%p!=0);
  return nativeAdditionalCheckedMultiply(members,perProgression);
}

// Allocation bound on EMITTED EVENTS, not unique factors or mean density.
// Feed precisely the producer's ACTUAL additional-prime index range, AFTER
// even-index rounding; one addPrime per distinct producer prime/generation.
// The arithmetic permits S<=2^32. Native min5's independent S<=2^25, F/nonce,
// layout and lifecycle guards remain mandatory. Root qualifies integration for
// I==1 only; this class does not enable larger-memory profiles automatically.
// Validity assumes one progression/member/prime/segment, correct reset and no
// stale/duplicate producer generation. Overflow diagnostics must remain: the
// bound is NOT evidence identifying the root cause of a previous capacity abort.
class NativeAdditionalHitCapacity {
  uint64_t S_,pattern_,optional_,entries_=0,primes_=0,maxContribution_=0;
  bool min5_;
public:
  NativeAdditionalHitCapacity(uint64_t S,uint64_t patternMembers,
      uint64_t optionalPrimeLimit,bool min5)
    :S_(S),pattern_(patternMembers),optional_(optionalPrimeLimit),min5_(min5){
    nativeAdditionalValidateSegment(S);
    (void)nativeAdditionalMembers(2,pattern_,optional_,min5_);
  }
  void addPrime(uint64_t p){
    const uint64_t members=nativeAdditionalMembers(p,pattern_,optional_,min5_);
    const uint64_t contribution=nativeAdditionalSegmentHitBound(S_,p,members);
    const uint64_t nextEntries=nativeAdditionalCheckedAdd(entries_,contribution);
    const uint64_t nextPrimes=nativeAdditionalCheckedAdd(primes_,1);
    // No partial accumulator update on an invalid/overflowing contribution.
    entries_=nextEntries;primes_=nextPrimes;
    maxContribution_=std::max(maxContribution_,contribution);
  }
  uint64_t entries()const noexcept{return entries_;}
  uint64_t additionalPrimes()const noexcept{return primes_;}
  uint64_t maxPrimeContribution()const noexcept{return maxContribution_;}
  uint64_t bytes()const{return nativeAdditionalCheckedMultiply(entries_,sizeof(uint32_t));}
};
