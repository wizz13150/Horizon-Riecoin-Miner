#pragma once
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

// Limits task admission. A reduction lets already owned tasks complete; it
// never drops a task, clears a job, rebuilds the sieve, or reconnects the pool.
class NativeThreadBudget {
public:
 struct Package { int package_id; unsigned capacity; bool eligible; bool topology_known=true; };
 // A processor group is an OS locator, never a package identifier.
 struct Worker { int package_id; unsigned rank,group,logical; };
 struct Locator { int package_id; unsigned group,logical; bool topology_known=true; };
 struct Layout { std::vector<Package> packages; std::vector<Worker> workers; };
 struct Desired { int package_id; unsigned threads; };
 struct PackageState {
  int package_id; unsigned capacity; bool eligible; unsigned requested,owned; bool applied,topology_known;
 };
 struct State {
  unsigned requested,capacity; bool applied; uint64_t request_id;
  std::vector<PackageState> packages;
 };
private:
 mutable std::mutex mutex_;
 std::condition_variable changed_;
 std::vector<bool> admitted_;
 std::vector<Package> packages_;
 std::vector<Worker> workers_;
 std::vector<unsigned> workerPackages_,desired_;
 unsigned requested_=0;
 uint64_t requestId_=0;
 bool running_=false;
 bool allowed(unsigned id) const { return workers_.at(id).rank<desired_.at(workerPackages_.at(id)); }
 static bool validateVector(const std::vector<Package>& packages,unsigned capacity,
                            const std::vector<Desired>& vector,std::vector<unsigned>& result) {
  if(vector.size()!=packages.size())return false;
  result.assign(packages.size(),0);std::vector<bool> seen(packages.size(),false);uint64_t total=0;
  for(const auto& entry:vector){
   auto at=std::find_if(packages.begin(),packages.end(),[&](const Package& p){return p.package_id==entry.package_id;});
   if(at==packages.end())return false;
   const auto index=unsigned(at-packages.begin());
   if(seen[index]||entry.threads>at->capacity||(!at->eligible&&entry.threads))return false;
   seen[index]=true;result[index]=entry.threads;total+=entry.threads;
  }
  return total>=1&&total<=capacity;
 }
 void assign(const std::vector<unsigned>& vector,uint64_t revision) {
  desired_=vector;requested_=0;for(auto count:desired_)requested_+=count;
  if(revision)requestId_=revision;
 }
 std::vector<unsigned> globalVector(unsigned count) const {
  std::vector<unsigned> result(packages_.size(),0);
  for(unsigned id=0;id<count;++id)++result.at(workerPackages_.at(id));
  return result;
 }
public:
 // Pure construction used by OS discovery and by the closed offline fixture.
 // Input order is physical-core-first; no package/group/SMT adjacency is guessed.
 static Layout layout(const std::vector<Locator>& locators,const std::vector<int>& selected={},bool all=true) {
  std::map<int,Package> inventory;std::set<std::pair<unsigned,unsigned>> locations;
  std::set<int> eligible;
  for(auto id:selected)if(!eligible.insert(id).second)throw std::invalid_argument("Duplicate selected package");
  for(const auto& locator:locators){
   if(locator.logical>=64||!locations.emplace(locator.group,locator.logical).second)
    throw std::invalid_argument("Invalid or duplicate OS processor locator");
   auto at=inventory.emplace(locator.package_id,Package{locator.package_id,0,all||eligible.count(locator.package_id)!=0,locator.topology_known}).first;
   ++at->second.capacity;at->second.topology_known&=locator.topology_known;
  }
  for(auto id:eligible)if(!inventory.count(id))throw std::invalid_argument("Selected package is not allowed/visible");
  Layout result;for(const auto& entry:inventory)result.packages.push_back(entry.second);
  std::map<int,unsigned> ranks;
  for(const auto& locator:locators)if(inventory.at(locator.package_id).eligible)
   result.workers.push_back({locator.package_id,ranks[locator.package_id]++,locator.group,locator.logical});
  if(result.workers.empty())throw std::invalid_argument("No eligible processor package");
  return result;
 }
 void start(unsigned capacity,unsigned requested){
  std::vector<Worker> workers;
  for(unsigned i=0;i<capacity;++i)workers.push_back({0,i,i/64,i%64});
  start({Package{0,capacity,true,false}},workers,requested);
 }
 void start(const std::vector<Package>& packages,const std::vector<Worker>& workers,unsigned requested,
            const std::vector<Desired>& initial={}) {
  // Validate the immutable map before publishing any new admission state.
  if(packages.empty()||workers.empty()||requested<1||requested>workers.size())
   throw std::invalid_argument("Invalid worker budget capacity/request");
  std::map<int,unsigned> ids;std::vector<std::set<unsigned>> ranks(packages.size());
  std::set<std::pair<unsigned,unsigned>> locations;std::vector<unsigned> workerPackages;
  for(unsigned i=0;i<packages.size();++i){
   if(!packages[i].capacity||!ids.emplace(packages[i].package_id,i).second)
    throw std::invalid_argument("Invalid or duplicate package inventory");
  }
  for(const auto& worker:workers){
   const auto at=ids.find(worker.package_id);
   if(at==ids.end()||!packages[at->second].eligible||worker.rank>=packages[at->second].capacity||
      worker.logical>=64||!ranks[at->second].insert(worker.rank).second||
      !locations.emplace(worker.group,worker.logical).second)
    throw std::invalid_argument("Invalid immutable worker locator/rank");
   // Prefix requests must also be prefixes of each package's local ranks.
   if(worker.rank!=ranks[at->second].size()-1)
    throw std::invalid_argument("Worker package ranks are not in prefix order");
   workerPackages.push_back(at->second);
  }
  for(unsigned i=0;i<packages.size();++i)
   if(ranks[i].size()!=(packages[i].eligible?packages[i].capacity:0))
    throw std::invalid_argument("Worker map does not cover eligible package capacity");
  std::vector<unsigned> vector;
  if(!initial.empty()){
   if(!validateVector(packages,unsigned(workers.size()),initial,vector))
    throw std::invalid_argument("Invalid initial package budgets");
  }else {
   vector.assign(packages.size(),0);for(unsigned id=0;id<requested;++id)++vector[workerPackages[id]];
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if(running_||std::any_of(admitted_.begin(),admitted_.end(),[](bool owned){return owned;}))
   throw std::logic_error("Cannot replace a running or still-owned worker generation");
  packages_=packages;workers_=workers;workerPackages_=std::move(workerPackages);
  admitted_.assign(workers.size(),false);requestId_=0;assign(vector,0);running_=true;
 }
 bool enter(unsigned id){
  std::unique_lock<std::mutex> lock(mutex_);
  if(id>=workers_.size())throw std::out_of_range("Unknown worker budget slot");
  changed_.wait(lock,[&]{return !running_||allowed(id);});
  if(!running_)return false;
  if(admitted_.at(id))throw std::logic_error("Worker already owns an admission");
  admitted_.at(id)=true;return true;
 }
 // The nonblocking path shares the exact predicate used by production enter().
 bool tryEnter(unsigned id){
  std::lock_guard<std::mutex> lock(mutex_);
  if(!running_||!allowed(id)||admitted_.at(id))return false;
  admitted_[id]=true;return true;
 }
 // Used only before a queue item is taken; it never cancels a popped task.
 bool mayTakeTask(unsigned id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return running_&&admitted_.at(id)&&allowed(id);
 }
 void leave(unsigned id){
  std::lock_guard<std::mutex> lock(mutex_);
  if(!admitted_.at(id))throw std::logic_error("Worker has no owned admission");
  admitted_[id]=false;
 }
 bool request(unsigned count,uint64_t revision=0){
  {std::lock_guard<std::mutex> lock(mutex_);
   if(!running_||count<1||count>workers_.size()||(revision&&revision<=requestId_))return false;
   assign(globalVector(count),revision);}
  changed_.notify_all();return true;
 }
 bool request(const std::vector<Desired>& vector,uint64_t revision){
  {std::lock_guard<std::mutex> lock(mutex_);std::vector<unsigned> values;
   if(!running_||!revision||revision<=requestId_||
      !validateVector(packages_,unsigned(workers_.size()),vector,values))return false;
   assign(values,revision);}
  changed_.notify_all();return true;
 }
 void stop(){
  {std::lock_guard<std::mutex> lock(mutex_);running_=false;}
  changed_.notify_all();
 }
 State state() const {
  std::lock_guard<std::mutex> lock(mutex_);
  State result{requested_,unsigned(workers_.size()),true,requestId_,{}};
  for(unsigned i=0;i<packages_.size();++i){const auto& p=packages_[i];
   result.packages.push_back({p.package_id,p.capacity,p.eligible,desired_[i],0,true,p.topology_known});}
  for(unsigned id=0;id<workers_.size();++id)if(admitted_[id]){
   auto& package=result.packages[workerPackages_[id]];++package.owned;
   if(!allowed(id)){package.applied=false;result.applied=false;}
  }
  return result;
 }
};
