#pragma once
#include <array>
#include <cstdint>
#include <istream>
#include <ostream>
#include <stdexcept>
// Byte-identical R215DV1 transport; no verdict or GPU state is trusted.
namespace riecoin_r215 {
using u64=std::uint64_t;using u32=std::uint32_t;
constexpr u64 max_rows=66666666ull,max_file_bytes=1600000000ull;
constexpr u64 header_bytes=344,trailer_bytes=16,record_bytes=16;
struct Contract {u64 begin{},end{},rows{};u32 minimum{},target_bits{};
 std::array<u32,40> base{};std::array<u32,27> primorial{};std::array<u32,7> offsets{};};
struct Proposal {u64 divisor{};u32 row{},member{};};
struct Header {Contract contract;u64 records{};};
inline void need(bool ok){if(!ok)throw std::runtime_error("R215 untrusted proposal checkpoint rejected");}
inline bool valid_contract(const Contract& c){return c.begin<c.end&&c.rows<=max_rows&&c.rows<=c.end-c.begin&&c.minimum>=1&&c.minimum<=7&&c.target_bits>=1&&c.target_bits<=1280;}
inline bool same_semantics(const Contract& a,const Contract& b){return a.minimum==b.minimum&&a.target_bits==b.target_bits&&a.base==b.base&&a.primorial==b.primorial&&a.offsets==b.offsets;}
inline bool prefix_compatible(const Contract& a,const Contract& b){return valid_contract(a)&&valid_contract(b)&&same_semantics(a,b)&&a.begin==b.begin&&a.end<=b.end&&a.rows<=b.rows;}
inline u64 wire_bytes(u64 rows,u64 records){need(rows<=max_rows);const u64 fixed=header_bytes+rows*8+trailer_bytes;need(records<=(max_file_bytes-fixed)/record_bytes);return fixed+record_bytes*records;}
inline bool valid_proposal(const Proposal& p,const Contract& c){return p.row<c.rows&&p.member<7&&p.divisor>1000000000ull&&p.divisor<=16000000000000ull&&(p.divisor&1u);}
inline void store32(char* b,u32 x){for(unsigned i=0;i<4;++i)b[i]=char(x>>(8*i));}
inline void store64(char* b,u64 x){store32(b,u32(x));store32(b+4,u32(x>>32));}
inline u32 load32(const char* b){u32 x=0;for(unsigned i=0;i<4;++i)x|=u32(static_cast<unsigned char>(b[i]))<<(8*i);return x;}
inline u64 load64(const char* b){return u64(load32(b))|(u64(load32(b+4))<<32);}
inline void put32(std::ostream& out,u32 x){char b[4];store32(b,x);out.write(b,4);need(bool(out));}
inline void put64(std::ostream& out,u64 x){char b[8];store64(b,x);out.write(b,8);need(bool(out));}
inline u32 get32(std::istream& in){char b[4];in.read(b,4);need(bool(in));return load32(b);}
inline u64 get64(std::istream& in){char b[8];in.read(b,8);need(bool(in));return load64(b);}
inline void magic(std::ostream& out,const char* p){out.write(p,8);need(bool(out));}
inline void expect(std::istream& in,const char* p){char b[8];in.read(b,8);need(bool(in));for(unsigned i=0;i<8;++i)need(b[i]==p[i]);}
inline void write_header(std::ostream& out,Header h){
 need(valid_contract(h.contract)&&h.records<=7*h.contract.rows);wire_bytes(h.contract.rows,h.records);
 magic(out,"R215DV1\0");put32(out,h.contract.minimum);put32(out,h.contract.target_bits);
 put64(out,h.contract.begin);put64(out,h.contract.end);put64(out,h.contract.rows);put64(out,h.records);
 for(auto x:h.contract.base)put32(out,x);for(auto x:h.contract.primorial)put32(out,x);for(auto x:h.contract.offsets)put32(out,x);
}
inline Header read_header(std::istream& in,const Contract& current){
 expect(in,"R215DV1\0");Header h{};h.contract.minimum=get32(in);h.contract.target_bits=get32(in);
 h.contract.begin=get64(in);h.contract.end=get64(in);h.contract.rows=get64(in);h.records=get64(in);
 for(auto& x:h.contract.base)x=get32(in);for(auto& x:h.contract.primorial)x=get32(in);for(auto& x:h.contract.offsets)x=get32(in);
 need(prefix_compatible(h.contract,current)&&h.records<=7*h.contract.rows);wire_bytes(h.contract.rows,h.records);return h;
}
template<class FactorAt>inline void write_factors(std::ostream& out,const Contract& c,FactorAt factor_at){
 u64 previous=0;for(u64 row=0;row<c.rows;++row){const u64 f=factor_at(row);need(f>=c.begin&&f<c.end&&(!row||f>previous));put64(out,f);previous=f;}
}
template<class FactorAt>inline void read_factors(std::istream& in,const Contract& c,FactorAt factor_at){
 u64 previous=0;for(u64 row=0;row<c.rows;++row){const u64 f=get64(in);need(f>=c.begin&&f<c.end&&(!row||f>previous)&&f==factor_at(row));previous=f;}
}
inline void write_proposal(std::ostream& out,Proposal p,const Contract& c){
 need(valid_proposal(p,c));char b[16];store64(b,p.divisor);store32(b+8,p.row);store32(b+12,p.member);out.write(b,16);need(bool(out));
}
inline Proposal read_proposal(std::istream& in,const Contract& c){
 char b[16];in.read(b,16);need(bool(in));Proposal p{load64(b),load32(b+8),load32(b+12)};need(valid_proposal(p,c));return p;
}
inline void write_trailer(std::ostream& out,u64 records){magic(out,"END215V1");put64(out,records);}
inline void read_trailer(std::istream& in,u64 records){expect(in,"END215V1");need(get64(in)==records);need(in.peek()==std::char_traits<char>::eof());}
template<class FactorAt,class Consumer>inline u64 read_proposals(std::istream& in,const Contract& current,FactorAt factor_at,Consumer consume){
 const auto h=read_header(in,current);read_factors(in,h.contract,factor_at);for(u64 i=0;i<h.records;++i)consume(read_proposal(in,h.contract));read_trailer(in,h.records);return h.records;
}
} // namespace riecoin_r215
