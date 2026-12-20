#pragma once
#include "DivisorProposalCheckpoint.hpp"
#include "WideDivisorEnvelope.hpp"
#include <algorithm>
#include <vector>

namespace riecoin_r215 {
using Wide=riecoin_r213::WideWitness;
struct BankView {std::vector<Wide>* proposals{};u64 rows{};};
struct MergeResult {
 u64 raw{},added{},added_q0{},duplicates{},unknown{},saved_rows{};
 bool full_cohort{};
};
// Host-only append transaction. It never publishes a GPU mask or a verdict.
// Two complete parses avoid a second file-sized staging allocation. The first
// validates every factor and the trailer before reserving bounded bank space.
inline MergeResult merge_proposals(std::istream& in,const Contract& current,
 const std::vector<u64>& factors,const std::vector<BankView>& banks,u64 entry_budget){
 need(valid_contract(current)&&factors.size()==current.rows);
 need(entry_budget<=(max_file_bytes-current.rows*8)/sizeof(Wide));
 std::vector<u64> prefix(banks.size()+1),old_size(banks.size()),additional(banks.size());
 std::vector<std::uint8_t> seen(std::size_t(current.rows)),selected(std::size_t(current.rows));
 u64 entries=0,q0=0;
 for(std::size_t b=0;b<banks.size();++b){
  need(banks[b].proposals&&banks[b].rows<=current.rows-prefix[b]);prefix[b+1]=prefix[b]+banks[b].rows;
  for(std::size_t earlier=0;earlier<b;++earlier)need(banks[earlier].proposals!=banks[b].proposals);
  const auto& v=*banks[b].proposals;old_size[b]=v.size();need(v.size()<=7*banks[b].rows);
  for(const auto w:v){
   need(riecoin_r213::valid(w,banks[b].rows));const u64 row=prefix[b]+w.row;const unsigned bit=1u<<w.member;
   need(!(seen[std::size_t(row)]&bit));seen[std::size_t(row)]|=std::uint8_t(bit);++entries;q0+=w.member==0;
  }
 }
 need(prefix.back()==current.rows&&entries<=entry_budget&&q0<=current.rows);
 // Reserve every still-possible Q0 slot before accepting optional imports.
 need(current.rows-q0<=entry_budget-entries);
 const auto bank_for=[&](u32 row){const auto i=std::upper_bound(prefix.begin(),prefix.end(),u64(row))-prefix.begin()-1;
  need(i>=0&&std::size_t(i)<banks.size());return std::size_t(i);};
 in.clear();in.seekg(0);need(bool(in));const auto header=read_header(in,current);
 MergeResult result{};result.raw=header.records;result.saved_rows=header.contract.rows;
 result.full_cohort=header.contract.rows==current.rows&&header.contract.end==current.end;
 in.clear();in.seekg(0);need(bool(in));
 const auto consumed=read_proposals(in,current,[&](u64 row){return factors[std::size_t(row)];},[&](Proposal p){
  const auto bit=std::uint8_t(1u<<p.member);auto& mask=seen[std::size_t(p.row)];
  if(mask&bit){++result.duplicates;return;}mask|=bit;
  if(p.member&&entry_budget-entries<=current.rows-q0){++result.unknown;return;}
  need(entries<entry_budget);selected[std::size_t(p.row)]|=bit;
  ++additional[bank_for(p.row)];++entries;++result.added;
  if(!p.member){++q0;++result.added_q0;}
 });
 need(consumed==result.raw&&result.raw==result.added+result.duplicates+result.unknown);
 u64 capacities=0;
 for(std::size_t b=0;b<banks.size();++b){
  const auto& v=*banks[b].proposals;need(additional[b]<=entry_budget-old_size[b]);
  const u64 wanted=old_size[b]+additional[b];need(std::max<u64>(v.capacity(),wanted)<=entry_budget-capacities);
  capacities+=std::max<u64>(v.capacity(),wanted);
 }
 for(std::size_t b=0;b<banks.size();++b)banks[b].proposals->reserve(std::size_t(old_size[b]+additional[b]));
 capacities=0;for(const auto& b:banks){need(b.proposals->capacity()<=entry_budget-capacities);capacities+=b.proposals->capacity();}
 try{
  in.clear();in.seekg(0);need(bool(in));u64 appended=0;
  read_proposals(in,current,[&](u64 row){return factors[std::size_t(row)];},[&](Proposal p){
   const auto bit=std::uint8_t(1u<<p.member);auto& mask=selected[std::size_t(p.row)];if(!(mask&bit))return;
   const auto b=bank_for(p.row);auto& v=*banks[b].proposals;need(v.size()<old_size[b]+additional[b]);
   const Wide w{p.divisor,u32(u64(p.row)-prefix[b]),p.member};need(riecoin_r213::valid(w,banks[b].rows));
   v.push_back(w);mask&=std::uint8_t(~bit);++appended;
  });
  need(appended==result.added);
  for(std::size_t b=0;b<banks.size();++b)need(banks[b].proposals->size()==old_size[b]+additional[b]);
 }catch(...){for(std::size_t b=0;b<banks.size();++b)banks[b].proposals->resize(std::size_t(old_size[b]));throw;}
 return result;
}
}
