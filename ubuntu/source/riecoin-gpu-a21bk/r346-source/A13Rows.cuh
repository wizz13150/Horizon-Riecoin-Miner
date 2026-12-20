#pragma once
// Included after the R212 and R208 definitions, outside their namespaces.
#include <cub/device/device_scan.cuh>
#include <memory>
#include "A21Witness.cuh"
#include <vector>

extern "C" cudaError_t a16_grid_36(const void*,std::uint8_t*,const std::uint32_t*,
    const std::uint32_t*,std::uint32_t,std::uint32_t,cudaStream_t);
extern "C" cudaError_t a16_grid_38(const void*,std::uint8_t*,const std::uint32_t*,
    const std::uint32_t*,std::uint32_t,std::uint32_t,cudaStream_t);
extern "C" cudaError_t a16_grid_40(const void*,std::uint8_t*,const std::uint32_t*,
    const std::uint32_t*,std::uint32_t,std::uint32_t,cudaStream_t);
extern "C" cudaError_t a16_grid_20(const void*,std::uint8_t*,const std::uint32_t*,
    const std::uint32_t*,std::uint32_t,std::uint32_t,cudaStream_t);
extern "C" cudaError_t a16_grid_22(const void*,std::uint8_t*,const std::uint32_t*,
    const std::uint32_t*,std::uint32_t,std::uint32_t,cudaStream_t);
extern "C" cudaError_t a16_grid_24(const void*,std::uint8_t*,const std::uint32_t*,
    const std::uint32_t*,std::uint32_t,std::uint32_t,cudaStream_t);
extern "C" cudaError_t a16_grid_26(const void*,std::uint8_t*,const std::uint32_t*,
    const std::uint32_t*,std::uint32_t,std::uint32_t,cudaStream_t);
extern "C" cudaError_t a16_grid_28(const void*,std::uint8_t*,const std::uint32_t*,
    const std::uint32_t*,std::uint32_t,std::uint32_t,cudaStream_t);
extern "C" cudaError_t a16_grid_30(const void*,std::uint8_t*,const std::uint32_t*,
    const std::uint32_t*,std::uint32_t,std::uint32_t,cudaStream_t);
extern "C" cudaError_t a16_grid_32(const void*,std::uint8_t*,const std::uint32_t*,
    const std::uint32_t*,std::uint32_t,std::uint32_t,cudaStream_t);
extern "C" cudaError_t a16_grid_34(const void*,std::uint8_t*,const std::uint32_t*,
    const std::uint32_t*,std::uint32_t,std::uint32_t,cudaStream_t);

namespace a13_rows {
using U = std::uint32_t;
using L = std::uint64_t;
using r200::ck;
template<class T> using Buffer = r200::Device<T>;
template<class T> using Owner = std::unique_ptr<Buffer<T>>;
constexpr U packet = r212::CERTIFICATE_SPAN, F = r200::SPAN, E = 1u<<30, group = 1u<<31;
constexpr U full = 0xffffffffu;
constexpr L bias = r208::low;
static_assert(F == r200::SPAN && F == 8*packet && E == 4*F && group == 2*E,
              "A13 RC8 ownership units");

static bool a16_flag(const char* name,bool fallback=false) {
  const char* s=std::getenv(name);
  if (!s || !*s) return fallback;
  if (!std::strcmp(s,"1")) return true;
  if (!std::strcmp(s,"0")) return false;
  throw std::runtime_error(std::string(name)+" must be 0 or 1");
}
static bool disabled=false;
static bool a16_on() { return !disabled && a16_flag("ASTRA_A16"); }
static bool a16_small() { return a16_on() && a16_flag("ASTRA_A16_SMALL_CTA"); }
#include "A21Schedule.cuh"
static U depth() {
  if(a21_on() && !a21_pair_requested())return 8;
  if (!a16_on()) return 8;
  const char* s=std::getenv("ASTRA_A15_DEPTH_G");
  if(a21_pair_requested() && (!s || !*s))return 16;
  if (!s || !*s || !std::strcmp(s,"8") || !std::strcmp(s,"0")) return 8;
  if (!std::strcmp(s,"12")) return 12;
  if (!std::strcmp(s,"16")) return 16;
  throw std::runtime_error("A16 supports 8, 12 or 16 G");
}
static bool requested() {
  if(disabled)return false;
  if (a16_on()) {
    if (!a16_flag("ASTRA_A13_ROWS",true)) throw std::runtime_error("A16 requires ROWS");
    return true;
  }
  const char* v = std::getenv("ASTRA_A13_ROWS");
  if (!v || !*v || !std::strcmp(v,"0")) return false;
  if (std::strcmp(v,"1")) throw std::runtime_error("ASTRA_A13_ROWS must be 0 or 1");
  return true;
}

// The high two bits of mu are free above 4 billion. Each z is RELATIVE
// to this job's factor_origin, even when it is not a multiple of E.
struct alignas(16) Row { U delta, inverse, zero, clock; };
static_assert(sizeof(Row)==16, "packed A12 row");
#define A13_HD __host__ __device__ __forceinline__
A13_HD L sub(L a,L b,L p) { return a>=b ? a-b : a+p-b; }
template<bool Wide> A13_HD Row encode(L p,L v,L z) {
  U mu = U((L(1)<<61)/p);
  if constexpr(Wide) mu |= (U(v>>32)<<30) | (U(z>>32)<<31);
  return {U(p-(Wide?bias:0)),U(v),U(z),mu};
}
template<bool Wide> A13_HD L decode(Row a,L g,L& p,L& v) {
  p = L(a.delta)+(Wide?bias:0);
  v = L(a.inverse) | (Wide ? L((a.clock>>30)&1u)<<32 : 0);
  const L z = L(a.zero) | (Wide ? L(a.clock>>31)<<32 : 0);
  const U mu = Wide ? a.clock&0x3fffffffu : a.clock;
  // floor(g*mu/2^31) misses at most one quotient unit when g<2^31.
  // Very long reservations keep the exact remainder without truncating g.
  if (g >= (L(1)<<31)) return sub(z,(g<<30)%p,p);
  const L q = (g*mu)>>31;
  L r = (g<<30)-q*p;
  if (r>=p) r-=p;
  return sub(z,r,p);
}
// 8..16 G. The band selects the base, hence delta still fits 32 bits.
// 2^60 / 8e9 < 2^28. The high four bits hold both high pairs.
A13_HD Row encode34(L p,L v,L z,L base) {
  return {U(p-base),U(v),U(z),U((L(1)<<60)/p)|(U(v>>32)<<28)|(U(z>>32)<<30)};
}
A13_HD L decode34(Row a,L g,L base,L& p,L& v) {
  p=base+a.delta;
  v=L(a.inverse)|(L((a.clock>>28)&3)<<32);
  const L z=L(a.zero)|(L(a.clock>>30)<<32);
  if (g>=(L(1)<<30)) return sub(z,(g<<30)%p,p);
  const L q=(g*(a.clock&0x0fffffffu))>>30;
  L r=(g<<30)-q*p;
  if (r>=p) r-=p;
  return sub(z,r,p);
}
A13_HD U hybrid(U n,U first,U last,U mask) {
  if (n>2) return 0x80000000u | mask | ((mask>>31)<<30);
  return n ? (1u<<20) | (last<<10) | first : 0u;
}
A13_HD bool admitted(U c,U x) {
  if (c>>31) { const U w=x>>5; return (c>>(w==31?30:w))&1u; }
  return c && ((c&1023u)==x || ((c>>10)&1023u)==x);
}
#undef A13_HD

template<bool Wide, class T>
__global__ void compile_rows(Row* rows,const U* primes,const T* inv,
    const T* roots,U n,L start,U* error) {
  const U i=blockDim.x*blockIdx.x+threadIdx.x;
  if (i>=n) return;
  const L p=L(primes[i])+(Wide?bias:0), v=inv[i], raw=roots[i];
  if (p<=(Wide?bias:1000000000ull) || p>(Wide?8000000000ull:bias) ||
      !v || v>=p || raw>=p) { atomicOr(error,1u); return; }
  const L z=Wide ? sub(raw,start%p,p) : raw;
  const Row a=encode<Wide>(p,v,z);
  L pp,vv;
  if (decode<Wide>(a,0,pp,vv)!=z || pp!=p || vv!=v) atomicOr(error,2u);
  rows[i]=a;
}
__global__ void certify_pages(const U* bit,U* pages) {
  const U j=blockIdx.x*blockDim.x+threadIdx.x, b=bit[j], start=(j&31)*32;
  const U n=__reduce_add_sync(full,__popc(b));
  const U lo=__reduce_min_sync(full,b?start+U(__ffs(b)-1):1024u);
  const U hi=__reduce_max_sync(full,b?start+31u-U(__clz(b)):0u);
  const U mask=__ballot_sync(full,b!=0);
  if (!(j&31)) pages[j>>5]=hybrid(n,lo,hi,mask);
}
__device__ __forceinline__ void probe(U x,U* bit,const U* dir) {
  if (admitted(dir[x>>10],x&1023u)) atomicAnd(bit+(x>>5),~(1u<<(x&31)));
}
template<bool Wide,L Base=0> __global__ void run_rows(const Row* rows,U n,L g,U* bit,const U* dir,
    U span=E,U shift=0,L base=Base) {
  const U i=blockIdx.x*blockDim.x+threadIdx.x;
  if (i>=n) return;
  L p,v;
  L r;
  if constexpr(Base!=0) r=decode34(rows[i],g,base,p,v);
  else r=decode<Wide>(rows[i],g,p,v);
  if(shift)r=sub(r,shift,p); // shift = 0, F, 2F or 3F, always smaller than p
  const L two=r62_policy::add(v,v,p), four=r62_policy::add(two,two,p);
  const L six=r62_policy::add(two,four,p);
#pragma unroll
  for (U m=0;m<7;++m) {
    if (m) r=sub(r,(m==2 || m==4)?four:(m==5?six:two),p);
    if (r<span) probe(U(r),bit,dir);
    if constexpr(!Wide) if (r+p<span) probe(U(r+p),bit,dir);
  }
}

// Only the ordered producer builds the cache. R259 owns the cold reference.
// No speculative frame advances a Q0 credit.
constexpr L billion=1000000000ull;
#include "A16Plan.cuh"
struct Cache {
  std::vector<Owner<Row>> bands;
  Owner<U> bits, pages, error;
  Owner<unsigned long long> pair_totals;
  const U *pair_B=nullptr, *pair_P=nullptr;
  U pair_bw=0,pair_pw=0;
  L pair_groups=0;
  Owner<U> numbers,keys,slots;
  Owner<std::uint8_t> verdicts;
  L start=0, origin=0, windows=0, published=0, built=0;
  U packets=0;
  const U *primes=nullptr, *roots=nullptr;
  cudaEvent_t packed=nullptr;
  bool packed_recorded=false;
  ~Cache() { if (packed) cudaEventDestroy(packed); }
};
static std::unique_ptr<Cache> state;

template<bool Wide,class T> static void append(const U* primes,const T* inv,
    const T* roots,U n) {
  auto& c=*state;
  auto rows=std::make_unique<Buffer<Row>>(n);
  compile_rows<Wide><<<(n+255)/256,256>>>(rows->p,primes,inv,roots,n,c.start,c.error->p);
  ck(cudaGetLastError(),"A13 certified roots to rows");
  U error=0; c.error->get(&error);
  if (error) throw std::runtime_error("A13 root/row roundtrip failed");
  c.bands.push_back(std::move(rows));
}
static void begin(L start) {
  if (state || r62_policy::members!=7 || r212::bands.size()!=catalog.low ||
      !r212::enabled || r212::phase_origin!=start || r212::calls)
    throw std::runtime_error("ROWS requires all untouched RC8 low bands");
  // Reserve the large buffers before relinquishing even one R212 phase.
  // A failed attempt can drop half the fronts without replaying setup.
  for(;;) {
    try {
      auto tmp=std::make_unique<Cache>();
      tmp->start=start;
      tmp->bits=std::make_unique<Buffer<U>>(shape.positions()/32);
      tmp->pages=std::make_unique<Buffer<U>>(shape.window*F/1024);
      if(a16_on()) {
        const size_t n=shape.capacity();
        tmp->numbers=std::make_unique<Buffer<U>>(n*40);
        tmp->keys=std::make_unique<Buffer<U>>(n);
        tmp->slots=std::make_unique<Buffer<U>>(n);
        tmp->verdicts=std::make_unique<Buffer<std::uint8_t>>(n);
      }
      state=std::move(tmp);break;
    } catch(const std::runtime_error& ex) {
      if(!a16_on() || !allocation_failure(ex) || shape.fronts<=1) throw;
      clear_oom();
      shape.resize(shape.fronts/2);
      r345::out()<<"phase=a16_smaller_reservation fronts="<<shape.fronts<<std::endl;
    }
  }
  auto& c=*state;
  c.error=std::make_unique<Buffer<U>>(1);
  ck(cudaMemset(c.error->p,0,4),"A13 sticky reset");
  ck(cudaEventCreateWithFlags(&c.packed,cudaEventDisableTiming),"A13 bitmap last reader");
  for (auto& b:r212::bands) {
    if (!b.phase) throw std::runtime_error("A13 missing certified relative low roots");
    append<false>(b.primes(),b.inv->p,b.phase->p,b.n);
    b.phase.reset(); // the independent absolute oracle uses primes + inv + full_base
  }
}
static void finish_setup() {
  L n=0;
  if(state->bands.size()!=catalog.counts.size())throw std::runtime_error("Incomplete ROWS catalog");
  for(size_t i=0;i<state->bands.size();++i) {
    if(state->bands[i]->n!=catalog.counts[i])throw std::runtime_error("ROWS band cardinality");
    n+=state->bands[i]->n;
  }
  if(n!=catalog.rows)throw std::runtime_error("ROWS population");
  r345::out()<<"phase=a13_rows rows="<<n<<" bytes="<<16*n
    <<" page_bytes="<<shape.window*F/256<<" fronts_per_window="<<shape.window<<" windows_per_test="<<shape.fronts/shape.window
    <<" r178=0 r212_strike=0 calendars=0"<<std::endl;
}
static void filter(U* bits,L delta,cudaStream_t stream) {
  auto& c=*state;
  const U span=shape.window*F, shift=U(delta%E);
  const L g=delta/E;
  if(shift%F || shift>E-span) throw std::runtime_error("ROWS phase discontinuity");
  certify_pages<<<span/32/256,256,0,stream>>>(bits,c.pages->p);
  ck(cudaGetLastError(),"ROWS adaptive page directory");
  const U threads=a16_small()?128u:256u;
  // The job-wide pair mode reserves the deep bands for the last frame.
  // Both control and experiment retain the identical seven-way 8G front.
  const U upper=c.pair_totals ? catalog.wide : U(c.bands.size());
  for (U i=0;i<upper;++i) {
    const auto& b=*c.bands[i];
    const U n=U(b.n);
    if (i<catalog.low) run_rows<false><<<(n+threads-1)/threads,threads,0,stream>>>(b.p,n,g,bits,c.pages->p,span,shift,0);
    else if (i<catalog.wide) run_rows<true><<<(n+threads-1)/threads,threads,0,stream>>>(b.p,n,g,bits,c.pages->p,span,shift,0);
    else {
      const L base=L((i+1)/4)*4*billion;
      run_rows<true,1><<<(n+threads-1)/threads,threads,0,stream>>>(b.p,n,g,bits,c.pages->p,span,shift,base);
    }
    ck(cudaGetLastError(),"ROWS band");
  }
  ++c.windows;
}
#include "A21Pair.cuh"
static void filter_frame(Cache& c,U f,cudaStream_t stream) {
  const U w=shape.window;
  if(f%w!=w-1 && (f+1)*per_front<c.packets)return;
  const U index=f/w*w,span=w*F,valid=(f-index+1)*F;
  U* window=c.bits->p+index*(F/32);
  if(valid<span)ck(cudaMemsetAsync(window+valid/32,0,(span-valid)/8,stream),"ROWS last pad");
  filter(window,c.origin-c.start+L(index)*F,stream);
  if(c.pair_totals && (f+1)*per_front>=c.packets && c.origin!=c.start && a21_pair())
    a21_pair_filter::run(c,stream);
}
static void close(L steps,L next) {
  auto& c=*state;
  ck(cudaDeviceSynchronize(),"A13 terminal guard");
  U error=0; c.error->get(&error);
  if (error || steps!=c.published || steps>c.built || next-c.start!=steps*F ||
      steps!=r212::calls || next!=r212::phase_origin)
    throw std::runtime_error("A13 sticky or frontier conservation failed");
  if(c.pair_totals) {
    unsigned long long totals[3]{};
    c.pair_totals->get(totals);
    if(totals[1]>totals[0] || totals[2]>totals[0]-totals[1])
      throw std::runtime_error("A21 pair receipt mismatch");
    r345::out()<<"phase=a21_pair groups="<<c.pair_groups<<" witnesses="<<totals[0]
      <<" overflow="<<totals[1]<<" removed="<<totals[2]<<" depth_g="<<depth()
      <<" errors=0"<<std::endl;
  }
  r345::out()<<"phase=a13_rows_complete frontiers="<<steps<<" windows="<<c.windows
    <<" prepared_frontiers="<<c.built<<" errors=0"<<std::endl;
  state.reset();
}
} // namespace a13_rows
