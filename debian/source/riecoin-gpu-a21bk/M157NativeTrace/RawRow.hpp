#pragma once
#include <cstdint>
#include <cstdio>
namespace horizon_native_trace {
struct Row {
 std::uint32_t record_class{},site{},edge_op{},api_return{},copy_kind{},src_kind{},dst_kind{},flags{};
 std::uint32_t kind{},device{},context{},stream{},correlation{},cbid{},pid{},tid{};
 std::uint64_t stream_handle{},event_handle{};
 std::uint64_t start{},end{},bytes{};
 std::int32_t grid[3]{},block[3]{};
 std::uint32_t registers{};
 std::uint32_t runtime_correlation{};
 const char* name{};
};
inline bool write_header(std::FILE* f) {
 return std::fputs("record_class,kind,start_ns,end_ns,device,context,stream,correlation,bytes,cbid,pid,tid,gx,gy,gz,bx,by,bz,registers,site,edge_op,api_return,copy_kind,src_kind,dst_kind,flags,stream_handle,event_handle,runtime_correlation,name_hex\n",f)>=0;
}
// Hex-encoded bytes preserve arbitrary CUDA names without CSV commas, quotes,
// newlines, locale conversion or a fixed-width/truncated kernel-name buffer.
inline bool write_row(std::FILE* f,const Row& r) {
 if(std::fprintf(f,"%u,%u,%llu,%llu,%u,%u,%u,%u,%llu,%u,%u,%u,%d,%d,%d,%d,%d,%d,%u,%u,%u,%u,%u,%u,%u,%u,%llu,%llu,%u,",
   r.record_class,r.kind,static_cast<unsigned long long>(r.start),static_cast<unsigned long long>(r.end),
   r.device,r.context,r.stream,r.correlation,static_cast<unsigned long long>(r.bytes),
   r.cbid,r.pid,r.tid,r.grid[0],r.grid[1],r.grid[2],r.block[0],r.block[1],r.block[2],r.registers,
   r.site,r.edge_op,r.api_return,r.copy_kind,r.src_kind,r.dst_kind,r.flags,
   static_cast<unsigned long long>(r.stream_handle),static_cast<unsigned long long>(r.event_handle),r.runtime_correlation)<0)return false;
 constexpr char hex[]="0123456789abcdef";
 if(r.name)for(const auto* p=reinterpret_cast<const unsigned char*>(r.name);*p;++p)
  if(std::fputc(hex[*p>>4],f)==EOF || std::fputc(hex[*p&15],f)==EOF)return false;
 return std::fputc('\n',f)!=EOF;
}
}
