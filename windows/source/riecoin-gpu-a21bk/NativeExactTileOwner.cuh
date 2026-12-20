#pragma once
#include "ExactTileRowIndexKernels.cuh"
#include <cuda_runtime.h>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

// Private default-OFF native bridge. The original licensed immutable factor
// array, original Bloom fallback, original N40 verifier and source ownership
// remain unchanged. All setup/drain costs enter native wall time.
namespace riecoin_exact_tile {
class NativeOwner {
 using ViewType=View<12>;
 ViewType view_{};u64 canonical_groups_{};
 u64 *cells_{},*generation_{};
 unsigned* error_{};
 unsigned long long* counts_{};
 cudaStream_t stream_{};
 bool* healthy_{};
 bool ready_=false;
 void check(cudaError_t code){
  if(code==cudaSuccess)return;
  if(healthy_)*healthy_=false;
  throw std::runtime_error("R225 exact index CUDA status="+std::to_string(int(code)));
 }
 template<class T>void allocate(T*&p,u64 n){
  check(cudaMalloc(&p,std::size_t(n)*sizeof(T)));
 }
public:
 static bool requested(){
  const char* s=std::getenv("ASTRA_R225_EXACT_TILE_INDEX");
  if(!s||std::string(s)=="0")return false;
  if(std::string(s)=="1")return true;
  throw std::runtime_error("R225 exact index flag must be canonical0/1");
 }
 NativeOwner()=default;
 NativeOwner(const NativeOwner&)=delete;
 NativeOwner&operator=(const NativeOwner&)=delete;
 ~NativeOwner(){close();}
 void build(const u64* factors,u64 rows,riecoin_r168::Domain domain,
  const riecoin_r168::Domain* live,cudaStream_t stream,bool&healthy){
  if(!requested()||!rows)return;
  if(healthy_||ready_)throw std::runtime_error("R225 exact index no implicit reuse");
  if(!factors||!live||!stream||!domain.job||!domain.epoch||domain.begin>=domain.end||
     rows>(u64(1)<<27))throw std::runtime_error("R225 exact index source licence");
  const u64 cells=((domain.end-domain.begin-1)>>12)+1;
  // Wider domains keep the original exact lookup; never truncate a domain.
  if(cells>(u64(1)<<24)){
   std::cout<<"phase=r225_exact_index enabled=0 reason=directory_bound original_fallback=1\n";
   return;
  }
  stream_=stream;healthy_=&healthy;
  const auto start=std::chrono::steady_clock::now();
  try{
   allocate(cells_,cells);allocate(generation_,1);allocate(error_,1);allocate(counts_,3);
   const u64 generation=1;
   view_={cells_,factors,rows,cells,domain,generation};
   check(cudaMemsetAsync(cells_,0,cells*8,stream_));
   check(cudaMemsetAsync(error_,0,4,stream_));check(cudaMemsetAsync(counts_,0,24,stream_));
   check(cudaMemcpyAsync(generation_,&generation,8,cudaMemcpyHostToDevice,stream_));
   riecoin_exact_tile::build<12><<<512,256,0,stream_>>>(view_,domain,live,generation_,error_,counts_);
   check(cudaGetLastError());
   validate_all_keys<12><<<512,256,0,stream_>>>(view_,domain,live,generation_,error_,counts_);
   check(cudaGetLastError());
   unsigned error=0;unsigned long long counts[3]{};
   check(cudaMemcpyAsync(&error,error_,4,cudaMemcpyDeviceToHost,stream_));
   check(cudaMemcpyAsync(counts,counts_,24,cudaMemcpyDeviceToHost,stream_));
   check(cudaStreamSynchronize(stream_));
   if(error||counts[0]!=rows||counts[2]!=rows||!counts[1]||counts[1]>rows)
    throw std::runtime_error("R225 exact index all-original-key publication refusal");
   // No publishing until BOTH original-row censuses and all-key checks pass.
   canonical_groups_=counts[1];ready_=true;
   const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
   std::cout<<"phase=r225_exact_index enabled=1 rows="<<rows<<" cells="<<cells
    <<" extra_GPU_bytes="<<cells*8+36<<" source_keys_checked="<<counts[2]
    <<" groups="<<counts[1]<<" setup_wall_ms="<<ms
    <<" original_Bloom_and_N40_retained=1 all_costs_in_native_wall=1\n";
  }catch(...){close();throw;}
 }
 u64 canonical_groups()const noexcept{return ready_?canonical_groups_:0;}
 bool ready()const noexcept{return ready_;}
 ViewType view()const noexcept{return ready_?view_:ViewType{};}
 const u64* live_generation()const noexcept{return ready_?generation_:nullptr;}
 void close()noexcept{
  ready_=false;canonical_groups_=0;
  if(!healthy_||!*healthy_)return;
  if(stream_&&cudaStreamSynchronize(stream_)!=cudaSuccess){*healthy_=false;return;}
  for(void*p:{static_cast<void*>(cells_),static_cast<void*>(generation_),
      static_cast<void*>(error_),static_cast<void*>(counts_)}){
   if(p&&cudaFree(p)!=cudaSuccess){*healthy_=false;return;}
  }
  cells_=nullptr;generation_=nullptr;error_=nullptr;counts_=nullptr;view_={};healthy_=nullptr;
 }
};
} // namespace riecoin_exact_tile
