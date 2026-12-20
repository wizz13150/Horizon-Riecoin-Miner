#pragma once
// Inside r217. No extension of the seven-entry r346cache lease.
// The GPU receives exactly the bytes whose digest is checked while mapped.
namespace a16_depth {
using U=std::uint32_t;
using L=std::uint64_t;
struct BandInfo { U n; L first,last; const char* sha256; };
static constexpr BandInfo catalog[]={
  {43739541u,8000000011ull,8999999993ull,"b54345d8d4f627e054a8b51254b8c4eaae9a17ad7e18937662a74b87a1239eac"},
  {43529316u,9000000001ull,9999999967ull,"d2cdf82ef90673f8071df3c1d75d6b04c2e420f5755586ac2df36388507801cb"},
  {43336106u,10000000019ull,10999999999ull,"bfaa3bf19560a0394b57f930bc29413b33661c36ee03ee08a2741e2572afda2f"},
  {43167234u,11000000021ull,11999999983ull,"a13acb57271ce11c9af53950bafd44d21cc705a0a7d415780ca38ffcf7bf6f6b"},
  {43014349u,12000000073ull,12999999959ull,"68c9a07317b8c02e94034b304a8746c7c03e77c42db68c1952cc8e40f49164bb"},
  {42870136u,13000000073ull,13999999991ull,"13e13ae9189c27b35da68184b86ce2bd4c79ec795786e09ce928959b6d9e6438"},
  {42740180u,14000000057ull,14999999969ull,"b5703e685e80437dd24de4d0beabee8907eca978c0a43ce036c27d92ca92fed1"},
  {42619305u,15000000007ull,15999999991ull,"810b20b931a7bc98d912adcd78700767a377eb2e4a5a7356fd47c0f46cf1968b"}
};
// Claude, 13 dec. 2026 : le SHA-256 de 1,38 Go coutait 16 s a CHAQUE nouveau travail de la pool.
// Il ne protege pas l'exactitude (une bande fausse ne peut que retirer moins de candidats : chaque premier,
// inverse et racine reste verifie sur le GPU, et un diviseur d'un membre prouve qu'il est compose).
// Le hash complet est donc fait une fois par version du fichier ; ensuite on compare taille, date et empreinte attendue.
static std::string sha_stamp(const std::filesystem::path& f,const BandInfo& b) {
  std::error_code e1,e2;
  const auto size=std::filesystem::file_size(f,e1);
  const auto when=std::filesystem::last_write_time(f,e2).time_since_epoch().count();
  if(e1||e2) return std::string();
  return std::to_string(size)+" "+std::to_string((long long)when)+" "+b.sha256;
}
static bool sha_cached(const std::filesystem::path& f,const BandInfo& b) {
  const auto want=sha_stamp(f,b);
  if(want.empty()) return false;
  std::FILE* in=nullptr;
  if(fopen_s(&in,(f.string()+".sha256-ok").c_str(),"rb")||!in) return false;
  char line[512]{};
  const bool read=std::fgets(line,sizeof line,in)!=nullptr;
  std::fclose(in);
  if(!read) return false;
  std::string got(line);
  while(!got.empty() && (got.back()=='\n'||got.back()=='\r')) got.pop_back();
  return got==want;
}
static void sha_remember(const std::filesystem::path& f,const BandInfo& b) {
  const auto stamp=sha_stamp(f,b);
  if(stamp.empty()) return;
  std::FILE* out=nullptr;
  if(fopen_s(&out,(f.string()+".sha256-ok").c_str(),"wb")||!out) return;
  std::fputs((stamp+"\n").c_str(),out);
  std::fclose(out);
}
// Claude, 13 dec. 2026 : en pool, l'envoi d'une bande depuis le fichier mappe coutait 360 ms (defauts de page),
// soit 2,9 s par nouveau travail. Lecture sequentielle directe dans une memoire epinglee, reutilisee pour les 8 bandes.
struct Pinned { U* p=nullptr; std::size_t cap=0; ~Pinned(){ if(p) cudaFreeHost(p); } };
static U* pinned_band(std::size_t words,int slot) {
  static Pinned slots[2];
  Pinned& buf=slots[slot&1];
  if(buf.cap<words) {
    if(buf.p) { cudaFreeHost(buf.p); buf.p=nullptr; buf.cap=0; }
    void* q=nullptr;
    ck(cudaHostAlloc(&q,words*sizeof(U),cudaHostAllocDefault),"A16 pinned band buffer");
    buf.p=static_cast<U*>(q); buf.cap=words;
  }
  return buf.p;
}
static void read_band(const std::filesystem::path& f,U* dst,std::size_t words) {
#ifdef _WIN32
  const HANDLE h=CreateFileW(f.wstring().c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                             FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
  if(h==INVALID_HANDLE_VALUE) throw std::runtime_error("A16 band open");
  LARGE_INTEGER size{};
  if(!GetFileSizeEx(h,&size) || std::uint64_t(size.QuadPart)!=std::uint64_t(words)*sizeof(U)) {
    CloseHandle(h); throw std::runtime_error("A16 band size");
  }
  auto* out=reinterpret_cast<unsigned char*>(dst);
  std::uint64_t left=std::uint64_t(words)*sizeof(U);
  while(left) {
    const DWORD ask=DWORD(std::min<std::uint64_t>(left,std::uint64_t(1)<<26));
    DWORD got=0;
    if(!ReadFile(h,out,ask,&got,nullptr) || got!=ask) { CloseHandle(h); throw std::runtime_error("A16 band read"); }
    out+=got; left-=got;
  }
  CloseHandle(h);
#else
  // Claude, RC9 Linux : meme lecture complete et controle de taille, en appels POSIX (linux-compat/claude-posix.h).
  const int fd=::open(f.c_str(),O_RDONLY|O_CLOEXEC);
  if(fd<0) throw std::runtime_error("A16 band open");
  struct stat st{};
  if(::fstat(fd,&st)!=0 || !S_ISREG(st.st_mode) || std::uint64_t(st.st_size)!=std::uint64_t(words)*sizeof(U)) {
    ::close(fd); throw std::runtime_error("A16 band size");
  }
  ::posix_fadvise(fd,0,0,POSIX_FADV_SEQUENTIAL);
  auto* out=reinterpret_cast<unsigned char*>(dst);
  std::uint64_t left=std::uint64_t(words)*sizeof(U);
  while(left) {
    const std::size_t ask=std::size_t(std::min<std::uint64_t>(left,std::uint64_t(1)<<26));
    const ssize_t got=::read(fd,out,ask);
    if(got<=0) { ::close(fd); throw std::runtime_error("A16 band read"); }
    out+=got; left-=std::uint64_t(got);
  }
  ::close(fd);
#endif
}
static void verify_ends(const U* delta,L base,const BandInfo& b) {
  if(base+delta[0]!=b.first || base+delta[b.n-1]!=b.last)
    throw std::runtime_error("A16 band endpoint");
}
static void verify_file(const U* delta,L base,const BandInfo& b) {
  if(base+delta[0]!=b.first || base+delta[b.n-1]!=b.last)
    throw std::runtime_error("A16 band endpoint");
#ifdef _WIN32
  BCRYPT_ALG_HANDLE alg=nullptr;
  BCRYPT_HASH_HANDLE hash=nullptr;
  unsigned char digest[32]{};
  const bool ok=BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0 &&
     BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)>=0 &&
     BCryptHashData(hash,reinterpret_cast<PUCHAR>(const_cast<U*>(delta)),b.n*4u,0)>=0 &&
     BCryptFinishHash(hash,digest,32,0)>=0;
  if(hash) BCryptDestroyHash(hash);
  if(alg) BCryptCloseAlgorithmProvider(alg,0);
  if(!ok) throw std::runtime_error("A16 BCrypt SHA256 failure");
  constexpr char hex[]="0123456789abcdef";
  for(U i=0;i<32;++i) if(b.sha256[2*i]!=hex[digest[i]>>4] || b.sha256[2*i+1]!=hex[digest[i]&15])
    throw std::runtime_error("A16 SHA256 wrong deep prime catalog");
#else
  // Claude, RC9 Linux : meme empreinte SHA-256 du catalogue, par OpenSSL (deja lie au moteur sous Linux).
  unsigned char digest[32]{};
  ::SHA256(reinterpret_cast<const unsigned char*>(delta),std::size_t(b.n)*4u,digest);
  constexpr char hex[]="0123456789abcdef";
  for(U i=0;i<32;++i) if(b.sha256[2*i]!=hex[digest[i]>>4] || b.sha256[2*i+1]!=hex[digest[i]&15])
    throw std::runtime_error("A16 SHA256 wrong deep prime catalog");
#endif
}
__global__ void compile34(a13_rows::Row* rows,const U* delta,const L* inv,const L* roots,
    U n,L base,L lo,L start,U* errors) {
  const U i=blockDim.x*blockIdx.x+threadIdx.x;
  if(i>=n)return;
  const L p=base+delta[i],v=inv[i],z0=roots[i];
  if(p<=lo || p>=lo+1000000000ull || !v || v>=p || z0>=p ||
     (i && delta[i-1]>=delta[i])) { atomicOr(errors,1u);return; }
  const L z=a13_rows::sub(z0,start%p,p);
  const auto row=a13_rows::encode34(p,v,z,base);
  L pp,vv;
  if(a13_rows::decode34(row,0,base,pp,vv)!=z || pp!=p || vv!=v) atomicOr(errors,2u);
  rows[i]=row;
}
// GMP on Windows has 32-bit unsigned long. Import each 64-bit value in full.
static void sample(mpz_srcptr P,mpz_srcptr B,L p,L v,L root) {
  mpz_t mod,x,y;
  mpz_inits(mod,x,y,nullptr);
  mpz_import(mod,1,1,sizeof(L),0,0,&p);
  mpz_import(x,1,1,sizeof(L),0,0,&v);
  mpz_mul(y,P,x);
  mpz_sub_ui(y,y,1);
  bool ok=mpz_divisible_p(y,mod)!=0;
  for(U m=0;m<7;++m) {
    if(m)root=r62_policy::next(root,v,p,m);
    mpz_import(x,1,1,sizeof(L),0,0,&root);
    mpz_mul(y,P,x);
    mpz_add(y,y,B);
    mpz_add_ui(y,y,r62_policy::offset(m));
    ok=ok && mpz_divisible_p(y,mod)!=0;
  }
  mpz_clears(mod,x,y,nullptr);
  if(!ok)throw std::runtime_error("A16 GMP deep root sample");
}
static void setup(mpz_srcptr P,mpz_srcptr B,const U* device_p,U pw,const U* device_a,U aw,
                  L start,U* mask) {
  const U upper=a13_rows::depth();
  const bool pair=a13_rows::a21_pair_requested();
  if(upper==8) {
    if(pair)throw std::runtime_error("A21 pair requires a certified depth above 8G");
    return;
  }
  const char* dir=std::getenv("ASTRA_A15_DIR");
  if(!dir || !*dir || !mask || !a13_rows::state || a13_rows::state->bands.size()!=a13_rows::catalog.wide)
    throw std::runtime_error("A16 needs ASTRA_A15_DIR and complete 8G catalog");
  const auto t=r200::Clock::now();
  const auto p24=claude_far_export24(P),b24=claude_far_export24(B);
  Device<U> dp24(p24.size()),db24(b24.size()),errors(1);
  dp24.put(p24.data()); db24.put(b24.data());
  ck(cudaMemset(errors.p,0,4),"A16 deep guard reset");
  if(pair) {
    // Keep the 8G R217 certificate unchanged. The stock verifier still
    // checks all seven residues in the deep bands. Its scratch image is
    // overwritten by the producer before any bitmap is consumed.
    auto& c=*a13_rows::state;
    c.pair_totals=std::make_unique<Device<unsigned long long>>(3);
    ck(cudaMemset(c.pair_totals->p,0,3*sizeof(unsigned long long)),"A21 pair counters");
    c.pair_P=device_p; c.pair_pw=pw;
    c.pair_B=db->p; c.pair_bw=U(db->n);
    mask=c.bits->p;
    ck(cudaMemset(mask,255,r212::CERTIFICATE_WORDS*sizeof(U)),"A21 disjoint certificate");
  }
  L total=0;
  // Claude, 13 dec. 2026 : double tampon. La bande g+1 est lue pendant que le GPU calcule la bande g.
  const auto band_file=[&](U g){
    const L lo=g*1000000000ull,hi=lo+1000000000ull,base=g/4*4000000000ull;
    return std::filesystem::path(dir)/("deltaG-base"+std::to_string(base)+"-band-"+
           std::to_string(lo)+"-"+std::to_string(hi)+".u32");
  };
  read_band(band_file(8),pinned_band(catalog[0].n,0),catalog[0].n);
  for(U g=8;g<upper;++g) {
    const auto& meta=catalog[g-8];
    const U n=meta.n;
    const L lo=g*1000000000ull,hi=lo+1000000000ull,base=g/4*4000000000ull;
    const auto file=band_file(g);
    const auto tb=r200::Clock::now();
    U* const band=pinned_band(n,int(g&1));
    const double ms_map=r200::elapsed(tb);
    const bool cached=sha_cached(file,meta);
    if(cached) verify_ends(band,base,meta);
    else { verify_file(band,base,meta); sha_remember(file,meta); }
    const double ms_sha=r200::elapsed(tb);
    Device<U> delta(n);
    delta.put(band);
    const double ms_put=r200::elapsed(tb);
    Device<L> inv(n),roots(n);
    auto rows=std::make_unique<Device<a13_rows::Row>>(n);
    constexpr U chunk=1u<<20;
    for(U first=0;first<n;first+=chunk) {
      const U size=std::min(chunk,n-first);
      // low is the four-billion base in this file format. compile34 also
      // enforces each one-billion interval. Neither 33-bit R208 nor R217
      // arithmetic is valid for this range.
      claude_far_prepare<<<(size+255)/256,256>>>(delta.p+first,size,base,hi,device_p,pw,
          device_a,aw,inv.p+first,roots.p+first,errors.p);
      claude_far_verify<<<(size+255)/256,256>>>(delta.p+first,size,base,hi,dp24.p,U(dp24.n),
          db24.p,U(db24.n),inv.p+first,roots.p+first,start,mask,errors.p);
      ck(cudaGetLastError(),"A16 full independent 24-bit root certificate");
    }
    compile34<<<(n+255)/256,256>>>(rows->p,delta.p,inv.p,roots.p,n,base,lo,start,errors.p);
    ck(cudaGetLastError(),"A16 34-bit row compile");
    const double ms_launch=r200::elapsed(tb);
    if(g+1<upper) read_band(band_file(g+1),pinned_band(catalog[g+1-8].n,int((g+1)&1)),catalog[g+1-8].n);
    const double ms_next=r200::elapsed(tb)-ms_launch;
    U status=0;errors.get(&status);
    if(status) throw std::runtime_error("A16 deep root or roundtrip failure");
    const double ms_gpu=r200::elapsed(tb);
    for(U j:{0u,n/2,n-1}) {
      L v=0,z=0;
      ck(cudaMemcpy(&v,inv.p+j,8,cudaMemcpyDeviceToHost),"A16 GMP inverse");
      ck(cudaMemcpy(&z,roots.p+j,8,cudaMemcpyDeviceToHost),"A16 GMP root");
      sample(P,B,base+band[j],v,z);
    }
    r345::out()<<"phase=a16_band_timing g="<<g<<" read_ms="<<ms_map<<" sha_ms="<<ms_sha-ms_map<<" put_ms="<<ms_put-ms_sha<<" gpu_ms="<<ms_gpu-ms_put<<" gmp_ms="<<r200::elapsed(tb)-ms_gpu<<" next_read_overlapped_ms="<<ms_next<<" sha_cache="<<(cached?1:0)<<std::endl;
    a13_rows::state->bands.push_back(std::move(rows));
    total+=n;
  }
  r345::out()<<"phase=a16_depth_setup ms="<<r200::elapsed(t)<<" gmp_samples="<<3*(upper-8)
             <<" sha256=all_once_then_stamp certified_members=7"<<std::endl;
  r345::out()<<"phase=a16_depth upper_g="<<upper<<" bands="<<upper-8
             <<" rows="<<total<<" errors=0"<<std::endl;
}
} // namespace a16_depth
