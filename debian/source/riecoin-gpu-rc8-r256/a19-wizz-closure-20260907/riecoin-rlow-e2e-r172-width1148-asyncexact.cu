// Exact composition of two independently validated operators:
//  1. admit complete <=1148-bit reservations to the existing 1152/TPI4 Q0;
//  2. drain unchanged GMP verification + durable journaling on one bounded CPU worker.
// Widths >=1149 retain the exact 1280/TPI8 fallback. No candidate filtering.
#define RIECOIN_RLOW_NARROW_MAX_INPUT_BITS 1148u
#define RIECOIN_RLOW_NARROW_LAZY_Q0
#define RIECOIN_RLOW_ASYNC_EXACT_VERIFY
#include "riecoin-rlow-e2e-deeproot64.cu"
