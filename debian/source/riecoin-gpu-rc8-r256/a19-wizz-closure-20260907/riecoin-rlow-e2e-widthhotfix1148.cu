// Temporary physical-routing hotfix: preserve the exact Silver pipeline and
// candidate support, but admit complete reservations through 1148 bits to the
// existing 1152/TPI4 lazy-Q0 executor. Widths 1149+ retain the exact
// 1280/TPI8 fallback. This is not the long-term arbitrary-width architecture.
#define RIECOIN_RLOW_NARROW_MAX_INPUT_BITS 1148u
#define RIECOIN_RLOW_NARROW_LAZY_Q0
#include "riecoin-rlow-e2e-deeproot64.cu"
