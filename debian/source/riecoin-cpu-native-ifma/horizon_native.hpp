#pragma once
// Composition experiment: upstream MIT scheduler + independently verified IFMA52.
// Counters are actual completed task/PRP events, not modeled pool yield.
#include <array>
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <set>
#include <sstream>
#include "native_platform.hpp"
#include <chrono>
#include <cstdint>
#include <vector>
#include "native_trace_runtime.hpp"
#include "debian_tuple_science.hpp"
namespace HorizonNative {
// Order: queue wait, presieve, sieve, Q0 pack+PRP, remaining tuple, final GMP.
// Final GMP is nested in remaining tuple; subtract it for an exclusive split.
inline std::atomic<std::uint64_t> phaseWall[6]{},phaseCpu[6]{};
inline std::uint64_t threadCpuNs(){
#ifdef _WIN32
 FILETIME a,b,k,u;if(!GetThreadTimes(GetCurrentThread(),&a,&b,&k,&u))return 0;ULARGE_INTEGER x,y;x.LowPart=k.dwLowDateTime;x.HighPart=k.dwHighDateTime;y.LowPart=u.dwLowDateTime;y.HighPart=u.dwHighDateTime;return (x.QuadPart+y.QuadPart)*100;
#else
 timespec t{};if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t))return 0;return std::uint64_t(t.tv_sec)*1000000000+t.tv_nsec;
#endif
}
struct Scope {
 unsigned phase;std::chrono::steady_clock::time_point wall=std::chrono::steady_clock::now();std::uint64_t cpu=threadCpuNs();
 explicit Scope(unsigned p):phase(p){NativeTraceRuntime::event(phase,0);}
 ~Scope(){NativeTraceRuntime::event(phase,1);phaseWall[phase].fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-wall).count(),std::memory_order_relaxed);phaseCpu[phase].fetch_add(threadCpuNs()-cpu,std::memory_order_relaxed);}
};
inline std::mutex mutex;
inline const ULONGLONG birth=GetTickCount64();
inline std::uint64_t entered=0,passed=0,accepted=0,rejected=0,submitted=0,unknown=0;
inline std::array<std::uint64_t,6> tested{},positives{},certifiedComposite{};
inline std::set<unsigned> pending;
inline std::atomic<unsigned> bits{0},primeIndex{0};
inline std::atomic<unsigned> blockHeight{0},tupleLength{0};
inline std::atomic<double> networkDifficulty{0};
inline std::atomic<unsigned> cpuThreadsRequested{0},cpuThreadsCapacity{0};
inline std::atomic<bool> cpuThreadsApplied{true};
inline const bool ifma=[] {const auto* v=std::getenv("HORIZON_NATIVE_IFMA");return v && std::string(v)=="1";}();
inline std::atomic<bool> ifmaAvailable{false},ifmaChecked{false};
// Certificate classes are exact optional-composite counts, not quality scores.
// All lane updates stay local. The existing telemetry mutex merges one terminal
// Check delta; publication has one post-push merge per packet, never per lane.
using Min5ClassBins=std::array<std::uint64_t,3>;
inline unsigned min5ClassIndex(std::uint8_t certificate) {
 return __builtin_popcount(unsigned(certificate)); // native codec already validates <=2
}
struct Min5ClassDelta {
 Min5ClassBins input{},q0Done{},q0Passed{},q0BatchDone{},q0ScalarDone{},tailStarted{};
 Min5ClassBins fermatMin5{},gmpChecked{},gmpValid{},gmpValidCurrent{},resultEnqueued{};
 std::uint64_t fullTasks=0,partialTasks=0,emptyTasks=0,obsoleteEntryTasks=0;
 std::uint64_t batchAttempts=0,batchCompleted=0;
 void recordInput(const std::uint8_t* certificates,unsigned count,unsigned capacity) {
  for(unsigned lane=0;lane<count;++lane)++input[min5ClassIndex(certificates[lane])];
  fullTasks+=count==capacity;partialTasks+=count>0 && count<capacity;emptyTasks+=count==0;
 }
 void recordBatchDone() {q0Done=input;q0BatchDone=input;++batchCompleted;}
 void recordScalarQ0(std::uint8_t certificate,bool prime) {
  const auto c=min5ClassIndex(certificate);++q0Done[c];++q0ScalarDone[c];q0Passed[c]+=prime;
 }
 Min5ClassBins skippedBeforeQ0() const {
  Min5ClassBins skipped{};for(unsigned c=0;c<3;++c)skipped[c]=input[c]-q0Done[c];return skipped;
 }
 Min5ClassBins skippedTail() const {
  Min5ClassBins skipped{};for(unsigned c=0;c<3;++c)skipped[c]=q0Passed[c]-tailStarted[c];return skipped;
 }
 void add(const Min5ClassDelta& d) {
  for(unsigned c=0;c<3;++c) {
   input[c]+=d.input[c];q0Done[c]+=d.q0Done[c];q0Passed[c]+=d.q0Passed[c];
   q0BatchDone[c]+=d.q0BatchDone[c];q0ScalarDone[c]+=d.q0ScalarDone[c];tailStarted[c]+=d.tailStarted[c];
   fermatMin5[c]+=d.fermatMin5[c];gmpChecked[c]+=d.gmpChecked[c];gmpValid[c]+=d.gmpValid[c];
   gmpValidCurrent[c]+=d.gmpValidCurrent[c];resultEnqueued[c]+=d.resultEnqueued[c];
  }
  fullTasks+=d.fullTasks;partialTasks+=d.partialTasks;emptyTasks+=d.emptyTasks;
  obsoleteEntryTasks+=d.obsoleteEntryTasks;batchAttempts+=d.batchAttempts;batchCompleted+=d.batchCompleted;
 }
};
inline Min5ClassDelta min5ClassTotals{};
inline Min5ClassBins min5ClassPublished{};
inline std::uint64_t min5PublishedFullTasks=0,min5PublishedPartialTasks=0;
inline bool min5ClassesEnabled=false; // read/written only under mutex
inline std::array<std::uint64_t,8> tupleCounts{};
inline bool tupleCountsAvailable=false,tupleCountsMin5=false,tupleCountsStrict=false;
inline void publishedMin5(const Min5ClassBins& counts,bool full=false) {
 std::lock_guard<std::mutex> lock(mutex);min5ClassesEnabled=true;
 for(unsigned c=0;c<3;++c)min5ClassPublished[c]+=counts[c];
 if(full)++min5PublishedFullTasks;else ++min5PublishedPartialTasks;
}
inline void complete(std::uint64_t n,std::uint64_t p,
 const std::array<std::uint64_t,6>& t,const std::array<std::uint64_t,6>& q,
 const std::array<std::uint64_t,6>& certified={},const Min5ClassDelta* classes=nullptr,
 const std::vector<std::uint64_t>* discoveries=nullptr) {
 std::lock_guard<std::mutex> lock(mutex);entered+=n;passed+=p;
 for(unsigned i=0;i<6;++i){tested[i]+=t[i];positives[i]+=q[i];certifiedComposite[i]+=certified[i];}
 if(classes){min5ClassesEnabled=true;min5ClassTotals.add(*classes);}
 // Only transport the real seven-member Check vector, never infer it from
 // physical member tests. The work_id and lifetime match entered/passed.
 if(discoveries && discoveries->size()==tupleCounts.size()) {
  tupleCountsAvailable=true;tupleCountsMin5|=classes!=nullptr;tupleCountsStrict|=classes==nullptr;
  for(unsigned i=0;i<tupleCounts.size();++i)tupleCounts[i]+=(*discoveries)[i];
 }
}
inline void write(const std::string& fields) {
 const auto* path=std::getenv("HORIZON_NATIVE_EVENTS");if(!path||!*path)return;
 std::ofstream out(path,std::ios::app);
 if(!out)throw std::runtime_error("Native telemetry file unavailable");
 out<<"{\"schema\":\"riecoin-network-event-v1\",\"backend_pid\":"<<GetCurrentProcessId()
    <<",\"event_tick_ms\":"<<GetTickCount64()<<",\"gpu_uuid\":\""
    <<(std::getenv("HORIZON_NATIVE_RESOURCE_ID")?std::getenv("HORIZON_NATIVE_RESOURCE_ID"):"CPU-R4-SYSTEM")<<"\","
    <<fields<<"}\n";
}
// Caller holds mutex. Exposed separately for the closed source oracle: no file,
// UI, process or network operation is needed to inspect these exact fields.
inline void appendMin5ClassFields(std::ostringstream& o) {
 o<<",\"min5_classes_enabled\":"<<(min5ClassesEnabled?"true":"false");
 if(!min5ClassesEnabled)return;
 const auto bins=[&](const char* key,const Min5ClassBins& values) {
  o<<",\""<<key<<"\":[";for(unsigned c=0;c<3;++c)o<<(c?",":"")<<values[c];o<<"]";
 };
 bins("min5_class_admitted_q0",min5ClassPublished);
 bins("min5_class_task_input_retired",min5ClassTotals.input);
 bins("min5_class_q0_physical_done",min5ClassTotals.q0Done);
 bins("min5_class_q0_physical_passed",min5ClassTotals.q0Passed);
 bins("min5_class_q0_batch_done",min5ClassTotals.q0BatchDone);
 bins("min5_class_q0_scalar_done",min5ClassTotals.q0ScalarDone);
 bins("min5_class_skipped_before_q0",min5ClassTotals.skippedBeforeQ0());
 bins("min5_class_tail_started",min5ClassTotals.tailStarted);
 bins("min5_class_skipped_tail",min5ClassTotals.skippedTail());
 bins("min5_class_fermat_at_least5",min5ClassTotals.fermatMin5);
 bins("min5_class_gmp_checked",min5ClassTotals.gmpChecked);
 bins("min5_class_gmp_valid",min5ClassTotals.gmpValid);
 bins("min5_class_gmp_valid_current",min5ClassTotals.gmpValidCurrent);
 bins("min5_class_results_enqueued",min5ClassTotals.resultEnqueued);
 o<<",\"min5_class_order\":[0,1,2],\"min5_class_scope\":\"engine cumulative; post-publication admission; Check-terminal Q0/proof deltas; primary real Q0 lanes excluding padding, shadows, in-flight and aborted tasks; pre-submit, not ACK\""
  <<",\"min5_proof_scope\":\"Fermat threshold is not proof; GMP valid requires mandatory members and min5; current is a snapshot; result enqueued is not sent or ACK\""
  <<",\"min5_published_full_tasks\":"<<min5PublishedFullTasks<<",\"min5_published_partial_tasks\":"<<min5PublishedPartialTasks
  <<",\"min5_retired_full_tasks\":"<<min5ClassTotals.fullTasks<<",\"min5_retired_partial_tasks\":"<<min5ClassTotals.partialTasks
  <<",\"min5_retired_empty_tasks\":"<<min5ClassTotals.emptyTasks<<",\"min5_obsolete_entry_tasks\":"<<min5ClassTotals.obsoleteEntryTasks
  <<",\"min5_q0_batch_attempts\":"<<min5ClassTotals.batchAttempts<<",\"min5_q0_batch_completed\":"<<min5ClassTotals.batchCompleted;
}
// Caller holds mutex. Vk records the kth discovered PRP, not member k-1.
// In min5 mode optional exact-composite holes are legal; V7 is not GMP or ACK.
inline void appendTupleCountFields(std::ostringstream& o) {
 if(!tupleCountsAvailable)return; // unavailable is not a fabricated zero vector
 o<<",\"tuple_counts\":[";for(unsigned i=0;i<tupleCounts.size();++i)o<<(i?",":"")<<tupleCounts[i];o<<"]";
 o<<",\"tuple_counts_scope\":\"PRP_discovered_count/"
  <<(tupleCountsMin5 ? (tupleCountsStrict?"mixed_check_modes":"min5_holes") : "strict_tuple")
  <<"; engine cumulative seven-member Check-terminal deltas; V0=Q0 physical done, V1=Q0 PRP passed, Vk=kth PRP discovered; not member prefix, GMP validated or ACK\"";
}
inline void progress() {
 NativeTraceRuntime::poll();
 std::lock_guard<std::mutex> lock(mutex);std::ostringstream o;o<<std::setprecision(17);
 o<<"\"phase\":\"q0_measure_progress\",\"terminal_status\":\"running\",\"work_id\":\"native-run\",\"elapsed_s\":"
   <<double(GetTickCount64()-birth)/1000.0<<",\"q0_entered\":"<<entered<<",\"q0_passed\":"<<passed
   <<",\"target_bits\":"<<bits.load()<<",\"primorial_number\":"<<primeIndex.load()
   <<",\"height\":"<<blockHeight.load()<<",\"network_difficulty\":"<<networkDifficulty.load()
   <<",\"tuple_length\":"<<tupleLength.load()<<",\"r_emp\":";
 if(passed)o<<double(entered)/passed;else o<<"null";
 o<<",\"member_tested\":[";for(unsigned i=0;i<6;++i)o<<(i?",":"")<<tested[i];
 o<<"],\"member_prp_passed\":[";for(unsigned i=0;i<6;++i)o<<(i?",":"")<<positives[i];o<<"]";
 o<<",\"member_certified_composite\":[";for(unsigned i=0;i<6;++i)o<<(i?",":"")<<certifiedComposite[i];o<<"]";
 o<<",\"member_classified\":[";for(unsigned i=0;i<6;++i)o<<(i?",":"")<<(tested[i]+certifiedComposite[i]);o<<"]";
 o<<",\"member_tested_scope\":\"physical_prp_tests\",\"member_classified_scope\":\"physical_prp_or_exact_composite_certificate\"";
 o<<",\"phase_worker_wall_ns\":[";for(unsigned i=0;i<6;++i)o<<(i?",":"")<<phaseWall[i].load(std::memory_order_relaxed);o<<"]";
 o<<",\"phase_cpu_ns\":[";for(unsigned i=0;i<6;++i)o<<(i?",":"")<<phaseCpu[i].load(std::memory_order_relaxed);o<<"]";
 o<<",\"cpu_threads_requested\":"<<cpuThreadsRequested.load()
  <<",\"cpu_threads_capacity\":"<<cpuThreadsCapacity.load()
  <<",\"cpu_threads_applied\":"<<(cpuThreadsApplied.load()?"true":"false");
 o<<",\"ifma_requested\":"<<(ifma?"true":"false")
  <<",\"ifma_available\":"<<(ifmaAvailable.load()?"true":"false")
  <<",\"ifma_checked\":"<<(ifmaChecked.load()?"true":"false")
  <<",\"ifma_enabled\":"<<(ifma && ifmaAvailable.load()?"true":"false");
 appendMin5ClassFields(o);appendTupleCountFields(o);write(o.str());
}
// Sparse matched-input diagnostic. Shadows never publish or increment work.
inline void pairedAudit(int words,const uint32_t* input,const uint32_t* expected,
 bool(*sample)(int,int,const uint32_t*,uint32_t*)) {
 static const bool enabled=[] {auto v=std::getenv("HORIZON_NATIVE_PAIRED_AUDIT");return v && std::string(v)=="1";}();
 if(!enabled)return;
 static std::atomic<uint64_t> sequence{0};
 const auto serial=sequence.fetch_add(1,std::memory_order_relaxed);
 if(serial%64)return;
 const auto allBegin=std::chrono::steady_clock::now();
 uint64_t wall[6]{},cycles[6]{},fingerprint=1469598103934665603ULL;
 for(int i=0;i<words*8;++i){fingerprint^=input[i];fingerprint*=1099511628211ULL;}
 bool equal=true,cyclesAvailable=true;uint32_t result[8]{};
 static const int alternative=[] {
  auto c=std::getenv("HORIZON_IFMA_AUDIT_KERNEL");
  if(c && std::string(c)=="4")return 4;
  if(c && std::string(c)=="5")return 5;
  if(c && std::string(c)=="6")return 6;
  auto v=std::getenv("HORIZON_IFMA_WINDOW");return v && std::string(v)=="1"?3:2;
 }();
 const int kernels[6]={1,1,1,alternative,alternative,1}; // A/A control, then A/B/B/A.
 unsigned sparseEligibleLanes=0;
 if(alternative==6)for(int lane=0;lane<8;++lane){
  bool eligible=true;
  // Radix52 columns5..17 are zero and column4 contains at most bit208.
  // Diagnostic input property, not a claim about the production path.
  for(int word=0;word<words;++word){
   const int low=(std::max)(0,209-32*word),high=(std::min)(32,936-32*word);
   if(high>low){const auto mask=((uint64_t(1)<<(high-low))-1)<<low;
    if(uint64_t(input[lane*words+word])&mask)eligible=false;
   }
  }
  if(eligible)++sparseEligibleLanes;
 }
 for(int run=0;run<6;++run){
  ULONG64 before=0,after=0;
  cyclesAvailable=QueryThreadCycleTime(GetCurrentThread(),&before)&&cyclesAvailable;
  const auto begin=std::chrono::steady_clock::now();
  if(!sample(words,kernels[run],input,result))return; // unsupported geometry
  wall[run]=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-begin).count();
  cyclesAvailable=QueryThreadCycleTime(GetCurrentThread(),&after)&&cyclesAvailable;
  cycles[run]=after-before;
  for(int i=0;i<8;++i)equal=equal && result[i]==expected[i];
 }
 const auto total=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-allBegin).count();
 std::ostringstream o;o<<"\"phase\":\"kernel_paired_audit\",\"sample_id\":"<<serial
  <<",\"input_fnv64\":\""<<std::hex<<fingerprint<<std::dec<<"\",\"words\":"<<words
  <<",\"lanes\":8,\"kernel_order\":[1,1,1,"<<alternative<<','<<alternative<<",1],\"all_verdicts_equal\":"<<(equal?"true":"false")
  <<",\"cycles_available\":"<<(cyclesAvailable?"true":"false")<<",\"audit_wall_ns\":"<<total<<",\"wall_ns\":[";
 for(int i=0;i<6;++i)o<<(i?",":"")<<wall[i];o<<"],\"thread_cycles\":[";
 for(int i=0;i<6;++i)o<<(i?",":"")<<cycles[i];o<<"]";
 if(alternative==6)o<<",\"sparse_input_eligible_lanes\":"<<sparseEligibleLanes
  <<",\"alternative_effective_kernel\":\""<<(sparseEligibleLanes==8?"sparse_unit_redc":"dense_fallback")<<"\"";
 {std::lock_guard<std::mutex> lock(mutex);write(o.str());}
 if(!equal)throw std::runtime_error("Paired arithmetic audit mismatch; no promotion allowed");
}
inline void sent(unsigned id) {std::lock_guard<std::mutex> lock(mutex);pending.insert(id);++submitted;}
inline void walletBlock(unsigned id,const char* outcome,bool confirmed=false) {
 std::lock_guard<std::mutex> lock(mutex);
 write("\"phase\":\"wallet_block_"+std::string(outcome)+"\",\"submission_id\":"+std::to_string(id)+
  ",\"network_block_confirmed\":"+(confirmed?"true":"false"));
}
inline void finalChecked(std::uint64_t work,const std::string& base,unsigned reported,unsigned exact,bool mandatory,bool current,
 int min5Class=-1,unsigned optionalCertificate=0){
 std::lock_guard<std::mutex> lock(mutex);
 const std::string classification=min5Class<0?std::string{}:
  ",\"min5_class\":"+std::to_string(min5Class)+",\"optional_composite_certificate\":"+std::to_string(optionalCertificate);
 write("\"phase\":\"proof_final_checked\",\"work_id\":\"native-"+std::to_string(work)+
  "\",\"base_hex\":\""+base+"\",\"fermat_count\":"+std::to_string(reported)+
  ",\"gmp_count\":"+std::to_string(exact)+",\"mandatory_ok\":"+(mandatory?"true":"false")+
  ",\"owner_current\":"+(current?"true":"false")+classification);
}
inline void obsoleteProof(std::uint64_t work,unsigned primes){
 std::lock_guard<std::mutex> lock(mutex);
 write("\"phase\":\"share_not_submitted\",\"reason\":\"job_obsolete_before_send\",\"work_id\":\"native-"+
  std::to_string(work)+"\",\"prime_count\":"+std::to_string(primes));
}
inline void scienceCoverage(std::uint64_t work,bool fullSeven,bool extensions) {
 std::lock_guard<std::mutex> lock(mutex);
 const auto id="native-"+std::to_string(work);
 write("\"phase\":\"work_dispatched\",\"work_id\":\""+id+"\",\"template_id\":\""+id+"\"");
 std::ostringstream fields;
 fields<<"\"phase\":\"science_coverage\",\"work_id\":\""<<id<<"\",\"template_id\":\""<<id
  <<"\",\"proof_classes_coverage\":[";
 for(unsigned i=0;i<8;++i)fields<<(i?",":"")<<(fullSeven?"true":"false");
 fields<<"],\"extension_coverage\":"<<(extensions?"true":"false")
  <<",\"proof_class_population\":\"rare_final_candidates_after_existing_fermat_screen\""
  <<",\"science_counts_scope\":\"post_gmp64_strict7\"";
 write(fields.str());
}
inline void tupleVerified(std::uint64_t work,const std::string& nonce,unsigned primes,
 const DebianScience::Evaluation& science,bool current) {
 std::lock_guard<std::mutex> lock(mutex);
 write("\"phase\":\"tuple_proof_verified\",\"work_id\":\"native-"+std::to_string(work)+
  "\",\"template_id\":\"native-"+std::to_string(work)+"\",\"nonce_v1_uint256_hex\":\""+nonce+
  "\",\"prime_count\":"+std::to_string(primes)+
  ",\"proof_scope\":\"individual_gmp32_tuple_not_stage_coverage\""+
  ",\"owner_current\":"+(current?"true":"false")+DebianScience::fields(science));
}
inline void validated(std::uint64_t work,const std::string& nonce,unsigned primes,
 const DebianScience::Evaluation& science={}) {
 std::lock_guard<std::mutex> lock(mutex);
 write("\"phase\":\"share_proof_admitted\",\"work_id\":\"native-"+std::to_string(work)+
  "\",\"template_id\":\"native-"+std::to_string(work)+"\",\"nonce_v1_uint256_hex\":\""+nonce+
  "\",\"prime_count\":"+std::to_string(primes)+
  ",\"proof_scope\":\"individual_gmp32_min5_with_holes_not_stage_coverage\""+DebianScience::fields(science));
}
inline void ack(unsigned id,bool ok) {
 std::lock_guard<std::mutex> lock(mutex);if(!pending.erase(id))return;
 if(ok)++accepted;else ++rejected;
 write(std::string("\"phase\":\"")+(ok?"share_accepted":"share_rejected")+"\",\"accepted\":"+
  std::to_string(accepted)+",\"rejected\":"+std::to_string(rejected)+",\"submitted\":"+std::to_string(submitted)+
  ",\"pending_submissions\":"+std::to_string(pending.size())+",\"outcomes_unknown\":"+std::to_string(unknown));
}
inline void outcomeUnknown(unsigned id) {
 std::lock_guard<std::mutex> lock(mutex);if(!pending.erase(id))return;++unknown;
 write("\"phase\":\"submission_unknown\",\"accepted\":"+std::to_string(accepted)+
  ",\"rejected\":"+std::to_string(rejected)+",\"submitted\":"+std::to_string(submitted)+
  ",\"pending_submissions\":"+std::to_string(pending.size())+",\"outcomes_unknown\":"+std::to_string(unknown));
}
inline void disconnect() {
 std::lock_guard<std::mutex> lock(mutex);unknown+=pending.size();pending.clear();
 write("\"phase\":\"reconnecting\"");
}
}
