// C-only boundary: no C++ classes, containers, or ownership cross compilers.
#include "../riecoin-bronze-r167/cpu-b231-r167-persistent-offset-grid-20260829/src/riecoin_ifma52_fermat.hpp"
extern "C" RI_IFMA_BASELINE bool horizon_ifma_available(){return riecoin_ifma52::detect_available();}
// Called only on a worker whose immutable OS affinity has been acknowledged.
extern "C" RI_IFMA_BASELINE bool horizon_ifma_admit_pinned_worker(){return riecoin_ifma52::admit_pinned_worker();}
extern "C" RI_IFMA_BASELINE bool horizon_ifma_test(int words,int count,const uint32_t* input,uint32_t* output){
 if(!riecoin_ifma52::pinned_worker_admitted())return false;
 return riecoin_ifma52::test(words,count,input,output);
}
// Diagnostic only: eight identical real inputs, exact redundant range n<R/16.
// No counters, jobs, network or ownership cross this C-only boundary.
extern "C" RI_IFMA_BASELINE bool horizon_ifma_sample(int words,int kernel,const uint32_t* input,uint32_t* output){
 if(!riecoin_ifma52::pinned_worker_admitted() || words<=0 || !riecoin_ifma52::available())return false;
 const int n=(words*32+51)/52;
 if(n!=24 && !(n==23 && (kernel==3 || kernel==8 || kernel==9)))return false;
 for(int lane=0;lane<8;++lane){
  if(!(input[lane*words]&1))return false;
  int top=words-1;while(top>0 && input[lane*words+top]==0)--top;
  if(32*top+32-__builtin_clz(input[lane*words+top])>1244)return false;
 }
 if(kernel==1)riecoin_ifma52::test8<24,true,1>(words,input,output,8);
 else if(kernel==2)riecoin_ifma52::test8<24,true,2>(words,input,output,8);
 else if(kernel==3)riecoin_ifma52::test8<24,true,0,true>(words,input,output,8);
 else if(kernel==4)riecoin_ifma52::test8<24,true,4>(words,input,output,8);
 else if(kernel==5)for(int begin=0;begin<8;begin+=2)
   riecoin_ifma52::test2_vertical24(words,input+begin*words,output+begin,2);
 else if(kernel==6)riecoin_ifma52::test8<24,true,6>(words,input,output,8);
 else if(kernel==7)riecoin_ifma52::test8<24,true,6,true>(words,input,output,8);
 else if(kernel==8)riecoin_ifma52::test8<24,true,7>(words,input,output,8);
 else if(kernel==9)riecoin_ifma52::test8<24,true,7,true>(words,input,output,8);
 else return false;
 return true;
}

// Diagnostic raw Montgomery boundary, compiled by the same Clang as production.
// Arrays are row-major24x8 radix52 digits. Caller proves x*x<n*R for Lazy;
// This entry additionally proves n<R/16 and validates the low inverse, digits,
// oddness/sparse geometry. Thus Lazy has no discarded high REDC limb.
__attribute__((target("avx512f,avx512dq,avx512ifma")))
static bool raw_square24(int kernel,int canonical,const uint64_t* modulus,
 const uint64_t* operand,const uint64_t* inverses,uint64_t* output) {
 __m512i m[24],a[24];__mmask8 unit4=0;
 const auto z=_mm512_setzero_si512(),mask=_mm512_set1_epi64(riecoin_ifma52::mask52);
 for(int j=0;j<24;++j) {
  m[j]=_mm512_loadu_si512(modulus+j*8);a[j]=_mm512_loadu_si512(operand+j*8);
  if(_mm512_cmpneq_epi64_mask(_mm512_andnot_si512(mask,m[j]),z) ||
     _mm512_cmpneq_epi64_mask(_mm512_andnot_si512(mask,a[j]),z))return false;
 }
 if(_mm512_cmpeq_epi64_mask(_mm512_and_si512(m[0],_mm512_set1_epi64(1)),z))return false;
 if(_mm512_cmplt_epu64_mask(m[23],_mm512_set1_epi64(uint64_t(1)<<48))!=255)return false;
 const auto inverse=_mm512_loadu_si512(inverses);
 if(_mm512_cmpeq_epi64_mask(_mm512_and_si512(
      _mm512_madd52lo_epu64(z,m[0],inverse),mask),mask)!=255)return false;
 if(kernel==7) {
  auto middle=z;for(int j=5;j<=16;++j)middle=_mm512_or_si512(middle,m[j]);
  unit4=_mm512_cmpeq_epi64_mask(m[4],_mm512_set1_epi64(1));
  if(_mm512_cmpneq_epi64_mask(middle,z) ||
     static_cast<__mmask8>(unit4|_mm512_cmpeq_epi64_mask(m[4],z))!=255)return false;
 } else if(kernel!=0)return false;
 if(kernel==7)riecoin_ifma52::square24_sparse_band17_fused<true>(a,m,inverse,unit4);
 else riecoin_ifma52::square24_fused<true>(a,m,inverse);
 if(canonical)riecoin_ifma52::reduce_once<24>(a,m,z);
 for(int j=0;j<24;++j)_mm512_storeu_si512(output+j*8,a[j]);
 return true;
}
extern "C" RI_IFMA_BASELINE bool horizon_ifma_square_sample(int kernel,int canonical,
 const uint64_t* modulus,const uint64_t* operand,const uint64_t* inverses,uint64_t* output) {
 if(!riecoin_ifma52::pinned_worker_admitted() || !riecoin_ifma52::available() || (canonical!=0 && canonical!=1))return false;
 return raw_square24(kernel,canonical,modulus,operand,inverses,output);
}
