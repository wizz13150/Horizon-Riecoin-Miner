#pragma once
#include <cstdint>
namespace riecoin_r225 {
// Conservative bound for B+P*relative where 0<=relative<=last_factor. A caller
// using an anchored nonnegative factor only makes this bound larger. Every
// omitted original limb is ALSO checked zero by the GPU publisher, so this
// host bound never substitutes for the actual-N40 qualification comparison.
inline unsigned reference_words_bound(const std::uint32_t* B,const std::uint32_t* P,
 std::uint64_t last_factor){
 if(!B||!P)return 40;
 const auto lo=std::uint32_t(last_factor),hi=std::uint32_t(last_factor>>32);
 std::uint32_t out[40]{};std::uint64_t carry=0;
 for(unsigned i=0;i<40;++i){const std::uint64_t v=std::uint64_t(P[i])*lo+B[i]+carry;out[i]=std::uint32_t(v);carry=v>>32;}
 bool overflow=carry||(hi&&P[39]);carry=0;
 if(hi)for(unsigned i=1;i<40;++i){const std::uint64_t v=std::uint64_t(P[i-1])*hi+out[i]+carry;out[i]=std::uint32_t(v);carry=v>>32;}
 if(overflow||carry)return 40;
 unsigned words=40;while(words>1&&!out[words-1])--words;return words;
}
}
