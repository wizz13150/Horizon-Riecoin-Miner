// A1: exact R202 arithmetic; exercise two different jobs in one CUDA context.
// This is an offline qualification, not a pool miner or a performance claim.
#define RIECOIN_RLOW_PROCESS_RESIDENT_BASIS
#define main astra_riecoin_r202_epoch
#include "riecoin-rlow-e2e-r202-canonicalp114-min109-compressedconsumers-width1148-asyncexact.cu"
#undef main
#include <cuda.h>
#include <process.h>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace astra_a1 {
int epoch(const std::string& hash, const std::filesystem::path& root, char arm) {
  const auto prefix=root/std::string(1,arm);
  const uint64_t origin=arm=='A'?0ull:(1ull<<34);
  const uint64_t finish=origin+(1ull<<33);
  std::vector<std::string> args{
    "astra-riecoin-resident-a1", "--candidates","524288","--prime-limit","100000000",
    "--pattern","0","--primorial-number","111","--primorial-offset","114023297140211",
    "--target-bits",arm=='A'?"1147":"1143",
    "--factor-origin",std::to_string(origin),"--factor-max",std::to_string(finish),
    "--production-session-seconds","30","--rejected-audit-per-stage","8","--device","0",
    "--expect-uuid","GPU-9b4a9af7-c0e9-a061-212b-9d31188a24ac",
    "--expect-pci","00000000:04:00.0","--runtime-sha256",hash,
    "--gpu-identity-sha256","1B5805983AC71139BAABA73958AF6742D322F90B13AAEC56963C7016D1E59189",
    "--results-jsonl",prefix.string()+"-results.jsonl",
    "--q0-summary-json",prefix.string()+"-q0-summary.json",
    "--work-id",std::string("offline-astra-a1-")+arm,
    "--template-id",std::string("fixed-astra-a1-")+arm};
  std::vector<char*> argv;
  for(auto& arg:args)argv.push_back(arg.data());
  const auto start=std::chrono::steady_clock::now();
  const int rc=astra_riecoin_r202_epoch(static_cast<int>(argv.size()),argv.data());
  std::cout<<"phase=astra_a1_epoch arm="<<arm<<" exit="<<rc
    <<" pid="<<_getpid()<<" wall_s="
    <<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()
    <<std::endl;
  return rc;
}
CUcontext context() {
  CUcontext ctx=nullptr;
  if(cuCtxGetCurrent(&ctx)!=CUDA_SUCCESS || !ctx)
    throw std::runtime_error("A1 CUDA context unavailable");
  return ctx;
}
}
int main(int argc,char** argv) {
  try {
    if(argc!=4)throw std::invalid_argument("usage: a1 <self-sha256> <new-root> <A|B|two>");
    const std::string hash=argv[1],mode=argv[3];
    if(hash.size()!=64 || (mode!="A" && mode!="B" && mode!="two"))
      throw std::invalid_argument("A1 invalid identity or mode");
    const std::filesystem::path root=argv[2];
    if(std::filesystem::exists(root))throw std::runtime_error("A1 output collision");
    std::filesystem::create_directories(root);
    const char first=mode=="B"?'B':'A';
    if(astra_a1::epoch(hash,root,first)!=0)return 81;
    const auto ctx=astra_a1::context();
    if(mode=="two") {
      if(astra_a1::epoch(hash,root,'B')!=0)return 82;
      if(astra_a1::context()!=ctx)throw std::runtime_error("A1 context changed");
    }
    std::cout<<"ASTRA_A1_PASS pid="<<_getpid()<<" context="
      <<reinterpret_cast<uintptr_t>(ctx)<<" epochs="<<(mode=="two"?2:1)<<std::endl;
    return 0;
  } catch(const std::exception& e) {
    std::cerr<<"ASTRA_A1_ERROR "<<e.what()<<std::endl;
    return 80;
  }
}

