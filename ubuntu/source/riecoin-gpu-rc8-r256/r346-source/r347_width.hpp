#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cuda_runtime.h>
// R347 laboratory gate. Existing production binaries and the 38-limb route
// remain unchanged. A full-reservation bound selects each arithmetic ABI.
namespace r347 {
inline bool enabled=false;
inline bool dense_wide=false;
inline bool members_wide=false;
// Claude : ASTRA_CLAUDE_TEST_WORDS=auto|c38|c40 choisit les noyaux a largeur exacte (claude38, claude40), valables
// jusqu a 32N-4 bits. La borne admise par le moteur suit.
inline unsigned claude_ceiling(){const char* e=std::getenv("ASTRA_CLAUDE_TEST_WORDS");if(!e)return 0u;
 if(!std::strcmp(e,"auto")||!std::strcmp(e,"c40"))return 1276u;if(!std::strcmp(e,"c38"))return 1212u;return 0u;}
inline unsigned maximum_bits(){const unsigned c=claude_ceiling(),k=enabled?1248u:1184u;return c>k?c:k;}
// Claude, 10 decembre : interrupteur de preuve. Fait passer par le test 40 mots des nombres que le test 38 mots
// sait aussi traiter, pour comparer les compteurs des deux sur une plage fixe. Jamais pose par le lanceur.
inline bool forced(){const char* e=std::getenv("ASTRA_CLAUDE_FORCE_WIDE40");return e&&e[0]=='1'&&!e[1];}
}
#ifdef RIECOIN_R347_WIDTH_LAB
extern "C" cudaError_t riecoin_r347_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_r347_launch_oracle(const void*,std::uint8_t*,
    std::uint32_t*,std::uint32_t,cudaStream_t);
#endif
