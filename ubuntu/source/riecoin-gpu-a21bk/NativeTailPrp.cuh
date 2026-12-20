#pragma once
// Included in the original stage scope, after global native140/CountView APIs.
// Borrow only the parent's GENERIC whole38_dense_native function. No new math,
// module load, GPU count D2H, per-launch allocation or host feedback loop.
namespace m169_native_tail {
#include "native-grid-cubin.inc"
inline bool grid_requested() {
  const char* p=std::getenv("ASTRA_M169_NATIVE_TAIL_GRID");
  if(!p||!*p||!std::strcmp(p,"0"))return false;
  if(!std::strcmp(p,"1"))return true;
  throw std::runtime_error("M169 invalid native grid opt-in");
}
inline bool prefix_resource_requested() {
  const char* p=std::getenv("ASTRA_M169_PREFIX_TAIL");
  if(!p||!*p||!std::strcmp(p,"0"))return false;
  if(!std::strcmp(p,"1"))return true;
  throw std::runtime_error("M169 specialized tail must be0or1");
}
inline bool requested() {
  const char* p=std::getenv("ASTRA_M169_NATIVE_TAIL");
  if(!p||!*p||!std::strcmp(p,"0"))return false;
  if(std::strcmp(p,"1"))throw std::runtime_error("M169 native tail must be0or1");
  return true;
}
__global__ void identity_slots(std::uint32_t* slots,std::uint32_t capacity) {
  const auto i=std::uint64_t(blockIdx.x)*blockDim.x+threadIdx.x;
  if(i<capacity)slots[i]=static_cast<std::uint32_t>(i);
}
__global__ void guarded_count(::m157_device_count::CountView view,
    std::uint32_t capacity,std::uint32_t* immutable_count) {
  if(blockIdx.x||threadIdx.x)return;
  std::uint32_t n=0;
  const bool ok=::m157_device_count::bounded_count(view,capacity,n) &&
    ::m157_device_count::healthy(view);
  // Failure is an existing fatal, NEVER a synthetic composite verdict. The
  // downstream transaction and exact collector still reject the poisoned run.
  *immutable_count=ok?n:0u;
}
struct Qualification {unsigned long long compared{},mismatches{};};
__global__ void compare_every_active_row(const std::uint8_t* native,
    const std::uint8_t* reference,const std::uint32_t* count,
    ::m157_device_count::CountView view,std::uint32_t capacity,Qualification* out) {
  const auto n=*count;
  if(n>capacity){::m157_device_count::poison(view,::m157_device_count::CountOutsideAllocation);return;}
  const auto i=std::uint64_t(blockIdx.x)*blockDim.x+threadIdx.x;
  if(i>=n)return;
  atomicAdd(&out->compared,1ull);
  if(native[i]>1u||reference[i]>1u||native[i]!=reference[i]){
    atomicAdd(&out->mismatches,1ull);
    ::m157_device_count::poison(view,::m157_device_count::UnknownVerdict);
  }
}
class Context {
  CUfunction function_{};
  CUmodule owned_grid_module_{};
  unsigned grid_x_{},block_x_{};
  std::uint32_t* slots_{};
  std::uint32_t* count_{};
  std::uint32_t max_capacity_{};
  cudaStream_t stream_{};
  std::uint8_t* oracle_{};
  Qualification* qualification_{};
public:
  Context()=default;
  Context(const Context&)=delete;
  Context& operator=(const Context&)=delete;
  ~Context(){destroy_after_parent_drain();}
  void destroy_after_parent_drain()noexcept {
    if(slots_)cudaFree(slots_);slots_=nullptr;
    if(count_)cudaFree(count_);count_=nullptr;
    if(oracle_)cudaFree(oracle_);oracle_=nullptr;
    if(qualification_)cudaFree(qualification_);qualification_=nullptr;
    function_=nullptr;stream_=nullptr;max_capacity_=0;
    if(owned_grid_module_)cuModuleUnload(owned_grid_module_);owned_grid_module_=nullptr;
    grid_x_=0;block_x_=0;
  }
  cudaError_t prepare(CUfunction generic,std::uint32_t capacity,cudaStream_t stream,bool qualify,unsigned expected_registers=140u,bool borrowed_grid=false) {
    if(function_||slots_||count_||!generic||!capacity||!stream||
       stream==cudaStreamLegacy||stream==cudaStreamPerThread)
      return cudaErrorInvalidValue;
    const bool use_grid=grid_requested();
    // Specialized borrowed function is independently sealed and job-licensed
    // by the parent. Never substitute the old embedded GENERIC grid module.
    if(!expected_registers||expected_registers>255u||
       (borrowed_grid&&(use_grid||capacity>(1u<<24))))return cudaErrorInvalidValue;
    if(borrowed_grid){grid_x_=qualify?8u:(::m183_q1_reservoir::requested()?1024u:128u);block_x_=32u;}
    if(use_grid){
      if(cuModuleLoadData(&owned_grid_module_,r169_native_grid_cubin)!=CUDA_SUCCESS)
        return cudaErrorInvalidDeviceFunction;
      if(cuModuleGetFunction(&generic,owned_grid_module_,"whole38_dense_native")!=CUDA_SUCCESS)
        return cudaErrorInvalidDeviceFunction;
      // Force repeated rows per lane in qualification; speed mapping is
      // separate but obeys the identical Euclidean indexing invariant.
      grid_x_=qualify?8u:128u;block_x_=32u;
    }
    int regs=0,threads=0;
    if(cuFuncGetAttribute(&regs,CU_FUNC_ATTRIBUTE_NUM_REGS,generic)!=CUDA_SUCCESS||
       cuFuncGetAttribute(&threads,CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK,generic)!=CUDA_SUCCESS||
       regs!=(use_grid?int(r169_native_grid_registers):int(expected_registers))||threads<128)
      return cudaErrorInvalidDeviceFunction;
    if(borrowed_grid)std::cout<<"phase=m169_borrowed_grid_native enabled=1 registers="<<regs
      <<" grid_x="<<grid_x_<<" block_x="<<block_x_
      <<" sealed_job_domain=1 bounded_count=1 independent_resource=1\n";
    if(use_grid)std::cout<<"phase=m169_grid_native enabled=1 registers="<<regs
      <<" grid_x="<<grid_x_<<" block_x="<<block_x_
      <<" cubin_sha256="<<r169_native_grid_cubin_sha256
      <<" ptx_sha256="<<r169_native_grid_ptx_sha256<<"\n";
    auto e=cudaMalloc(reinterpret_cast<void**>(&count_),sizeof(*count_));if(e!=cudaSuccess)return e;
    if(std::uint64_t(capacity)>std::numeric_limits<std::size_t>::max()/sizeof(*slots_))
      return cudaErrorInvalidValue;
    e=cudaMalloc(reinterpret_cast<void**>(&slots_),std::size_t(capacity)*sizeof(*slots_));if(e!=cudaSuccess)return e;
    if(qualify){
      e=cudaMalloc(reinterpret_cast<void**>(&oracle_),std::size_t(capacity));if(e!=cudaSuccess)return e;
      e=cudaMalloc(reinterpret_cast<void**>(&qualification_),sizeof(*qualification_));if(e!=cudaSuccess)return e;
      e=cudaMemsetAsync(qualification_,0,sizeof(*qualification_),stream);if(e!=cudaSuccess)return e;
    }
    function_=generic;max_capacity_=capacity;stream_=stream;
    identity_slots<<<(capacity+255ull)/256ull,256,0,stream_>>>(slots_,capacity);
    return cudaGetLastError();
  }
  cudaError_t launch(const cgbn_mem_t<1280u>* candidates,std::uint8_t* flags,
      ::m157_device_count::CountView view,std::uint32_t capacity,cudaStream_t stream) {
    if(!function_||!count_||!slots_||!candidates||!flags||stream!=stream_||
       capacity>max_capacity_||!::m157_device_count::host_valid(view,capacity,stream))
      return cudaErrorInvalidValue;
    guarded_count<<<1,1,0,stream>>>(view,capacity,count_);
    auto e=cudaGetLastError();if(e!=cudaSuccess)return e;
    // Exactly the existing Q0 five-argument ABI; identity slots make its dense
    // row index also the physical flag index. Count remains entirely on GPU.
    CUdeviceptr input=reinterpret_cast<CUdeviceptr>(candidates);
    CUdeviceptr verdicts=reinterpret_cast<CUdeviceptr>(flags);
    CUdeviceptr slots=reinterpret_cast<CUdeviceptr>(slots_);
    CUdeviceptr count=reinterpret_cast<CUdeviceptr>(count_);
    void* args[]{&input,&verdicts,&slots,&count,&capacity};
    const auto blocks=grid_x_?grid_x_:
      static_cast<unsigned>((std::uint64_t(capacity)+127u)/128u);
    const auto threads=grid_x_?block_x_:128u;
    const auto r=cuLaunchKernel(function_,blocks,1,1,threads,1,1,0,
      reinterpret_cast<CUstream>(stream),args,nullptr);
    if(r!=CUDA_SUCCESS){std::cerr<<"phase=m169_native_tail_driver_error code="<<int(r)<<'\n';return cudaErrorUnknown;}
    if(oracle_){
      // Same original scalar dispatch and actual CountView, EVERY active row.
      // Extra PRP is qualification-only and never called a speed result.
      e=rlow_tail_host::launch_member_prp_counted(candidates,oracle_,view,capacity,stream);
      if(e!=cudaSuccess)return e;
      compare_every_active_row<<<(std::uint64_t(capacity)+255u)/256u,256,0,stream>>>(
        flags,oracle_,count_,view,capacity,qualification_);
      return cudaGetLastError();
    }
    return cudaSuccess;
  }
  cudaError_t finish_after_parent_drain() {
    if(!function_)return cudaSuccess;
    Qualification q{};
    if(qualification_){
      const auto e=cudaMemcpy(&q,qualification_,sizeof(q),cudaMemcpyDeviceToHost);
      if(e!=cudaSuccess)return e;
      if(!q.compared||q.mismatches)return cudaErrorUnknown;
    }
    std::cout<<"phase=m169_native_tail_closed qualification="<<(qualification_?1:0)
      <<" compared="<<q.compared<<" mismatches="<<q.mismatches
      <<" device_count=1 exact_predicate_preserved=1\n";
    return cudaSuccess;
  }
};
} // namespace m169_native_tail
