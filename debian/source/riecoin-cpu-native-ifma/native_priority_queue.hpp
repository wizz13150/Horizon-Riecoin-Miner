#pragma once
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <utility>

// Two scheduling classes share one wake condition and one ownership counter.
// Primary queue size preserves the manager's historical demand metric.
// Assistance remains visible to drain/clear, without synthetic primary tasks.
template<class T> class NativePriorityQueue {
 std::deque<T> primary_, assistance_;
 std::mutex mutex_;
 std::condition_variable changed_;
 std::atomic<uint64_t> owned_{0};
 T take(std::deque<T>& queue) {
  T item=std::move(queue.front());queue.pop_front();
  owned_.fetch_add(1,std::memory_order_release);
  return item;
 }
public:
 void push_back(T item) {
  {std::lock_guard<std::mutex> lock(mutex_);primary_.push_back(std::move(item));}
  changed_.notify_one();
 }
 void push_front(T item) {
  {std::lock_guard<std::mutex> lock(mutex_);primary_.push_front(std::move(item));}
  changed_.notify_one();
 }
 void push_assist_back(T item) {
  {std::lock_guard<std::mutex> lock(mutex_);assistance_.push_back(std::move(item));}
  changed_.notify_one();
 }
 T blocking_pop_front_tracked(bool& fromAssist) {
  std::unique_lock<std::mutex> lock(mutex_);
  changed_.wait(lock,[&]{return !primary_.empty()||!assistance_.empty();});
  fromAssist=primary_.empty();
  return take(fromAssist?assistance_:primary_);
 }
 T blocking_pop_front_tracked() {
  bool fromAssist=false;return blocking_pop_front_tracked(fromAssist);
 }
 template<class MayTake> bool blocking_pop_front_tracked(T& item,bool& fromAssist,MayTake mayTake) {
  std::unique_lock<std::mutex> lock(mutex_);
  changed_.wait(lock,[&]{return !mayTake()||!primary_.empty()||!assistance_.empty();});
  // Cancellation wins without removing an item or acquiring tracked ownership.
  // A request racing after this check leaves the already-owned admission valid
  // for this one popped item; its mathematical receipt must still finish.
  if(!mayTake())return false;
  fromAssist=primary_.empty();item=take(fromAssist?assistance_:primary_);return true;
 }
 void wake_waiters() {
  // Admission has its own mutex. Synchronize with the queue mutex before
  // notifying so a change cannot be lost between predicate check and wait.
  {std::lock_guard<std::mutex> lock(mutex_);}
  changed_.notify_all();
 }
 bool try_pop_front_tracked(T& item) {
  std::lock_guard<std::mutex> lock(mutex_);
  if(primary_.empty())return false;
  item=take(primary_);return true;
 }
 bool try_pop_assist_tracked(T& item) {
  std::lock_guard<std::mutex> lock(mutex_);
  if(assistance_.empty())return false;
  item=take(assistance_);return true;
 }
 void retire_tracked() {
  const auto previous=owned_.fetch_sub(1,std::memory_order_acq_rel);
  assert(previous!=0);
 }
 bool tracked_drained() {
  std::lock_guard<std::mutex> lock(mutex_);
  return primary_.empty()&&assistance_.empty()&&owned_.load(std::memory_order_acquire)==0;
 }
 uint32_t size() {
  std::lock_guard<std::mutex> lock(mutex_);return static_cast<uint32_t>(primary_.size());
 }
 uint32_t assist_size() {
  std::lock_guard<std::mutex> lock(mutex_);return static_cast<uint32_t>(assistance_.size());
 }
 uint64_t owned() const {return owned_.load(std::memory_order_acquire);}
 uint64_t clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  const uint64_t removed=primary_.size()+assistance_.size();
  primary_.clear();assistance_.clear();return removed;
 }
};
