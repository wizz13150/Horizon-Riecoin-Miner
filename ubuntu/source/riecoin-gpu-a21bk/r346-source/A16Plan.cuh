#pragma once
// Inside a13_rows. The packet and first cold comparison are the engine ABI.
// Vary the number of these packets in a scan, not the consumer's exponent.
constexpr U per_front=F/packet;
constexpr U macros_per_packet=packet/(1u<<19);
constexpr U entries_per_packet=macros_per_packet*4096u;
constexpr L MiB=1ull<<20;
struct Shape {
  U fronts=group/F,window=E/F,slots=8,receipts=group/packet,quantum=4;
  L budget=0;
  U packets() const { return fronts*per_front; }
  U positions() const { return fronts*F; }
  U capacity() const { return packets()*entries_per_packet; }
  void resize(U n) {
    fronts=n; window=std::min(n,E/F); slots=std::min(8u,2u*n);
    receipts=packets(); quantum=std::max(2u,slots/2u);
  }
};
static Shape shape;
static Shape fit(U sm,U words,L free_bytes,L rows,L retained,L temporary,U cap) {
  // 8 SM/front at 36 limbs is a sizing heuristic. Its only effect on
  // semantics is segmentation. Never infer a bound from expected density.
  Shape v{};
  const U limit=std::max(1u,sm*36u/(8u*std::max(1u,words)));
  for(U n=group/F;n;n/=2) {
    if(n>cap || n>limit)continue;
    v.resize(n);
    // Exact N40 storage including two side arrays and the verdict. Reserve
    // headroom for the normal miner (compressed roots, queue, tail, CUB,
    // inherited front, driver), including the other R345 setup thread.
    const L slots=L(v.slots)*(L(entries_per_packet)*173+macros_per_packet*4+16);
    v.budget=rows*16+retained+temporary+L(v.capacity())*169+v.positions()/8+
             L(v.window)*F/256+slots+2048*MiB;
    if(v.budget<=free_bytes)return v;
  }
  v.fronts=0;
  return v;
}
struct Schedule {
  std::vector<U> counts;
  U low=0,wide=0;
  L rows=0;
};
static Schedule catalog;
static bool allocation_failure(const std::runtime_error& ex) {
  // r200::Device raises exactly this diagnostic at cudaMalloc. Never
  // retry failed certificates, trap errors or unexpected engine failures.
  return std::string(ex.what())==std::string("allocation: ")+cudaGetErrorString(cudaErrorMemoryAllocation);
}
static void clear_oom() {
  const auto status=cudaGetLastError();
  if(status!=cudaSuccess && status!=cudaErrorMemoryAllocation) ck(status,"A16 unrelated error at allocation");
}
static void fallback(const char* reason) {
  disabled=true;
  r345::out()<<"phase=a16_fallback route=RC8 depth_g=8 reason="<<reason
             <<" published=0 restart=0"<<std::endl;
}
static void configure(const std::vector<U>& wide,const std::vector<U>& deep,U words) {
  catalog={}; shape={};
  auto add=[](U n){if(!n)throw std::runtime_error("ROWS empty band");
                   catalog.counts.push_back(n);catalog.rows+=n;};
  for(const auto& b:r212::bands)add(b.n);
  catalog.low=U(catalog.counts.size());
  for(U n:wide)add(n);
  catalog.wide=U(catalog.counts.size());
  for(U n:deep)add(n);
  if(catalog.low!=r212::requested_limit()/billion-1 ||
     catalog.wide!=r208::high/billion-1 || catalog.counts.size()!=depth()-1)
    throw std::runtime_error("ROWS missing interval in certified catalog");
  if(!a16_on())return;
  int device=0;cudaDeviceProp prop{};
  size_t available=0,total=0;
  ck(cudaGetDevice(&device),"A16 current device");
  ck(cudaGetDeviceProperties(&prop,device),"A16 current device properties");
  ck(cudaMemGetInfo(&available,&total),"A16 admission memory snapshot");
  L retained=0,temp=0;
  for(U n:wide) {
    if(!r346cache::lease)retained+=L(n)*4;
    temp=std::max(temp,L(n)*16);
  }
  for(U n:deep)temp=std::max(temp,L(n)*20);
  shape=fit(U(prop.multiProcessorCount),words,available,catalog.rows,retained,temp,group/F);
  r345::out()<<"phase=a16_plan sm="<<prop.multiProcessorCount<<" limbs="<<words
    <<" available="<<available<<" total="<<total<<" requested_g="<<depth()
    <<" admission_bytes="<<shape.budget<<" fronts="<<shape.fronts<<std::endl;
  if(!shape.fronts) fallback("memory_budget");
}

