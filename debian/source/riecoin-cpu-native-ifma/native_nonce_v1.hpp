#pragma once
#include <array>
#include <cstdint>

// Shared pool/solo codec: explicit little endian, no unaligned pointer aliasing.
// Existing native fields use64 of the available96 offset/128 factor bits.
inline std::array<uint8_t,32> nativeNonceV1(uint16_t primorialNumber,
 uint64_t factor,uint64_t offset,uint16_t difficultyOffset){
 std::array<uint8_t,32> out{};
 const uint16_t reserved=static_cast<uint16_t>(2U+(uint32_t(difficultyOffset)<<5U));
 for(unsigned i=0;i<2;++i)out[i]=uint8_t(reserved>>(8*i));
 for(unsigned i=0;i<8;++i){out[2+i]=uint8_t(offset>>(8*i));out[14+i]=uint8_t(factor>>(8*i));}
 for(unsigned i=0;i<2;++i)out[30+i]=uint8_t(primorialNumber>>(8*i));
 return out;
}
