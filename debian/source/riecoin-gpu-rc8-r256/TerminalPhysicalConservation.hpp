#pragma once
#include <cstdint>
namespace m157_device_tail {
// Used by EVERY terminal consumer, including the original Collector/Rail.
// With zero skips/quorum this is exactly the former full-work relation.
inline bool physical_conservation(std::uint64_t entered,std::uint64_t drained,
 const std::uint64_t physical[6],const std::uint64_t certified_skip[6],
 std::uint64_t quorum_rows){
 if(drained>entered||physical[0]>entered||certified_skip[0]!=entered-physical[0])return false;
 for(unsigned i=1;i<6;++i){
  if(physical[i]>drained)return false;
  const auto absent=drained-physical[i];
  if(certified_skip[i]>absent||quorum_rows!=absent-certified_skip[i])return false;
 }
 return true;
}
} // namespace m157_device_tail
