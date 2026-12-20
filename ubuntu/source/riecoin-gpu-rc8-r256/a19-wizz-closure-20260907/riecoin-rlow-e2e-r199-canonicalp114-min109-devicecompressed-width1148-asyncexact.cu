// R199 reconnects the complete device-resident consumer that the staged R197
// closure lacked.  One immutable P114 suffix serves P109..P114; 0..5 direct
// prefix inverses and one uint64 quotient are fused into compressed roots.
// Every effective requested-P inverse and every root is checked on-device
// before the sieve can observe the table.  R194 Q0/width/async semantics stay.
#define RIECOIN_RLOW_PRIME_ROOT_CACHE_CANONICAL_FIRST 114u
#define RIECOIN_RLOW_PRIME_ROOT_CACHE_CANONICAL_MIN_FIRST 109u
#define RIECOIN_RLOW_CANONICAL_DEVICE_TRANSFORM
#define RIECOIN_RLOW_COMPRESSED_ROOTS
#include "riecoin-rlow-e2e-r194-residentroots-width1148-asyncexact.cu"
