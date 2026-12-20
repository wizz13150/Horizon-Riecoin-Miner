#pragma once
// SOURCE ONLY, UNCOMPILED. Diagnostic host-call intervals, NEVER GPU activity.
// One preallocated writer per worker. Parent reads/writes CSV only after join.
#if !defined(_WIN32) && !defined(CLAUDE_LINUX_WIN32_SHIM)
#error This probe requires the Windows QPC clock used by the actual worker.
#endif
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <atomic>
#include <memory>
#include <ostream>
#include <stdexcept>

namespace m129_host_probe {
enum class Role : std::uint32_t { Producer=1, Submitter=2, Snapshotter=3, Tail=4 };
enum class Kind : std::uint32_t {
 SourceReuseWait=1, SourceFill=2, AfterPublish=3, SubmitGroup=4,
 GatherEnqueue=5, NativeCuLaunch=6, ScatterEnqueue=7, RailAcquire=8,
 RailExportEnqueue=9, ObserverSubmission=10, TailFlush=11, TailAppend=12,
 FinalDrain=13, DeviceTailBankEnqueue=14 // actual snapshotter direct-bank submission
};
struct Tag {
 Kind kind{};
 std::uint64_t source_sequence{}, bank_generation{}, job_epoch{};
};
struct Record {
 std::int64_t begin_tick{}, end_tick{};
 Tag tag{};
};
struct Clock {
 std::int64_t origin{}, frequency{};
 static Clock make_before_workers() {
  LARGE_INTEGER f{},t{};
  if(!QueryPerformanceFrequency(&f) || f.QuadPart<=0 || !QueryPerformanceCounter(&t))
   throw std::runtime_error("QPC unavailable: no fabricated diagnostic clock");
  return {t.QuadPart,f.QuadPart};
 }
};

class Probe;
class Scope {
 Probe* probe_{};
 Tag tag_{};
 std::int64_t begin_{};
 bool valid_{};
public:
 explicit Scope(Probe* probe,Tag tag) noexcept;
 Scope(const Scope&)=delete;
 Scope& operator=(const Scope&)=delete;
 Scope(Scope&&)=delete;
 ~Scope() noexcept;
};

class Probe {
 friend class Scope;
 Clock clock_{};
 Role role_{};
 std::unique_ptr<Record[]> records_;
 std::size_t capacity_{}, count_{};
 std::uint64_t overflow_{}, invalid_{};
 std::atomic<DWORD> writer_thread_{0};
 std::atomic<std::uint64_t> binding_errors_{0};
 // Only the bound writer touches records/counts; foreign callers only touch
 // the atomic error counter and cannot produce a successful empty diagnostic.
 bool begin(std::int64_t& value) noexcept {
  const DWORD tid=GetCurrentThreadId();
  DWORD owner=writer_thread_.load(std::memory_order_relaxed);
  if(!owner){
   DWORD expected=0;
   if(writer_thread_.compare_exchange_strong(expected,tid,std::memory_order_relaxed))owner=tid;
   else owner=expected;
  }
  if(owner!=tid){binding_errors_.fetch_add(1,std::memory_order_relaxed);return false;}
  LARGE_INTEGER t{};
  if(!QueryPerformanceCounter(&t)){++invalid_;return false;}
  value=t.QuadPart;
  return true;
 }
 void end(Tag tag,std::int64_t start) noexcept {
  // The RAII scope must be destroyed on the same worker that constructed it.
  if(GetCurrentThreadId()!=writer_thread_.load(std::memory_order_relaxed)){
   binding_errors_.fetch_add(1,std::memory_order_relaxed);return;
  }
  LARGE_INTEGER t{};
  if(!QueryPerformanceCounter(&t) || t.QuadPart<start || start<clock_.origin){
   ++invalid_;return;
  }
  if(count_==capacity_){++overflow_;return;}
  records_[count_++]={start,t.QuadPart,tag};
 }
public:
 // Construct before the timed interval. Capacity is a gate choice, not an
 // automatically growing queue; <=262144 explicitly bounds extended lab records; no auto-growth.
 Probe(Clock clock,Role role,std::size_t capacity)
     :clock_(clock),role_(role),capacity_(capacity) {
  if(clock.frequency<=0 || !capacity || capacity>262144u)
   throw std::runtime_error("invalid bounded host probe configuration");
  records_.reset(new Record[capacity]);
 }
 Probe(const Probe&)=delete;
 Probe& operator=(const Probe&)=delete;
 std::size_t size_after_join()const noexcept{return count_;}
 bool complete_after_join()const noexcept{
  return overflow_==0 && invalid_==0 && binding_errors_.load(std::memory_order_relaxed)==0;
 }
 // Parent must ALSO check external single-writer bindings and join receipt;
 // this class cannot turn a caller's data race into a successful diagnostic.
 void write_after_join(std::ostream& out)const {
  if(!out)throw std::runtime_error("host probe output unavailable");
  out<<"# host_QPC_intervals_NOT_GPU_activity frequency="<<clock_.frequency
     <<" origin="<<clock_.origin<<" role="<<static_cast<std::uint32_t>(role_)
     <<" writer_thread="<<writer_thread_.load(std::memory_order_relaxed)<<" records="<<count_
     <<" overflow="<<overflow_<<" invalid="<<invalid_
     <<" binding_errors="<<binding_errors_.load(std::memory_order_relaxed)
     <<" physical_nanosecond_precision_claimed=0\n";
  out<<"kind,source_sequence,bank_generation,job_epoch,begin_tick,end_tick\n";
  for(std::size_t i=0;i<count_;++i){
   const auto& r=records_[i];
   out<<static_cast<std::uint32_t>(r.tag.kind)<<','<<r.tag.source_sequence<<','
      <<r.tag.bank_generation<<','<<r.tag.job_epoch<<','
      <<r.begin_tick<<','<<r.end_tick<<'\n';
  }
  if(!out)throw std::runtime_error("host probe output failed");
 }
};
inline Scope::Scope(Probe* probe,Tag tag) noexcept:probe_(probe),tag_(tag) {
 if(probe_)valid_=probe_->begin(begin_);
}
inline Scope::~Scope() noexcept {
 if(probe_ && valid_)probe_->end(tag_,begin_);
}
} // namespace m129_host_probe
