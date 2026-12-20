#include "M194FailureFence.cuh"
#pragma once
// SOURCE ONLY. Not compiled, assembled, loaded, tested or GPU-qualified.
// Include before namespace riecoin_continuous, beside AffineCaptureGuard.cuh.
// The parent already links GMP, bcrypt, cudart_static and cuda_driver.
#include "r184_verified_file_lease.hpp"
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <openssl/sha.h>
#include <algorithm>
#include <filesystem>
#include <vector>
#endif
#include <cuda.h>
#include <gmp.h>
#include <cstring>
#include <iostream>
#include <map>
#include <utility>

namespace m129_prefix28_resource_v1 {
inline void need(bool ok,const char* text) { if(!ok)throw std::runtime_error(text); }
inline bool requested() {
  const char* s=std::getenv("ASTRA_M129_PREFIX28");
  if(!s||!*s||!std::strcmp(s,"0"))return false;
  need(!std::strcmp(s,"1"),"prefix28 opt-in must be0or1");return true;
}
inline std::string digest(std::string s) {
  need(s.size()==64,"prefix28 digest length");
  for(char& c:s){if(c>='A'&&c<='F')c=char(c-'A'+'a');
    need((c>='0'&&c<='9')||(c>='a'&&c<='f'),"prefix28 digest syntax");}
  need(s!=std::string(64,'0'),"prefix28 unsealed zero digest");return s;
}
inline std::uint32_t decimal(const std::string& s,std::uint32_t bound) {
  need(!s.empty()&&s.size()<=10,"prefix28 decimal syntax");std::uint64_t n=0;
  for(char c:s){need(c>='0'&&c<='9',"prefix28 decimal digit");n=n*10+unsigned(c-'0');
    need(n<=bound,"prefix28 decimal bound");}
  return std::uint32_t(n);
}

// Absolute ASCII DOS paths only. No ADS, UNC, relative segments or aliases.
// This is a resource reader, not an authority/lease provider.
inline std::filesystem::path checked_path(const std::string& s) {
  need(s.size()>=4&&s.size()<=1024&&((s[0]>='A'&&s[0]<='Z')||(s[0]>='a'&&s[0]<='z'))&&
    s[1]==':'&&(s[2]=='/'||s[2]=='\\'),"prefix28 absolute resource path");
  for(std::size_t i=0;i<s.size();++i)
    need(s[i]>=32&&s[i]<=126&&(s[i]!=':'||i==1)&&s[i]!='"'&&s[i]!='*'&&s[i]!='?',
      "prefix28 resource path character");
  std::filesystem::path p(s);
  for(const auto& part:p)need(part!=".."&&part!=".","prefix28 path traversal");
  return p.lexically_normal();
}
#ifdef _WIN32
inline std::vector<std::uint8_t> read_sealed(const std::filesystem::path& path,std::size_t cap) {
  r184_lease::Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
    FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
  need(bool(file),"prefix28 resource open (deny write/delete)");
  const auto before=r184_lease::info(file.h);
  need(!(before.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)),
    "prefix28 resource must be regular non-reparse file");
  std::wstring final_name(32768,L'\0');
  const DWORD got=GetFinalPathNameByHandleW(file.h,final_name.data(),DWORD(final_name.size()),
    FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
  need(got&&got<final_name.size(),"prefix28 final resource path");final_name.resize(got);
  if(final_name.rfind(L"\\\\?\\",0)==0)final_name.erase(0,4);
  need(_wcsicmp(std::filesystem::path(final_name).lexically_normal().c_str(),path.c_str())==0,
    "prefix28 resource path alias/reparse parent");
  LARGE_INTEGER size{};need(GetFileSizeEx(file.h,&size)&&size.QuadPart>0&&
    std::uint64_t(size.QuadPart)<=cap,"prefix28 resource size bound");
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size.QuadPart));
  for(std::size_t at=0;at<bytes.size();){DWORD n=0;
    const DWORD take=DWORD((std::min)(std::size_t(65536),bytes.size()-at));
    need(ReadFile(file.h,bytes.data()+at,take,&n,nullptr)&&n==take,"prefix28 complete resource read");at+=n;}
  const auto after=r184_lease::info(file.h);
  need(r184_lease::same_file(before,after)&&before.nFileSizeHigh==after.nFileSizeHigh&&
    before.nFileSizeLow==after.nFileSizeLow&&
    before.ftLastWriteTime.dwHighDateTime==after.ftLastWriteTime.dwHighDateTime&&
    before.ftLastWriteTime.dwLowDateTime==after.ftLastWriteTime.dwLowDateTime,
    "prefix28 resource changed during read");return bytes;
}
inline std::string sha(const std::vector<std::uint8_t>& b) {
  return r184_lease::hex(r184_lease::sha(b.data(),b.size()));
}
#else
// Claude, RC8 Linux: same sealed read with POSIX calls (regular file, no symbolic link, unchanged during the read).
inline std::vector<std::uint8_t> read_sealed(const std::filesystem::path& path,std::size_t cap) {
  const int fd=::open(path.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
  need(fd>=0,"prefix28 resource open");
  struct Closer{int fd;~Closer(){::close(fd);}} closer{fd};
  struct stat before{};
  need(::fstat(fd,&before)==0&&S_ISREG(before.st_mode),"prefix28 resource must be regular non-link file");
  need(before.st_size>0&&std::uint64_t(before.st_size)<=cap,"prefix28 resource size bound");
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(before.st_size));
  for(std::size_t at=0;at<bytes.size();){
    const std::size_t take=(std::min)(std::size_t(65536),bytes.size()-at);
    const ssize_t n=::read(fd,bytes.data()+at,take);
    need(n>0&&std::size_t(n)==take,"prefix28 complete resource read");at+=std::size_t(n);}
  struct stat after{};
  need(::fstat(fd,&after)==0&&before.st_dev==after.st_dev&&before.st_ino==after.st_ino&&
    before.st_size==after.st_size&&before.st_mtim.tv_sec==after.st_mtim.tv_sec&&
    before.st_mtim.tv_nsec==after.st_mtim.tv_nsec,"prefix28 resource changed during read");return bytes;
}
inline std::string sha(const std::vector<std::uint8_t>& b) {
  unsigned char d[SHA256_DIGEST_LENGTH];SHA256(b.data(),b.size(),d);
  std::string s;for(unsigned char x:d){s+="0123456789abcdef"[x>>4];s+="0123456789abcdef"[x&15];}return s;
}
#endif

struct Manifest {
  std::string ptx_sha,target_sha,target_hex,key,entry,cubin_sha,closed_receipt_sha;
  std::uint32_t bytes{},registers{},shared{},local{};
};
inline Manifest parse(const std::vector<std::uint8_t>& bytes) {
  // Rigid ASCII key=value, LF/CRLF, exactly these17 distinct fields. No JSON,
  // escaping, duplicate fields, extension fields or arbitrary payload path.
  std::map<std::string,std::string> fields;std::string line;
  const std::string text(bytes.begin(),bytes.end());need(!text.empty()&&text.back()=='\n',"prefix28 manifest final newline");
  std::size_t start=0;
  while(start<text.size()){
    const auto end=text.find('\n',start);need(end!=std::string::npos,"prefix28 manifest line");
    line=text.substr(start,end-start);start=end+1;if(!line.empty()&&line.back()=='\r')line.pop_back();
    need(!line.empty()&&line.size()<=1024,"prefix28 manifest line bound");
    for(unsigned char c:line)need(c>=33&&c<=126,"prefix28 manifest ASCII/no whitespace");
    const auto eq=line.find('=');need(eq!=std::string::npos&&eq&&eq+1<line.size(),"prefix28 manifest key/value");
    need(fields.emplace(line.substr(0,eq),line.substr(eq+1)).second,"prefix28 duplicate field");
  }
  need(fields.size()==17,"prefix28 manifest exact field count");
  auto get=[&](const char* key)->const std::string&{
    const auto i=fields.find(key);need(i!=fields.end(),"prefix28 missing field");return i->second;};
  need(get("schema")=="m129-prefix28-resource-v1"&&get("state")=="RESOURCE_CLOSED"&&
    get("semantics")=="whole38-euler-jacobi-prefix28-v1"&&
    get("abi")=="n40_flags_slots_devicecount_capacity_v1"&&
    get("domain")=="pn113_o114023297140211_core888_n1153"&&
    get("binary_version")=="86","prefix28 resource schema/domain/ABI");
  Manifest m;m.ptx_sha=digest(get("ptx_sha256"));m.target_sha=digest(get("target_snapshot_sha256"));
  m.key=digest(get("module_key"));m.cubin_sha=digest(get("cubin_sha256"));
  m.closed_receipt_sha=digest(get("resource_closed_receipt_sha256"));m.target_hex=get("target_hex");
  need(m.target_hex.size()==289&&m.target_hex[0]=='1',"prefix28 target bit width");
  for(char c:m.target_hex)need((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F'),"prefix28 target hex");
  m.entry=get("entry");need(m.entry=="whole38_jobprefix28_"+m.key.substr(0,16),"prefix28 entry/key binding");
  m.bytes=decimal(get("cubin_bytes"),1048576);need(m.bytes>=64,"prefix28 unsealed payload size");
  m.registers=decimal(get("registers"),255);need(m.registers!=0,"prefix28 unsealed registers");
  m.shared=decimal(get("shared_bytes"),98304);m.local=decimal(get("local_bytes"),1048576);
  return m;
}

struct Mp {
  mpz_t n;Mp(){mpz_init(n);}~Mp(){mpz_clear(n);}Mp(const Mp&)=delete;Mp& operator=(const Mp&)=delete;
};
inline void words(Mp& n,const std::uint32_t* w){mpz_import(n.n,40,-1,4,0,0,w);}
inline void u64(Mp& n,std::uint64_t v){mpz_import(n.n,1,-1,sizeof(v),0,0,&v);}
inline bool small_prime(unsigned n){for(unsigned d=2;d<=n/d;++d)if(n%d==0)return false;return n>=2;}
template<class Job> inline bool numeric_job(const Job& j,bool range_derived,const Manifest& m,bool offline_low896=false) {
  if(!range_derived||!j.job_epoch||!j.lease||j.first>=j.end)return false;
  Mp T,P,B,expected,rem,F,lo,hi,upper,referenceP,O;
  if(mpz_set_str(T.n,m.target_hex.c_str(),16)||mpz_sizeinbase(T.n,2)!=1153||
    !mpz_divisible_2exp_p(T.n,888))return false;
  // Original Core888 production admission remains the default. The explicit
  // offline M187 branch has an independent fixed-high-prefix proof: T is a
  // multiple of2^896 and every admitted n is strictly belowT+2^896. Thus the
  // unmodified resource's literal words28..36 equal n>>896 for every member.
  if(offline_low896&&!mpz_divisible_2exp_p(T.n,896))return false;
  words(P,j.P);words(B,j.Bglobal);mpz_set_ui(referenceP.n,1);
  unsigned count=0;for(unsigned p=2;count<113;++p)if(small_prime(p)){mpz_mul_ui(referenceP.n,referenceP.n,p);++count;}
  if(mpz_cmp(P.n,referenceP.n))return false; // exact PN113, not just850-bit shape
  mpz_mod(rem.n,T.n,P.n);mpz_sub(expected.n,P.n,rem.n);mpz_add(expected.n,expected.n,T.n);
  u64(O,114023297140211ull);mpz_add(expected.n,expected.n,O.n);
  if(mpz_cmp(expected.n,B.n))return false; // original Bglobal, NOT base_at_first
  u64(F,j.first);mpz_mul(lo.n,P.n,F.n);mpz_add(lo.n,lo.n,B.n);
  u64(F,j.end-1);mpz_mul(hi.n,P.n,F.n);mpz_add(hi.n,hi.n,B.n);mpz_add_ui(hi.n,hi.n,20);
  mpz_set_ui(upper.n,1);mpz_mul_2exp(upper.n,upper.n,offline_low896?896:888);mpz_add(upper.n,upper.n,T.n);
  return mpz_cmp(lo.n,T.n)>0&&mpz_cmp(hi.n,upper.n)<0&&
    mpz_sizeinbase(lo.n,2)==1153&&mpz_sizeinbase(hi.n,2)==1153&&mpz_odd_p(lo.n);
}

struct Prepared {
  Manifest manifest;std::string manifest_sha;std::vector<std::uint8_t> payload;
  bool admitted=false;std::uint64_t prepared_job{},prepared_lease{},first{},end{};
  template<class Job> void prepare(const Job& j,bool range_derived,
      const char* path_key="ASTRA_M129_PREFIX28_MANIFEST",
      const char* pin_key="ASTRA_M129_PREFIX28_MANIFEST_SHA256",
      const char* phase="m129_prefix28_route",bool offline_low896=false) {
    need(!admitted&&payload.empty(),"prefix28 prepare once");
    const char* path=std::getenv(path_key);
    const char* pin=std::getenv(pin_key);
    need(path&&*path&&pin&&*pin,"prefix28 requested manifest and independent plan pin required");
    manifest_sha=digest(pin);const auto manifest_path=checked_path(path);
    const auto data=read_sealed(manifest_path,4096);
    need(sha(data)==manifest_sha,"prefix28 manifest SHA mismatch");manifest=parse(data);
    if(!numeric_job(j,range_derived,manifest,offline_low896)){
      std::cout<<"phase="<<phase<<" requested=1 selected=generic reason=numeric_job_inadmissible job_epoch="
        <<j.job_epoch<<" manifest_sha256="<<manifest_sha<<std::endl;return;
    }
    std::cout<<"phase="<<phase<<"_domain offline_low896="<<offline_low896
      <<" dynamic_low_bits="<<(offline_low896?896:888)
      <<" fixed_high_prefix_verified=1 production_default_core888=1 resource_bytes_changed=0"<<std::endl;
    payload=read_sealed(manifest_path.parent_path()/L"prefix28.cubin",1048576);
    need(payload.size()==manifest.bytes&&payload[0]==0x7f&&payload[1]=='E'&&payload[2]=='L'&&payload[3]=='F'&&
      sha(payload)==manifest.cubin_sha,"prefix28 CUBIN bytes/ELF/SHA mismatch");
    prepared_job=j.job_epoch;prepared_lease=j.lease;first=j.first;end=j.end;admitted=true;
  }
  void load(CUmodule& module,CUfunction& function,std::uint64_t job,const char* phase="m129_prefix28_route") const {
    need(admitted&&job==prepared_job&&!module&&!function,"prefix28 admitted same-job uninitialized module required");
    auto check=[](CUresult r,const char* text){m194_failure_fence::driver(r,text);};
    check(cuModuleLoadData(&module,payload.data()),"prefix28 load exact retained verified CUBIN bytes");
    check(cuModuleGetFunction(&function,module,manifest.entry.c_str()),"prefix28 entry missing");
    auto attr=[&](CUfunction_attribute a){int v=-1;check(cuFuncGetAttribute(&v,a,function),"prefix28 resource attribute query");return v;};
    need(attr(CU_FUNC_ATTRIBUTE_NUM_REGS)==int(manifest.registers)&&
      attr(CU_FUNC_ATTRIBUTE_SHARED_SIZE_BYTES)==int(manifest.shared)&&
      attr(CU_FUNC_ATTRIBUTE_LOCAL_SIZE_BYTES)==int(manifest.local)&&
      attr(CU_FUNC_ATTRIBUTE_BINARY_VERSION)==86&&attr(CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK)>=128,
      "prefix28 loaded resource differs from closed manifest");
    std::cout<<"phase="<<phase<<" requested=1 selected=prefix28 job_epoch="<<job
      <<" lease="<<prepared_lease<<" first="<<first<<" end_exclusive="<<end
      <<" manifest_sha256="<<manifest_sha<<" cubin_sha256="<<manifest.cubin_sha
      <<" cubin_bytes="<<manifest.bytes<<" ptx_sha256="<<manifest.ptx_sha
      <<" target_snapshot_sha256="<<manifest.target_sha<<" module_key="<<manifest.key
      <<" entry="<<manifest.entry<<" resource_closed_receipt_sha256="<<manifest.closed_receipt_sha
      <<" registers="<<manifest.registers<<" shared_bytes="<<manifest.shared<<" local_bytes="<<manifest.local
      <<" binary_version=86 abi_args=5 resource_identity_only_not_numerical_qualification=1"<<std::endl;
  }
};
} // namespace m129_prefix28_resource_v1
