#pragma once
#include "native_platform.hpp"
#include "native_thread_budget.hpp"
#ifndef _WIN32
#include <sched.h>
#include <fstream>
#endif
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <stdexcept>
#include <type_traits>
#include <vector>
#ifdef __MINGW32__
#include <pthread.h>
#endif

// No vendor names, guessed SMT adjacency or single global 64-bit CPU index.
// One logical processor per physical core precedes any SMT sibling.
namespace NativeWorkerPlacement {
// Borrow the OS handle without changing ownership. MinGW's POSIX std::thread
// native_handle is a pthread_t identifier, NOT a Win32 HANDLE. Never cast that
// identifier to a pointer: winpthreads owns the lookup and lifetime.
template<class NativeHandle> inline HANDLE osHandle(NativeHandle native) {
#ifndef _WIN32
 return native;
#else
 if constexpr(std::is_convertible_v<NativeHandle,HANDLE>)return native;
 else {
#ifdef __MINGW32__
  static_assert(std::is_same_v<NativeHandle,pthread_t>,"Unknown native thread handle representation");
  return pthread_gethandle(native);
#else
  static_assert(std::is_convertible_v<NativeHandle,HANDLE>,"Unsupported native thread handle representation");
  return nullptr;
#endif
 }
#endif
}
struct Target { WORD group; BYTE logical; unsigned core; BYTE efficiency; int package; unsigned rank=0; };
struct Core { unsigned index; BYTE efficiency; std::vector<Target> logical; int package; bool topologyKnown=true; };
inline std::vector<Target> spread(const std::vector<Core>& cores,bool physicalOnly) {
 std::vector<Target> result;
 for(unsigned sibling=0;;++sibling){
  bool found=false;
  for(const auto& core:cores)if(sibling<core.logical.size()){result.push_back(core.logical[sibling]);found=true;}
  if(!found||physicalOnly)break;
 }
 return result;
}
inline std::vector<Core> discover(bool respectProcessMask=true) {
#ifndef _WIN32
 (void)respectProcessMask;
 cpu_set_t allowed;CPU_ZERO(&allowed);
 if(sched_getaffinity(0,sizeof(allowed),&allowed))throw std::runtime_error("Allowed CPU topology unavailable");
 std::map<std::pair<int,int>,unsigned> keys;std::vector<Core> result;
 for(unsigned cpu=0;cpu<CPU_SETSIZE;++cpu)if(CPU_ISSET(cpu,&allowed)){
  int package=-1,core=-1;
  const auto root=std::string("/sys/devices/system/cpu/cpu")+std::to_string(cpu)+"/topology/";
  std::ifstream(root+"physical_package_id")>>package;std::ifstream(root+"core_id")>>core;
  // Missing package topology is unreported, not an invented physical socket.
  const bool known=package>=0;
  if(!known){package=-1;core=int(cpu);}else if(core<0)core=-int(cpu)-1;
  const auto key=std::make_pair(package,core);
  auto at=keys.find(key);
  if(at==keys.end()){const unsigned id=result.size();keys.emplace(key,id);result.push_back(Core{id,0,{},package,known});at=keys.find(key);}
  result[at->second].logical.push_back(Target{WORD(cpu/64),BYTE(cpu%64),at->second,0,package});
 }
 if(result.empty())throw std::runtime_error("No allowed CPU cores");return result;
#else
 const auto query=[](LOGICAL_PROCESSOR_RELATIONSHIP relation){
  DWORD size=0;
  if(GetLogicalProcessorInformationEx(relation,nullptr,&size)||GetLastError()!=ERROR_INSUFFICIENT_BUFFER||!size)
   throw std::runtime_error("Processor topology query failed");
  std::vector<unsigned char> storage(size);
  if(!GetLogicalProcessorInformationEx(relation,reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(storage.data()),&size))
   throw std::runtime_error("Processor topology read failed");
  storage.resize(size);return storage;
 };
 const auto recordAt=[](const std::vector<unsigned char>& storage,size_t at,LOGICAL_PROCESSOR_RELATIONSHIP relation){
  constexpr size_t prefix=offsetof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX,Processor)+offsetof(PROCESSOR_RELATIONSHIP,GroupMask);
  if(at>storage.size()||storage.size()-at<prefix)throw std::runtime_error("Truncated processor topology record");
  const auto* record=reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(storage.data()+at);
  if(record->Relationship!=relation||record->Size<prefix||record->Size>storage.size()-at||
     !record->Processor.GroupCount||record->Processor.GroupCount>(record->Size-prefix)/sizeof(GROUP_AFFINITY))
   throw std::runtime_error("Invalid processor topology record boundary");
  return record;
 };
 // Packages may share a group, and one package may span several groups.
 // Windows supplies package masks, not numeric package IDs; stable indexes
 // here are ordered by the lowest locator before process-mask filtering.
 const auto packageStorage=query(RelationProcessorPackage);
 std::vector<std::set<std::pair<WORD,BYTE>>> packageMasks;
 for(size_t at=0;at<packageStorage.size();){
  const auto* record=recordAt(packageStorage,at,RelationProcessorPackage);
  std::set<std::pair<WORD,BYTE>> mask;
  for(WORD j=0;j<record->Processor.GroupCount;++j){const auto& group=record->Processor.GroupMask[j];
   for(unsigned bit=0;bit<sizeof(KAFFINITY)*8;++bit)if(group.Mask&(KAFFINITY(1)<<bit))mask.emplace(group.Group,BYTE(bit));}
  if(mask.empty())throw std::runtime_error("Empty processor package mask");
  packageMasks.push_back(std::move(mask));at+=record->Size;
 }
 std::sort(packageMasks.begin(),packageMasks.end(),[](const auto& a,const auto& b){return *a.begin()<*b.begin();});
 std::map<std::pair<WORD,BYTE>,int> packageFor;
 for(unsigned package=0;package<packageMasks.size();++package)
  for(const auto& locator:packageMasks[package])
   if(!packageFor.emplace(locator,int(package)).second)throw std::runtime_error("Overlapping processor package masks");
 const auto storage=query(RelationProcessorCore);const auto size=storage.size();
 GROUP_AFFINITY current{};
 if(!GetThreadGroupAffinity(GetCurrentThread(),&current))throw std::runtime_error("Current processor group unavailable");
 DWORD_PTR allowed=0,system=0;
 const bool restricted=respectProcessMask&&GetProcessAffinityMask(GetCurrentProcess(),&allowed,&system)&&allowed&&allowed!=system;
 std::vector<Core> result;unsigned coreIndex=0;
 for(size_t at=0;at<size;){
  const auto* record=recordAt(storage,at,RelationProcessorCore);
  Core core{coreIndex++,record->Processor.EfficiencyClass,{},-1};
  for(WORD j=0;j<record->Processor.GroupCount;++j){
   const auto& group=record->Processor.GroupMask[j];
   auto mask=group.Mask;
   if(restricted){if(group.Group!=current.Group)continue;mask&=allowed;}
   for(unsigned bit=0;bit<sizeof(KAFFINITY)*8;++bit)
    if(mask&(KAFFINITY(1)<<bit)){
     const auto package=packageFor.find({group.Group,BYTE(bit)});
     if(package==packageFor.end())throw std::runtime_error("Core locator has no processor package");
     if(core.package!=-1&&core.package!=package->second)throw std::runtime_error("Physical core crosses processor packages");
     core.package=package->second;core.logical.push_back(Target{group.Group,BYTE(bit),core.index,core.efficiency,core.package});
    }
  }
  if(!core.logical.empty())result.push_back(std::move(core));
  at+=record->Size;
 }
 std::stable_sort(result.begin(),result.end(),[](const Core& a,const Core& b){return a.efficiency>b.efficiency;});
 if(result.empty())throw std::runtime_error("No allowed physical cores");
 return result;
#endif
}
inline std::vector<Target> targets;
inline std::string mode="off";
inline unsigned physicalCores=0;
inline NativeThreadBudget::Layout budgetLayout;
inline std::vector<NativeThreadBudget::Desired> initialBudgets;
inline bool configured=false;
inline int integer(const std::string& text) {
 size_t used=0;const auto value=std::stoll(text,&used);
 if(used!=text.size()||value<std::numeric_limits<int>::min()||value>std::numeric_limits<int>::max())
  throw std::invalid_argument("Invalid package ID/thread count");
 return int(value);
}
inline std::vector<std::string> fields(const std::string& text) {
 if(text.empty()||text.back()==',')throw std::invalid_argument("Empty package selection/budget field");
 std::vector<std::string> result;std::istringstream input(text);std::string field;
 while(std::getline(input,field,',')){if(field.empty())throw std::invalid_argument("Empty package selection/budget field");result.push_back(field);}
 return result;
}
// Called only before a worker generation starts. That generation retains its
// immutable placement throughout dynamic task-admission changes.
inline unsigned configure(unsigned requested,unsigned oldCapacity) {
 (void)oldCapacity;
 if(configured){
  if(requested<1||requested>targets.size())throw std::runtime_error("Requested worker count exceeds fixed eligible capacity");
  return unsigned(targets.size());
 }
 const char* setting=std::getenv("HORIZON_NATIVE_CORE_MODE");mode=setting?setting:"auto";
 if(mode!="off"&&mode!="auto"&&mode!="physical"&&mode!="logical")throw std::runtime_error("Core mode must be auto, physical, logical or off");
 const char* selectedSetting=std::getenv("HORIZON_NATIVE_CPU_PACKAGES");
 const char* budgetsSetting=std::getenv("HORIZON_NATIVE_CPU_BUDGETS");
 const bool all=!selectedSetting||std::string(selectedSetting)=="all";
 if(mode=="off"&&(!all||budgetsSetting))throw std::runtime_error("Package controls require enforced worker placement");
 std::vector<int> selected;if(!all)for(const auto& field:fields(selectedSetting))selected.push_back(integer(field));
 const auto cores=discover();physicalCores=unsigned(cores.size());const auto available=spread(cores,mode=="physical");
 std::vector<NativeThreadBudget::Locator> locators;
 for(const auto& target:available){
  const auto core=std::find_if(cores.begin(),cores.end(),[&](const Core& c){return c.index==target.core;});
  locators.push_back({target.package,target.group,target.logical,core!=cores.end()&&core->topologyKnown});
 }
 auto plan=NativeThreadBudget::layout(locators,selected,all);
 std::vector<Target> chosen;unsigned slot=0;
 for(const auto& target:available){
  const auto package=std::find_if(plan.packages.begin(),plan.packages.end(),[&](const auto& p){return p.package_id==target.package;});
  if(package->eligible){auto copy=target;copy.rank=plan.workers[slot++].rank;chosen.push_back(copy);}
 }
 if(requested<1||requested>chosen.size()||chosen.size()>std::numeric_limits<uint16_t>::max())
  throw std::runtime_error("Requested worker count exceeds allowed core-mode capacity");
 std::vector<NativeThreadBudget::Desired> budgets;
 if(budgetsSetting){
  std::map<int,unsigned> values;
  for(const auto& field:fields(budgetsSetting)){
   const auto colon=field.find(':');if(colon==std::string::npos)throw std::invalid_argument("Package budget must be id:threads");
   const int id=integer(field.substr(0,colon)),count=integer(field.substr(colon+1));
   if(count<0||!values.emplace(id,unsigned(count)).second)throw std::invalid_argument("Invalid/duplicate package budget");
  }
  uint64_t total=0;
  for(const auto& package:plan.packages){
   const auto at=values.find(package.package_id);
   if(package.eligible&&at==values.end())throw std::invalid_argument("Initial budgets must include every eligible package");
   const unsigned count=at==values.end()?0:at->second;
   if(count>package.capacity||(!package.eligible&&count))throw std::invalid_argument("Initial package budget exceeds eligible capacity");
   budgets.push_back({package.package_id,count});total+=count;
   if(at!=values.end())values.erase(at);
  }
  if(!values.empty()||total!=requested)throw std::invalid_argument("Initial package budgets must match total Threads");
 }
 targets=std::move(chosen);budgetLayout=std::move(plan);initialBudgets=std::move(budgets);configured=true;
 return unsigned(targets.size());
}
inline bool set(HANDLE thread,const Target& target) {
#ifndef _WIN32
 cpu_set_t wanted,actual;CPU_ZERO(&wanted);CPU_ZERO(&actual);const unsigned cpu=unsigned(target.group)*64+target.logical;
 if(cpu>=CPU_SETSIZE)return false;CPU_SET(cpu,&wanted);
 return pthread_setaffinity_np(thread,sizeof(wanted),&wanted)==0&&pthread_getaffinity_np(thread,sizeof(actual),&actual)==0&&CPU_EQUAL(&wanted,&actual);
#else
 GROUP_AFFINITY wanted{};wanted.Group=target.group;wanted.Mask=KAFFINITY(1)<<target.logical;
 if(!SetThreadGroupAffinity(thread,&wanted,nullptr))return false;
 GROUP_AFFINITY actual{};
 return GetThreadGroupAffinity(thread,&actual)&&actual.Group==wanted.Group&&actual.Mask==wanted.Mask;
#endif
}
inline bool pinWorker(HANDLE thread,unsigned id) {
 return mode=="off"||(id<targets.size()&&set(thread,targets[id]));
}
inline bool pinManager(HANDLE thread,unsigned requested) {
 if(mode=="off")return true;
#ifndef _WIN32
 cpu_set_t wanted;CPU_ZERO(&wanted);
 for(unsigned i=0;i<targets.size();++i){
  bool enabled=i<requested;
  if(!initialBudgets.empty())for(const auto& budget:initialBudgets)if(budget.package_id==targets[i].package)enabled=targets[i].rank<budget.threads;
  if(enabled)CPU_SET(unsigned(targets[i].group)*64+targets[i].logical,&wanted);
 }
 return pthread_setaffinity_np(thread,sizeof(wanted),&wanted)==0;
#else
 GROUP_AFFINITY wanted{};bool found=false;
 for(unsigned i=0;i<targets.size();++i){
  bool enabled=i<requested;
  if(!initialBudgets.empty())for(const auto& budget:initialBudgets)if(budget.package_id==targets[i].package)enabled=targets[i].rank<budget.threads;
  if(enabled){if(!found){wanted.Group=targets[i].group;found=true;}if(targets[i].group==wanted.Group)wanted.Mask|=KAFFINITY(1)<<targets[i].logical;}
 }
 if(!found)return false;
 if(!SetThreadGroupAffinity(thread,&wanted,nullptr))return false;
 GROUP_AFFINITY actual{};
 return GetThreadGroupAffinity(thread,&actual)&&actual.Group==wanted.Group&&actual.Mask==wanted.Mask;
#endif
}
}
