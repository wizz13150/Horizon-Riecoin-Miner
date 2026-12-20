#include <cuda_runtime.h>
#include <gmp.h>
#include <cgbn/cgbn.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#ifdef ASTRA_SQUARE_A32
#include "riecoin_square_symmetric_1280_tpi4_a32.cuh"
#endif
#include "riecoin_square_symmetric_1280_tpi4_a31.cuh"

using Ctx=cgbn_context_t<4>;
using Env=cgbn_env_t<Ctx,1280>;
struct Case { cgbn_mem_t<1280> n,x,want; uint32_t inverse; };
template<int Variant> __global__ void square_test(const Case* cases,uint32_t* wrong,uint32_t count,uint32_t iterations) {
 const uint32_t slot=(blockIdx.x*blockDim.x+threadIdx.x)/4;
 if(slot>=count)return;
 Ctx ctx(cgbn_no_checks,nullptr,slot);Env env(ctx);
 Env::cgbn_t n,x,want;
 cgbn_load(env,n,const_cast<cgbn_mem_t<1280>*>(&cases[slot].n));
 cgbn_load(env,x,const_cast<cgbn_mem_t<1280>*>(&cases[slot].x));
 cgbn_load(env,want,const_cast<cgbn_mem_t<1280>*>(&cases[slot].want));
 for(uint32_t i=0;i<iterations;++i) {
#if defined(__CUDA_ARCH__)
#ifdef ASTRA_SQUARE_A32
  if constexpr(Variant==2) square_reduce_symmetric_1280_tpi4_a32(env,x,n,cases[slot].inverse);
  else
#endif
  if constexpr(Variant==1) square_reduce_symmetric_1280_tpi4(env,x,n,cases[slot].inverse);
  else cgbn_mont_sqr(env,x,x,n,cases[slot].inverse);
#endif
  // Canonicalize only between independent oracle operations. Full lazy exponent
  // integration is a later gate; initial operands include lazy representatives.
  if(cgbn_compare(env,x,n)>=0)cgbn_sub(env,x,x,n);
 }
 const bool mismatch=cgbn_compare(env,x,want)!=0;
 if(!(threadIdx.x&3u))wrong[slot]=mismatch?1:0;
}
static void check(cudaError_t e,const char* where){if(e!=cudaSuccess){std::fprintf(stderr,"CUDA %s: %s\n",where,cudaGetErrorString(e));std::exit(2);}}
static void pack(cgbn_mem_t<1280>& out,const mpz_t z){std::memset(&out,0,sizeof(out));size_t written=0;mpz_export(&out,&written,-1,4,0,0,z);if(written>40)std::abort();}
int main(int argc,char** argv){
 if(argc!=2){std::fprintf(stderr,"usage: oracle CUDA_DEVICE_INDEX\n");return 64;}
 const int device=std::atoi(argv[1]);check(cudaSetDevice(device),"device");
 cudaDeviceProp prop{};check(cudaGetDeviceProperties(&prop,device),"properties");
 if(!std::strstr(prop.name,"3090")){std::fprintf(stderr,"3090-only test refused: %s\n",prop.name);return 65;}
 std::printf("scope=operation_oracle device=%s storage_bits=1280 tpi=4 NOT_MINER_C_S\n",prop.name);
#ifdef ASTRA_SQUARE_SATURATED
 constexpr uint32_t count=32768;
#else
 constexpr uint32_t count=4096;
#endif
 std::mt19937_64 rng(0xa3120260907ULL);
 mpz_t n,x,r,rinv,bound,t,want;mpz_inits(n,x,r,rinv,bound,t,want,nullptr);mpz_setbit(r,1280);
 std::vector<Case> cases(count);std::vector<uint32_t> wrong(count);
 Case* dc=nullptr;uint32_t* dw=nullptr;
 check(cudaMalloc(&dc,count*sizeof(Case)),"cases allocate");check(cudaMalloc(&dw,count*sizeof(uint32_t)),"errors allocate");
 cudaEvent_t begin,end;check(cudaEventCreate(&begin),"event");check(cudaEventCreate(&end),"event");
 const uint32_t shapes[]={3,64,512,1024,1152,1168,1177,1193,1216,1276,1279,1280};
 uint64_t total_errors=0;
 for(uint32_t iterations: {1u,32u}) {
  uint32_t lazy=0;
  for(uint32_t slot=0;slot<count;++slot) {
   uint32_t limbs[40];for(auto& limb:limbs)limb=uint32_t(rng());
   const uint32_t bits=shapes[slot%12];mpz_import(n,40,-1,4,0,0,limbs);
   mpz_fdiv_r_2exp(n,n,bits);mpz_setbit(n,bits-1);mpz_setbit(n,0);
   if(slot%5==0){mpz_set_ui(n,0);mpz_setbit(n,bits);mpz_sub_ui(n,n,1);}
   if(!mpz_invert(rinv,r,n))return 66;
   // Largest exact REDC-safe input: x^2<nR. This includes stronger lazy
   // adversaries than the production width bound without overflowing storage.
   mpz_mul(bound,n,r);mpz_sub_ui(bound,bound,1);mpz_sqrt(bound,bound);
   switch((slot/12)%8) {
    case 0:mpz_set_ui(x,0);break;
    case 1:mpz_set_ui(x,1);break;
    case 2:mpz_sub_ui(x,n,1);break;
    case 3:mpz_set(x,n);break;
    case 4:mpz_add_ui(x,n,1);break;
    case 5:mpz_set(x,bound);break;
    case 6:mpz_sub_ui(x,bound,1);break;
    default:for(auto& limb:limbs)limb=uint32_t(rng());mpz_import(x,40,-1,4,0,0,limbs);mpz_add_ui(t,bound,1);mpz_mod(x,x,t);break;
   }
   if(mpz_cmp(x,bound)>0)mpz_set(x,bound);
   if(mpz_cmp(x,n)>=0)++lazy;
   mpz_set(want,x);for(uint32_t i=0;i<iterations;++i){mpz_mul(want,want,want);mpz_mul(want,want,rinv);mpz_mod(want,want,n);}
   pack(cases[slot].n,n);pack(cases[slot].x,x);pack(cases[slot].want,want);
   uint32_t n0=uint32_t(mpz_get_ui(n)),inverse=1;for(int k=0;k<5;++k)inverse*=2-n0*inverse;cases[slot].inverse=0-inverse;
  }
  check(cudaMemcpy(dc,cases.data(),count*sizeof(Case),cudaMemcpyHostToDevice),"cases H2D");
  for(int pass=0;pass<12;++pass) {
#ifdef ASTRA_SQUARE_A32
   const int order[]={0,1,2,2,1,0};const int variant=order[pass%6];
#else
   const int variant=(pass%4==1 || pass%4==2)?1:0;
#endif
   const char* label=variant==2?"A32":variant==1?"A31":"CGBN";
   check(cudaEventRecord(begin),"start");
#ifdef ASTRA_SQUARE_A32
   if(variant==2)square_test<2><<<(count+31)/32,128>>>(dc,dw,count,iterations);
   else
#endif
   if(variant==1)square_test<1><<<(count+31)/32,128>>>(dc,dw,count,iterations);
   else square_test<0><<<(count+31)/32,128>>>(dc,dw,count,iterations);
   check(cudaGetLastError(),"launch");check(cudaEventRecord(end),"end");check(cudaEventSynchronize(end),"wait");
   float ms=0;check(cudaEventElapsedTime(&ms,begin,end),"timing");
   check(cudaMemcpy(wrong.data(),dw,count*sizeof(uint32_t),cudaMemcpyDeviceToHost),"errors D2H");
   uint32_t errors=0;for(uint32_t i=0;i<count;++i)if(wrong[i]){if(errors<3)std::printf("mismatch slot=%u bits=%u variant=%s\n",i,shapes[i%12],label);++errors;}
   total_errors+=errors;
   std::printf("variant=%s iterations=%u count=%u lazy=%u pass=%d kernel_ms=%.6f errors=%u\n",label,iterations,count,lazy,pass,ms,errors);std::fflush(stdout);
  }
 }
 cudaEventDestroy(begin);cudaEventDestroy(end);cudaFree(dc);cudaFree(dw);mpz_clears(n,x,r,rinv,bound,t,want,nullptr);
 std::printf("result=%s total_errors=%llu\n",total_errors?"FAIL":"PASS",(unsigned long long)total_errors);
 return total_errors?1:0;
}
