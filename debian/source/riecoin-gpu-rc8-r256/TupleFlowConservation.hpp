#pragma once
#include <cstdint>
namespace riecoin_tuple_flow {
// Distinct, actual outcomes. Quorum rejection does NOT fabricate a failed
// Euler verdict for an unknown member. Subtraction avoids u64 wraparound.
constexpr bool conserved(std::uint64_t entered,std::uint64_t rejected_by_test,
 std::uint64_t certified_quorum_rejected,std::uint64_t completed) noexcept {
 return rejected_by_test<=entered&&certified_quorum_rejected<=entered-rejected_by_test&&
   completed==entered-rejected_by_test-certified_quorum_rejected;
}
}
