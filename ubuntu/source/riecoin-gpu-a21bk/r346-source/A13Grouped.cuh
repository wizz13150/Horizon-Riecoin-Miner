#pragma once
// Included inside rlow_batch_producer. Eight physical credits remain eight.
// One ordered speculative evaluation spans up to 64 packets. Each R105 ticket
// later proves a bijection with its own subrange before any verdict is used.
namespace a13_group {
using namespace a13_rows;
using Number=cgbn_mem_t<1280u>;
constexpr U threads=256, blocks_per_packet=packet/32/threads;
constexpr U max_blocks=64*blocks_per_packet;

__global__ void block_counts(const U* bit,U* counts,const U* sticky) {
  const U j=blockDim.x*blockIdx.x+threadIdx.x;
  const U n=__reduce_add_sync(full,__popc(bit[j]));
  __shared__ U part[8];
  if (!(threadIdx.x&31)) part[threadIdx.x/32]=n;
  __syncthreads();
  if (!threadIdx.x) {
    U sum=0;
    for (U i=0;i<8;++i) sum+=part[i];
    counts[blockIdx.x]=sum;
    if (!blockIdx.x) {
      if (*sticky) asm volatile("trap;");
      counts[gridDim.x]=0;
    }
  }
}

struct View {
  Number* numbers;
  U *keys,*slots,*prefix;
  std::uint8_t* verdicts;
  L origin;
  U packets,total;
};
__global__ void pack_group(const U* bit,View v,const Number* base,const Number* wheel) {
  using Scan=cub::BlockScan<U,threads>;
  __shared__ typename Scan::TempStorage tmp;
  const U j=blockIdx.x*blockDim.x+threadIdx.x;
  U bits=bit[j],local=0;
  Scan(tmp).ExclusiveSum(U(__popc(bits)),local);
  U at=v.prefix[blockIdx.x]+local;
  while (bits) {
    const U x=j*32+U(__ffs(bits)-1);
    if (at>=v.total) { asm volatile("trap;"); return; }
    if (riecoin_rlow_bridge::rlow_pack_candidate(v.numbers+at,base,wheel,x) ||
        !(v.numbers[at]._limbs[0]&1u)) asm volatile("trap;");
    v.keys[at]=x;
    v.slots[at]=at;
    v.verdicts[at]=0xffu;
    ++at;
    bits&=bits-1;
  }
}

// The producer thread is the sole host writer. Its stream joins the previous
// generation's four actual readers before overwriting even the prefix table.
struct Grouped {
  Owner<U> counts,prefix,keys,slots;
  Owner<std::uint8_t> scratch,verdicts;
  Owner<Number> numbers;
  size_t bytes=0;
  cudaEvent_t ready=nullptr, read[4]{};
  bool used[4]{};
  View view{};
  U submitted=0;
  L groups=0, launches=0, tickets=0, evaluations=0;
  ~Grouped() {
    if (ready) cudaEventDestroy(ready);
    for (auto e:read) if (e) cudaEventDestroy(e);
  }
  void init() {
    counts=std::make_unique<Buffer<U>>(max_blocks+1);
    prefix=std::make_unique<Buffer<U>>(max_blocks+1);
    ck(cub::DeviceScan::ExclusiveSum(nullptr,bytes,counts->p,prefix->p,
        int(max_blocks+1),cudaStreamPerThread),"A13 prefix scratch size");
    scratch=std::make_unique<Buffer<std::uint8_t>>(bytes?bytes:1);
    ck(cudaEventCreateWithFlags(&ready,cudaEventDisableTiming),"A13 PRP ready");
    for (auto& e:read) ck(cudaEventCreateWithFlags(&e,cudaEventDisableTiming),"A13 reader");
  }
  void prepare(L origin,const Number* base,const Number* wheel) {
    auto& c=*state;
    if (origin!=c.origin || !c.packets || c.packets>64 ||
        (groups && (submitted!=view.packets || origin-view.origin!=group)))
      throw std::runtime_error("A13 grouped bitmap generation or ticket gap");
    for (U i=0;i<4;++i) if (used[i]) {
      ck(cudaStreamWaitEvent(cudaStreamPerThread,read[i],0),"A13 wait last verifier");
      used[i]=false;
    }
    const U blocks=c.packets*blocks_per_packet;
    block_counts<<<blocks,threads>>>(c.bits->p,counts->p,c.error->p);
    ck(cudaGetLastError(),"A13 group counts");
    size_t available=bytes;
    ck(cub::DeviceScan::ExclusiveSum(scratch->p,available,counts->p,prefix->p,
        int(blocks+1),cudaStreamPerThread),"A13 ordered group scan");
    // One four-byte join per eight fronts, charged to the timed run. No
    // density assumption or truncation. Grow beyond A12's usual capacity.
    U n=0;
    ck(cudaMemcpy(&n,prefix->p+blocks,sizeof(n),cudaMemcpyDeviceToHost),"A13 group size");
    rlow_queue::added_d2h_bytes+=sizeof(n);
    if (n>c.packets*kCapacity) throw std::runtime_error("A13 exceeds source capacity");
    if (!numbers || numbers->n<n) {
      const U cap=n>524288u?n:524288u;
      numbers=std::make_unique<Buffer<Number>>(cap);
      keys=std::make_unique<Buffer<U>>(cap);
      slots=std::make_unique<Buffer<U>>(cap);
      verdicts=std::make_unique<Buffer<std::uint8_t>>(cap);
    }
    view={numbers->p,keys->p,slots->p,prefix->p,verdicts->p,origin,c.packets,n};
    pack_group<<<blocks,threads>>>(c.bits->p,view,base,wheel);
    ck(cudaGetLastError(),"A13 ordered group pack");
    ck(cudaEventRecord(c.packed,cudaStreamPerThread),"A13 last grouped bitmap read");
    c.packed_recorded=true;
    submitted=0;
    ++groups;
  }

  // First R105 stream has already waited for the source packet produced
  // after pack_group. Other bank streams wait for this same PRP generation.
  void launch_or_join(L origin,U count,cudaStream_t stream) {
    if (!count || submitted>view.packets || count>view.packets-submitted ||
        origin!=view.origin+L(submitted)*packet)
      throw std::runtime_error("A13 ticket sequence mismatch");
    if (!submitted) {
      ck(r294_dense_dispatch(view.numbers,view.verdicts,view.slots,
           view.prefix+view.packets*blocks_per_packet,view.total?view.total:1u,stream),
         "A13 grouped RC8 Q0 dispatch");
      ck(cudaEventRecord(ready,stream),"A13 grouped verdict publication");
      ++launches; evaluations+=view.total;
    } else ck(cudaStreamWaitEvent(stream,ready,0),"A13 same grouped verdict generation");
    submitted+=count;
    tickets+=count;
  }
  void finish_reader(U index,cudaStream_t stream) {
    if (index>=4) throw std::runtime_error("A13 reader index");
    ck(cudaEventRecord(read[index],stream),"A13 ticket comparison complete");
    used[index]=true;
  }
};
static std::unique_ptr<Grouped> batch;
static void prepare(L origin,const Number* base,const Number* wheel) {
  if (origin<state->start) throw std::runtime_error("A13 group origin below job");
  if ((origin-state->start)%group) return;
  if (!batch) {
    batch=std::make_unique<Grouped>();
    batch->init();
  }
  batch->prepare(origin,base,wheel);
}
static void close() {
  if (!batch) return;
  auto& b=*batch;
  ck(cudaDeviceSynchronize(),"A13 grouped terminal drain");
  // A timed stop can leave a tested suffix unpublished. No Q0 credit for it.
  if (b.groups!=b.launches || b.tickets!=rlow_queue::fill_calls)
    throw std::runtime_error("A13 terminal group/ticket mismatch");
  std::cout<<"phase=a13_grouped_complete groups="<<b.launches<<" tickets="<<b.tickets
    <<" evaluated_including_lookahead="<<b.evaluations
    <<" size_readbacks="<<b.groups<<" errors=0"<<std::endl;
  batch.reset();
}
} // namespace a13_group
