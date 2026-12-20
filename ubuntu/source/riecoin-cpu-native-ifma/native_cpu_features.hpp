#pragma once
#include <cstdint>
#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif
// Baseline-safe CPU+OS admission. Hardware feature bits alone are insufficient
// under virtualization or when the OS does not preserve the extended state.
namespace NativeCpuFeatures {
struct Features { bool avx=false,avx2=false,avx512=false,ifma=false; };
constexpr Features decode(std::uint32_t leaf1ecx,std::uint32_t leaf7ebx,
                          std::uint64_t xcr0) {
 const bool os=(leaf1ecx&(1u<<27)) && (leaf1ecx&(1u<<26));
 const bool avx=os && (leaf1ecx&(1u<<28)) && (xcr0&6u)==6u;
 const bool zmm=avx && (xcr0&0xe6u)==0xe6u;
 return {avx,avx && bool(leaf7ebx&(1u<<5)),
         zmm && bool(leaf7ebx&(1u<<16)),
         zmm && (leaf7ebx&((1u<<16)|(1u<<17)|(1u<<21)))==((1u<<16)|(1u<<17)|(1u<<21))};
}
inline Features detect() {
#if defined(__x86_64__) || defined(__i386__)
 std::uint32_t a=0,b=0,c=0,d=0;
 const auto maximum=__get_cpuid_max(0,nullptr);
 if(maximum<1)return {};
 __cpuid_count(1,0,a,b,c,d);const auto leaf1=c;
 std::uint64_t xcr0=0;
 if((leaf1&(1u<<27)) && (leaf1&(1u<<26))) {
  std::uint32_t lo=0,hi=0;
  asm volatile("xgetbv" : "=a"(lo),"=d"(hi) : "c"(0));
  xcr0=std::uint64_t(lo)|(std::uint64_t(hi)<<32);
 }
 b=0;if(maximum>=7)__cpuid_count(7,0,a,b,c,d);
 return decode(leaf1,b,xcr0);
#else
 return {};
#endif
}
inline const Features& usable(){static const Features f=detect();return f;}
}
