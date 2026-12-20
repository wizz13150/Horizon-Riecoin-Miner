#pragma once
// Optional diagnostic primitive. No ISA, CPU topology, GPU API or OS dependency.
// One writer per channel; fixed storage, no overwrite and no I/O while recording.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace NativeExecutionTrace {
inline std::uint64_t clockNs() {
 return std::chrono::duration_cast<std::chrono::nanoseconds>(
  std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Event {
 std::uint64_t timestamp_ns, tag, value;
 std::uint32_t kind, edge;
};
class Recorder {
 struct alignas(64) Slot {
  std::uint32_t producer;
  std::unique_ptr<Event[]> events;
  std::atomic<std::uint32_t> published{0};
  std::atomic<std::uint64_t> overflow{0}, outside_window{0};
  Slot(std::uint32_t p,std::uint32_t n):producer(p),events(new Event[n]){}
 };
 const std::uint32_t limit_, maxWriters_;
 std::uint64_t start_=0,end_=0;
 std::atomic<bool> active_{false};
 std::atomic<std::uint32_t> inFlight_{0};
 std::mutex registration_;
 std::vector<std::unique_ptr<Slot>> slots_;
 std::atomic<std::uint64_t> registrationOverflow_{0};
 using Clock=std::uint64_t(*)();
 Clock clock_;
 bool append(Slot* slot,std::uint32_t kind,std::uint32_t edge,std::uint64_t tag,std::uint64_t value){
  if(!slot||!active_.load(std::memory_order_acquire))return false;
  inFlight_.fetch_add(1,std::memory_order_acq_rel);
  struct Release { std::atomic<std::uint32_t>& n; ~Release(){n.fetch_sub(1,std::memory_order_release);} } release{inFlight_};
  if(!active_.load(std::memory_order_acquire))return false;
  const auto stamp=clock_();
  if(stamp<start_||stamp>=end_){slot->outside_window.fetch_add(1,std::memory_order_relaxed);return false;}
  // Stop racing a timestamp query must not publish after a quiescent snapshot.
  if(!active_.load(std::memory_order_acquire))return false;
  const auto n=slot->published.load(std::memory_order_relaxed);
  if(n==limit_){slot->overflow.fetch_add(1,std::memory_order_relaxed);return false;}
  slot->events[n]=Event{stamp,tag,value,kind,edge};
  slot->published.store(n+1,std::memory_order_release);
  return true;
 }
public:
 class Writer {
  friend class Recorder;
  Recorder* owner_=nullptr; Slot* slot_=nullptr;
  Writer(Recorder* owner,Slot* slot):owner_(owner),slot_(slot){}
 public:
  Writer()=default;
  bool record(std::uint32_t kind,std::uint32_t edge,std::uint64_t tag=0,std::uint64_t value=0){return owner_&&owner_->append(slot_,kind,edge,tag,value);}
  explicit operator bool()const{return slot_!=nullptr;}
 };
 struct ChannelSnapshot {std::uint32_t producer;std::uint64_t overflow,outside_window;std::vector<Event> events;};
 struct Snapshot {std::uint64_t start_ns,end_ns,registration_overflow;std::vector<ChannelSnapshot> channels;};
 explicit Recorder(std::uint32_t eventsPerWriter=8192,std::uint32_t maxWriters=64,Clock clock=&clockNs)
  :limit_(eventsPerWriter),maxWriters_(maxWriters),clock_(clock){
  if(!limit_||limit_>65536||!maxWriters_||maxWriters_>256||!clock_)throw std::invalid_argument("Bounded trace configuration");
  slots_.reserve(maxWriters_);
 }
 Writer writer(std::uint32_t producer){
  std::lock_guard<std::mutex> guard(registration_);
  for(const auto& s:slots_)if(s->producer==producer)throw std::invalid_argument("Producer channel already registered");
  if(slots_.size()==maxWriters_){registrationOverflow_.fetch_add(1);return Writer();}
  slots_.emplace_back(new Slot(producer,limit_));return Writer(this,slots_.back().get());
 }
 void start(std::uint64_t begin,std::uint64_t end){
  if(active_.load()||inFlight_.load()||end<=begin)throw std::logic_error("Trace start must be quiescent and have a finite window");
  std::lock_guard<std::mutex> guard(registration_);
  for(auto& s:slots_){s->published=0;s->overflow=0;s->outside_window=0;}
  start_=begin;end_=end;active_.store(true,std::memory_order_release);
 }
 bool stop(){active_.store(false,std::memory_order_release);return inFlight_.load(std::memory_order_acquire)==0;}
 bool active()const{return active_.load(std::memory_order_acquire);}
 Snapshot snapshot(){
  if(active_.load(std::memory_order_acquire)||inFlight_.load(std::memory_order_acquire))throw std::logic_error("Snapshot requires stopped/quiescent recorder");
  std::lock_guard<std::mutex> guard(registration_);Snapshot out{start_,end_,registrationOverflow_.load(),{}};
  for(const auto& s:slots_){const auto n=s->published.load(std::memory_order_acquire);out.channels.push_back(ChannelSnapshot{s->producer,s->overflow.load(),s->outside_window.load(),std::vector<Event>(s->events.get(),s->events.get()+n)});}
  return out;
 }
};
}
