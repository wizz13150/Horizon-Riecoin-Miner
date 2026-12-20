// Claude, 10 decembre 2026 : bandes profondes au-dela de 8 milliards (ASTRA_CLAUDE_DEEP_FAR=<borne haute en milliards>).
// Inclus dans namespace r217, apres claude_deep_epoch.cuh. Ne fonctionne qu'avec les longues bandes (ASTRA_CLAUDE_DEEP_EPOCH).
//
// Pourquoi : r ne depend que de la profondeur du crible (r = ln N / (1,781 x ln P)). Le crible de Codex s'arrete a 8 milliards
// parce que son arithmetique est bornee a 33 bits. Ici l'arithmetique est generique (tout premier impair < 2^40) :
//  - preparation : reduction de Montgomery 64 bits (P^-1 mod p, puis racine = -(A + O x P^-1) mod p, comme Codex) ;
//  - verification independante de chaque premier, par une autre arithmetique (chiffres de 24 bits et modulo natif,
//    produit par doublements) : P x inverse = 1, et pour les 7 membres B + decalage + racine x P = 0 (mod p).
//    Le meme noyau inscrit les frappes du premier groupe dans le certificat de reference de r217 : la comparaison
//    a froid de Codex controle donc aussi ces bandes.
// Les frappes passent par les memes listes par front que les autres bandes profondes.
// Fichiers : <ASTRA_CLAUDE_FAR_DIR>\claude-far-<bas>-<haut>.u32 (p - bas en entiers 32 bits, une bande par milliard),
// fabriques par outils\gen-bande-premiers.py.
struct ClaudeDeepFar{uint32_t n=0;uint64_t low=0u,high=0u;std::unique_ptr<Device<uint32_t>> delta;std::unique_ptr<Device<uint64_t>> inverse,roots;};
static std::vector<ClaudeDeepFar> claude_far_bands;
static uint64_t claude_far_high=0u;
static uint64_t claude_far_requested(){
 static const uint64_t high=[]()->uint64_t{
  const char* v=std::getenv("ASTRA_CLAUDE_DEEP_FAR");
  if(!v||!*v||!std::strcmp(v,"0"))return 0u;
  char* end=nullptr;const unsigned long long billions=std::strtoull(v,&end,10);
  if(!end||*end||billions<9u||billions>64u)throw std::runtime_error("ASTRA_CLAUDE_DEEP_FAR must be 0 or a bound in billions from 9 to 64");
  if(!claude_deep_requested())throw std::runtime_error("ASTRA_CLAUDE_DEEP_FAR requires ASTRA_CLAUDE_DEEP_EPOCH");
  return uint64_t(billions)*1000000000ull;
 }();
 return high;
}
// -p^-1 mod 2^64 pour p impair (Newton : 3, 6, 12, 24, 48, 96 bits exacts).
__device__ __forceinline__ uint64_t claude_far_neginv(uint64_t p){
 uint64_t x=p;
 x*=2u-p*x;x*=2u-p*x;x*=2u-p*x;x*=2u-p*x;x*=2u-p*x;
 return 0u-x;
}
// a x b / 2^64 mod p, pour a, b < p < 2^63.
__device__ __forceinline__ uint64_t claude_far_mul(uint64_t a,uint64_t b,uint64_t p,uint64_t ninv){
 const uint64_t lo=a*b,hi=__umul64hi(a,b),m=lo*ninv;
 const uint64_t r=hi+__umul64hi(m,p)+(lo?1u:0u);
 return r>=p?r-p:r;
}
// Somme des mots de 32 bits mod p (p > 2^32), par Horner : r <- r x 2^32 + mot. c96 = 2^96 mod p.
__device__ __forceinline__ uint64_t claude_far_words(const uint32_t* w,uint32_t n,uint64_t p,uint64_t ninv,uint64_t c96){
 uint64_t r=0u;
 for(uint32_t i=n;i;--i){r=claude_far_mul(r,c96,p,ninv)+w[i-1];if(r>=p)r-=p;}
 return r;
}
__global__ void claude_far_prepare(const uint32_t* delta,uint32_t n,uint64_t low,uint64_t high,const uint32_t* P,uint32_t pw,
 const uint32_t* A,uint32_t aw,uint64_t* inverse,uint64_t* roots,uint32_t* errors){
 const uint32_t i=blockIdx.x*blockDim.x+threadIdx.x;if(i>=n)return;
 const uint64_t p=low+delta[i];
 if(p<=low||p>high||!(p&1u)||p<=0xFFFFFFFFull){inverse[i]=roots[i]=0u;atomicOr(errors,1u);return;}
 const uint64_t ninv=claude_far_neginv(p);
 uint64_t c96=(UINT64_MAX%p+1u)%p;                    // 2^64 mod p
 for(unsigned k=0;k<32u;++k){c96+=c96;if(c96>=p)c96-=p;}  // 2^96 mod p
 const uint64_t r2=claude_far_mul(c96,c96,p,ninv);     // 2^128 mod p
 const uint64_t pm=claude_far_words(P,pw,p,ninv,c96),iv=inverse64(pm,p);
 if(!iv){inverse[i]=roots[i]=0u;atomicOr(errors,2u);return;}
 const uint64_t am=claude_far_words(A,aw,p,ninv,c96),om=r200::OFFSET%p;
 uint64_t x=claude_far_mul(claude_far_mul(om,iv,p,ninv),r2,p,ninv)+am;if(x>=p)x-=p;
 inverse[i]=iv;roots[i]=x?p-x:0u;
}
// Arithmetique de controle, sans rapport avec la preparation : chiffres de 24 bits et modulo natif (p < 2^40),
// produit par doublements.
__device__ __forceinline__ uint64_t claude_far_digits24(const uint32_t* d,uint32_t n,uint64_t p){
 uint64_t r=0u;for(uint32_t i=n;i;--i)r=((r<<24)|d[i-1])%p;return r;
}
__device__ __forceinline__ uint64_t claude_far_slow_product(uint64_t a,uint64_t b,uint64_t p){
 uint64_t r=0u;while(b){if(b&1u){r+=a;if(r>=p)r-=p;}a+=a;if(a>=p)a-=p;b>>=1;}return r;
}
__global__ void claude_far_verify(const uint32_t* delta,uint32_t n,uint64_t low,uint64_t high,const uint32_t* P24,uint32_t pw,
 const uint32_t* B24,uint32_t bw,const uint64_t* inverse,const uint64_t* roots,uint64_t origin,uint32_t* mask,uint32_t* errors){
 const uint32_t i=blockIdx.x*blockDim.x+threadIdx.x;if(i>=n)return;
 const uint64_t p=low+delta[i];
 if(p<=low||p>high||!(p&1u)||(p>>40)){atomicOr(errors,1u);return;}
 const uint64_t pm=claude_far_digits24(P24,pw,p),bm=claude_far_digits24(B24,bw,p),iv=inverse[i];
 if(!iv||iv>=p||claude_far_slow_product(pm,iv,p)!=1u){atomicOr(errors,2u);return;}
 uint64_t root=roots[i];if(root>=p){atomicOr(errors,4u);return;}
 const uint64_t shift=origin%p;
 for(unsigned m=0;m<r62_policy::members;++m){
  if(m)root=r62_policy::next(root,iv,p,m);
  // B + decalage(m) + racine x P doit etre divisible par p.
  uint64_t v=bm+r62_policy::offset(m);if(v>=p)v-=p;
  v+=claude_far_slow_product(root,pm,p);if(v>=p)v-=p;
  if(v){atomicOr(errors,4u);return;}
  const uint64_t hit=root>=shift?root-shift:root+p-shift;
  if(hit<r212::CERTIFICATE_SPAN)atomicAnd(mask+(hit>>5),~(1u<<(hit&31u)));
 }
}
// Meme noyau que claude_deep_epoch_wide, avec la base de la bande en argument.
__global__ void claude_deep_epoch_far(const uint32_t* delta,const uint64_t* inverse,const uint64_t* roots,uint32_t n,uint64_t low,
 uint64_t origin,uint64_t span,uint32_t groups,uint32_t* hits,uint32_t capacity,uint32_t* counts,uint32_t* error){
 __shared__ uint32_t local[CLAUDE_DEEP_MAXK],base[CLAUDE_DEEP_MAXK];
 const uint32_t i=blockIdx.x*blockDim.x+threadIdx.x;const bool valid=i<n;
 uint64_t p=0u,iv=0u,rel=0u;
 if(valid){
  p=low+delta[i];iv=inverse[i];
  const uint64_t absolute=roots[i],shift=origin%p;
  rel=absolute>=shift?absolute-shift:absolute+p-shift;
 }
 claude_deep_emit(local,base,valid,p,iv,rel,span,groups,hits,capacity,counts,error);
}
static std::vector<uint32_t> claude_far_export24(mpz_srcptr n){
 std::vector<uint32_t> d((mpz_sizeinbase(n,2)+23)/24);size_t count=0;mpz_export(d.data(),&count,-1,4,0,8,n);d.resize(count?count:1);return d;
}
// Appele depuis r217::init, apres les quatre bandes de Codex et avant claude_deep_init. P, A (mots de 32 bits) deja sur la carte.
static void claude_far_init(mpz_srcptr P,mpz_srcptr B,const uint32_t* device_p,uint32_t pw,const uint32_t* device_a,uint32_t aw,
 uint64_t start,uint32_t* mask){
 claude_far_high=claude_far_requested();
 if(!claude_far_high)return;
 const char* dir=std::getenv("ASTRA_CLAUDE_FAR_DIR");
 if(!dir||!*dir)throw std::runtime_error("ASTRA_CLAUDE_FAR_DIR required with ASTRA_CLAUDE_DEEP_FAR");
 auto p24=claude_far_export24(P),b24=claude_far_export24(B);
 Device<uint32_t> dp24(p24.size()),db24(b24.size()),errors(1);dp24.put(p24.data());db24.put(b24.data());
 ck(cudaMemset(errors.p,0,4u),"Claude far error reset");
 uint64_t total=0u;const auto begin=r200::Clock::now();
 for(uint64_t lo=r208::high;lo<claude_far_high;lo+=1000000000ull){
  const uint64_t hi=lo+1000000000ull;
  const auto path=std::filesystem::path(dir)/("claude-far-"+std::to_string(lo)+"-"+std::to_string(hi)+".u32");
  std::error_code ec;const auto bytes=std::filesystem::file_size(path,ec);
  if(ec||!bytes||(bytes&3u)||bytes>(uint64_t(1)<<31))throw std::runtime_error("Claude far band file missing or malformed: "+path.string());
  ClaudeDeepFar f;f.n=uint32_t(bytes/4u);f.low=lo;f.high=hi;
  {r201::Mapping mapped(path,bytes);f.delta=std::make_unique<Device<uint32_t>>(f.n);f.delta->put(mapped.data);}
  f.inverse=std::make_unique<Device<uint64_t>>(f.n);f.roots=std::make_unique<Device<uint64_t>>(f.n);
  claude_far_prepare<<<(f.n+255u)/256u,256>>>(f.delta->p,f.n,lo,hi,device_p,pw,device_a,aw,f.inverse->p,f.roots->p,errors.p);
  ck(cudaGetLastError(),"Claude far prepare");
  claude_far_verify<<<(f.n+255u)/256u,256>>>(f.delta->p,f.n,lo,hi,dp24.p,uint32_t(p24.size()),db24.p,uint32_t(b24.size()),
   f.inverse->p,f.roots->p,start,mask,errors.p);
  ck(cudaGetLastError(),"Claude far verify");
  uint32_t e=0;errors.get(&e);if(e)throw std::runtime_error("Claude far band failed its independent verification");
  total+=f.n;claude_far_bands.push_back(std::move(f));
 }
 r345::out()<<"phase=claude_deep_far upper_prime="<<claude_far_high<<" bands="<<claude_far_bands.size()<<" primes="<<total
  <<" bytes="<<total*20u<<" prepare_and_verify_ms="<<r200::elapsed(begin)<<" independent_verification=all_primes_all_members errors=0"<<std::endl;
}
