#pragma once
#include "native_platform.hpp"
#ifndef _WIN32
#include <sched.h>
#include <fstream>
#include <map>
#endif
#include <algorithm>
#include <cstdlib>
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
struct Target { WORD group; BYTE logical; unsigned core; BYTE efficiency; };
struct Core { unsigned index; BYTE efficiency; std::vector<Target> logical; };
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
  if(package<0||core<0){package=0;core=int(cpu);}
  const auto key=std::make_pair(package,core);
  auto at=keys.find(key);
  if(at==keys.end()){const unsigned id=result.size();keys.emplace(key,id);result.push_back(Core{id,0,{}});at=keys.find(key);}
  result[at->second].logical.push_back(Target{WORD(cpu/64),BYTE(cpu%64),at->second,0});
 }
 if(result.empty())throw std::runtime_error("No allowed CPU cores");return result;
#else
 DWORD size=0;
 if(GetLogicalProcessorInformationEx(RelationProcessorCore,nullptr,&size)||GetLastError()!=ERROR_INSUFFICIENT_BUFFER)
  throw std::runtime_error("Physical-core topology query failed");
 std::vector<unsigned char> storage(size);
 if(!GetLogicalProcessorInformationEx(RelationProcessorCore,reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(storage.data()),&size))
  throw std::runtime_error("Physical-core topology read failed");
 GROUP_AFFINITY current{};
 if(!GetThreadGroupAffinity(GetCurrentThread(),&current))throw std::runtime_error("Current processor group unavailable");
 DWORD_PTR allowed=0,system=0;
 const bool restricted=respectProcessMask&&GetProcessAffinityMask(GetCurrentProcess(),&allowed,&system)&&allowed&&allowed!=system;
 std::vector<Core> result;unsigned coreIndex=0;
 for(DWORD at=0;at<size;){
  const auto* record=reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(storage.data()+at);
  if(record->Size<sizeof(DWORD)*2||record->Size>size-at)throw std::runtime_error("Invalid topology record boundary");
  Core core{coreIndex++,record->Processor.EfficiencyClass,{}};
  for(WORD j=0;j<record->Processor.GroupCount;++j){
   const auto& group=record->Processor.GroupMask[j];
   auto mask=group.Mask;
   if(restricted){if(group.Group!=current.Group)continue;mask&=allowed;}
   for(unsigned bit=0;bit<sizeof(KAFFINITY)*8;++bit)
    if(mask&(KAFFINITY(1)<<bit))core.logical.push_back(Target{group.Group,BYTE(bit),core.index,core.efficiency});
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
// Called only before a worker generation starts. That generation retains its
// immutable placement throughout dynamic task-admission changes.
inline unsigned configure(unsigned requested,unsigned oldCapacity) {
 const char* setting=std::getenv("HORIZON_NATIVE_CORE_MODE");mode=setting?setting:"auto";
 if(mode=="off"){targets.clear();physicalCores=0;return oldCapacity;}
 if(mode!="auto"&&mode!="physical"&&mode!="logical")throw std::runtime_error("Core mode must be auto, physical, logical or off");
 const auto cores=discover();physicalCores=unsigned(cores.size());targets=spread(cores,mode=="physical");
 if(requested>targets.size())throw std::runtime_error("Requested worker count exceeds allowed core-mode capacity");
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
 for(unsigned i=0;i<std::min(requested,unsigned(targets.size()));++i)CPU_SET(unsigned(targets[i].group)*64+targets[i].logical,&wanted);
 return pthread_setaffinity_np(thread,sizeof(wanted),&wanted)==0;
#else
 GROUP_AFFINITY wanted{};wanted.Group=targets.front().group;
 for(unsigned i=0;i<std::min(requested,unsigned(targets.size()));++i)
  if(targets[i].group==wanted.Group)wanted.Mask|=KAFFINITY(1)<<targets[i].logical;
 if(!SetThreadGroupAffinity(thread,&wanted,nullptr))return false;
 GROUP_AFFINITY actual{};
 return GetThreadGroupAffinity(thread,&actual)&&actual.Group==wanted.Group&&actual.Mask==wanted.Mask;
#endif
}
}
