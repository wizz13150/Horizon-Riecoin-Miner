#pragma once
#include "RankedTileRowIndexKernels.cuh"
#include <cuda_runtime.h>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

namespace riecoin_ranked_tile {
class NativeOwner{
 View<12> view_{};u64 *present_{},*compact_{};
 u32 *prefix_{},*partial_{},*sums_{},*offset_{};unsigned*error_{};unsigned long long*counts_{};
 cudaStream_t stream_{};bool*healthy_{};bool ready_{};
 void ck(cudaError_t e){if(e!=cudaSuccess){if(healthy_)*healthy_=false;throw std::runtime_error("R230 ranked index CUDA status="+std::to_string(int(e)));}}
 template<class T>void allocate(T*&p,u64 n){ck(cudaMalloc(&p,std::size_t(n)*sizeof(T)));}
public:
 static bool requested(){const char*s=std::getenv("ASTRA_R230_RANKED_INDEX");
  if(!s||std::string(s)=="0")return false;if(std::string(s)=="1")return true;
  throw std::runtime_error("R230 ranked index flag canonical0/1");}
 NativeOwner()=default;NativeOwner(const NativeOwner&)=delete;NativeOwner&operator=(const NativeOwner&)=delete;
 ~NativeOwner(){close();}
 void build(riecoin_exact_tile::View<12>source,const u64*generation,u64 nonzero,
  bool source_published,cudaStream_t stream,bool&healthy){
  if(!requested())return;
  if(healthy_||ready_)throw std::runtime_error("R230 ranked index no implicit reuse");
  if(!source_published||!source.cells||!source.factors||!source.rows||!generation||!stream||!healthy||
     !source.domain.job||!source.domain.epoch||source.domain.begin>=source.domain.end||
     source.cell_count!=((source.domain.end-source.domain.begin-1)>>12)+1||source.cell_count>max_cells||
     !nonzero||nonzero>source.cell_count)
   throw std::runtime_error("R230 ranked index requires actual published immutable source");
  stream_=stream;healthy_=&healthy;
  const auto start=std::chrono::steady_clock::now();const u64 words=(source.cell_count+63)/64,groups=(words+prefix_group-1)/prefix_group;
  try{
   allocate(present_,words);allocate(prefix_,words+1);allocate(compact_,nonzero);
   allocate(partial_,words);allocate(sums_,groups);allocate(offset_,groups);allocate(error_,1);allocate(counts_,2);
   ck(cudaMemsetAsync(error_,0,4,stream_));ck(cudaMemsetAsync(counts_,0,16,stream_));
   view_={source,present_,prefix_,compact_,words,nonzero,false};
   make_presence<12><<<512,256,0,stream_>>>(source,generation,present_,words,error_);ck(cudaGetLastError());
   local_prefix<<<4,256,0,stream_>>>(present_,words,partial_,sums_);ck(cudaGetLastError());
   top_prefix<<<1,1,0,stream_>>>(sums_,groups,offset_,prefix_,words,nonzero,error_);ck(cudaGetLastError());
   scatter<12><<<512,256,0,stream_>>>(source,present_,partial_,offset_,prefix_,compact_,words,nonzero,error_);ck(cudaGetLastError());
   validate_cells<12><<<512,256,0,stream_>>>(view_,generation,error_,counts_);ck(cudaGetLastError());
   validate_keys<12><<<512,256,0,stream_>>>(view_,generation,error_,counts_);ck(cudaGetLastError());
   unsigned error=0;unsigned long long counts[2]{};
   ck(cudaMemcpyAsync(&error,error_,4,cudaMemcpyDeviceToHost,stream_));
   ck(cudaMemcpyAsync(counts,counts_,16,cudaMemcpyDeviceToHost,stream_));ck(cudaStreamSynchronize(stream_));
   if(error||counts[0]!=source.rows||counts[1]!=source.cell_count)
    throw std::runtime_error("R230 ranked index complete key/cell publication refusal");
   const u64 scratch=words*4+groups*8;
   ck(cudaFree(partial_));partial_=nullptr;ck(cudaFree(sums_));sums_=nullptr;ck(cudaFree(offset_));offset_=nullptr;
   // Publish only AFTER actual all-cell and all-original-key GPU verification
   // plus successful drain/cleanup. Original full index stays owned/alive.
   view_.published=ready_=true;
   const u64 hot=words*8+(words+1)*4,persistent=hot+nonzero*8+20;
   const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
   std::cout<<"phase=r230_ranked_index enabled=1 rows="<<source.rows<<" source_cells="<<source.cell_count
    <<" nonzero_cells="<<nonzero<<" bitmap_words="<<words<<" hot_GPU_bytes="<<hot
    <<" extra_GPU_bytes="<<persistent<<" transient_setup_GPU_bytes="<<scratch
    <<" all_original_keys_checked="<<counts[0]<<" all_original_cells_checked="<<counts[1]
    <<" setup_wall_ms="<<ms<<" original_full_index_retained=1 original_Bloom_N40_retained=1 all_costs_in_native_wall=1\n";
  }catch(...){close();throw;}
 }
 bool ready()const noexcept{return ready_;}
 View<12> view()const noexcept{return ready_?view_:View<12>{};}
 void close()noexcept{
  ready_=false;view_.published=false;
  if(!healthy_||!*healthy_)return;
  if(stream_&&cudaStreamSynchronize(stream_)!=cudaSuccess){*healthy_=false;return;}
  for(void*p:{static_cast<void*>(present_),static_cast<void*>(compact_),static_cast<void*>(prefix_),
    static_cast<void*>(partial_),static_cast<void*>(sums_),static_cast<void*>(offset_),
    static_cast<void*>(error_),static_cast<void*>(counts_)})if(p&&cudaFree(p)!=cudaSuccess){*healthy_=false;return;}
  present_=compact_=nullptr;prefix_=partial_=sums_=offset_=nullptr;error_=nullptr;counts_=nullptr;
  healthy_=nullptr;view_={};
 }
};
}
