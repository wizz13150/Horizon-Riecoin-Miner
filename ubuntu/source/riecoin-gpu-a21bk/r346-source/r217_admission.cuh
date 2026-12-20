#pragma once
#define R202_MAPPED_INPUTS
#include "r212_admission.cuh"
#include "r217_native31.hpp"
#define R208_LIBRARY
#include "r208_admission8b.cu"
#ifdef RIECOIN_R62_ALL7_DEEP
#include "../AffinePrimeCalendar.cuh"
namespace r62cal=riecoin_affine_calendar;
#else
#include "r209_calendar.cuh"
namespace r62cal=r209cal;
#endif
#include "r346_wide.cuh"
#include "A13Rows.cuh"
#ifdef _WIN32
#include <bcrypt.h>
#endif
#include <cmath>
namespace r217 {
using r200::Device;using r200::ck;
struct Band{uint32_t n=0;std::unique_ptr<Device<uint32_t>> delta;std::unique_ptr<r62cal::Storage> calendar;uint32_t* borrowed=nullptr;uint32_t* primes()const{return borrowed?borrowed:delta->p;}};
static void advance_calendar(Band& b,uint32_t* bits,uint32_t current,uint64_t remaining,cudaStream_t stream,const uint32_t* occupied=nullptr){
#ifdef RIECOIN_R62_ALL7_DEEP
 r62cal::launch_advance(*b.calendar,bits,occupied?occupied:r212::occupied_hint,current,28,remaining,stream);
#else
 // Preserve the pre-R62 fallback: its calendar has only the original entry.
 r62cal::advance<<<256,256,0,stream>>>(b.calendar->d,bits,occupied?occupied:r212::occupied_hint,current,28,remaining);
#endif
}
static std::vector<Band> bands;
static std::unique_ptr<Device<uint32_t>> dp,db,error,certificate;
#include "claude_deep_epoch.cuh"
#include "A16Depth.cuh"
static std::vector<uint32_t> export31(mpz_srcptr n){std::vector<uint32_t> d((mpz_sizeinbase(n,2)+30)/31);size_t count=0;mpz_export(d.data(),&count,-1,4,0,1,n);return d;}
__global__ void certify(const uint32_t* delta,uint32_t n,const uint32_t* P,uint32_t pw,
 const uint32_t* A,uint32_t aw,const uint64_t* inverse,const uint64_t* roots,
 uint64_t origin,uint32_t* mask,uint32_t* errors){
 uint32_t i=blockIdx.x*blockDim.x+threadIdx.x;if(i>=n)return;
 const uint64_t p=r208::low+delta[i];
 if(p<=r208::low||p>r208::high||!(p&1)){atomicOr(errors,1u);return;}
 const auto pm=r217_native::words(P,pw,p),am=r217_native::words(A,aw,p),iv=inverse[i];
 if(!iv||iv>=p||r217_native::product(pm,iv,p)!=1){atomicOr(errors,2u);return;}
 const auto bm=r217_native::add(r217_native::product(am,pm,p),r200::OFFSET%p,p);
 for(unsigned m=0;m<r62_policy::members;++m){
  const auto b=r217_native::add(bm,r62_policy::offset(m),p),absolute=r217_native::product(b?p-b:0,iv,p);
  uint64_t observed=roots[i];if(m){uint64_t d=r217_native::product(r62_policy::offset(m),iv,p);observed=observed>=d?observed-d:observed+p-d;}
  if(observed!=absolute){atomicOr(errors,4u);return;}
  const auto hit=(absolute+p-origin%p)%p;
  if(hit<r212::CERTIFICATE_SPAN)atomicAnd(mask+(hit>>5),~(1u<<(hit&31)));
 }
}
static void reference_done(){r212::reference_done();certificate.reset();}
static bool enabled=false;
static bool m194_existing_occupied=false;
static bool m194_requested(){
 const char* v=std::getenv("ASTRA_M194_EXISTING_OCCUPANCY");
 if(!v||!std::strcmp(v,"0"))return false;
 if(std::strcmp(v,"1"))throw std::runtime_error("M194 existing occupancy accepts0or1");
 return true;
}
static const uint32_t* m194_select(const uint32_t* occupied,bool advance){
 if(!advance||!m194_existing_occupied)return nullptr;
 if(!occupied)throw std::runtime_error("M194 current producer occupancy required before mutation");
 return occupied;
}
static uint64_t start_origin=0,next_origin=0,steps=0;
static bool inject_hot_fault=false;
// Ordered in the producer stream. The existing immutable tail-rail receipt
// must reject this frontier before admitting any of its factors downstream.
__global__ void latch_calendar_errors(uint32_t* status,uint32_t* a,
 const uint32_t* b,const uint32_t* c,const uint32_t* d,bool inject
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
 ,const uint32_t* low0,const uint32_t* low1,const uint32_t* low2
#endif
 ){
 if(inject)atomicOr(a,0x80000000u);
 const uint32_t errors=*a|*b|*c|*d
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
  |(low0?*low0:0u)|(low1?*low1:0u)|(low2?*low2:0u)
#endif
 ;
 if(errors)atomicOr(status,errors);
}
// Independent oracle deliberately recomputes from full B, not compact roots,
// mutable calendar payloads or cached phase state.
__global__ void oracle(const uint32_t* delta,uint32_t n,const uint32_t* P,uint32_t pw,
 const uint32_t* B,uint32_t bw,uint64_t origin,uint32_t span,uint32_t* bits,uint32_t* errors){
 uint32_t i=blockIdx.x*blockDim.x+threadIdx.x;if(i>=n)return;uint64_t p=r208::low+delta[i];
 if(p<=r208::low||p>r208::high||!(p&1)){atomicOr(errors,1u);return;}
 uint64_t pm=r208::slow_words(P,pw,p),bm=r208::slow_words(B,bw,p),iv=inverse64(pm,p);
 if(!iv||r208::slow_product(pm,iv,p)!=1){atomicOr(errors,2u);return;}
 for(unsigned m=0;m<r62_policy::members;++m){uint64_t b=bm+r62_policy::offset(m);if(b>=p)b-=p;
  uint64_t r=r208::slow_product(b?p-b:0,iv,p),o=origin%p;r=r>=o?r-o:r+p-o;
  if(r<span)atomicAnd(bits+(r>>5),~(1u<<(r&31u)));
 }
}
static void init_once(mpz_srcptr P,mpz_srcptr B,const std::array<uint32_t,7>& offsets,uint32_t inherited){
 bool rows=a13_rows::requested();
 if(rows){
#ifndef RIECOIN_R101_PACKET_Q0
  throw std::runtime_error("A13 requires the RC8 packet build");
#endif
  const auto on=[](const char* key){
    const char* v=std::getenv(key);return v && !std::strcmp(v,"1");
  };
  const char* slots=std::getenv("ASTRA_R60_PACKET_SLOTS");
  if(!on("ASTRA_R105_OWNED_BANK") || !on("ASTRA_CLAUDE_BANK_DENSE") ||
     !on("ASTRA_R101_EAGER_Q0") || !on("ASTRA_R103_SEPARATE_OBSERVERS") ||
     !on("ASTRA_R100_BANK_DEPENDENCIES") || !on("ASTRA_R259_PREFETCH") ||
     !on("ASTRA_R270_QUANTUM") || !slots || std::strcmp(slots,"8") ||
     on("ASTRA_M129_CAPTURE_TAIL") || on("ASTRA_CLAUDE_GROUP_BATCH"))
    throw std::runtime_error("A13 requires RC8 R105 dense, eight slots and standard R100 prefetch");
  const char* wide=std::getenv("ASTRA_R217_WIDE");
  if(!wide || std::strcmp(wide,"1") || r62_policy::members!=7 ||
     r212::requested_limit()!=4000000000ull || claude_deep_requested() ||
     claude_far_requested() || m194_requested())
    throw std::runtime_error("A13 ROWS requires RC8 all-seven 8B, no alternate deep route");
 }
#ifdef RIECOIN_R62_ALL7_DEEP
 for(unsigned member=0;member<7;++member)if(offsets[member]!=r62_policy::offset(member))
   throw std::runtime_error("R62 pattern0 relation required before mutation");
#endif
 m194_existing_occupied=m194_requested();
 r212::start_origin=start_origin;r212::init(P,B,offsets,inherited);
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
 if(m194_existing_occupied&&!r212::low_calendar_active)throw std::runtime_error("M194 requires guarded LOW calendar");
#else
 if(m194_existing_occupied)throw std::runtime_error("M194 occupancy unsupported without LOW lab");
#endif
 const char* mode=std::getenv("ASTRA_R217_WIDE");if(!mode||std::strcmp(mode,"1"))return;
 if(!r212::enabled||offsets[0]!=0||offsets[1]!=2||mpz_sizeinbase(B,2)<=33||start_origin>UINT64_MAX-r208::high)throw std::runtime_error("R209 exact geometry");
 mpz_t a,o;mpz_inits(a,o,nullptr);mpz_fdiv_qr(a,o,B,P);
 mpz_t expected;mpz_init_set_str(expected,"114023297140211",10);
 if(mpz_cmp(o,expected)){mpz_clears(a,o,expected,nullptr);throw std::runtime_error("R217 exact B=A*P+O relation");}mpz_clear(expected);
 auto p31=export31(P),a31=export31(a);
 auto pw=r200::export_words(P),aw=r200::export_words(a),bw=r200::export_words(B);mpz_clears(a,o,nullptr);
 dp=std::make_unique<Device<uint32_t>>(pw.size());db=std::make_unique<Device<uint32_t>>(bw.size());error=std::make_unique<Device<uint32_t>>(1);
 Device<uint32_t> dp31(p31.size()),da31(a31.size());dp31.put(p31.data());da31.put(a31.data());
 certificate=std::make_unique<Device<uint32_t>>(r212::CERTIFICATE_WORDS);
 ck(cudaMemset(certificate->p,255,size_t(r212::CERTIFICATE_WORDS)*4),"R217 certificate ones");
 Device<uint32_t> da(aw.size());dp->put(pw.data());db->put(bw.data());da.put(aw.data());ck(cudaMemset(error->p,0,4),"R209 reset");
 const uint32_t counts[]={44992411,44591145,44258984,43979302};
 const char* dir=std::getenv("ASTRA_R209_CACHE");if(!dir||!*dir)throw std::runtime_error("R209 prepared cache required");
 // Claude, 10 decembre : interrupteur de mesure ASTRA_CLAUDE_WIDE_KEEP=0..4. Les bandes au-dela sont reduites a leurs
 // 256 premiers nombres premiers (la geometrie a quatre bandes reste intacte) : le crible s arrete alors a 4+KEEP milliards.
 // Sert a mesurer sur la carte ce que chaque milliard de profondeur coute et rapporte. Jamais pose par le lanceur.
 unsigned claude_wide_keep=4u;
 if(const char* keep_env=std::getenv("ASTRA_CLAUDE_WIDE_KEEP")){
  if(keep_env[0]<'0'||keep_env[0]>'4'||keep_env[1])throw std::runtime_error("ASTRA_CLAUDE_WIDE_KEEP must be 0..4");
  claude_wide_keep=unsigned(keep_env[0]-'0');
  r345::out()<<"phase=claude_wide_keep bands="<<claude_wide_keep<<" upper_prime="<<(4000000000ull+claude_wide_keep*1000000000ull)<<std::endl;}
 if(rows){
  if(claude_wide_keep!=4)throw std::runtime_error("A13 requires the full four wide bands");
  std::vector<uint32_t> extra;
  for(unsigned g=unsigned(r208::high/a13_rows::billion);g<a13_rows::depth();++g)
    extra.push_back(a16_depth::catalog[g-r208::high/a13_rows::billion].n);
  const unsigned words=claude36::dense?36u:(claudew::dense?claudew::dense:unsigned((mpz_sizeinbase(B,2)+31)/32));
  a13_rows::configure(std::vector<uint32_t>(counts,counts+sizeof(counts)/sizeof(*counts)),extra,words);
  rows=a13_rows::requested();
  if(rows)a13_rows::begin(start_origin);
 }
 for(unsigned j=0;j<sizeof(counts)/sizeof(*counts);++j){auto start=r200::Clock::now();uint64_t lo=r208::low+j*1000000000ull,hi=lo+1000000000ull;
  auto path=std::filesystem::path(dir)/("delta4b-band-"+std::to_string(lo)+"-"+std::to_string(hi)+".u32");
  Band b;b.n=j<claude_wide_keep?counts[j]:256u;if(r346cache::lease)b.borrowed=r346cache::lease->delta(j+r212::bands.size());else{r201::Mapping mapped(path,uint64_t(counts[j])*4);b.delta=std::make_unique<Device<uint32_t>>(b.n);b.delta->put(mapped.data);}
  Device<uint64_t> inverse(b.n),roots(b.n);constexpr uint32_t chunk=1u<<20;
  for(uint32_t first=0;first<b.n;first+=chunk){uint32_t n=std::min(chunk,b.n-first);
   if(r346cache::lease)r346cache::prepare_wide<<<(n+255)/256,256>>>(b.primes()+first,n,r346cache::lease->low(j+r212::bands.size())+first,r346cache::lease->high(j+r212::bands.size())+first/32,da.p,uint32_t(aw.size()),r346cache::ratio_device->p,uint32_t(r346cache::ratio_device->n),inverse.p+first,roots.p+first,error->p);
   else r208::prepare<<<(n+255)/256,256>>>(b.primes()+first,n,dp->p,uint32_t(pw.size()),da.p,uint32_t(aw.size()),inverse.p+first,roots.p+first,error->p);
   certify<<<(n+255)/256,256>>>(b.primes()+first,n,dp31.p,uint32_t(p31.size()),da31.p,uint32_t(a31.size()),inverse.p+first,roots.p+first,start_origin,certificate->p,error->p);
  }
  ck(cudaGetLastError(),"R209 roots");uint32_t errors=0;error->get(&errors);if(errors)throw std::runtime_error("R209 independent complete roots");
  double roots_ms=r200::elapsed(start);
  // Claude : en mode longues bandes, pas de calendrier ; on garde l'inverse et la racine verifies.
  if(rows)a13_rows::append<true>(b.primes(),inverse.p,roots.p,b.n);
  else if(claude_deep_requested())claude_deep_keep_wide(b,inverse,roots);
  else{b.calendar=std::make_unique<r62cal::Storage>(b.n,256);
  b.calendar->reset(b.primes(),roots.p,inverse.p,b.n,2,start_origin,UINT64_MAX,28,true);}
  r345::out()<<"phase=r217_setup high="<<hi<<" count="<<b.n<<" root_and_input_ms="<<roots_ms<<" complete_ms="<<r200::elapsed(start)<<" temporary_bytes_released="<<uint64_t(b.n)*16<<" errors=0\n"<<std::flush;
  bands.push_back(std::move(b));
 }
 next_origin=start_origin;steps=0;enabled=true;
 if(rows){
  a16_depth::setup(P,B,dp->p,uint32_t(pw.size()),da.p,uint32_t(aw.size()),start_origin,certificate->p);
  a13_rows::finish_setup();return;
 }
 claude_far_init(P,B,dp->p,uint32_t(pw.size()),da.p,uint32_t(aw.size()),start_origin,certificate->p);
 claude_deep_init();
 r345::out()<<"phase=m194_existing_occupied enabled="<<m194_existing_occupied
  <<" inherited_immutable_mask=1 added_allocations=0 added_kernels=0 cold_reference_uses_mask=0\n";
#ifdef RIECOIN_R62_ALL7_DEEP
 r345::out()<<"phase=r62_deep_conditioning members=7 upper_prime=8000000000"
  <<" record_bytes_per_prime=16 units=affine_prime_carriers"
  <<" oracle_members=7 complete_bitmap_gate=pending speed_gain=UNMEASURED\n"<<std::flush;
#endif
}
// A16 allocation recovery is confined to admission. No packet, generation,
// proof or external result has been emitted when we reconstruct RC8.
static void init(mpz_srcptr P,mpz_srcptr B,const std::array<uint32_t,7>& offsets,uint32_t inherited){
 a13_rows::disabled=false;
 try { init_once(P,B,offsets,inherited); }
 catch(const std::runtime_error& ex) {
   if(!a13_rows::a16_on() || !r212::enabled || !a13_rows::allocation_failure(ex))throw;
   a13_rows::clear_oom();
   ck(cudaDeviceSynchronize(),"A16 admission recovery before publication");
   a13_rows::state.reset();
   bands.clear(); dp.reset(); db.reset(); error.reset(); certificate.reset(); enabled=false;
   r212::cleanup();
   a13_rows::fallback("allocation");
   init_once(P,B,offsets,inherited);
 }
}
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
// This is a host submission licence, not a GPU completion/occupancy claim.
// All five parts bind one bitmap, error receipt, stream and origin. The
// inherited stream owns execution order; no CPU feedback is added here.
struct M193Submission {unsigned part=0;uint32_t* bits=nullptr;uint32_t* status=nullptr;cudaStream_t stream=nullptr;uint64_t origin=0;const uint32_t* occupied=nullptr;};
static M193Submission m193_submission;
static void m193_check_submission(uint32_t* bits,uint64_t origin,uint64_t span,
 uint32_t* status,cudaStream_t stream,bool phased,unsigned part=0,const uint32_t* occupied=nullptr){
 if(!r212::low_calendar_active)return;
 if(!enabled||bands.size()!=4||span!=r200::SPAN||origin!=next_origin||origin>UINT64_MAX-span)
  throw std::runtime_error("M193 complete seven-band frontier ownership");
 if(!phased){
  if(m193_submission.part||r212::r272_part)throw std::runtime_error("M193 mixed ordinary/phased submission");
  return;
 }
 if(part!=m193_submission.part)throw std::runtime_error("M193 skipped/repeated phase");
 if(!part){m193_submission.bits=bits;m193_submission.status=status;m193_submission.stream=stream;m193_submission.origin=origin;m193_submission.occupied=occupied;}
 else if(bits!=m193_submission.bits||status!=m193_submission.status||stream!=m193_submission.stream||origin!=m193_submission.origin||occupied!=m193_submission.occupied)
  throw std::runtime_error("M193 cross-generation bitmap/status/stream");
}
static void m193_accept_part(unsigned part){if(r212::low_calendar_active)m193_submission.part=(part+1)%5;}
#endif
static void apply(uint32_t* bits,uint64_t origin,uint64_t span,bool advance,uint32_t* consumer_status=nullptr,cudaStream_t stream=cudaStreamPerThread,const uint32_t* occupied=nullptr){
 if(advance && a13_rows::state)throw std::runtime_error("A13 hot work must use the ROWS producer");
 // Claude : passe profonde par longues bandes, a la place de r212::strike et des calendriers (ASTRA_CLAUDE_DEEP_EPOCH).
 if(advance&&enabled&&claude_deep_groups){
  claude_deep_frontier(bits,origin,span,consumer_status,stream,occupied?occupied:r212::occupied_hint);
  next_origin=origin+span;++steps;return;
 }
 occupied=m194_select(occupied,advance);
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
 if(advance)m193_check_submission(bits,origin,span,consumer_status,stream,false,0,occupied);
#endif
 r212::apply(bits,origin,span,advance,stream,occupied);if(!enabled)return;
 if(!span||span>r200::SPAN||origin>UINT64_MAX-span)throw std::runtime_error("R209 domain bound");
 if(advance){
  if(span!=r200::SPAN||origin!=next_origin)throw std::runtime_error("R209 requires contiguous complete frontiers");
  if(consumer_status&&bands.size()!=4)throw std::runtime_error("R209B status ownership geometry");
  for(auto& b:bands){advance_calendar(b,bits,uint32_t(steps%31),UINT64_MAX-origin,stream,occupied);ck(cudaGetLastError(),"R209 advance");if(!consumer_status){ck(cudaStreamSynchronize(stream),"R266 standalone calendar fence");b.calendar->validate();}}
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
  // Only the inherited synchronous control path crosses to the host here.
  // Async production uses the existing single seven-band device error latch.
  if(!consumer_status&&r212::low_calendar_active)for(auto& b:r212::bands)b.calendar->validate();
#endif
  if(consumer_status){
   const bool inject=inject_hot_fault&&steps==1;
   latch_calendar_errors<<<1,1,0,stream>>>(consumer_status,bands[0].calendar->d.error,
    bands[1].calendar->d.error,bands[2].calendar->d.error,bands[3].calendar->d.error,inject
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
   ,r212::calendar_error(0),r212::calendar_error(1),r212::calendar_error(2)
#endif
  );
   ck(cudaGetLastError(),"R209B inherited receipt latch");
   if(inject)r345::out()<<"phase=r209b_injected_hot_fault origin="<<origin<<"\n"<<std::flush;
  }
  next_origin=origin+span;++steps;
 }else{
  const uint64_t offset=origin-start_origin;
  if(certificate&&origin>=start_origin&&span<=r212::CERTIFICATE_SPAN&&offset<=r212::CERTIFICATE_SPAN-span&&!(offset&31u)){
   uint32_t words=uint32_t(span/32);r212::apply_certificate<<<(words+255)/256,256,0,stream>>>(bits,certificate->p,uint32_t(offset/32),words);
   ck(cudaGetLastError(),"R217 exact immutable wide certificate");return;
  }
  if(a13_rows::depth()>8)
    throw std::runtime_error("A16 deep reference requires certified initial window");
  constexpr uint32_t chunk=1u<<20;
  for(auto& b:bands)for(uint32_t first=0;first<b.n;first+=chunk){uint32_t n=std::min(chunk,b.n-first);
   oracle<<<(n+255)/256,256,0,stream>>>(b.primes()+first,n,dp->p,uint32_t(dp->n),db->p,uint32_t(db->n),origin,uint32_t(span),bits,error->p);
  }
  ck(cudaGetLastError(),"R209 full-domain oracle");ck(cudaStreamSynchronize(stream),"R266 oracle receipt fence");uint32_t errors=0;error->get(&errors);if(errors)throw std::runtime_error("R209 oracle failed closed");
 }
}
static void apply_async(uint32_t* bits,uint64_t origin,uint64_t span,uint32_t* status,cudaStream_t stream=cudaStreamPerThread,const uint32_t* occupied=nullptr){
 if(!status)throw std::runtime_error("R209B consumer guard required");
 apply(bits,origin,span,true,status,stream,occupied);
}
// Parts0..2 submit the three low bands; parts3..4 submit the four independent
// calendars in pairs. Their checked generation advances only after all four.
static unsigned r272_part=0;
static uint64_t r272_origin=0;
static void apply_phase(uint32_t* bits,uint64_t origin,uint64_t span,uint32_t* status,unsigned part,cudaStream_t stream,const uint32_t* occupied=nullptr){
 if(a13_rows::state)throw std::runtime_error("A13 requires R270 style 1");
 if(claude_deep_groups)throw std::runtime_error("Claude deep epoch does not support phased frontiers");
 occupied=m194_select(occupied,true);
 if(part>4 || !status)throw std::runtime_error("R272 high-band part/status");
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
 m193_check_submission(bits,origin,span,status,stream,true,part,occupied);
#endif
 if(part<3){r212::apply_part(bits,origin,span,part,stream,occupied);
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
  m193_accept_part(part);
#endif
  return;}
 if(!enabled)return;
 if(bands.size()!=4 || span!=r200::SPAN || origin!=next_origin || origin>UINT64_MAX-span ||
    part-3!=r272_part)throw std::runtime_error("R272 calendar ownership/generation");
 if(part==3)r272_origin=origin;
 if(origin!=r272_origin)throw std::runtime_error("R272 calendar origin changed");
 const unsigned first=2*(part-3);
 for(unsigned i=first;i<first+2;++i){auto& b=bands[i];
  advance_calendar(b,bits,uint32_t(steps%31),UINT64_MAX-origin,stream,occupied);
  ck(cudaGetLastError(),"R272 calendar pair");
 }
 if(++r272_part==2){
  r272_part=0;const bool inject=inject_hot_fault&&steps==1;
  latch_calendar_errors<<<1,1,0,stream>>>(status,bands[0].calendar->d.error,
   bands[1].calendar->d.error,bands[2].calendar->d.error,bands[3].calendar->d.error,inject
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
   ,r212::calendar_error(0),r212::calendar_error(1),r212::calendar_error(2)
#endif
  );
  ck(cudaGetLastError(),"R272 final calendar error latch");next_origin=origin+span;++steps;
 }
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
 m193_accept_part(part);
#endif
}
static void cleanup(){
 if(enabled && a13_rows::state){
  a13_rows::close(steps,next_origin);
  bands.clear();dp.reset();db.reset();error.reset();certificate.reset();enabled=false;
 }
#ifdef RIECOIN_M193_LOWBAND_CALENDAR_LAB
 if(r212::low_calendar_active&&(m193_submission.part||r212::r272_part||steps!=r212::calls||next_origin!=r212::phase_origin))
  throw std::runtime_error("M193 incomplete terminal frontier");
#endif
 if(enabled&&claude_deep_groups){
  claude_deep_cleanup();
  r345::out()<<"phase=r217_complete frontiers="<<steps<<" admitted=0 processed=0 retired=0 errors=0 claude_deep_epoch=1"<<std::endl;
  bands.clear();dp.reset();db.reset();error.reset();certificate.reset();enabled=false;
 }
 if(enabled){uint64_t admitted=0,processed=0,retired=0;
  for(auto& b:bands){b.calendar->validate();std::vector<r62cal::Stats> stats(256);ck(cudaMemcpy(stats.data(),b.calendar->d.stats,stats.size()*sizeof(stats[0]),cudaMemcpyDeviceToHost),"R209 stats");
   uint64_t local=0;for(auto& s:stats){local+=s.admitted;admitted+=s.admitted;processed+=s.processed;retired+=s.retired;}
#ifdef RIECOIN_R62_ALL7_DEEP
   if(local!=uint64_t(b.n))throw std::runtime_error("R62 affine carrier admission conservation");
#else
   if(local!=uint64_t(b.n)*2)throw std::runtime_error("R209 event admission conservation");
#endif
  }
  if(retired)throw std::runtime_error("R209 unexpected terminal retirement");
  r345::out()<<"phase=r217_complete frontiers="<<steps<<" admitted="<<admitted<<" processed="<<processed<<" retired="<<retired<<" errors=0\n";
  bands.clear();dp.reset();db.reset();error.reset();certificate.reset();enabled=false;
 }
 r212::cleanup();m194_existing_occupied=false;
}
}
