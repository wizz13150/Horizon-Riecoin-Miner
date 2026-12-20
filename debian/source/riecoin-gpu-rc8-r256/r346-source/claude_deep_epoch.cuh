// Claude, 10 decembre 2026 : passe profonde par longues bandes (ASTRA_CLAUDE_DEEP_EPOCH=2|4|8).
// Inclus dans namespace r217, apres la declaration de Band/bands.
//
// Constat sur la carte (trace du 10 decembre) : la passe profonde de Codex (nombres premiers de 1 a 8 milliards)
// prend 24 % du temps de la carte : r212::strike relit et reecrit les 139 millions de premiers des bandes 1-4 milliards
// a chaque front de 2^28 positions, et les calendriers r217 (4-8 milliards) trient leurs enregistrements a chaque front.
// Or un premier de plusieurs milliards ne frappe qu'une fois tous les p positions : on le visite 4 a 30 fois pour rien.
//
// Ici : une "epoque" couvre K fronts (K*2^28 positions). Au debut de l'epoque, chaque premier profond est visite UNE fois ;
// toutes ses frappes dans l'epoque sont rangees dans K listes (une par front). A chaque front, on relit simplement sa liste
// et on efface les bits, avec le meme filtre d'occupation que la passe d'origine. Les racines viennent de la preparation
// de Codex, verifiee par ses propres noyaux certify : memes frappes, donc meme bitmap.
struct ClaudeDeepWide{uint32_t n=0;const uint32_t* delta=nullptr;std::unique_ptr<Device<uint64_t>> inverse,roots;};
static std::vector<ClaudeDeepWide> claude_deep_wide;
static std::unique_ptr<Device<uint32_t>> claude_deep_hits,claude_deep_counts,claude_deep_error;
static uint32_t claude_deep_groups=0u,claude_deep_capacity=0u;
static uint64_t claude_deep_origin=0u,claude_deep_span=0u,claude_deep_epochs=0u,claude_deep_frontiers=0u;
static bool claude_deep_valid=false;
constexpr uint32_t CLAUDE_DEEP_SHIFT=28u,CLAUDE_DEEP_MAXK=8u;
static uint32_t claude_deep_requested(){
 static const uint32_t groups=[]{
  const char* v=std::getenv("ASTRA_CLAUDE_DEEP_EPOCH");
  if(!v||!std::strcmp(v,"0"))return 0u;
  if(!std::strcmp(v,"2"))return 2u;
  if(!std::strcmp(v,"4"))return 4u;
  if(!std::strcmp(v,"8"))return 8u;
  throw std::runtime_error("ASTRA_CLAUDE_DEEP_EPOCH must be 0, 2, 4 or 8");
 }();
 return groups;
}
// Un bloc de 256 premiers : compte ses frappes par front, reserve une plage par front (un seul atomicAdd global
// par front et par bloc), puis ecrit ses frappes dans ses plages. local/base sont en memoire partagee du bloc.
__device__ __forceinline__ void claude_deep_emit(uint32_t* local,uint32_t* base,bool valid,uint64_t p,uint64_t iv,uint64_t rel,
 uint64_t span,uint32_t groups,uint32_t* hits,uint32_t capacity,uint32_t* counts,uint32_t* error){
 const uint32_t tid=threadIdx.x;
 if(tid<CLAUDE_DEEP_MAXK)local[tid]=0u;
 __syncthreads();
 uint32_t cursor[CLAUDE_DEEP_MAXK];
 for(uint32_t g=0;g<CLAUDE_DEEP_MAXK;++g)cursor[g]=0u;
 if(valid){
  uint64_t root=rel;
  for(unsigned member=0;member<r62_policy::members;++member){
   if(member)root=r62_policy::next(root,iv,p,member);
   for(uint64_t hit=root;hit<span;hit+=p)++cursor[hit>>CLAUDE_DEEP_SHIFT];
  }
  for(uint32_t g=0;g<groups;++g)if(cursor[g])cursor[g]=atomicAdd(local+g,cursor[g]);
 }
 __syncthreads();
 if(tid<groups){
  const uint32_t total=local[tid];uint32_t start=0u;
  if(total){
   start=atomicAdd(counts+tid,total);
   if(start>capacity||total>capacity-start){atomicOr(error,8u);start=UINT32_MAX;}
  }
  base[tid]=start;
 }
 __syncthreads();
 if(valid){
  uint64_t root=rel;
  for(unsigned member=0;member<r62_policy::members;++member){
   if(member)root=r62_policy::next(root,iv,p,member);
   for(uint64_t hit=root;hit<span;hit+=p){
    const uint32_t g=uint32_t(hit>>CLAUDE_DEEP_SHIFT);
    if(base[g]!=UINT32_MAX)hits[uint64_t(g)*capacity+base[g]+cursor[g]]=uint32_t(hit)&((1u<<CLAUDE_DEEP_SHIFT)-1u);
    ++cursor[g];
   }
  }
 }
}
// Bandes 1-4 milliards : memes tableaux que r212::strike (premier, inverse, phase), lus sans jamais etre modifies.
__global__ void claude_deep_epoch_low(const uint32_t* primes,const uint32_t* inverse,const uint32_t* phases,uint32_t n,
 uint64_t represented,uint64_t origin,uint64_t span,uint32_t groups,uint32_t* hits,uint32_t capacity,uint32_t* counts,uint32_t* error){
 __shared__ uint32_t local[CLAUDE_DEEP_MAXK],base[CLAUDE_DEEP_MAXK];
 const uint32_t i=blockIdx.x*blockDim.x+threadIdx.x;const bool valid=i<n;
 uint64_t p=0u,iv=0u,rel=0u;
 if(valid){
  const uint32_t q=primes[i];uint32_t root=phases[i];
  if(represented!=origin)root=r211_relation::rebase(root,represented,origin,q);
  p=q;iv=inverse[i];rel=root;
 }
 claude_deep_emit(local,base,valid,p,iv,rel,span,groups,hits,capacity,counts,error);
}
// Bandes 4-8 milliards : racine absolue et inverse sur 64 bits, comme le noyau certify de r217.
__global__ void claude_deep_epoch_wide(const uint32_t* delta,const uint64_t* inverse,const uint64_t* roots,uint32_t n,
 uint64_t origin,uint64_t span,uint32_t groups,uint32_t* hits,uint32_t capacity,uint32_t* counts,uint32_t* error){
 __shared__ uint32_t local[CLAUDE_DEEP_MAXK],base[CLAUDE_DEEP_MAXK];
 const uint32_t i=blockIdx.x*blockDim.x+threadIdx.x;const bool valid=i<n;
 uint64_t p=0u,iv=0u,rel=0u;
 if(valid){
  p=r208::low+delta[i];iv=inverse[i];
  const uint64_t absolute=roots[i],shift=origin%p;
  rel=absolute>=shift?absolute-shift:absolute+p-shift;
 }
 claude_deep_emit(local,base,valid,p,iv,rel,span,groups,hits,capacity,counts,error);
}
// Un front : relit sa liste de frappes. Meme filtre d'occupation et meme atomicAnd que r212::strike.
__global__ void claude_deep_apply(const uint32_t* hits,const uint32_t* count,uint32_t capacity,uint32_t span,
 uint32_t* bits,const uint32_t* occupied){
 const uint32_t threads=gridDim.x*blockDim.x;
 uint32_t n=*count;if(n>capacity)n=capacity;
 for(uint32_t j=blockIdx.x*blockDim.x+threadIdx.x;j<n;j+=threads){
  const uint32_t hit=hits[j];if(hit>=span)continue;
  const uint32_t word=hit>>5;
  if(!occupied||((occupied[word>>5]>>(word&31u))&1u))atomicAnd(bits+word,~(1u<<(hit&31u)));
 }
}
__global__ void claude_deep_latch(uint32_t* status,const uint32_t* error){
 const uint32_t e=*error;if(e)atomicOr(status,e);
}
#include "claude_deep_far.cuh"
static void claude_deep_keep_wide(const Band& b,const Device<uint64_t>& inverse,const Device<uint64_t>& roots){
 ClaudeDeepWide w;w.n=b.n;w.delta=b.primes();
 w.inverse=std::make_unique<Device<uint64_t>>(b.n);w.roots=std::make_unique<Device<uint64_t>>(b.n);
 ck(cudaMemcpy(w.inverse->p,inverse.p,size_t(b.n)*8u,cudaMemcpyDeviceToDevice),"Claude deep epoch inverse copy");
 ck(cudaMemcpy(w.roots->p,roots.p,size_t(b.n)*8u,cudaMemcpyDeviceToDevice),"Claude deep epoch root copy");
 claude_deep_wide.push_back(std::move(w));
}
static void claude_deep_init(){
 const uint32_t groups=claude_deep_requested();
 if(!groups)return;
 if(r212::bands.size()!=3||claude_deep_wide.size()!=4)throw std::runtime_error("Claude deep epoch requires the seven prepared bands");
 // Frappes attendues par front : 7 * 2^28 * somme(1/p) sur 1e9 < p <= 8e9, soit 7 * 2^28 * ln(ln 8e9 / ln 1e9), plus 1 % et 2^20.
 const double expected=7.0*double(r200::SPAN)*std::log(std::log(double(claude_far_high?claude_far_high:r208::high))/std::log(1000000000.0));
 claude_deep_capacity=uint32_t(expected*1.01)+(1u<<20);
 claude_deep_hits=std::make_unique<Device<uint32_t>>(size_t(groups)*claude_deep_capacity);
 claude_deep_counts=std::make_unique<Device<uint32_t>>(CLAUDE_DEEP_MAXK);
 claude_deep_error=std::make_unique<Device<uint32_t>>(1);
 ck(cudaMemset(claude_deep_counts->p,0,size_t(CLAUDE_DEEP_MAXK)*4u),"Claude deep epoch count reset");
 ck(cudaMemset(claude_deep_error->p,0,4u),"Claude deep epoch error reset");
 claude_deep_groups=groups;claude_deep_valid=false;claude_deep_epochs=claude_deep_frontiers=0u;
 uint64_t primes=0u;for(auto& b:r212::bands)primes+=b.n;for(auto& w:claude_deep_wide)primes+=w.n;for(auto& f:claude_far_bands)primes+=f.n;
 r345::out()<<"phase=claude_deep_epoch groups="<<groups<<" epoch_positions="<<uint64_t(groups)*r200::SPAN
  <<" primes="<<primes<<" upper_prime="<<(claude_far_high?claude_far_high:r208::high)<<" hit_capacity_per_frontier="<<claude_deep_capacity
  <<" hit_bytes="<<uint64_t(groups)*claude_deep_capacity*4u<<" strike_and_calendars_replaced=1 same_roots_same_hits=1"<<std::endl;
}
static void claude_deep_frontier(uint32_t* bits,uint64_t origin,uint64_t span,uint32_t* status,cudaStream_t stream,const uint32_t* occupied){
 if(!span||span>r200::SPAN||(span&31u)||origin>UINT64_MAX-span)throw std::runtime_error("Claude deep epoch domain bound");
 if(r212::phase_origin!=r212::start_origin)throw std::runtime_error("Claude deep epoch requires untouched low phases");
 const uint64_t unit=r200::SPAN;
 const bool inside=claude_deep_valid&&origin>=claude_deep_origin&&origin-claude_deep_origin<claude_deep_span&&
  (origin-claude_deep_origin)%unit==0u&&origin-claude_deep_origin+span<=claude_deep_span;
 if(!inside){
  uint64_t total=uint64_t(claude_deep_groups)*unit;
  if(UINT64_MAX-origin<total)total=UINT64_MAX-origin;
  ck(cudaMemsetAsync(claude_deep_counts->p,0,size_t(CLAUDE_DEEP_MAXK)*4u,stream),"Claude deep epoch counts");
  for(auto& b:r212::bands){
   claude_deep_epoch_low<<<(b.n+255u)/256u,256,0,stream>>>(b.primes(),b.inv->p,b.phase->p,b.n,r212::phase_origin,origin,total,
    claude_deep_groups,claude_deep_hits->p,claude_deep_capacity,claude_deep_counts->p,claude_deep_error->p);
   ck(cudaGetLastError(),"Claude deep epoch low band");
  }
  for(auto& w:claude_deep_wide){
   claude_deep_epoch_wide<<<(w.n+255u)/256u,256,0,stream>>>(w.delta,w.inverse->p,w.roots->p,w.n,origin,total,
    claude_deep_groups,claude_deep_hits->p,claude_deep_capacity,claude_deep_counts->p,claude_deep_error->p);
   ck(cudaGetLastError(),"Claude deep epoch wide band");
  }
  for(auto& f:claude_far_bands){
   claude_deep_epoch_far<<<(f.n+255u)/256u,256,0,stream>>>(f.delta->p,f.inverse->p,f.roots->p,f.n,f.low,origin,total,
    claude_deep_groups,claude_deep_hits->p,claude_deep_capacity,claude_deep_counts->p,claude_deep_error->p);
   ck(cudaGetLastError(),"Claude deep epoch far band");
  }
  claude_deep_origin=origin;claude_deep_span=total;claude_deep_valid=true;++claude_deep_epochs;
 }
 const uint32_t g=uint32_t((origin-claude_deep_origin)/unit);
 claude_deep_apply<<<4096,256,0,stream>>>(claude_deep_hits->p+size_t(g)*claude_deep_capacity,claude_deep_counts->p+g,
  claude_deep_capacity,uint32_t(span),bits,occupied);
 ck(cudaGetLastError(),"Claude deep epoch apply");
 if(status){
  claude_deep_latch<<<1,1,0,stream>>>(status,claude_deep_error->p);
  ck(cudaGetLastError(),"Claude deep epoch receipt latch");
 }else{
  ck(cudaStreamSynchronize(stream),"Claude deep epoch standalone fence");
  uint32_t e=0;claude_deep_error->get(&e);if(e)throw std::runtime_error("Claude deep epoch hit list overflow");
 }
 ++claude_deep_frontiers;
}
static void claude_deep_cleanup(){
 if(!claude_deep_groups)return;
 ck(cudaDeviceSynchronize(),"Claude deep epoch terminal guard");
 uint32_t e=0;claude_deep_error->get(&e);
 r345::out()<<"phase=claude_deep_epoch_complete frontiers="<<claude_deep_frontiers<<" epochs="<<claude_deep_epochs
  <<" errors="<<e<<std::endl;
 claude_deep_wide.clear();claude_far_bands.clear();claude_deep_hits.reset();claude_deep_counts.reset();claude_deep_error.reset();
 claude_deep_groups=0u;claude_deep_valid=false;
 if(e)throw std::runtime_error("Claude deep epoch terminal error");
}
