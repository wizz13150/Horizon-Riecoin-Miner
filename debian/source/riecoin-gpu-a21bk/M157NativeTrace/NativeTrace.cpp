#include "NativeTrace.hpp"
#include "RawRow.hpp"
#include "../M194FailureFence.cuh"
#if defined(__MINGW32__) && !defined(__clang__)
// Local cross-host COMPILE check only: retain the SDK's MSVC pack(push,1)
// semantics. A real MSVC/SDK ABI check remains required before native use.
#define HNT_PRAGMA(x) _Pragma(#x)
#define __pragma(x) HNT_PRAGMA(x)
#endif
#include <cupti_activity.h>
#include <cupti_version.h>
#include <cupti_runtime_cbid.h>
#include <generated_cuda_runtime_api_meta.h>
#include <atomic>
#include <cstring>
#include <cstdlib>
#include <mutex>
#ifdef _WIN32
#include <malloc.h>
#include <windows.h>
#endif

// ABI bound to the installed CUDA12.8 CUPTI headers: Kernel9/Memcpy6/Memset4.
// Compile-only proposal; not included in frozen R104 or any promoted image.
namespace horizon_native_trace { namespace {
std::mutex writer_mutex;
std::FILE* output=nullptr;
std::atomic<unsigned> phase{0},errors{0};
std::uint64_t records=0,gpu_records=0,invalid_time=0,unknown=0,dropped=0,origin=0;
std::uint64_t edge_records=0;
std::uint32_t runtime_cupti_version=0;
CUpti_SubscriberHandle subscriber{};
bool subscribed=false;
bool runtime_domain_enabled=false,driver_domain_enabled=false;
#ifndef RIECOIN_CUPTI_STATUS_ONLY
#define RIECOIN_CUPTI_STATUS_ONLY 0
#endif
static_assert(RIECOIN_CUPTI_STATUS_ONLY==0 || RIECOIN_CUPTI_STATUS_ONLY==1,"observer mode");
constexpr bool status_only=RIECOIN_CUPTI_STATUS_ONLY!=0;
std::atomic<unsigned long long> status_exit_checks{0};
unsigned enabled=0;
constexpr CUpti_ActivityKind kinds[]={CUPTI_ACTIVITY_KIND_CONCURRENT_KERNEL,
 CUPTI_ACTIVITY_KIND_MEMCPY,CUPTI_ACTIVITY_KIND_MEMSET,
 CUPTI_ACTIVITY_KIND_RUNTIME,CUPTI_ACTIVITY_KIND_DRIVER};
// Deliberately NOT CUPTI_ACTIVITY_KIND_KERNEL: that mode serializes kernels.
// We must observe concurrency rather than remove it through instrumentation.
bool checked(CUptiResult r){
 if(r==CUPTI_SUCCESS)return true;
 m194_failure_fence::stop(int(r),"cupti","diagnostic API; no cleanup after error");
}
constexpr CUpti_CallbackId edge_callbacks[]={
 CUPTI_RUNTIME_TRACE_CBID_cudaEventRecord_v3020,
 CUPTI_RUNTIME_TRACE_CBID_cudaEventRecord_ptsz_v7000,
 CUPTI_RUNTIME_TRACE_CBID_cudaEventRecordWithFlags_v11010,
 CUPTI_RUNTIME_TRACE_CBID_cudaEventRecordWithFlags_ptsz_v11010,
 CUPTI_RUNTIME_TRACE_CBID_cudaStreamWaitEvent_v3020,
 CUPTI_RUNTIME_TRACE_CBID_cudaStreamWaitEvent_ptsz_v7000,
 CUPTI_RUNTIME_TRACE_CBID_cudaEventSynchronize_v3020,
 CUPTI_RUNTIME_TRACE_CBID_cudaStreamSynchronize_v3020,
 CUPTI_RUNTIME_TRACE_CBID_cudaStreamSynchronize_ptsz_v7000,
 CUPTI_RUNTIME_TRACE_CBID_cudaEventCreate_v3020,
 CUPTI_RUNTIME_TRACE_CBID_cudaEventCreateWithFlags_v3020,
 CUPTI_RUNTIME_TRACE_CBID_cudaEventDestroy_v3020,
 CUPTI_RUNTIME_TRACE_CBID_cudaStreamCreate_v3020,
 CUPTI_RUNTIME_TRACE_CBID_cudaStreamCreateWithFlags_v5000,
 CUPTI_RUNTIME_TRACE_CBID_cudaStreamCreateWithPriority_v5050,
 CUPTI_RUNTIME_TRACE_CBID_cudaStreamDestroy_v5050};
// record_class1 is a runtime callback instant; class0 remains Activity API.
// edge_op:1 record,2 wait,3 event sync,4 stream sync,5 event create,
// 6 event destroy,7 stream create,8 stream destroy. ENTER outputs are UNKNOWN.
void CUPTIAPI edge_callback(void*,CUpti_CallbackDomain domain,CUpti_CallbackId id,const void* data){
 if(domain!=CUPTI_CB_DOMAIN_RUNTIME_API || !data)return;
 const auto* info=static_cast<const CUpti_CallbackData*>(data);
 if(!info->functionParams){++errors;return;}
 Row r;r.record_class=1;r.kind=CUPTI_ACTIVITY_KIND_RUNTIME;r.cbid=id;
 r.stream=CUPTI_INVALID_STREAM_ID;
 r.correlation=info->correlationId;r.context=info->contextUid;
 if(info->callbackSite!=CUPTI_API_ENTER && info->callbackSite!=CUPTI_API_EXIT){++errors;return;}
 r.api_return=UINT32_MAX;
 const bool exited=info->callbackSite==CUPTI_API_EXIT;
 r.site=exited?2u:1u;
 if(exited){
  if(info->functionReturnValue)std::memcpy(&r.api_return,info->functionReturnValue,4);
  else ++errors;
 }
#ifdef _WIN32
 r.pid=GetCurrentProcessId();r.tid=GetCurrentThreadId();
#endif
#define HNT_EDGE_CASE(tag,code,...) case CUPTI_RUNTIME_TRACE_CBID_##tag: { \
 const auto& p=*static_cast<const tag##_params*>(info->functionParams); \
 r.edge_op=code; __VA_ARGS__; break; }
#define HNT_HANDLES r.event_handle=reinterpret_cast<std::uintptr_t>(p.event);r.stream_handle=reinterpret_cast<std::uintptr_t>(p.stream)
#define HNT_EVENT_OUTPUT if(exited && r.api_return==0 && p.event)r.event_handle=reinterpret_cast<std::uintptr_t>(*p.event)
#define HNT_STREAM_OUTPUT if(exited && r.api_return==0 && p.pStream)r.stream_handle=reinterpret_cast<std::uintptr_t>(*p.pStream)
 switch(id){
  HNT_EDGE_CASE(cudaEventRecord_v3020,1,HNT_HANDLES)
  HNT_EDGE_CASE(cudaEventRecord_ptsz_v7000,1,HNT_HANDLES)
  HNT_EDGE_CASE(cudaEventRecordWithFlags_v11010,1,HNT_HANDLES;r.flags=p.flags)
  HNT_EDGE_CASE(cudaEventRecordWithFlags_ptsz_v11010,1,HNT_HANDLES;r.flags=p.flags)
  HNT_EDGE_CASE(cudaStreamWaitEvent_v3020,2,HNT_HANDLES;r.flags=p.flags)
  HNT_EDGE_CASE(cudaStreamWaitEvent_ptsz_v7000,2,HNT_HANDLES;r.flags=p.flags)
  HNT_EDGE_CASE(cudaEventSynchronize_v3020,3,r.event_handle=reinterpret_cast<std::uintptr_t>(p.event))
  HNT_EDGE_CASE(cudaStreamSynchronize_v3020,4,r.stream_handle=reinterpret_cast<std::uintptr_t>(p.stream))
  HNT_EDGE_CASE(cudaStreamSynchronize_ptsz_v7000,4,r.stream_handle=reinterpret_cast<std::uintptr_t>(p.stream))
  HNT_EDGE_CASE(cudaEventCreate_v3020,5,HNT_EVENT_OUTPUT)
  HNT_EDGE_CASE(cudaEventCreateWithFlags_v3020,5,HNT_EVENT_OUTPUT;r.flags=p.flags)
  HNT_EDGE_CASE(cudaEventDestroy_v3020,6,r.event_handle=reinterpret_cast<std::uintptr_t>(p.event))
  HNT_EDGE_CASE(cudaStreamCreate_v3020,7,HNT_STREAM_OUTPUT)
  HNT_EDGE_CASE(cudaStreamCreateWithFlags_v5000,7,HNT_STREAM_OUTPUT;r.flags=p.flags)
  HNT_EDGE_CASE(cudaStreamCreateWithPriority_v5050,7,HNT_STREAM_OUTPUT;r.flags=p.flags)
  HNT_EDGE_CASE(cudaStreamDestroy_v5050,8,r.stream_handle=reinterpret_cast<std::uintptr_t>(p.stream))
  default:++errors;return;
 }
#undef HNT_HANDLES
#undef HNT_EVENT_OUTPUT
#undef HNT_STREAM_OUTPUT
#undef HNT_EDGE_CASE
 const bool stream_valid=(r.edge_op==1 || r.edge_op==2 || r.edge_op==4 ||
   (r.edge_op==7 && exited && r.api_return==0) || (r.edge_op==8 && !exited));
 const bool per_thread=id==CUPTI_RUNTIME_TRACE_CBID_cudaEventRecord_ptsz_v7000 ||
  id==CUPTI_RUNTIME_TRACE_CBID_cudaEventRecordWithFlags_ptsz_v11010 ||
  id==CUPTI_RUNTIME_TRACE_CBID_cudaStreamWaitEvent_ptsz_v7000 ||
  id==CUPTI_RUNTIME_TRACE_CBID_cudaStreamSynchronize_ptsz_v7000;
 if(stream_valid && info->context){
  checked(cuptiGetStreamIdEx(info->context,reinterpret_cast<CUstream>(
    static_cast<std::uintptr_t>(r.stream_handle)),per_thread?1u:0u,&r.stream));
 }
 if(!checked(cuptiGetTimestamp(&r.start)))return;
 r.end=r.start;
 std::lock_guard<std::mutex> lock(writer_mutex);++edge_records;
 if(!r.start)++invalid_time;
 if(!output || !write_row(output,r))++errors;
}
static_assert(sizeof(cudaError_t)==sizeof(int) && sizeof(CUresult)==sizeof(int),"CUPTI status ABI");
// CUPTI12.8 cupti_callbacks.h defines returnValue as cudaError_t/CUresult
// at API_EXIT. Exclude the three runtime APIs whose C return is not a status.
// Polling NOT_READY is normal ONLY for the exact event/stream query APIs.
void CUPTIAPI guarded_callback(void* user,CUpti_CallbackDomain domain,
                              CUpti_CallbackId id,const void* data){
 if(domain!=CUPTI_CB_DOMAIN_RUNTIME_API && domain!=CUPTI_CB_DOMAIN_DRIVER_API)return;
 if(!data)m194_failure_fence::stop(-1,"callback","missing API data");
 const auto* info=static_cast<const CUpti_CallbackData*>(data);
 const bool runtime=domain==CUPTI_CB_DOMAIN_RUNTIME_API;
 const bool non_status=runtime && (
   id==CUPTI_RUNTIME_TRACE_CBID_cudaGetErrorString_v3020 ||
   id==CUPTI_RUNTIME_TRACE_CBID_cudaGetErrorName_v6050 ||
   id==CUPTI_RUNTIME_TRACE_CBID_cudaCreateChannelDesc_v3020);
 if(info->callbackSite==CUPTI_API_EXIT && !non_status){
  if(!info->functionReturnValue)
   m194_failure_fence::stop(-1,"callback","missing API exit status");
  int code=0;std::memcpy(&code,info->functionReturnValue,sizeof(code));
  const char* name=info->functionName?info->functionName:"unknown";
  const bool query=runtime ?
    (!std::strcmp(name,"cudaEventQuery") || !std::strcmp(name,"cudaStreamQuery") ||
     !std::strcmp(name,"cudaStreamQuery_ptsz")) :
    (!std::strcmp(name,"cuEventQuery") || !std::strcmp(name,"cuStreamQuery") ||
     !std::strcmp(name,"cuStreamQuery_ptsz"));
  const int pending=runtime?int(cudaErrorNotReady):int(CUDA_ERROR_NOT_READY);
  if(code && !(query && code==pending))
   m194_failure_fence::stop(code,runtime?"runtime-exit":"driver-exit",name);
 }
  // Exact same API-exit fence above, but no stream-ID/timestamp/raw-edge work.
  if(status_only){
    if(info->callbackSite==CUPTI_API_EXIT && !non_status)
      status_exit_checks.fetch_add(1,std::memory_order_relaxed);
    return;
  }
  // Keep the original raw edge schema exact. Unrelated APIs are NOT fake edges.
 if(runtime)for(const auto edge:edge_callbacks)if(id==edge){
  edge_callback(user,domain,id,data);break;
 }
}
void CUPTIAPI request_buffer(std::uint8_t** buffer,std::size_t* size,std::size_t* max_records) {
 constexpr std::size_t capacity=8u*1024u*1024u;
#ifdef _WIN32
 *buffer=static_cast<std::uint8_t*>(_aligned_malloc(capacity,8));
#else
 *buffer=static_cast<std::uint8_t*>(std::aligned_alloc(8,capacity));
#endif
 *size=*buffer?capacity:0;*max_records=0;if(!*buffer)++errors;
}
void CUPTIAPI complete_buffer(CUcontext context,std::uint32_t stream,
                             std::uint8_t* buffer,std::size_t,std::size_t valid) {
 // CUPTI owns ordering between callbacks. Records are NOT assumed ordered.
 std::lock_guard<std::mutex> lock(writer_mutex);
 CUpti_Activity* activity=nullptr;
 for(;;){
  const auto status=cuptiActivityGetNextRecord(buffer,valid,&activity);
  if(status==CUPTI_ERROR_MAX_LIMIT_REACHED)break;
  if(!checked(status))break;
  Row r;r.kind=static_cast<std::uint32_t>(activity->kind);bool gpu=false;
  switch(activity->kind){
   case CUPTI_ACTIVITY_KIND_CONCURRENT_KERNEL:{
    const auto& a=*reinterpret_cast<const CUpti_ActivityKernel9*>(activity);
    r.start=a.start;r.end=a.end;r.device=a.deviceId;r.context=a.contextId;
    r.stream=a.streamId;r.correlation=a.correlationId;r.name=a.name;
    r.grid[0]=a.gridX;r.grid[1]=a.gridY;r.grid[2]=a.gridZ;
    r.block[0]=a.blockX;r.block[1]=a.blockY;r.block[2]=a.blockZ;
    r.registers=a.registersPerThread;gpu=true;break;
   }
   case CUPTI_ACTIVITY_KIND_MEMCPY:{
    const auto& a=*reinterpret_cast<const CUpti_ActivityMemcpy6*>(activity);
    r.start=a.start;r.end=a.end;r.device=a.deviceId;r.context=a.contextId;
    r.stream=a.streamId;r.correlation=a.correlationId;r.bytes=a.bytes;
    r.copy_kind=a.copyKind;r.src_kind=a.srcKind;r.dst_kind=a.dstKind;r.flags=a.flags;
    r.runtime_correlation=a.runtimeCorrelationId;
    gpu=true;break;
   }
   case CUPTI_ACTIVITY_KIND_MEMSET:{
    const auto& a=*reinterpret_cast<const CUpti_ActivityMemset4*>(activity);
    r.start=a.start;r.end=a.end;r.device=a.deviceId;r.context=a.contextId;
    r.stream=a.streamId;r.correlation=a.correlationId;r.bytes=a.bytes;gpu=true;break;
   }
   case CUPTI_ACTIVITY_KIND_RUNTIME:case CUPTI_ACTIVITY_KIND_DRIVER:{
    const auto& a=*reinterpret_cast<const CUpti_ActivityAPI*>(activity);
    r.start=a.start;r.end=a.end;r.correlation=a.correlationId;
    r.cbid=a.cbid;r.pid=a.processId;r.tid=a.threadId;r.api_return=a.returnValue;break;
   }
   default:++unknown;continue;
  }
  ++records;if(gpu)++gpu_records;
  if(!r.start || !r.end || r.end<r.start)++invalid_time;
  // Retain even incomplete/invalid records; reject qualification separately.
  if(!output || !write_row(output,r))++errors;
 }
 std::size_t lost=0;
 if(checked(cuptiActivityGetNumDroppedRecords(context,stream,&lost)))dropped+=lost;
#ifdef _WIN32
 _aligned_free(buffer);
#else
 std::free(buffer);
#endif
}
void stop_collection(){
 if(runtime_domain_enabled){checked(cuptiEnableDomain(0,subscriber,CUPTI_CB_DOMAIN_RUNTIME_API));runtime_domain_enabled=false;}
 if(driver_domain_enabled){checked(cuptiEnableDomain(0,subscriber,CUPTI_CB_DOMAIN_DRIVER_API));driver_domain_enabled=false;}
 if(subscribed){checked(cuptiUnsubscribe(subscriber));subscribed=false;}
 while(enabled)checked(cuptiActivityDisable(kinds[--enabled]));
 // Blocking delivery, NOT a device fence. Existing native drain must precede.
  if(!status_only)checked(cuptiActivityFlushAll(CUPTI_ACTIVITY_FLAG_FLUSH_FORCED));
}
} // namespace
const char* collection_mode() noexcept {return status_only?"status_only":"activity_and_edges";}
bool begin(const char* raw_csv){
 unsigned expected=0;if(!phase.compare_exchange_strong(expected,1))return false;
 output=std::fopen(raw_csv,"wbx"); // No overwrite; caller owns unique lab path.
 if(!output){phase=3;return false;}
 if(!write_header(output) || !checked(cuptiGetVersion(&runtime_cupti_version)) ||
     runtime_cupti_version!=CUPTI_API_VERSION ||
     (!status_only && (!checked(cuptiGetTimestamp(&origin)) ||
      !checked(cuptiActivityRegisterCallbacks(request_buffer,complete_buffer))))){
  std::fclose(output);output=nullptr;phase=3;return false;
 }
 if(!status_only)for(const auto kind:kinds){
  if(!checked(cuptiActivityEnable(kind))){
   stop_collection();std::fclose(output);output=nullptr;phase=3;return false;
  }
  ++enabled;
 }
 if(!checked(cuptiSubscribe(&subscriber,guarded_callback,nullptr))){
  stop_collection();std::fclose(output);output=nullptr;phase=3;return false;
 }
 subscribed=true;
 checked(cuptiEnableDomain(1,subscriber,CUPTI_CB_DOMAIN_DRIVER_API));
 driver_domain_enabled=true;
 checked(cuptiEnableDomain(1,subscriber,CUPTI_CB_DOMAIN_RUNTIME_API));
 runtime_domain_enabled=true;
 return true;
}
bool finish(const char* receipt_json){
 unsigned expected=1;if(!phase.compare_exchange_strong(expected,2))return false;
 stop_collection();
 std::lock_guard<std::mutex> lock(writer_mutex);
 if(!output || std::fflush(output)!=0 || std::ferror(output))++errors;
 if(output && std::fclose(output)!=0)++errors;
 output=nullptr;
  if(status_only){
    const auto checks=status_exit_checks.load(std::memory_order_relaxed);
    const bool valid=checks>0 && !errors.load() && !records && !gpu_records &&
      !edge_records && !unknown && !dropped && !invalid_time && !enabled &&
      !subscribed && !runtime_domain_enabled && !driver_domain_enabled;
    auto* receipt=std::fopen(receipt_json,"wbx");if(!receipt)return false;
    const bool written=std::fprintf(receipt,
      "{\"schema\":\"native-cupti-status-fence-v1\",\"mode\":\"status_only\","
      "\"state\":\"FINISHED_AFTER_EXISTING_CALLER_DRAIN\",\"api_exit_checks\":%llu,"
      "\"activity_collection_enabled\":false,\"GPU_activity_records\":0,"
      "\"raw_edge_records\":0,\"raw_integrity_checks_pass\":false,"
      "\"status_fence_checks_pass\":%s,\"compiled_cupti_api\":%u,"
      "\"runtime_cupti_api\":%u,\"coverage_or_speed_acceptance\":false}\n",
      checks,valid?"true":"false",static_cast<unsigned>(CUPTI_API_VERSION),
      runtime_cupti_version)>0;
    const bool closed=std::fclose(receipt)==0;return valid&&written&&closed;
  }
  const bool intact=!errors.load()&&!unknown&&!dropped&&!invalid_time&&gpu_records>0;
 auto* receipt=std::fopen(receipt_json,"wbx");if(!receipt)return false;
 const bool written=std::fprintf(receipt,
  "{\"schema\":\"native-cupti12.8-raw-v1\",\"state\":\"EXPLICIT_FINISH_AFTER_CALLER_DRAIN\","
  "\"origin_ns\":%llu,\"records\":%llu,\"gpu_records\":%llu,\"invalid_timestamps\":%llu,"
  "\"runtime_edge_records\":%llu,"
  "\"compiled_cupti_api\":%u,\"runtime_cupti_api\":%u,"
  "\"unknown_kinds\":%llu,\"dropped_records\":%llu,\"errors\":%u,\"raw_integrity_checks_pass\":%s,"
  "\"concurrent_kernel_kind_only\":true,\"physical_one_ns_accuracy_claim\":false,"
  "\"callback_sites\":\"1=ENTER,2=EXIT\",\"enter_return_is_unknown_UINT32_MAX\":true,"
  "\"native_oracle_and_coverage_qualification_still_required\":true}\n",
  static_cast<unsigned long long>(origin),static_cast<unsigned long long>(records),
  static_cast<unsigned long long>(gpu_records),static_cast<unsigned long long>(invalid_time),
  static_cast<unsigned long long>(edge_records),
  static_cast<unsigned>(CUPTI_API_VERSION),runtime_cupti_version,
  static_cast<unsigned long long>(unknown),static_cast<unsigned long long>(dropped),
  errors.load(),intact?"true":"false")>0;
 const bool closed=std::fclose(receipt)==0;return intact&&written&&closed;
}
} // namespace horizon_native_trace
