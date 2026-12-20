#pragma once
#include <stdexcept>
namespace riecoin_r223_live_filter {
struct Policy {bool continuous_divisor_band;bool axis_reference;};
inline Policy policy(bool requested,bool live,bool range_derived,bool qualified,
                     bool imported_proofs,bool synthetic_resources){
  if(requested&&(!live||!range_derived||!qualified||imported_proofs||synthetic_resources))
    throw std::invalid_argument("R223 live continuous filter requires sealed actual live range, original N40 qualification and no imported/synthetic proofs");
  // The generator's primality oracle is not a compositeness certificate.
  // Every proposed divisor still needs exact ACTUAL-N40 division plus the
  // independent original reference. Unknown rows still execute original Euler.
  return {requested,qualified&&!requested};
}
}
