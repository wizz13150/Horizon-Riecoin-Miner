#pragma once
// SOURCE ONLY. One finite monojob lab packet, no additional PRP or feedback.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "DeviceBankBridge.cuh"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
namespace m158_observation {
constexpr std::uint32_t Rows=12000, Q0Banks=8, Q0PerBank=1500, TailBatches=32;
#pragma pack(push,1)
struct Q0Row { std::uint64_t f;std::uint32_t dense_row,physical_row;std::uint16_t bank;std::uint8_t source_ordinal,execution_mask,pass_mask,reserved8;std::uint16_t reserved16; };
struct TailRow { std::uint64_t f;std::uint32_t batch,lane;std::uint8_t execution_mask,pass_mask;std::uint16_t parent_unavailable;std::uint32_t reserved; };
struct Source {
 std::uint64_t generation,sequence,origin,end;
 std::uint32_t offset,count,slot,capacity;
 std::uint64_t affine_rows,affine_words,affine_destination_rows;
 std::uint32_t affine_state,affine_error;
};
struct Bank {
 std::uint64_t launch_order,generation,lease,job_epoch;
 std::uint32_t published,sampled,record_base,bank_state,affine_mode,phase,physical_bank_index,reserved1;
 Source source[4];
};
struct Tail { std::uint64_t batch_order;std::uint32_t rows,sampled,record_base,execution_mask,parent_available,reserved; };
struct Snapshot { std::uint32_t q0_error,q1_error,tail_error,reserved;Bank bank[Q0Banks];Tail q1_batch[TailBatches],tail[TailBatches];Q0Row q0[Rows];TailRow q1[Rows],post_q1[Rows]; };
struct FileHeader {
 char magic[8];std::uint32_t version,header_bytes,snapshot_bytes,total_bytes,endian_marker;
 std::uint32_t q0_count,q1_count,post_q1_count,q0_max,q1_max,post_q1_max,extra_prp_tests,instrumentation_on,diagnostic_native,height_known;
 std::uint32_t affine_coverage_complete,original_exact_terminal_complete;
 std::uint64_t height,first,end,span,job_epoch,lease,tail_factor_anchor,tail_binding_generation;
 std::uint64_t physical_q0_total,affine_total_rows,affine_total_words,affine_total_destination_rows;
 std::uint32_t Bglobal[40],A[40],tail_base_at_anchor[40],offsets[7];
 char work_id[161],template_id[161],declared_runtime_sha256[65];
 char order_semantics[96],sampling[96],post_q1_parent[64];
};
#pragma pack(pop)
static_assert(sizeof(Q0Row)==24 && sizeof(TailRow)==24 && sizeof(Source)==80 && sizeof(Bank)==384 && sizeof(Tail)==32,"packet ABI");
static_assert(sizeof(FileHeader)==1323 && sizeof(Snapshot)==869136,"bounded metadata and payload ABI");
static_assert(2*sizeof(Snapshot)+sizeof(FileHeader)+512<=2097152,"combined D2H + stored file + new log ceiling");
inline void need(bool x,const char* why){if(!x)throw std::runtime_error(why);}
inline void check(cudaError_t e,const char* why){if(e!=cudaSuccess)throw std::runtime_error(why);}
template<std::size_t N> inline void text(char (&out)[N],const std::string& in){need(in.size()<N,"M158 metadata string bound");std::memcpy(out,in.c_str(),in.size()+1);}

template<class N40,class AffineReceipt>
__global__ void take_q0(Snapshot* out,const riecoin_owned_bank::Header* h,
 const riecoin_owned_bank::Ticket* tickets,riecoin_owned_bank::BankView<N40> view,
 const AffineReceipt* affine,std::uint64_t job,std::uint64_t span,std::uint64_t launch,std::uint32_t slot,std::uint32_t physical_bank) {
 const auto row=blockIdx.x*blockDim.x+threadIdx.x;
 auto& b=out->bank[slot];
 if(!row){
  b.launch_order=launch;b.generation=h->generation;b.lease=h->lease;b.job_epoch=job;
  b.published=h->published;b.sampled=h->published<Q0PerBank?h->published:Q0PerBank;
  b.record_base=slot*Q0PerBank;b.bank_state=static_cast<std::uint32_t>(h->state);
  b.affine_mode=affine[0].mode;b.phase=0;b.physical_bank_index=physical_bank; // after existing full affine-prefix guard
  for(unsigned i=0;i<4;++i){const auto& t=tickets[i];const auto& a=affine[i];
   b.source[i]={t.source.generation,t.source.sequence,t.source.origin,t.source.origin+span,
    t.offset,t.count,t.source.slot,t.source.capacity,a.rows,a.words,a.destination_rows,a.state,a.error};
  }
 }
 if(row>=h->published || row>=Q0PerBank)return;
 unsigned ordinal=4;for(unsigned i=0;i<4;++i)if(row>=tickets[i].offset && row-tickets[i].offset<tickets[i].count){ordinal=i;break;}
 const auto verdict=view.verdicts[row];
 if(ordinal==4 || verdict>1u){atomicOr(&out->q0_error,1u);return;} // invalid packet, never a production composite
 const auto identity=view.identities[row];
 out->q0[slot*Q0PerBank+row]={view.factors[row],row,identity.physical,static_cast<std::uint16_t>(slot),static_cast<std::uint8_t>(ordinal),1,verdict,0,0};
}
__global__ void take_q1(Snapshot* out,const std::uint64_t* factors,const std::uint8_t* verdicts,
 std::uint32_t count,std::uint32_t base,std::uint32_t limit,std::uint64_t ordinal,std::uint32_t slot) {
 const auto row=blockIdx.x*blockDim.x+threadIdx.x;
 if(!row)out->q1_batch[slot]={ordinal,count,limit,base,3,0,0};
 if(row>=count || row>=limit)return;
 const auto verdict=verdicts[row];if(verdict>1u){atomicOr(&out->q1_error,1u);return;}
 // Q0 physically passed before the existing immutable factor hand-off to Q1.
 out->q1[base+row]={factors[row],slot,row,3,static_cast<std::uint8_t>(1u|(verdict<<1)),1,0};
}
__global__ void take_full_five(Snapshot* out,const std::uint64_t* factors,const std::uint8_t* verdicts,
 std::uint32_t count,std::uint32_t base,std::uint32_t limit,std::uint64_t ordinal,std::uint32_t slot) {
 const auto row=blockIdx.x*blockDim.x+threadIdx.x;
 if(!row)out->tail[slot]={ordinal,count,limit,base,127,0,0};
 if(row>=count || row>=limit)return;
 std::uint8_t pass=3u; // actual Q0/Q1 passes are prerequisites of queue admission
 for(unsigned m=0;m<5;++m){const auto v=verdicts[5u*row+m];if(v>1u){atomicOr(&out->tail_error,1u);return;}if(v)pass|=static_cast<std::uint8_t>(1u<<(m+2));}
 out->post_q1[base+row]={factors[row],slot,row,127,pass,1,0};
}

class Observer {
 Snapshot* device_{};FileHeader header_{};std::string path_;
 std::uint64_t q0_launch_{},q1_batch_{},tail_batch_{};bool initialized_{},labels_{},published_{};
 std::uint32_t q1_used_{},post_used_{}; // observation only; counts already known by the ordinary tail controller
public:
 bool enabled()const{return initialized_;}
 template<class Job> void prepare(const Job& job,bool diagnostic) {
  need(!initialized_,"M158 once-only observer");
  const char* path=std::getenv("ASTRA_M158_EXPORT_FILE");
  need(path && std::strlen(path)>=4 && std::strlen(path)<=240 && path[1]==':' && (path[2]=='/' || path[2]=='\\'),"M158 explicit short absolute output path required");
  for(const char* p=path;*p;++p)need(static_cast<unsigned char>(*p)>=32 && static_cast<unsigned char>(*p)<127,"M158 ASCII output path");
  path_=path;std::memcpy(header_.magic,"M158V001",8);header_.version=1;
  header_.header_bytes=sizeof(FileHeader);header_.snapshot_bytes=sizeof(Snapshot);header_.total_bytes=sizeof(FileHeader)+sizeof(Snapshot);header_.endian_marker=0x01020304;
  header_.q0_max=header_.q1_max=header_.post_q1_max=Rows;header_.instrumentation_on=1;header_.diagnostic_native=diagnostic?1:0;
  // Lab Options supplies no chain height. Unknown is explicit, never invented0.
  header_.height_known=0;header_.height=0;header_.first=job.first;header_.end=job.end;header_.span=job.span;header_.job_epoch=job.job_epoch;header_.lease=job.lease;
  std::memcpy(header_.Bglobal,job.Bglobal,sizeof(header_.Bglobal));std::memcpy(header_.A,job.P,sizeof(header_.A));
  text(header_.order_semantics,"CPU-observed primary bank issue/row OR tail drain/row; NOT GPU completion order");
  text(header_.sampling,"Q0:first8/prefix1500;Q1/postQ1:first12000 existing rows each,at most32 batches");
  text(header_.post_q1_parent,"Q0 bank/source/physical parent NOT PROVIDED; strata independent");
  check(cudaMalloc(reinterpret_cast<void**>(&device_),sizeof(Snapshot)),"M158 observation allocation");
  try{
   check(cudaMemset(device_,0,sizeof(Snapshot)),"M158 observation initialize");
   // This target compiles --default-stream=per-thread. Publish initialization
   // ONCE before run() can launch observers on nonblocking capture/calc streams.
   check(cudaStreamSynchronize(cudaStreamPerThread),"M158 setup initialization publication fence");
   initialized_=true;
  }catch(...){cudaFree(device_);device_=nullptr;throw;}
 }
 template<class Binding> void bind(const std::string& work,const std::string& label,const std::string& runtime,
  const std::uint32_t* offsets,std::size_t n,const Binding& tail,std::uint32_t q1_offset) {
  if(!enabled())return;
  need(!labels_ && n==7 && offsets && work==tail.work_id && label==tail.template_id && tail.factor_anchor==header_.first && q1_offset==offsets[1],"M158 same monojob tail binding required");
  need(std::memcmp(header_.A,tail.primorial.data(),sizeof(header_.A))==0,"M158 actual stride A differs from tail stride");
  text(header_.work_id,work);text(header_.template_id,label);text(header_.declared_runtime_sha256,runtime);
  std::memcpy(header_.offsets,offsets,sizeof(header_.offsets));std::memcpy(header_.tail_base_at_anchor,tail.base_at_anchor.data(),sizeof(header_.tail_base_at_anchor));
  header_.tail_factor_anchor=tail.factor_anchor;header_.tail_binding_generation=tail.generation;labels_=true;
 }
 template<class N40,class Receipt> cudaError_t q0(const riecoin_owned_bank::Header* h,const riecoin_owned_bank::Ticket* tickets,
  riecoin_owned_bank::BankView<N40> view,const Receipt* affine,std::uint32_t physical_bank,cudaStream_t stream) {
  if(!enabled())return cudaSuccess;need(labels_,"M158 job labels before first sample");const auto order=++q0_launch_;
  if(order>Q0Banks)return cudaSuccess;
  take_q0<<<(Q0PerBank+255)/256,256,0,stream>>>(device_,h,tickets,view,affine,header_.job_epoch,header_.span,order,static_cast<std::uint32_t>(order-1),physical_bank);
  return cudaGetLastError();
 }
 cudaError_t q1(const std::uint64_t* factors,const std::uint8_t* verdicts,std::uint32_t count,cudaStream_t stream) {
  if(!enabled())return cudaSuccess;need(labels_ && count>0,"M158 Q1 binding/nonempty launch");const auto order=++q1_batch_,slot=order-1;
  if(slot>=TailBatches || q1_used_==Rows)return cudaSuccess;
  const auto limit=count<Rows-q1_used_?count:Rows-q1_used_,base=q1_used_;q1_used_+=limit;
  take_q1<<<(limit+255)/256,256,0,stream>>>(device_,factors,verdicts,count,base,limit,order,static_cast<std::uint32_t>(slot));
  return cudaGetLastError();
 }
 cudaError_t post_q1_full_five(const std::uint64_t* factors,const std::uint8_t* verdicts,std::uint32_t count,cudaStream_t stream) {
  if(!enabled())return cudaSuccess;need(labels_ && count>0,"M158 full-five binding/nonempty launch");const auto order=++tail_batch_,slot=order-1;
  if(slot>=TailBatches || post_used_==Rows)return cudaSuccess;
  const auto limit=count<Rows-post_used_?count:Rows-post_used_,base=post_used_;post_used_+=limit;
  take_full_five<<<(limit+255)/256,256,0,stream>>>(device_,factors,verdicts,count,base,limit,order,static_cast<std::uint32_t>(slot));
  return cudaGetLastError();
 }
 void coverage_after_existing_full_guard(std::uint64_t total,const unsigned long long* actual) {
  if(!enabled())return;header_.physical_q0_total=total;header_.affine_total_rows=actual[0];
  header_.affine_total_words=actual[1];header_.affine_total_destination_rows=actual[2];header_.affine_coverage_complete=1;
 }
 void publish_after_all_workers_exact_and_tail_drained() {
  if(!enabled())return;need(labels_ && !published_,"M158 publication once after full original terminal");
  need(header_.affine_coverage_complete==1,"M158 original full affine coverage not closed");header_.original_exact_terminal_complete=1;
  const auto began=std::chrono::steady_clock::now();
  auto snapshot=std::make_unique<Snapshot>();check(cudaMemcpy(snapshot.get(),device_,sizeof(Snapshot),cudaMemcpyDeviceToHost),"M158 terminal observation D2H");
  const auto copied=std::chrono::steady_clock::now();
  need(!snapshot->q0_error && !snapshot->q1_error && !snapshot->tail_error,"M158 invalid observation, no packet accepted");
  for(const auto& b:snapshot->bank)header_.q0_count+=b.sampled;
  for(const auto& b:snapshot->q1_batch)header_.q1_count+=b.sampled;
  for(const auto& b:snapshot->tail)header_.post_q1_count+=b.sampled;
  need(header_.q0_count<=Rows && header_.q1_count<=Rows && header_.post_q1_count<=Rows,"M158 packet count bound");
  const std::uint16_t little=1;need(*reinterpret_cast<const std::uint8_t*>(&little)==1,"M158 LE file ABI only");
  const HANDLE file=CreateFileA(path_.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  need(file!=INVALID_HANDLE_VALUE,"M158 create-new output refused");bool ok=true;DWORD n=0;
  ok=WriteFile(file,&header_,sizeof(header_),&n,nullptr)!=0 && n==sizeof(header_);
  if(ok)ok=WriteFile(file,snapshot.get(),sizeof(Snapshot),&n,nullptr)!=0 && n==sizeof(Snapshot);
  if(!CloseHandle(file))ok=false;need(ok,"M158 partial output is not a packet");
  check(cudaFree(device_),"M158 terminal observer free");device_=nullptr;published_=true;
  const auto ended=std::chrono::steady_clock::now();
  std::cout<<"phase=m158_observation_closed q0="<<header_.q0_count<<" q1="<<header_.q1_count<<" post_q1="<<header_.post_q1_count
   <<" d2h_bytes="<<sizeof(Snapshot)<<" file_bytes="<<header_.total_bytes<<" extra_prp=0 completion_order_claim=0 instrumentation_on=1"
   <<" d2h_host_ms="<<std::chrono::duration<double,std::milli>(copied-began).count()
   <<" export_total_host_ms="<<std::chrono::duration<double,std::milli>(ended-began).count()<<std::endl;
 }
 // No CUDA destructor: failure may still be draining the independent Rail.
 // At most this ONE bounded allocation lives until process/context exit on a
 // failed run. Never publish it, never free underneath a live tail callback.
};
inline Observer observer;
} // namespace m158_observation
