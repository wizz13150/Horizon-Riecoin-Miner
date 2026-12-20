#pragma once
#include "NativeBankSpool.cuh"
#include "AffineFactorSnapshot.cuh"
#include "RestoreAffineCheck.cuh"
#include "NativeGpuAxisFilter.cuh"
#include "NativeSharedGpuAxisFilter.cuh"
#include <cstdlib>
#include <cstring>
#include <iostream>
#include "NativeMemberAxisFilter.cuh"
#include <array>
#include <memory>
#include <filesystem>
#include <fstream>
#include "ProposalCheckpointMerge.hpp"
namespace riecoin_r168 {
template<class Bank> class FactorPlan {
 using Snapshot=riecoin_r168_native_spool::Snapshot<Bank>;
 using IdentityArray=typename std::decay<decltype(Bank{}.identities)>::type;
 using N40=typename std::remove_pointer<decltype(Bank{}.view.candidates)>::type;
 struct Record {Snapshot snapshot;std::vector<u64> witnesses;std::vector<riecoin_r213::WideWitness> member_witnesses;};
 std::vector<Record> records_;Domain domain_;unsigned capacity_;u64 next_input_,rows_{};
 u64 *roundtrip_{};unsigned* error_{};unsigned long long* checked_{};
 cudaStream_t stream_;bool healthy_=true,sealed_{},filtered_{};std::size_t next_restore_{};
 u64 divisions_{},certified_{},primes_{},pages_{},oracle_words_{},oracle_primes_{};
 bool members_started_{},members_mode_{};
 u64 member_proposals_{},member_discarded_{};
 void ck(cudaError_t e){if(e!=cudaSuccess){healthy_=false;throw std::runtime_error("R168 factor plan CUDA="+std::to_string(int(e)));}}
 static void need(bool b){if(!b)throw std::runtime_error("R168 factor-retention contract refusal");}
 unsigned blocks(u64 n)const{return unsigned(std::max<u64>(1,(n+255)/256));}
public:
 class StorageProof {
  IdentityArray identities_;friend class FactorPlan;
  explicit StorageProof(IdentityArray ids):identities_(ids){}
 public:
  bool covers(m129_bank_export::Identity expected)const{
   for(const auto& id:identities_)if(m129_bank_export::same(id,expected))return true;return false;
  }
 };
 struct Restored {u64 rows{},generation{};const u64* witnesses{};};
 struct RestoredMembers {u64 rows{},generation{};const riecoin_r213::WideWitness* packed{};u64 packed_count{};};
 FactorPlan(Domain domain,unsigned capacity,cudaStream_t stream)
  :domain_(domain),capacity_(capacity),next_input_(domain.begin),stream_(stream){
  need(domain.job&&domain.epoch&&domain.begin<domain.end&&capacity&&stream);
  try{ck(cudaMalloc(&roundtrip_,std::size_t(capacity)*8));ck(cudaMalloc(&error_,4));ck(cudaMalloc(&checked_,16));}
  catch(...){close();throw;}
 }
 FactorPlan(const FactorPlan&)=delete;
 ~FactorPlan(){close();}
 void close()noexcept{
  if(!healthy_)return;
  if(stream_&&cudaStreamSynchronize(stream_)!=cudaSuccess){healthy_=false;return;}
  for(void* p:{static_cast<void*>(roundtrip_),static_cast<void*>(error_),static_cast<void*>(checked_)})
   if(p&&cudaFree(p)!=cudaSuccess){healthy_=false;return;}
  roundtrip_=nullptr;error_=nullptr;checked_=nullptr;
 }
 StorageProof save(const Bank& bank,const m129_affine_capture_v1::JobAffine* job){
  need(!sealed_&&!filtered_);
  auto snapshot=Snapshot::capture_factors_only(bank,capacity_,stream_);const auto tag=snapshot.tag();
  need(tag.job==domain_.job&&tag.lease==domain_.epoch&&tag.begin==next_input_&&tag.end<=domain_.end);
  // Bound retained host payload (F+witness) to1.6GB, plus bounded filter slices.
  need(rows_<=100000000ull&&tag.rows<=100000000ull-rows_);
  std::vector<u64> factors;snapshot.append_factors(factors);
  if(!factors.empty())ck(cudaMemcpyAsync(roundtrip_,factors.data(),factors.size()*8,cudaMemcpyHostToDevice,stream_));
  ck(cudaMemsetAsync(error_,0,4,stream_));ck(cudaMemsetAsync(checked_,0,16,stream_));
  riecoin_r168_factor_snapshot::compare_retained_factors<<<blocks(tag.rows),256,0,stream_>>>(
    job,bank.header,tag.sequence,tag.lease,tag.job,bank.view.candidates,bank.view.factors,
    roundtrip_,bank.view.slots,unsigned(tag.rows),error_,checked_);ck(cudaGetLastError());
  unsigned error=0;unsigned long long checked=0;
  ck(cudaMemcpyAsync(&error,error_,4,cudaMemcpyDeviceToHost,stream_));
  ck(cudaMemcpyAsync(&checked,checked_,8,cudaMemcpyDeviceToHost,stream_));ck(cudaStreamSynchronize(stream_));
  need(!error&&checked==tag.rows);
  const auto ids=snapshot.identities();records_.push_back({std::move(snapshot),{}});
  next_input_=tag.end;rows_+=tag.rows;return StorageProof(ids);
 }
 void seal(u64 end){need(!sealed_&&end==next_input_&&end<=domain_.end);sealed_=true;}
 static bool shared_axis_requested(){
  const char* v=std::getenv("ASTRA_R196_SHARED_AXIS");return v&&v[0]=='1'&&!v[1];
 }
 void filter_shared(const std::vector<DivisorRange>& ranges,const std::uint32_t* B,unsigned bw,
   const std::uint32_t* P,unsigned pw,bool qualification){
  need(sealed_&&!filtered_&&!members_started_&&!ranges.empty());
  struct Region {std::size_t begin,end;u64 rows;};
  std::vector<Region> regions;
  std::vector<std::unique_ptr<SharedGpuAxisFilter>> stages;
  std::vector<SharedGpuAxisFilter*> views;
  std::size_t begin=0;u64 total=0;
  while(begin<records_.size()){
   std::size_t end=begin;u64 rows=0;
   while(end<records_.size()&&records_[end].snapshot.tag().rows<=(u64(1)<<25)-rows){
    rows+=records_[end].snapshot.tag().rows;++end;
   }
   need(end>begin&&regions.size()<4&&rows<=100000000ull-total);
   std::vector<u64> factors;factors.reserve(std::size_t(rows));
   for(auto i=begin;i<end;++i)records_[i].snapshot.append_factors(factors);
   Domain slice{domain_.job,domain_.epoch,records_[begin].snapshot.tag().begin,records_[end-1].snapshot.tag().end};
   stages.emplace_back(new SharedGpuAxisFilter(factors.data(),rows,slice,stream_,qualification));
   views.push_back(stages.back().get());regions.push_back({begin,end,rows});
   total+=rows;begin=end;
  }
  need(total==rows_);
  if(regions.empty()){need(!rows_);filtered_=true;return;}
  auto batch=SharedGpuAxisFilter::run_many(views,ranges,B,bw,P,pw);
  need(batch.pools.size()==regions.size());
  for(std::size_t k=0;k<regions.size();++k){
   const auto region=regions[k];auto& result=batch.pools[k];
   need(result.input_rows==region.rows&&result.witnesses.size()==region.rows);
   std::size_t offset=0;
   for(auto i=region.begin;i<region.end;++i){
    const auto count=std::size_t(records_[i].snapshot.tag().rows);
    if(count)records_[i].witnesses.assign(result.witnesses.begin()+offset,result.witnesses.begin()+offset+count);
    else records_[i].witnesses.clear();
    offset+=count;
   }
   need(offset==region.rows);
   divisions_+=result.physical_divisions;certified_+=result.certified;
   primes_+=result.primes_prepared;pages_+=result.pages;
   oracle_words_+=stages[k]->oracle_words();oracle_primes_+=stages[k]->oracle_primes();
   // Bound duplicate host witness storage to one <=2^25-row slice, as before.
   std::vector<u64>().swap(result.witnesses);
  }
  need(divisions_==certified_&&certified_<=rows_&&primes_==batch.unique_preparations&&pages_==batch.pages);
  std::cout<<"phase=r196_shared_axis pools="<<regions.size()
   <<" unique_prime_preparations="<<batch.unique_preparations<<" pool_prime_visits="<<batch.pool_visits
   <<" generated_pages="<<batch.pages<<" axis_gpu_ms="<<batch.axis_gpu_ms
   <<" pooled_accept_gpu_ms="<<batch.accept_gpu_ms
   <<" timing_scope=single_original_stream_axis_then_pool_accept_not_whole_native"
   <<" same_domain_rows=1 proper_divisor_acceptance_unchanged=1\n";
  filtered_=true;
 }

 void filter(const std::vector<DivisorRange>& ranges,const std::uint32_t* B,unsigned bw,
   const std::uint32_t* P,unsigned pw,bool qualification){
  if(shared_axis_requested()){filter_shared(ranges,B,bw,P,pw,qualification);return;}
  need(sealed_&&!filtered_&&!members_started_&&!ranges.empty());std::size_t begin=0;
  while(begin<records_.size()){
   std::size_t end=begin;u64 rows=0;
   while(end<records_.size()&&records_[end].snapshot.tag().rows<=(u64(1)<<25)-rows){
    rows+=records_[end].snapshot.tag().rows;++end;}
   need(end>begin);std::vector<u64> factors;factors.reserve(std::size_t(rows));
   for(auto i=begin;i<end;++i)records_[i].snapshot.append_factors(factors);
   Domain slice{domain_.job,domain_.epoch,records_[begin].snapshot.tag().begin,records_[end-1].snapshot.tag().end};
   GpuAxisFilter stage(factors.data(),rows,slice,stream_,qualification);
   auto result=stage.run(ranges,B,bw,P,pw);need(result.input_rows==rows&&result.witnesses.size()==rows);
   std::size_t offset=0;
   for(auto i=begin;i<end;++i){const auto count=std::size_t(records_[i].snapshot.tag().rows);
    records_[i].witnesses.assign(result.witnesses.begin()+offset,result.witnesses.begin()+offset+count);offset+=count;}
   divisions_+=result.physical_divisions;certified_+=result.certified;
   primes_+=result.primes_prepared;pages_+=result.pages;
   oracle_words_+=stage.oracle_words();oracle_primes_+=stage.oracle_primes();begin=end;
  }
  need(divisions_==certified_&&certified_<=rows_);filtered_=true;
 }
 void filter_members(const std::vector<DivisorRange>& ranges,const std::uint32_t* B,unsigned bw,
   const std::uint32_t* P,unsigned pw,const std::array<unsigned,7>& offsets,
   unsigned minimum,bool qualification,u64 device_witness_budget){
  need(!shared_axis_requested()); // Q0-only shared flag remains distinct.
  const char* fast_value=std::getenv("ASTRA_R212_SHARED_MEMBERS");
  const bool fast=fast_value&&fast_value[0]=='1'&&!fast_value[1];
  need(!fast_value||!std::strcmp(fast_value,"0")||fast);
  need(sealed_&&!filtered_&&!members_started_&&!ranges.empty());members_started_=true;
  // Preserve the existing 1.6GB RETAINED-payload bound. The finite dense
  // producer slice has a separate explicit caller-accounted device budget.
  const u64 retained_limit=1600000000ull;
  need(rows_<=retained_limit/24); // F8B + reserved Q0wide16B/row, unchanged1.6GB hostretention cap
  const u64 entry_budget=(retained_limit-rows_*8)/sizeof(riecoin_r213::WideWitness);
  u64 entries=0,processed=0;std::size_t begin=0;
  std::vector<riecoin_r168_members::ProposedMembers> shared_results;
  u64 shared_words=0,shared_primes=0;std::size_t shared_index=0;
  if(fast){
   std::vector<std::unique_ptr<riecoin_r168_members::MemberAxisFilter>> owned;
   std::vector<riecoin_r168_members::MemberAxisFilter*> views;
   for(std::size_t first=0;first<records_.size();){
    std::size_t end=first;u64 n=0;
    while(end<records_.size()&&records_[end].snapshot.tag().rows<=(u64(1)<<25)-n){n+=records_[end].snapshot.tag().rows;++end;}
    need(end>first&&owned.size()<4);std::vector<u64> factors;factors.reserve(std::size_t(n));
    for(auto i=first;i<end;++i)records_[i].snapshot.append_factors(factors);
    riecoin_r168_members::Binding b{};b.domain={domain_.job,domain_.epoch,records_[first].snapshot.tag().begin,records_[end-1].snapshot.tag().end};
    b.generation=records_[first].snapshot.tag().sequence;b.minimum=minimum;
    for(unsigned m=0;m<7;++m)b.offsets[m]=offsets[m];
    owned.emplace_back(new riecoin_r168_members::MemberAxisFilter(factors.data(),n,b,stream_,qualification,device_witness_budget));
    views.push_back(owned.back().get());first=end;
   }
   auto batch=riecoin_r168_members::MemberAxisFilter::run_many(views,ranges,B,bw,P,pw);
   for(const auto& stage:owned){shared_words+=stage->oracle_words();shared_primes+=stage->oracle_primes();}
   std::cout<<"phase=r212_shared_members pools="<<views.size()<<" unique_prime_preparations="<<batch.unique_preparations
    <<" pool_prime_visits="<<batch.pool_visits<<" generated_pages="<<batch.pages<<" proposals_not_certificates=1 full_cost_in_wall=1\n";
   shared_results=std::move(batch.pools);
  }

  while(begin<records_.size()){
   std::size_t end=begin;u64 rows=0;
   const u64 pool_rows=u64(1)<<25; // Same source grouping as measured Q0 path.
   while(end<records_.size()&&records_[end].snapshot.tag().rows<=pool_rows-rows){
    rows+=records_[end].snapshot.tag().rows;++end;}
   need(end>begin);std::vector<u64> factors;factors.reserve(std::size_t(rows));
   for(auto i=begin;i<end;++i)records_[i].snapshot.append_factors(factors);
   riecoin_r168_members::Binding binding{};
   binding.domain={domain_.job,domain_.epoch,records_[begin].snapshot.tag().begin,records_[end-1].snapshot.tag().end};
   binding.generation=records_[begin].snapshot.tag().sequence;binding.minimum=minimum;
   for(unsigned m=0;m<7;++m)binding.offsets[m]=offsets[m];
   std::unique_ptr<riecoin_r168_members::MemberAxisFilter> stage;
   riecoin_r168_members::ProposedMembers proposed;
   if(fast){need(shared_index<shared_results.size());proposed=std::move(shared_results[shared_index++]);}
   else {stage.reset(new riecoin_r168_members::MemberAxisFilter(factors.data(),rows,binding,stream_,qualification,device_witness_budget));proposed=stage->run(ranges,B,bw,P,pw);}
   need(proposed.input_rows==rows&&proposed.q0.size()==rows);
   std::size_t offset=0;
   // Reserve room for EVERY possible later Q0 witness. Optional proposals may
   // fall back to UNKNOWN at the bound, never to a fabricated composite/pass.
   for(auto i=begin;i<end;++i){auto& record=records_[i];const auto n=record.snapshot.tag().rows;
    std::size_t nonzero=0;
    for(unsigned row=0;row<n;++row)nonzero+=proposed.q0[offset+row]!=0;
    record.member_witnesses.reserve(nonzero);
    for(unsigned row=0;row<n;++row)if(const auto p=proposed.q0[offset+row]){
     const riecoin_r213::WideWitness packed{p,row,0};need(riecoin_r213::valid(packed,n));
     need(entries<entry_budget);record.member_witnesses.push_back(packed);++entries;++member_proposals_;++certified_;
    }
    offset+=std::size_t(n);
   }
   const u64 future_q0=rows_-processed-rows;
   std::vector<u64> prefix(end-begin+1),nonzero(end-begin),allowed(end-begin),used(end-begin);
   for(auto i=begin;i<end;++i)prefix[i-begin+1]=prefix[i-begin]+records_[i].snapshot.tag().rows;
   const auto record_for=[&](unsigned row){
    return std::size_t(std::upper_bound(prefix.begin(),prefix.end(),u64(row))-prefix.begin()-1);
   };
   for(const auto w:proposed.optional){
    need(riecoin_r213::valid(w,rows)&&w.member>0);
    ++nonzero[record_for(w.row)];
   }
   u64 free_entries=entry_budget-future_q0-entries;
   for(auto i=begin;i<end;++i){const auto j=i-begin;
    allowed[j]=std::min(nonzero[j],free_entries);free_entries-=allowed[j];
    records_[i].member_witnesses.reserve(records_[i].member_witnesses.size()+std::size_t(allowed[j]));
   }
   for(const auto w:proposed.optional){
    need(riecoin_r213::valid(w,rows));const auto j=record_for(w.row);
    if(used[j]>=allowed[j]){++member_discarded_;continue;}
    const riecoin_r213::WideWitness packed{w.divisor,unsigned(w.row-prefix[j]),w.member};need(riecoin_r213::valid(packed,prefix[j+1]-prefix[j]));
    records_[begin+j].member_witnesses.push_back(packed);++used[j];++entries;++member_proposals_;
   }
   member_discarded_+=proposed.optional_unknown;
   primes_+=proposed.primes_prepared;pages_+=proposed.pages;
   if(stage){oracle_words_+=stage->oracle_words();oracle_primes_+=stage->oracle_primes();}
   processed+=rows;begin=end;
  }
  if(fast){need(shared_index==shared_results.size());oracle_words_+=shared_words;oracle_primes_+=shared_primes;}
  need(processed==rows_&&entries==member_proposals_&&entries<=entry_budget);
  u64 allocated_entries=0;for(const auto& r:records_)allocated_entries+=r.member_witnesses.capacity();
  need(allocated_entries<=entry_budget);
  members_mode_=true;filtered_=true;
 }
 bool remaining()const{return filtered_&&next_restore_<records_.size();}
private:
 Restored restore_next_impl(Bank& bank,const m129_affine_capture_v1::JobAffine* job){
  need(remaining()&&!bank.cold);auto& r=records_[next_restore_];const auto tag=r.snapshot.tag();
  r.snapshot.restore_metadata_only(bank,capacity_,stream_);
  std::vector<u64> factors;r.snapshot.append_factors(factors);
  if(tag.rows)ck(cudaMemcpyAsync(bank.view.factors,factors.data(),std::size_t(tag.rows)*8,cudaMemcpyHostToDevice,stream_));
  ck(cudaMemsetAsync(error_,0,4,stream_));ck(cudaMemsetAsync(checked_,0,16,stream_));
  riecoin_r168_factor_snapshot::regenerate<<<blocks(tag.rows),256,0,stream_>>>(job,bank.header,
   bank.tickets,bank.affine,bank.view.factors,bank.view.candidates,bank.view.slots,bank.view.identities,bank.view.verdicts,error_);
  ck(cudaGetLastError());
  riecoin_r168_restore::verify<<<blocks(tag.rows),256,0,stream_>>>(job,bank.header,bank.tickets,bank.affine,
   bank.view.candidates,bank.view.factors,bank.view.slots,bank.view.identities,tag.sequence,tag.lease,tag.job,
   capacity_,error_,checked_,checked_+1);ck(cudaGetLastError());
  unsigned error=0;unsigned long long checked[2]{};
  ck(cudaMemcpyAsync(&error,error_,4,cudaMemcpyDeviceToHost,stream_));
  ck(cudaMemcpyAsync(checked,checked_,16,cudaMemcpyDeviceToHost,stream_));ck(cudaStreamSynchronize(stream_));
     if(error||checked[0]!=tag.rows||checked[1]!=tag.rows*40){
    std::cerr<<"phase=r223_restore_guard_refusal error_mask="<<error
      <<" checked_rows="<<checked[0]<<" checked_words="<<checked[1]
      <<" expected_rows="<<tag.rows<<" expected_words="<<tag.rows*40<<std::endl;
    need(false);
   }
  ck(cudaEventRecord(bank.captured,stream_));++next_restore_;
  return {tag.rows,tag.sequence,r.witnesses.empty()?nullptr:r.witnesses.data()};
 }
public:
 Restored restore_next(Bank& bank,const m129_affine_capture_v1::JobAffine* job){
  need(!members_mode_);return restore_next_impl(bank,job);
 }
 RestoredMembers restore_members_next(Bank& bank,const m129_affine_capture_v1::JobAffine* job){
  need(members_mode_&&remaining());const auto& wide=records_[next_restore_].member_witnesses;const auto n=wide.size();const auto* ptr=wide.empty()?nullptr:wide.data();
  const auto r=restore_next_impl(bank,job);return {r.rows,r.generation,ptr,u64(n)};
 }
 u64 member_proposals()const{return member_proposals_;}
 u64 member_unknown_fallbacks()const{return member_discarded_;}
 std::vector<u64> export_member_factors()const{
  need(filtered_&&members_mode_);std::vector<u64> out;out.reserve(std::size_t(rows_));
  for(const auto& record:records_)record.snapshot.append_factors(out);return out;
 }
 // Allocation metadata ONLY, never an arithmetic certificate. The GPU still
 // independently audits every proposal and checks the actual pending count.
 u64 potential_optional_pending()const{
  need(filtered_&&members_mode_);u64 total=0;
  for(const auto& record:records_){
   const auto rows=record.snapshot.tag().rows;need(rows<=capacity_);
   std::vector<unsigned char> masks(std::size_t(rows),0);
   for(const auto& w:record.member_witnesses){
    need(riecoin_r213::valid(w,rows));const unsigned bit=1u<<w.member;
    need(!(masks[w.row]&bit));masks[w.row]|=bit;
   }
   for(unsigned mask:masks){unsigned optional=mask&124u,count=0;
    for(;optional;optional&=optional-1)++count;
    if(!(mask&3u)&&count&&count<=2)++total;
   }
  }
  return total;
 }
 u64 saved_banks()const{return records_.size();}u64 input_rows()const{return rows_;}
 u64 last_rows()const{need(!records_.empty());return records_.back().snapshot.tag().rows;}
 u64 certified()const{return certified_;}u64 divisions()const{return divisions_;}
 u64 primes()const{return primes_;}u64 pages()const{return pages_;}
 u64 oracle_words()const{return oracle_words_;}u64 oracle_primes()const{return oracle_primes_;}
 u64 prefix_end()const{return next_input_;}
#include "FactorPlanCheckpointMethods.inc"
};
} // namespace riecoin_r168
