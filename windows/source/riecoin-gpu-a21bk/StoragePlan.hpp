#pragma once
#include "StableBankQ1.cuh"
#include <array>
#include <cstdint>

namespace m157_bank_q1 {
// Host setup only, no pointer dereference/CUDA query. The caller must actually
// allocate these licensed byte lengths. A shared old ExportWorkspace is NOT
// four independent lanes. Shared immutable inputs/global error are permitted.
struct Span {std::uintptr_t begin,end;};
inline bool span(const void* p,std::uint64_t n,Span& out){
  const auto b=reinterpret_cast<std::uintptr_t>(p);
  if(!b || !n || n>UINTPTR_MAX-b)return false;out={b,b+static_cast<std::uintptr_t>(n)};return true;
}
inline bool overlap(Span a,Span b){return a.begin<b.end && b.begin<a.end;}
inline bool disjoint_four_lanes(const std::array<Storage,4>& s,const std::array<Input,4>& in){
  std::array<Span,24> writes{};std::array<Span,44> reads{};unsigned nw=0,nr=0;
  for(unsigned k=0;k<4;++k){
    if(k && (in[k].run_error!=in[0].run_error ||
        in[k].global_selected_total!=in[0].global_selected_total))return false;
    if(reinterpret_cast<std::uintptr_t>(in[k].global_selected_total)%alignof(std::uint64_t))return false;
    if(!s[k].input_capacity || s[k].input_capacity>MaxInput || !s[k].output_capacity ||
        s[k].output_capacity>s[k].input_capacity)return false;
    const auto cap=std::uint64_t(s[k].input_capacity),out=std::uint64_t(s[k].output_capacity);
    const auto addw=[&](const void* p,std::uint64_t n){return span(p,n,writes[nw++]);};
    const auto addr=[&](const void* p,std::uint64_t n){return span(p,n,reads[nr++]);};
    if(!addw(s[k].receipt,sizeof(Receipt)) || !addw(s[k].chunks,4u*blocks(s[k].input_capacity)) ||
        !addw(s[k].offsets,4u*blocks(s[k].input_capacity)) || !addw(s[k].compact_factors,8u*out))return false;
    if(s[k].dense_rows && !addw(s[k].dense_rows,4u*out))return false;
    if(!addr(in[k].header,sizeof(bank::Header)) || !addr(in[k].tickets,4u*sizeof(bank::Ticket)) ||
        !addr(in[k].factors,8u*cap) || !addr(in[k].verdicts,cap) ||
        !addr(in[k].identities,sizeof(bank::Identity)*cap) || !addr(in[k].slots,4u*cap) ||
        !addr(in[k].job_stamp,8u) || !addr(in[k].affine,4u*sizeof(m129_affine_capture_v1::Receipt)) ||
        !addr(in[k].guard3,48u) || !addr(in[k].run_error,4u) ||
        !addr(in[k].global_selected_total,8u))return false;
    if(overlap(reads[nr-1],reads[nr-2]))return false;
  }
  for(unsigned a=0;a<nw;++a){
    for(unsigned b=0;b<a;++b)if(overlap(writes[a],writes[b]))return false;
    for(unsigned b=0;b<nr;++b)if(overlap(writes[a],reads[b]))return false;
  }
  // The two shared mutable globals must not alias any immutable source span.
  for(unsigned k=0;k<4;++k)for(unsigned j=0;j<nr;++j)if(j%11u<9u){
    if(overlap(reads[11u*k+9u],reads[j]) || overlap(reads[11u*k+10u],reads[j]))return false;
  }
  return true;
}
} // namespace m157_bank_q1
