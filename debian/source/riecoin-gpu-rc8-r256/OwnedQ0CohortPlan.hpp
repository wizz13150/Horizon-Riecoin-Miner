#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
namespace riecoin_cohort {
constexpr std::uint32_t max_packets=4;
inline std::uint32_t group_size(std::uint64_t begin,std::uint64_t end,
    std::uint64_t span,std::uint32_t credits,bool first) {
  if(!span || begin>=end || (end-begin)%span || !credits || credits>64)
    throw std::runtime_error("R68 incomplete/invalid owned domain");
  return first?1u:static_cast<std::uint32_t>(std::min<std::uint64_t>(
      std::min(credits,max_packets),(end-begin)/span));
}
struct Plan {
  std::array<std::uint32_t,max_packets+1> offsets{};
  std::array<std::uint64_t,max_packets> identities{};
  std::uint64_t begin{},end{},span{};
  std::uint32_t capacity{},size{};
  Plan(std::uint64_t b,std::uint64_t e,std::uint64_t s,std::uint32_t c)
      :begin(b),end(e),span(s),capacity(c) {
    if(!span || begin>=end || (end-begin)%span || !capacity ||
        capacity>UINT32_MAX/max_packets)throw std::runtime_error("R68 bad plan");
  }
  void append(std::uint64_t identity,std::uint64_t origin,std::uint32_t count) {
    if(size==max_packets || std::uint64_t(size)>=(end-begin)/span ||
        count>capacity || origin!=begin+std::uint64_t(size)*span)
      throw std::runtime_error("R68 nonprefix/overflow packet");
    for(unsigned i=0;i<size;++i)if(identities[i]==identity)
      throw std::runtime_error("R68 duplicate packet credit");
    identities[size]=identity;offsets[size+1]=offsets[size]+count;++size;
  }
  std::uint32_t total()const{return offsets[size];}
};
}
