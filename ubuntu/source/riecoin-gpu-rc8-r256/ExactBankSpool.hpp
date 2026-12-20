#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <stdexcept>
#include <cstring>
namespace riecoin_r168_spool {
// Private Windows lab adapter. It preserves actual already-qualified N40 data,
// not regenerated candidates or a fabricated legacy completion/credit history.
// FNV is ONLY an accidental-corruption check. Native full-affine validation,
// original PRP oracle and exact mathematical result checks remain mandatory.
struct Tag {std::uint64_t job,lease,sequence,begin,end,rows;};
struct Segment {void* data;std::uint64_t bytes;};
struct Header {
 std::uint64_t magic,version;Tag tag;std::uint64_t bytes[6],check[6];
};
inline void need(bool ok){if(!ok)throw std::runtime_error("R168 spool exact-record refusal");}
struct File {
 HANDLE h=INVALID_HANDLE_VALUE;
 File(const std::wstring& p,bool write){
  h=CreateFileW(p.c_str(),write?GENERIC_WRITE:GENERIC_READ,0,nullptr,
      write?CREATE_NEW:OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
  need(h!=INVALID_HANDLE_VALUE);
 }
 File(const File&)=delete;File& operator=(const File&)=delete;
 ~File(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
 void close(){need(CloseHandle(h)!=0);h=INVALID_HANDLE_VALUE;}
 void transfer(void* data,std::uint64_t bytes,bool write){
  auto* p=static_cast<unsigned char*>(data);
  while(bytes){const DWORD chunk=bytes>65536?65536:DWORD(bytes);DWORD done=0;
   const BOOL ok=write?WriteFile(h,p,chunk,&done,nullptr):ReadFile(h,p,chunk,&done,nullptr);
   need(ok&&done==chunk);p+=done;bytes-=done;
  }
 }
};
inline std::uint64_t check(const Segment& s){
 auto* p=static_cast<const unsigned char*>(s.data);std::uint64_t h=14695981039346656037ull;
 for(std::uint64_t i=0;i<s.bytes;++i){h^=p[i];h*=1099511628211ull;}return h;
}
inline bool same(Tag a,Tag b){return a.job==b.job&&a.lease==b.lease&&a.sequence==b.sequence&&
 a.begin==b.begin&&a.end==b.end&&a.rows==b.rows;}
inline void validate(Tag t,const Segment (&s)[6],std::uint64_t byte_limit){
 need(t.job&&t.lease&&t.sequence&&t.begin<t.end);
 std::uint64_t total=0;for(const auto& v:s){
  need(!v.bytes||v.data);need(v.bytes<=byte_limit-total);total+=v.bytes;
 }
}
inline void write_record(const std::wstring& final,Tag t,const Segment (&s)[6],
                         std::uint64_t byte_limit){
 validate(t,s,byte_limit);
 // CREATE_NEW and non-replacing rename preserve any earlier complete/partial
 // record. Failure never deletes evidence and never grants a bank credit.
 const auto partial=final+L".partial";File out(partial,true);
 Header h{};h.magic=0x314c4f4f50533852ull;h.version=1;h.tag=t;
 for(unsigned i=0;i<6;++i){h.bytes[i]=s[i].bytes;h.check[i]=check(s[i]);}
 out.transfer(&h,sizeof(h),true);
 for(const auto& v:s)out.transfer(v.data,v.bytes,true);
 need(FlushFileBuffers(out.h)!=0);out.close();
 need(MoveFileExW(partial.c_str(),final.c_str(),MOVEFILE_WRITE_THROUGH)!=0);
}
inline void read_record(const std::wstring& path,Tag expected,const Segment (&s)[6],
                        std::uint64_t byte_limit){
 validate(expected,s,byte_limit);File in(path,false);Header h{};in.transfer(&h,sizeof(h),false);
 need(h.magic==0x314c4f4f50533852ull&&h.version==1&&same(h.tag,expected));
 for(unsigned i=0;i<6;++i){need(h.bytes[i]==s[i].bytes);in.transfer(s[i].data,s[i].bytes,false);
  need(check(s[i])==h.check[i]);}
 unsigned char extra=0;DWORD n=0;need(ReadFile(in.h,&extra,1,&n,nullptr)&&n==0);
}
} // namespace riecoin_r168_spool
