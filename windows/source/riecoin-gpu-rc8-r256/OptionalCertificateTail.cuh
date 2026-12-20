#pragma once
// Include in the ORIGINAL native stage, after DeviceTailCounted.cuh. Reuses
// original Queue, CountView, pack_relative64, scans, commits and classify.
namespace m168_certificate_tail {
using ::m157_device_count::CountView;
using u64=std::uint64_t;
struct Table {
 const u64* factors{};const unsigned* masks{};u64 rows{};
 ::riecoin_r168_members::Binding expected{};
 const ::riecoin_r168_members::Binding* current{};
 ::riecoin_r225::PendingPair* pending{};
 unsigned* writable_masks{};
 ::riecoin_r168_members::Counts* productive_counts{};
 const std::uint32_t* reference_candidates{}; // qualification only, dense ORIGINAL bank limbs
 bool lazy_reference{};
 const unsigned* reference_indices{};unsigned reference_capacity{},reference_words{};
};
struct Stats {
 unsigned long long certified_skip[6]{},quorum_rows{},lookups{},missing{};
 unsigned long long late_productive[5]{},late_reference[5]{},late_resolved_rows{},late_reference_words{};
};
static constexpr u64 NoTableRow=~u64(0);
__device__ inline u64 lookup_row(Table t,u64 factor,CountView view,Stats* stats) {
 if(!t.rows)return NoTableRow; // Cold/empty table: original exact PRP, not rejection.
 atomicAdd(&stats->lookups,1ull);
 if(!t.factors||!t.masks||!t.current||!::riecoin_r168_members::same(t.expected,*t.current)) {
  ::m157_device_count::poison(view,0x10000000u);return NoTableRow;
 }
 if(factor<t.expected.domain.begin||factor>=t.expected.domain.end)return NoTableRow;
 const auto row=::riecoin_r168::lower_bound(t.factors,t.rows,factor);
 if(row==t.rows||t.factors[row]!=factor){atomicAdd(&stats->missing,1ull);return NoTableRow;}
 return row;
}
__device__ inline unsigned lookup(Table t,u64 factor,CountView view,Stats* stats) {
 const auto row=lookup_row(t,factor,view,stats);if(row==NoTableRow)return 0;
 const auto mask=t.masks[row];
 if(mask&~127u){::m157_device_count::poison(view,0x10000000u);return 0;}
 return mask;
}
// Reuse the ORIGINAL optional workspace before its original construction.
// Qualification compares every limb with the ORIGINAL captured bank candidate,
// not with another affine-root calculation or a probabilistic digest.
__global__ void prepare_lazy_optional(rlow_q1_tail::DeviceQueue queue,CountView rows,
 const Table* table,Stats* stats,u64* global_rows,cgbn_mem_t<1280u>* workspace,
 const cgbn_mem_t<1280u>* base,const cgbn_mem_t<1280u>* P,u64 anchor){
 unsigned n=0;if(!m157_counted_tail::row_count(rows,queue.capacity,n))return;
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;
 if(row>=n||!::m157_device_count::healthy(rows))return;
 global_rows[row]=NoTableRow;
 if(*queue.count!=n){m157_counted_tail::fail(rows,queue,16u);return;}
 const auto t=*table;const auto factor=queue.factors[row];
 const auto original=lookup_row(t,factor,rows,stats);
 if(original==NoTableRow||!::m157_device_count::healthy(rows))return;
 if(!t.pending||!t.writable_masks||!t.productive_counts||t.writable_masks!=t.masks){
  ::m157_device_count::poison(rows,0x04000000u);return;}
 const auto p=t.pending[original];
 if(!p.word[0]){if(p.word[1])::m157_device_count::poison(rows,0x04000000u);return;}
 unsigned previous=0;
 for(unsigned at=0;at<2;++at)if(p.word[at]){
  unsigned member=0;u64 divisor=0;
  if(!::riecoin_r225::unpack_optional(p.word[at],member,divisor)||
     !::riecoin_r213::valid_member_divisor(member,divisor)||(at&&member<=previous)){
   ::m157_device_count::poison(rows,0x04000000u);return;}
  previous=member;
 }
 if((t.masks[original]&~127u)||(t.masks[original]&3u)||factor<anchor||
    !rlow_q1_tail::pack_relative64(workspace[row]._limbs,base->_limbs,P->_limbs,factor-anchor,0)){
  ::m157_device_count::poison(rows,0x04000000u);return;}
 if(t.lazy_reference){
  if(!t.reference_candidates||!t.reference_indices||!t.reference_words||t.reference_words>40){::m157_device_count::poison(rows,0x04000000u);return;}
  const unsigned ref=t.reference_indices[original];
  if(ref>=t.reference_capacity){::m157_device_count::poison(rows,0x04000000u);return;}
  for(unsigned word=0;word<40;++word)if(workspace[row]._limbs[word]!=(word<t.reference_words?t.reference_candidates[u64(ref)*t.reference_words+word]:0u)){
   ::m157_device_count::poison(rows,0x00800000u);return;}
  atomicAdd(&stats->late_reference_words,40ull);
 }
 global_rows[row]=original;
}
struct LateActualN40Verifier {
 const std::uint32_t* candidate;const unsigned* offsets;
 ::riecoin_r168_members::Counts* counts;Stats* stats;CountView view;bool reference;
 __device__ bool operator()(unsigned member,u64 divisor){
  atomicAdd(reinterpret_cast<unsigned long long*>(&counts->divisions[member]),1ull);
  atomicAdd(stats->late_productive+member-2,1ull);
  const bool proper=::riecoin_r222::proper_member_divisor(candidate,40,offsets[member],divisor);
  if(reference){
   atomicAdd(stats->late_reference+member-2,1ull);
   const bool exact=::riecoin_r168_members::proper_member_divisor(candidate,40,offsets[member],divisor);
   if(proper!=exact||!exact){::m157_device_count::poison(view,0x02000000u);return false;}
  }
  if(!proper){::m157_device_count::poison(view,0x02000000u);return false;}
  atomicAdd(reinterpret_cast<unsigned long long*>(&counts->certified[member]),1ull);return true;
 }
};
__global__ void verify_lazy_optional(rlow_q1_tail::DeviceQueue queue,CountView rows,
 const Table* table,Stats* stats,const u64* global_rows,const cgbn_mem_t<1280u>* workspace){
 unsigned n=0;if(!m157_counted_tail::row_count(rows,queue.capacity,n))return;
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;
 if(row>=n||!::m157_device_count::healthy(rows))return;
 const auto original=global_rows[row];if(original==NoTableRow)return;
 const auto t=*table;
 if(*queue.count!=n||!t.pending||!t.writable_masks||!t.productive_counts||
    original>=t.rows||t.factors[original]!=queue.factors[row]||
    !t.current||!::riecoin_r168_members::same(t.expected,*t.current)){
  ::m157_device_count::poison(rows,0x04000000u);return;}
 const auto pending=t.pending[original];
 if(!pending.word[0]){::m157_device_count::poison(rows,0x04000000u);return;}
 LateActualN40Verifier verifier{workspace[row]._limbs,t.expected.offsets,t.productive_counts,stats,rows,t.lazy_reference};
 const auto resolved=::riecoin_r225::late(pending,verifier);
 if(resolved.error!=::riecoin_r225::Error::none){::m157_device_count::poison(rows,0x02000000u);return;}
 const unsigned before=atomicOr(t.writable_masks+original,resolved.verified);
 if((before&~127u)||(before&3u)||(before&resolved.verified)){
  ::m157_device_count::poison(rows,0x04000000u);return;}
 t.pending[original]=::riecoin_r225::PendingPair{};
 atomicAdd(&stats->late_resolved_rows,1ull);
}
// Selected logical indices, not counterfeit TRUE/FALSE arithmetic inputs.
__global__ void select_q1(const u64* factors,CountView rows,unsigned capacity,
 const Table* table,Stats* stats,unsigned* selected,unsigned* selected_count,std::uint8_t* logical_flags) {
 unsigned n=0;if(!m157_counted_tail::row_count(rows,capacity,n))return;
 const auto i=blockIdx.x*blockDim.x+threadIdx.x;
 if(i>=n||!::m157_device_count::healthy(rows))return;
 const auto mask=lookup(*table,factors[i],rows,stats);
 if(!::m157_device_count::healthy(rows))return;
 if(mask&2u){logical_flags[i]=0;atomicAdd(stats->certified_skip,1ull);return;}
 logical_flags[i]=::m157_device_count::NoVerdict;
 const auto out=atomicAdd(selected_count,1u);
 if(out>=capacity){::m157_device_count::poison(rows,0x20000000u);return;}
 selected[out]=i;
}
__global__ void construct_selected_q1(const u64* factors,CountView physical,
 unsigned capacity,const unsigned* selected,const cgbn_mem_t<1280u>* base,
 const cgbn_mem_t<1280u>* P,u64 anchor,unsigned offset,cgbn_mem_t<1280u>* workspace,
 std::uint8_t* dense_flags) {
 unsigned n=0;if(!m157_counted_tail::row_count(physical,capacity,n))return;
 const auto i=blockIdx.x*blockDim.x+threadIdx.x;
 if(i>=n||!::m157_device_count::healthy(physical))return;
 dense_flags[i]=::m157_device_count::NoVerdict;
 const auto row=selected[i];
 if(row>=capacity||factors[row]<anchor||!rlow_q1_tail::pack_relative64(workspace[i]._limbs,
    base->_limbs,P->_limbs,factors[row]-anchor,offset))
  ::m157_device_count::poison(physical,0x20000000u);
}
__global__ void scatter_selected(const unsigned* selected,CountView physical,
 unsigned capacity,const std::uint8_t* dense_flags,std::uint8_t* logical_flags) {
 unsigned n=0;if(!m157_counted_tail::row_count(physical,capacity,n))return;
 const auto i=blockIdx.x*blockDim.x+threadIdx.x;
 if(i>=n||!::m157_device_count::healthy(physical))return;
 const auto slot=selected[i];const auto flag=dense_flags[i];
 if(slot>=capacity||flag>1u){::m157_device_count::poison(physical,0x20000000u);return;}
 logical_flags[slot]=flag;
}
__global__ void append_q1(const u64* factors,const std::uint8_t* flags,
 CountView view,unsigned capacity,const unsigned* prefixes,const unsigned* offsets,
 const unsigned* accepted,const unsigned* device_before,rlow_q1_tail::Frame frame,
 rlow_q1_tail::DeviceQueue queue,rlow_q1_tail::DeviceCounters c,const Table* table,Stats* stats) {
 const auto i=blockIdx.x*blockDim.x+threadIdx.x;unsigned n=0;
 if(!m157_counted_tail::row_count(view,capacity,n)||i>=n||!::m157_device_count::healthy(view))return;
 const auto before=*device_before;
 if(*queue.count!=before||before>queue.capacity||*accepted>n||*accepted>queue.capacity-before||
    factors[i]<frame.begin||factors[i]>=frame.end||flags[i]>1u) {
  m157_counted_tail::fail(view,queue,2u);return;
 }
 const auto certified=lookup(*table,factors[i],view,stats)&2u;
 if(!::m157_device_count::healthy(view))return;
 if(certified&&flags[i]){m157_counted_tail::fail(view,queue,2u);return;}
 if(!certified)atomicAdd(c.tested,1ull); // PHYSICAL Euler only.
 if(!flags[i]){const auto sample=atomicAdd(c.rejected+1u,1ull);
  if(sample<c.sample_limit)c.samples[c.sample_limit+sample]=factors[i];return;}
 const auto rank=offsets[i/m157_counted_tail::Threads]+prefixes[i];
 if(rank>=*accepted){m157_counted_tail::fail(view,queue,4u);return;}
 queue.factors[before+rank]=factors[i];
 atomicAdd(c.observed_pass,1ull);atomicAdd(c.active,1ull);atomicAdd(c.strict,1ull);
}
__global__ void select_optional(rlow_q1_tail::DeviceQueue queue,CountView rows,
 const Table* table,Stats* stats,unsigned* selected,unsigned* selected_count,
 std::uint8_t* logical_flags,std::uint8_t* quorum) {
 unsigned n=0;if(!m157_counted_tail::row_count(rows,queue.capacity,n))return;
 const auto row=blockIdx.x*blockDim.x+threadIdx.x;
 if(row>=n||!::m157_device_count::healthy(rows))return;
 if(*queue.count!=n){m157_counted_tail::fail(rows,queue,16u);return;}
 const auto mask=lookup(*table,queue.factors[row],rows,stats);
 if(!::m157_device_count::healthy(rows))return;
 // Q0 and Q1 really passed admission. Contradicting their certificates is
 // an integrity error, not a new inference or a synthetic missing verdict.
 if(mask&3u){m157_counted_tail::fail(rows,queue,16u);return;}
 const bool impossible=::riecoin_r168_members::pop7(mask&124u)>=3;
 quorum[row]=impossible?1u:0u;
 if(impossible){atomicAdd(&stats->quorum_rows,1ull);return;}
 for(unsigned member=0;member<5;++member){
  const unsigned logical=5u*row+member;
  if(mask&(1u<<(member+2))){logical_flags[logical]=0;atomicAdd(stats->certified_skip+member+1u,1ull);}
  else {
   logical_flags[logical]=::m157_device_count::NoVerdict;
   const auto out=atomicAdd(selected_count,1u);
   if(out>=5u*queue.capacity){m157_counted_tail::fail(rows,queue,16u);return;}
   selected[out]=logical;
  }
 }
}
__global__ void construct_selected_optional(rlow_q1_tail::DeviceQueue queue,
 CountView physical,const unsigned* selected,const cgbn_mem_t<1280u>* base,
 const cgbn_mem_t<1280u>* P,u64 anchor,const unsigned* offsets6,
 cgbn_mem_t<1280u>* workspace,std::uint8_t* dense_flags) {
 unsigned n=0;if(!m157_counted_tail::row_count(physical,5u*queue.capacity,n))return;
 const auto i=blockIdx.x*blockDim.x+threadIdx.x;
 if(i>=n||!::m157_device_count::healthy(physical))return;
 dense_flags[i]=::m157_device_count::NoVerdict;
 const auto source=selected[i];const auto row=source/5u;
 if(row>=*queue.count||row>=queue.capacity){m157_counted_tail::fail(physical,queue,32u);return;}
 const auto f=queue.factors[row];
 if(f<anchor||!rlow_q1_tail::pack_relative64(workspace[i]._limbs,base->_limbs,P->_limbs,
     f-anchor,offsets6[source%5u+1u]))m157_counted_tail::fail(physical,queue,32u);
}
__global__ void reduce_optional(const std::uint8_t* flags,const std::uint8_t* quorum,
 CountView rows,rlow_q1_tail::DeviceQueue queue,rlow_q1_tail::DeviceCounters c,const Table* table,Stats* stats) {
 unsigned n=0;if(!m157_counted_tail::row_count(rows,queue.capacity,n))return;
 const auto i=blockIdx.x*blockDim.x+threadIdx.x;
 if(i>=n||!::m157_device_count::healthy(rows))return;
 if(*queue.count!=n){m157_counted_tail::fail(rows,queue,64u);return;}
 // Unknown tests in quorum-rejected rows are NOT reported as composites,
 // measured passes, a fabricated rejection stage, or prefix statistics.
 if(quorum[i])return;
 const auto certified=lookup(*table,queue.factors[i],rows,stats);
 if(!::m157_device_count::healthy(rows))return;
 std::uint8_t passed=1u;
 for(unsigned m=0;m<5;++m){
  const auto flag=flags[5u*i+m];
  if(flag>1u||((certified&(1u<<(m+2)))&&flag)){m157_counted_tail::fail(rows,queue,512u);return;}
  if(!(certified&(1u<<(m+2))))atomicAdd(c.tested+m+1u,1ull);
  if(flag){passed|=std::uint8_t(1u<<(m+1));atomicAdd(c.observed_pass+m+1u,1ull);}
 }
 const auto result=rlow_q1_tail::classify(passed,63u);
 for(unsigned m=1;m<6;++m){if(result.active&(1u<<m))atomicAdd(c.active+m,1ull);if(result.strict&(1u<<m))atomicAdd(c.strict+m,1ull);}
 if(!result.complete){const auto stage=result.reject_stage;const auto sample=atomicAdd(c.rejected+stage,1ull);
  if(sample<c.sample_limit)c.samples[std::size_t(stage)*c.sample_limit+sample]=queue.factors[i];}
 else{const auto out=atomicAdd(c.complete_count,1ull);if(out>=c.complete_capacity)m157_counted_tail::fail(rows,queue,128u);else c.complete[out]=queue.factors[i];}
}
__global__ void validate_extent(CountView rows,CountView extent,rlow_q1_tail::DeviceQueue queue) {
 if(blockIdx.x||threadIdx.x)return;
 unsigned n=0,e=0;
 if(!m157_counted_tail::row_count(rows,queue.capacity,n)||
    !m157_counted_tail::row_count(extent,5u*queue.capacity,e))return;
 if(e!=5u*n)m157_counted_tail::fail(rows,queue,16u);
}
class Context {
 unsigned capacity_{};
 unsigned *selected_{},*physical_count_{};
 std::uint8_t *dense_flags_{},*quorum_{};
 Stats* stats_{};Table* table_{};
 u64* lazy_global_rows_{};
 Table persistent_table_{};bool activated_{},healthy_=true;
 cudaStream_t stream_{};
 static void must(cudaError_t e){if(e!=cudaSuccess)throw std::runtime_error("R168 member-tail allocation/runtime failure");}
 template<class T>static void allocate(T*& p,std::size_t n){must(cudaMalloc(&p,n*sizeof(T)));}
 template<class T>static void release(T*& p)noexcept{if(p)cudaFree(p);p=nullptr;}
 bool bind_stream(cudaStream_t s){
  if(!s||s==cudaStreamLegacy||s==cudaStreamPerThread)return false;
  if(stream_)return stream_==s;stream_=s;return true;
 }
public:
 explicit Context(unsigned capacity,bool reserve_lazy=false):capacity_(capacity){
  if(!capacity||capacity>UINT32_MAX/5u)throw std::runtime_error("R168 member-tail capacity");
  try{allocate(selected_,5u*capacity);allocate(physical_count_,1);allocate(dense_flags_,5u*capacity);
   allocate(quorum_,capacity);allocate(stats_,1);allocate(table_,1);
   if(reserve_lazy)allocate(lazy_global_rows_,capacity);
   must(cudaMemset(stats_,0,sizeof(Stats)));must(cudaMemset(table_,0,sizeof(Table)));
  }catch(...){healthy_=false;throw;}
 }
 Context(const Context&)=delete;
 ~Context(){close_after_drain();}
 void close_after_drain()noexcept{
  if(!healthy_)return;
  if(stream_&&cudaStreamSynchronize(stream_)!=cudaSuccess)return;
  release(selected_);release(physical_count_);release(dense_flags_);release(quorum_);release(stats_);release(table_);release(lazy_global_rows_);
 }
 bool bind_setup_stream(cudaStream_t stream){return bind_stream(stream);}
 void detach_after_actual_drain(bool healthy){healthy_=healthy_&&healthy;stream_=nullptr;}
  // Host admission has already charged the complete extra-byte budget. Called
  // once before immutable table activation, never from the asynchronous drain.
  void reserve_lazy_before_activation(){
   if(activated_||lazy_global_rows_)throw std::runtime_error("R225 late scratch ownership");
   allocate(lazy_global_rows_,capacity_);
  }
 // Exactly one activation, queued on the SAME tail stream. Factor/mask tables
 // must first have completed their producer upload. Cold factors outside the
 // admitted retained domain remain unknown before AND after this publication.
 cudaError_t activate_once(Table table,cudaStream_t stream){
  if(activated_||!table.rows||!table.factors||!table.masks||!table.current||
     !::riecoin_r168_members::valid(table.expected)||table.expected.minimum!=5||!bind_stream(stream))return cudaErrorInvalidValue;
  if(table.pending&&(!lazy_global_rows_||!table.productive_counts||
      table.writable_masks!=table.masks||(table.lazy_reference&&(!table.reference_indices||
       !table.reference_words||table.reference_words>40||(table.reference_capacity&&!table.reference_candidates)))))return cudaErrorInvalidValue;
  persistent_table_=table;activated_=true;
  return cudaMemcpyAsync(table_,&persistent_table_,sizeof(Table),cudaMemcpyHostToDevice,stream);
 }
 template<class ExactPrp>
 cudaError_t append(m157_counted_tail::AppendBuffers b,CountView rows,unsigned capacity,
  const unsigned* before,rlow_q1_tail::Frame frame,rlow_q1_tail::DeviceQueue q,
  rlow_q1_tail::DeviceCounters counters,const cgbn_mem_t<1280u>* base,
  const cgbn_mem_t<1280u>* P,u64 anchor,unsigned offset,cudaStream_t stream,ExactPrp prp){
  if(!bind_stream(stream)||q.capacity!=capacity_||capacity>capacity_||
     !m157_counted_tail::append_buffers_valid(b)||!before||!base||!P||
     !::m157_device_count::host_valid(rows,capacity,stream))return cudaErrorInvalidValue;
  const CountView physical{physical_count_,rows.error,rows.upstream_error};
  auto e=cudaMemsetAsync(physical_count_,0,4,stream);if(e!=cudaSuccess)return e;
  select_q1<<<m157_counted_tail::blocks(capacity),256,0,stream>>>(b.factors,rows,capacity,table_,stats_,selected_,physical_count_,b.flags);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  construct_selected_q1<<<m157_counted_tail::blocks(capacity),256,0,stream>>>(b.factors,physical,capacity,selected_,base,P,anchor,offset,b.workspace,dense_flags_);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  e=prp(b.workspace,dense_flags_,physical,capacity,stream);if(e!=cudaSuccess)return e;
  scatter_selected<<<m157_counted_tail::blocks(capacity),256,0,stream>>>(selected_,physical,capacity,dense_flags_,b.flags);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  m157_counted_tail::scan_flags_counted<<<m157_counted_tail::blocks(capacity),256,0,stream>>>(b.flags,rows,capacity,b.prefixes,b.chunks);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  m157_counted_tail::scan_chunks_counted<<<1,256,0,stream>>>(b.chunks,rows,capacity,b.offsets,b.accepted);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  append_q1<<<m157_counted_tail::blocks(capacity),256,0,stream>>>(b.factors,b.flags,rows,capacity,b.prefixes,b.offsets,b.accepted,before,frame,q,counters,table_,stats_);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  m157_counted_tail::commit_append_counted<<<1,1,0,stream>>>(q,rows,capacity,before,b.accepted);
  return cudaGetLastError();
 }
 template<class ExactPrp>
 cudaError_t drain(CountView rows,CountView dense_extent,rlow_q1_tail::DeviceQueue q,
  rlow_q1_tail::DeviceCounters counters,cgbn_mem_t<1280u>* workspace,std::uint8_t* flags,
  const cgbn_mem_t<1280u>* base,const cgbn_mem_t<1280u>* P,u64 anchor,
  const unsigned* offsets6,cudaStream_t stream,ExactPrp prp){
  if(!bind_stream(stream)||q.capacity!=capacity_||!workspace||!flags||!base||!P||!offsets6||
    !::m157_device_count::host_valid(rows,capacity_,stream)||
    !::m157_device_count::host_valid(dense_extent,5u*capacity_,stream))return cudaErrorInvalidValue;
  const CountView physical{physical_count_,rows.error,rows.upstream_error};
  validate_extent<<<1,1,0,stream>>>(rows,dense_extent,q);
  auto e=cudaGetLastError();if(e!=cudaSuccess)return e;
  if(persistent_table_.pending){
   prepare_lazy_optional<<<m157_counted_tail::blocks(capacity_),256,0,stream>>>(q,rows,table_,stats_,lazy_global_rows_,workspace,base,P,anchor);
   e=cudaGetLastError();if(e!=cudaSuccess)return e;
   verify_lazy_optional<<<m157_counted_tail::blocks(capacity_),256,0,stream>>>(q,rows,table_,stats_,lazy_global_rows_,workspace);
   e=cudaGetLastError();if(e!=cudaSuccess)return e;
  }
  e=cudaMemsetAsync(physical_count_,0,4,stream);if(e!=cudaSuccess)return e;
  select_optional<<<m157_counted_tail::blocks(capacity_),256,0,stream>>>(q,rows,table_,stats_,selected_,physical_count_,flags,quorum_);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  construct_selected_optional<<<m157_counted_tail::blocks(5u*capacity_),256,0,stream>>>(q,physical,selected_,base,P,anchor,offsets6,workspace,dense_flags_);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  e=prp(workspace,dense_flags_,physical,5u*capacity_,stream);if(e!=cudaSuccess)return e;
  scatter_selected<<<m157_counted_tail::blocks(5u*capacity_),256,0,stream>>>(selected_,physical,5u*capacity_,dense_flags_,flags);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  reduce_optional<<<m157_counted_tail::blocks(capacity_),256,0,stream>>>(flags,quorum_,rows,q,counters,table_,stats_);
  e=cudaGetLastError();if(e!=cudaSuccess)return e;
  m157_counted_tail::commit_drain_counted<<<1,1,0,stream>>>(q,rows);
  return cudaGetLastError();
 }
 Stats after_actual_tail_drain()const{Stats s{};must(cudaMemcpy(&s,stats_,sizeof(s),cudaMemcpyDeviceToHost));return s;}
 const unsigned long long* device_skips()const{return stats_->certified_skip;}
 const unsigned long long* device_quorum()const{return &stats_->quorum_rows;}
};
} // namespace m168_certificate_tail
