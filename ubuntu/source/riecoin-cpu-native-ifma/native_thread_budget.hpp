#pragma once
#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <vector>

// Limits task admission. A reduction lets already owned tasks complete; it
// never drops a task, clears a job, rebuilds the sieve, or reconnects the pool.
class NativeThreadBudget {
 mutable std::mutex mutex_;
 std::condition_variable changed_;
 std::vector<bool> admitted_;
 unsigned requested_=0;
 bool running_=false;
public:
 void start(unsigned capacity,unsigned requested){
  std::lock_guard<std::mutex> lock(mutex_);
  admitted_.assign(capacity,false);requested_=std::clamp(requested,1U,capacity);running_=true;
 }
 bool enter(unsigned id){
  std::unique_lock<std::mutex> lock(mutex_);
  changed_.wait(lock,[&]{return !running_||id<requested_;});
  if(!running_)return false;
  admitted_.at(id)=true;return true;
 }
 void leave(unsigned id){std::lock_guard<std::mutex> lock(mutex_);admitted_.at(id)=false;}
 bool request(unsigned count){
  {std::lock_guard<std::mutex> lock(mutex_);
   if(!running_||count<1||count>admitted_.size())return false;
   requested_=count;}
  changed_.notify_all();return true;
 }
 void stop(){
  {std::lock_guard<std::mutex> lock(mutex_);running_=false;}
  changed_.notify_all();
 }
 struct State{unsigned requested,capacity;bool applied;};
 State state() const {
  std::lock_guard<std::mutex> lock(mutex_);bool applied=true;
  for(unsigned i=requested_;i<admitted_.size();++i)applied&=!admitted_[i];
  return {requested_,unsigned(admitted_.size()),applied};
 }
};
