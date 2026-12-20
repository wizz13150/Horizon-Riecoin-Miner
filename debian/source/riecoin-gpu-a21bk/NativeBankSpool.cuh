#pragma once
#include "ExactBankSpool.hpp"
#include <cuda_runtime.h>
#include <array>
#include <type_traits>
#include <vector>
// Include after the ORIGINAL DeviceBankBridge/AffineCaptureGuard declarations.
namespace riecoin_r168_native_spool {
inline void ck(cudaError_t e){if(e!=cudaSuccess)throw std::runtime_error("R168 bank spool CUDA refusal");}
template<class Bank> class Snapshot {
 using H=typename std::remove_pointer<decltype(Bank{}.header)>::type;
 using T=typename std::remove_pointer<decltype(Bank{}.tickets)>::type;
 using A=typename std::remove_pointer<decltype(Bank{}.affine)>::type;
 using I=typename std::decay<decltype(Bank{}.identities)>::type;
 struct Meta {H header{};T tickets[4]{};A affine[4]{};std::uint32_t guard[12]{};
  std::uint64_t job{};I identities{};};
 static_assert(std::is_trivially_copyable<Meta>::value,"Native metadata must be raw-copyable");
 Meta meta_{};std::array<std::vector<unsigned char>,4> data_{};
 std::array<std::uint64_t,4> sizes_{};
 riecoin_r168_spool::Tag tag_{};
 void validate(unsigned capacity)const{
  using S=decltype(meta_.header.state);const auto& h=meta_.header;
  riecoin_r168_spool::need(h.state==S::sealed&&h.sources==4&&h.pending==0&&
   h.capacity==capacity&&h.reserved==h.published&&h.published<=capacity&&
   h.generation==tag_.sequence&&h.lease==tag_.lease&&h.published==tag_.rows&&meta_.job==tag_.job);
  std::uint64_t count=0;
  for(unsigned i=0;i<4;++i){const auto& t=meta_.tickets[i];const auto& r=meta_.affine[i];
   const auto& id=meta_.identities[i];
   riecoin_r168_spool::need(t.bank_generation==tag_.sequence&&t.lease==tag_.lease&&
    t.offset==count&&t.committed==1&&t.count<=t.source.capacity&&
    id.bank_generation==tag_.sequence&&id.job==tag_.job&&id.lease==tag_.lease&&
    id.source_sequence==t.source.sequence&&id.source_generation==t.source.generation&&
    id.source_slot==t.source.slot&&id.origin==t.source.origin&&id.origin<id.end&&
    r.job_epoch==tag_.job&&r.lease==tag_.lease&&r.bank_generation==tag_.sequence&&
    r.sequence==id.source_sequence&&r.source_generation==id.source_generation&&
    r.origin==id.origin&&r.end==id.end&&r.source_slot==id.source_slot&&r.count==t.count&&
    r.error==0&&r.state==m129_affine_capture_v1::FullChecked&&
    r.mode==static_cast<unsigned>(m129_affine_capture_v1::Mode::FullDestinationQualification)&&
    r.rows==t.count&&r.destination_rows==t.count&&r.words==std::uint64_t(t.count)*40&&
    meta_.guard[i*3]==0&&meta_.guard[i*3+2]==0);
   if(i)riecoin_r168_spool::need(meta_.identities[i-1].end==id.origin);
   count+=t.count;
  }
  riecoin_r168_spool::need(count==tag_.rows&&meta_.identities[0].origin==tag_.begin&&
    meta_.identities[3].end==tag_.end);
 }
 auto segments(){return std::array<riecoin_r168_spool::Segment,6>{{
  {data_[0].data(),data_[0].size()},{data_[1].data(),data_[1].size()},
  {data_[2].data(),data_[2].size()},{data_[3].data(),data_[3].size()},
  {&meta_,sizeof(meta_)},{nullptr,0}}};}
public:
 class DurableProof {
  I identities_;riecoin_r168_spool::Tag tag_;
  friend class Snapshot;
  DurableProof(I identities,riecoin_r168_spool::Tag tag):identities_(identities),tag_(tag){}
 public:
  const auto& tag()const{return tag_;}
  bool covers(m129_bank_export::Identity expected)const{
   for(const auto& id:identities_)if(m129_bank_export::same(id,expected))return true;
   return false;
  }
 };
 const auto& tag()const{return tag_;}
 const auto& identities()const{return meta_.identities;}
 std::uint64_t serialized_bytes()const{
  std::uint64_t n=sizeof(Meta)+sizeof(riecoin_r168_spool::Header);
  for(auto x:sizes_)n+=x;return n;
 }
 void append_factors(std::vector<std::uint64_t>& out)const{
  riecoin_r168_spool::need(data_[1].size()==tag_.rows*8);
  const auto before=out.size();out.resize(before+std::size_t(tag_.rows));
  if(tag_.rows)std::memcpy(out.data()+before,data_[1].data(),std::size_t(tag_.rows)*8);
 }
 static Snapshot capture(const Bank& b,unsigned capacity,cudaStream_t stream,bool factors_only=false){
  // Cold source leases need the real old native cold guard. NEVER spill them.
  riecoin_r168_spool::need(!b.cold&&capacity&&stream);Snapshot s;
  ck(cudaStreamWaitEvent(stream,b.captured,0));
  ck(cudaMemcpyAsync(&s.meta_.header,b.header,sizeof(H),cudaMemcpyDeviceToHost,stream));
  ck(cudaMemcpyAsync(s.meta_.tickets,b.tickets,sizeof(s.meta_.tickets),cudaMemcpyDeviceToHost,stream));
  ck(cudaMemcpyAsync(s.meta_.affine,b.affine,sizeof(s.meta_.affine),cudaMemcpyDeviceToHost,stream));
  ck(cudaMemcpyAsync(s.meta_.guard,b.guard3,sizeof(s.meta_.guard),cudaMemcpyDeviceToHost,stream));
  ck(cudaMemcpyAsync(&s.meta_.job,b.job_stamp,8,cudaMemcpyDeviceToHost,stream));
  ck(cudaStreamSynchronize(stream));s.meta_.identities=b.identities;
  s.tag_={b.identities[0].job,b.identities[0].lease,b.generation,
          b.identities[0].origin,b.identities[3].end,s.meta_.header.published};
  s.validate(capacity);const std::uint64_t n=s.tag_.rows;
  using N=typename std::remove_pointer<decltype(b.view.candidates)>::type;
  using RI=typename std::remove_pointer<decltype(b.view.identities)>::type;
  static_assert(sizeof(N)==160,"Preserve actual N40 bytes");
  const void* pointers[4]={b.view.candidates,b.view.factors,b.view.slots,b.view.identities};
  const std::uint64_t sizes[4]={n*sizeof(N),n*8,n*4,n*sizeof(RI)};
  for(unsigned i=0;i<4;++i){const auto bytes=(factors_only&&i!=1)?0ull:sizes[i];s.sizes_[i]=bytes;s.data_[i].resize(static_cast<std::size_t>(bytes));
   if(bytes)ck(cudaMemcpyAsync(s.data_[i].data(),pointers[i],bytes,cudaMemcpyDeviceToHost,stream));}
  ck(cudaStreamSynchronize(stream));return s;
 }
 static Snapshot capture_factors_only(const Bank& b,unsigned capacity,cudaStream_t stream){
  return capture(b,capacity,stream,true);
 }
 void restore_metadata_only(Bank& b,unsigned capacity,cudaStream_t stream)const{
  validate(capacity);riecoin_r168_spool::need(stream&&!b.cold);
  ck(cudaMemcpyAsync(b.header,&meta_.header,sizeof(H),cudaMemcpyHostToDevice,stream));
  ck(cudaMemcpyAsync(b.tickets,meta_.tickets,sizeof(meta_.tickets),cudaMemcpyHostToDevice,stream));
  ck(cudaMemcpyAsync(b.affine,meta_.affine,sizeof(meta_.affine),cudaMemcpyHostToDevice,stream));
  ck(cudaMemcpyAsync(b.guard3,meta_.guard,sizeof(meta_.guard),cudaMemcpyHostToDevice,stream));
  ck(cudaMemcpyAsync(b.job_stamp,&meta_.job,8,cudaMemcpyHostToDevice,stream));
  b.identities=meta_.identities;b.generation=tag_.sequence;
  ck(cudaStreamSynchronize(stream)); // this descriptor owns the host DMA source
 }
 DurableProof write(const std::wstring& path,std::uint64_t limit){
  auto v=segments();riecoin_r168_spool::Segment a[6];for(unsigned i=0;i<6;++i)a[i]=v[i];
  riecoin_r168_spool::write_record(path,tag_,a,limit);
  return DurableProof(meta_.identities,tag_);
 }
 void read(const std::wstring& path,unsigned capacity,std::uint64_t limit){
  // Expected sizes/tag come from this OWNER manifest, never an untrusted file.
  std::uint64_t total=sizeof(Meta);riecoin_r168_spool::need(total<=limit);
  for(unsigned i=0;i<4;++i){riecoin_r168_spool::need(sizes_[i]<=limit-total);
   total+=sizes_[i];data_[i].resize(static_cast<std::size_t>(sizes_[i]));}
  auto v=segments();riecoin_r168_spool::Segment a[6];for(unsigned i=0;i<6;++i)a[i]=v[i];
  riecoin_r168_spool::read_record(path,tag_,a,limit);validate(capacity);
 }
 void drop_payload_keep_manifest(){
  for(auto& v:data_)std::vector<unsigned char>().swap(v);
 }
 void restore(Bank& b,unsigned capacity,cudaStream_t stream)const{
  validate(capacity);riecoin_r168_spool::need(stream&&!b.cold);
  void* pointers[4]={b.view.candidates,b.view.factors,b.view.slots,b.view.identities};
  for(unsigned i=0;i<4;++i)if(!data_[i].empty())
   ck(cudaMemcpyAsync(pointers[i],data_[i].data(),data_[i].size(),cudaMemcpyHostToDevice,stream));
  ck(cudaMemcpyAsync(b.header,&meta_.header,sizeof(H),cudaMemcpyHostToDevice,stream));
  ck(cudaMemcpyAsync(b.tickets,meta_.tickets,sizeof(meta_.tickets),cudaMemcpyHostToDevice,stream));
  ck(cudaMemcpyAsync(b.affine,meta_.affine,sizeof(meta_.affine),cudaMemcpyHostToDevice,stream));
  ck(cudaMemcpyAsync(b.guard3,meta_.guard,sizeof(meta_.guard),cudaMemcpyHostToDevice,stream));
  ck(cudaMemcpyAsync(b.job_stamp,&meta_.job,8,cudaMemcpyHostToDevice,stream));
  b.identities=meta_.identities;b.generation=tag_.sequence;
  ck(cudaEventRecord(b.captured,stream));
  ck(cudaStreamSynchronize(stream)); // host buffers remain alive through real DMA
  // This is actual restored-copy completion, NOT a fake PRP phase4 or tail ACK.
  // Caller must recheck every restored N40 against the original immutable job,
  // then perform real native/tail work before granting any result/retire credit.
 }
};
} // namespace riecoin_r168_native_spool
