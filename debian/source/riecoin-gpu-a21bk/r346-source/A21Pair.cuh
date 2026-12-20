// Inside a13_rows. Called only AFTER every 8G window of the current
// group. The old directory storage can now be overwritten on the same stream.
namespace a21_pair_filter {
constexpr U page_bits=12u, page_size=1u<<page_bits;
constexpr L first_prime_bound=8000000000ull;
static_assert(group==(1u<<31) && first_prime_bound>group && F%page_size==0,
              "A21 compact witness coordinates");

// Each lane owns four words at equal offsets in four 1024-bit stripes.
// >2 candidates: record occupied lanes, folding lane 31 onto lane 30.
// Only the extra exact-bit lookup can be triggered by an alias.
__host__ __device__ __forceinline__ U summary(U n,U first,U last,U mask) {
  if(n>2)return 0x80000000u | mask | ((mask>>31)<<30);
  return n ? (1u<<24)|(last<<12)|first : 0u;
}
__host__ __device__ __forceinline__ bool possible(U cell,U x) {
  if(cell>>31) {
    const U lane=(x>>5)&31;
    return (cell>>(lane==31?30:lane))&1u;
  }
  const U pos=x&4095u;
  return cell && (pos==(cell&4095u) || pos==((cell>>12)&4095u));
}
__global__ void directory(const U* bit,U* cells) {
  const U j=blockIdx.x*blockDim.x+threadIdx.x, page=j>>5, lane=j&31;
  const U* w=bit+128*page+lane;
  const U a=w[0], b=w[32], c=w[64], d=w[96];
  const U mask=__ballot_sync(full,(a|b|c|d)!=0);
  if(!mask) { if(!lane)cells[page]=0; return; }
  const U n=__reduce_add_sync(full,__popc(a)+__popc(b)+__popc(c)+__popc(d));
  if(n>2) { if(!lane)cells[page]=summary(n,0,0,mask); return; }
  const U i=a?0:b?1:c?2:3, k=d?3:c?2:b?1:0;
  const U low=a?a:b?b:c?c:d, high=d?d:c?c:b?b:a;
  const U lo=__reduce_min_sync(full, low ? i*1024+lane*32+U(__ffs(low)-1) : 4096u);
  const U hi=__reduce_max_sync(full, high ? k*1024+lane*32+31u-U(__clz(high)) : 0u);
  if(!lane)cells[page]=summary(n,lo,hi,mask);
}

// Queue words 1+2*i, 2+2*i carry exactly x (31 bits), h/2 (1 bit)
// and (p-8G-1)/2 (32 bits). Never erase while the input is being read.
__device__ __forceinline__ void collect(U x,U h,L p,const U* bit,const U* cells,
                                       U* queue,U capacity) {
  if(!possible(cells[x>>page_bits],x) || !(bit[x>>5]&(1u<<(x&31))))return;
  const U slot=atomicAdd(queue,1u);
  if(slot>=capacity)return; // The original test still owns this candidate.
  queue[1+2*slot]=x|(h<<30);
  queue[2+2*slot]=U((p-first_prime_bound)>>1);
}
__global__ void scan(const Row* rows,U n,L g,U shift,L base,U span,
                     const U* bit,const U* cells,U* queue,U capacity) {
  const U i=blockDim.x*blockIdx.x+threadIdx.x;
  if(i>=n)return;
  L p,v;
  L x=decode34(rows[i],g,base,p,v);
  if(shift)x=sub(x,shift,p);
  const L y=sub(x,r62_policy::add(v,v,p),p);
  if(x<span)collect(U(x),0,p,bit,cells,queue,capacity);
  if(y<span)collect(U(y),2,p,bit,cells,queue,capacity);
}

// A factor alone is never permission to discard. Recompute divisibility
// and prove the Euler-Jacobi failure on this member before clearing a bit.
__global__ void verify(const U* queue,U capacity,U* bit,L origin,
                       const U* B,U bw,const U* P,U pw,unsigned long long* totals) {
  const U i=blockDim.x*blockIdx.x+threadIdx.x, n=queue[0];
  if(!i) {
    atomicAdd(totals,static_cast<unsigned long long>(n));
    if(n>capacity)atomicAdd(totals+1,static_cast<unsigned long long>(n-capacity));
  }
  if(i>=n || i>=capacity)return;
  const U tag=queue[1+2*i],x=tag&0x7fffffffu,h=(tag>>31)*2;
  const L p=first_prime_bound+1+2ull*queue[2+2*i];
  if(a21_witness::a21_reject(B,bw,P,pw,origin+x,p,h)) {
    const U mask=1u<<(x&31);
    if(atomicAnd(bit+(x>>5),~mask)&mask)atomicAdd(totals+2,1ull);
  }
}

static void run(Cache& c,cudaStream_t stream) {
  const U span=c.packets*packet, cells=span>>page_bits;
  const U words=U(c.pages->n);
  if(!span || c.packets>shape.packets() || c.origin<c.start ||
     c.origin>UINT64_MAX-span || !c.pair_totals || !c.pair_B || !c.pair_P ||
     words<cells+3 || c.bands.size()<=catalog.wide ||
     catalog.rows>0x7fffffffull)
    throw std::runtime_error("A21 pair group or scratch mismatch");
  const U capacity=(words-cells-1)/2;
  const L delta=c.origin-c.start, g=delta/E;
  U* const buf=c.pages->p;
  U* const queue=buf+cells;
  ck(cudaMemsetAsync(queue,0,sizeof(U),stream),"A21 pair witness reset");
  directory<<<cells/8,256,0,stream>>>(c.bits->p,buf);
  ck(cudaGetLastError(),"A21 pair directory");
  const U threads=a16_small()?128u:256u;
  for(U i=catalog.wide;i<c.bands.size();++i) {
    const auto& b=*c.bands[i];
    const U n=U(b.n);
    const L base=L((i+1)/4)*4*billion;
    scan<<<(n+threads-1)/threads,threads,0,stream>>>(b.p,n,g,U(delta%E),base,span,
         c.bits->p,buf,queue,capacity);
    ck(cudaGetLastError(),"A21 pair collect");
  }
  verify<<<(capacity+127)/128,128,0,stream>>>(queue,capacity,c.bits->p,c.origin,
        c.pair_B,c.pair_bw,c.pair_P,c.pair_pw,c.pair_totals->p);
  ck(cudaGetLastError(),"A21 pair certificate");
  ++c.pair_groups;
}
} // namespace a21_pair_filter
