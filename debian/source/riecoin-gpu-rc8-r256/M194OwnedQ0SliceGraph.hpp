#pragma once
#include <cuda.h>
#include <cuda_runtime_api.h>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

// SOURCE prototype, not wired into the accepted miner. Pinned CUDA12.8/SM86.
// The caller MUST have admitted the exact sliced CUBIN/job before prepare().
// Same bank/count/slots must remain immutable under the EXISTING capture,
// calculation and tail-retire dependencies. Never add a host wait per bank.
namespace m194_q0_slices {
struct Config {
  bool enabled{};
  unsigned bits{128};
};
inline Config config() {
  Config c{};
  const char* on=std::getenv("ASTRA_M194_Q0_SLICED");
  if(!on||!std::strcmp(on,"0"))return c;
  if(std::strcmp(on,"1"))throw std::runtime_error("M194 Q0 sliced accepts only explicit0or1");
  c.enabled=true;
  const char* bits=std::getenv("ASTRA_M194_Q0_SLICE_BITS");
  if(bits&&*bits) {
    char* end=nullptr;const auto value=std::strtoul(bits,&end,10);
    if(!end||*end||value<32||value>1152||value%32)
      throw std::runtime_error("M194 Q0 slice width must be32..1152,multiple32");
    c.bits=static_cast<unsigned>(value);
  }
  return c;
}
struct Input {
  CUdeviceptr numbers{},flags{},slots{},count{};
  std::uint32_t capacity{};
};
class OwnedGraph {
  static constexpr unsigned max_nodes=36,words=37;
  struct Args {
    CUdeviceptr numbers{},flags{},slots{},count{};
    std::uint32_t capacity{};
    CUdeviceptr state{};
    std::uint32_t top{},bottom{};
  };
  CUgraph graph_{};
  CUgraphExec executable_{};
  CUstream stream_{};
  CUfunction slice_{};
  std::uint32_t* state_{};
  std::array<Args,max_nodes> args_{};
  std::array<std::array<void*,8>,max_nodes> parameters_{};
  std::array<CUgraphNode,max_nodes> nodes_{};
  std::size_t bytes_{};
  unsigned count_{};
  std::uint64_t launches_{};
public:
  OwnedGraph()=default;
  OwnedGraph(const OwnedGraph&)=delete;
  OwnedGraph& operator=(const OwnedGraph&)=delete;
  OwnedGraph(OwnedGraph&&)=delete;
  OwnedGraph& operator=(OwnedGraph&&)=delete;
  // No implicit CUDA cleanup: a first-fault process must issue no later CUDA
  // calls. Normal caller cleanup MUST close after its existing successful drain.
  ~OwnedGraph() noexcept {
    if(graph_||executable_||state_)
      std::fputs("phase=m194_q0_slice_unclosed_resources accepted=0\n",stderr);
  }
  bool prepared()const noexcept{return executable_!=nullptr;}
  std::size_t bytes()const noexcept{return bytes_;}
  unsigned nodes()const noexcept{return count_;}
  std::uint64_t launches()const noexcept{return launches_;}

  template<class RuntimeCheck,class DriverCheck>
  void prepare(CUfunction admitted_scalar,Input input,cudaStream_t stream,
      unsigned slice_bits,RuntimeCheck rt,DriverCheck drv) {
    if(graph_||executable_||state_||!admitted_scalar||!input.numbers||
       !input.flags||!input.slots||!input.count||!input.capacity||
       input.capacity>1048576u||!stream||stream==cudaStreamLegacy||
       stream==cudaStreamPerThread||slice_bits<32||slice_bits>1152||slice_bits%32)
      throw std::runtime_error("M194 invalid immutable sliced graph binding");
    stream_=reinterpret_cast<CUstream>(stream);
    CUmodule borrowed=nullptr;const char* scalar_name=nullptr;
    drv(cuFuncGetModule(&borrowed,admitted_scalar),"M194 borrow admitted prefix module");
    drv(cuFuncGetName(&scalar_name,admitted_scalar),"M194 admitted scalar entry name");
    if(!scalar_name||std::strlen(scalar_name)>160)
      throw std::runtime_error("M194 invalid admitted scalar name");
    const std::string sliced_name=std::string(scalar_name)+"_slice_r66";
    drv(cuModuleGetFunction(&slice_,borrowed,sliced_name.c_str()),"M194 exact sliced entry");
    drv(cuFuncLoad(slice_),"M194 load exact slice before resource query");
    // borrowed is owned by the original prefix resource. NEVER unload it here.
    int registers=0,local=0,binary=0,threads=0;
    drv(cuFuncGetAttribute(&registers,CU_FUNC_ATTRIBUTE_NUM_REGS,slice_),"M194 slice registers");
    drv(cuFuncGetAttribute(&local,CU_FUNC_ATTRIBUTE_LOCAL_SIZE_BYTES,slice_),"M194 slice local bytes");
    drv(cuFuncGetAttribute(&binary,CU_FUNC_ATTRIBUTE_BINARY_VERSION,slice_),"M194 slice binary target");
    drv(cuFuncGetAttribute(&threads,CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK,slice_),"M194 slice block bound");
    if(registers!=128||local!=0||binary!=86||threads<128)
      throw std::runtime_error("M194 sliced resource differs from closed offline receipt");
    bytes_=std::size_t(input.capacity)*words*sizeof(std::uint32_t);
    // Runtime allocator, so the existing M193 forced tracked guard sees it.
    rt(cudaMalloc(reinterpret_cast<void**>(&state_),bytes_),"M194 tracked state per bank");
    drv(cuGraphCreate(&graph_,0),"M194 owned per-bank graph");
    unsigned top=1152;
    while(top) {
      if(count_>=max_nodes)throw std::runtime_error("M194 node count bound");
      auto& a=args_[count_];a.numbers=input.numbers;a.flags=input.flags;
      a.slots=input.slots;a.count=input.count;a.capacity=input.capacity;
      a.state=reinterpret_cast<CUdeviceptr>(state_);a.top=top;
      a.bottom=top>slice_bits?top-slice_bits:0u;
      parameters_[count_]={&a.numbers,&a.flags,&a.slots,&a.count,
                          &a.capacity,&a.state,&a.top,&a.bottom};
      CUDA_KERNEL_NODE_PARAMS p{};p.func=slice_;
      p.gridDimX=(input.capacity+127u)/128u;p.gridDimY=p.gridDimZ=1;
      p.blockDimX=128;p.blockDimY=p.blockDimZ=1;p.sharedMemBytes=0;
      p.kernelParams=parameters_[count_].data();p.extra=nullptr;
      drv(cuGraphAddKernelNode(&nodes_[count_],graph_,
          count_?&nodes_[count_-1]:nullptr,count_?1u:0u,&p),"M194 ordered Q0 slice");
      top=a.bottom;++count_;
    }
#if CUDA_VERSION >= 12000
    drv(cuGraphInstantiate(&executable_,graph_,0ULL),"M194 instantiate owned graph");
#else
    drv(cuGraphInstantiateWithFlags(&executable_,graph_,0ULL),"M194 instantiate owned graph");
#endif
  }
  template<class DriverCheck>
  void launch(cudaStream_t stream,DriverCheck drv) {
    if(!executable_||reinterpret_cast<CUstream>(stream)!=stream_)
      throw std::runtime_error("M194 graph launch must keep its original calculation stream");
    // Re-launch is queued on SAME stream. Existing device tail-retire/captured
    // edges protect each bank generation; do not force a CPU completion wait.
    drv(cuGraphLaunch(executable_,stream_),"M194 one host submission per bank");
    ++launches_;
  }
  template<class RuntimeCheck,class DriverCheck>
  void close_after_existing_drain(bool workers_joined_and_stream_drained,
      RuntimeCheck rt,DriverCheck drv) {
    if(!workers_joined_and_stream_drained)
      throw std::runtime_error("M194 graph close requires original completed drain");
    if(executable_){drv(cuGraphExecDestroy(executable_),"M194 destroy drained executable");executable_=nullptr;}
    if(graph_){drv(cuGraphDestroy(graph_),"M194 destroy owned graph");graph_=nullptr;}
    if(state_){rt(cudaFree(state_),"M194 tracked state release");state_=nullptr;}
    slice_=nullptr;stream_=nullptr;bytes_=0;count_=0;
  }
};
} // namespace m194_q0_slices
