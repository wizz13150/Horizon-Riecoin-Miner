#pragma once
#include <cstdint>
// Every hit, not just the first: a sparse admission prime can be smaller
// than a complete factor reservation even when larger than the dense cutoff.
template<class Emit> bool nativeRootProgression(std::uint64_t root,
    std::uint64_t prime,std::uint64_t limit,Emit emit) {
  if(!prime || root>=prime)return false;
  for(auto hit=root;hit<limit;) {
    if(!emit(hit))return false;
    if(prime>=limit-hit)break;
    hit+=prime;
  }
  return true;
}
