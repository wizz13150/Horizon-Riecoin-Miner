#pragma once
// Opt-in P32 geometry. This changes generation, never the nonce/verifier contract.
#include <gmpxx.h>
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace NativeExperimentalPrimorial {
inline mpz_class integer(uint64_t value){mpz_class out;mpz_import(out.get_mpz_t(),1,-1,sizeof(value),0,0,&value);return out;}
inline mpz_class p32(const std::vector<uint32_t>& primes){
 if(primes.size()<32)throw std::runtime_error("Experimental P32 needs at least32 primes");
 mpz_class value=1;for(unsigned i=0;i<32;++i)value*=primes[i];return value;
}
inline uint64_t maximumOffset(const std::vector<uint64_t>& offsets){
 if(offsets.empty())throw std::runtime_error("Experimental P32 requires offsets");
 return *std::max_element(offsets.begin(),offsets.end());
}
inline void configuration(const mpz_class& P,uint64_t factors,const std::vector<uint64_t>& offsets,
 uint64_t diameter,uint32_t windowBits){
 // Existing bucket and compact layouts carry uint32 absolute local factors.
 if(P<=0||!factors||factors>(1ULL<<32))throw std::runtime_error("Experimental P32 factor window exceeds existing ABI");
 const mpz_class limit=mpz_class(1)<<windowBits;
 if(P*integer(factors)+integer(maximumOffset(offsets))+integer(diameter)>=limit)
  throw std::runtime_error("Experimental P32 displacement exceeds configured offset window");
}
inline mpz_class workBase(const mpz_class& target,const mpz_class& P,uint64_t factors,
 const std::vector<uint64_t>& offsets,uint64_t diameter,uint32_t configuredBits){
 if(target<=0)throw std::runtime_error("Experimental P32 requires positive target");
 const auto bits=mpz_sizeinbase(target.get_mpz_t(),2);
 if(bits<=265)throw std::runtime_error("Experimental P32 target is too short");
 // PoWv1's prefix coefficient is256..511, followed by256 hash bits.
 // Thus network window Z=bit_length(T)-265. v2(T) can be larger if hash is even.
 const auto windowBits=static_cast<uint32_t>(std::min<size_t>(configuredBits,bits-265));
 configuration(P,factors,offsets,diameter,windowBits);
 if(mpz_scan1(target.get_mpz_t(),0)<windowBits)throw std::runtime_error("Experimental P32 target alignment invalid");
 const mpz_class round=P-target%P;
 const mpz_class displacement=round+P*integer(factors-1)+integer(maximumOffset(offsets))+integer(diameter);
 if(displacement>=(mpz_class(1)<<windowBits))throw std::runtime_error("Experimental P32 actual displacement exceeds network window");
 return target+round;
}
inline void localFactor(uint64_t factor,uint64_t factors){
 if(factor>=factors)throw std::runtime_error("Experimental P32 factor outside local window");
}
inline void proof(const mpz_class& candidate,const mpz_class& base,const mpz_class& P,
 uint64_t offset,uint64_t factor,uint64_t factors){
 localFactor(factor,factors);
 if(candidate!=base+P*integer(factor)+integer(offset))
  throw std::runtime_error("Experimental P32 proof disagrees with nonce-bound candidate");
}
} // namespace NativeExperimentalPrimorial
