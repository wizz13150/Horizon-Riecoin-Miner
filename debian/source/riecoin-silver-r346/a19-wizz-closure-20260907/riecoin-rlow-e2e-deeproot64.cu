// Same 100M/64-macro exact GPU pipeline. Change only stateless CPU setup:
// identical ordered primes/roots, segmented odd sieve and affine root steps.
#define RIECOIN_RLOW_FAST_PRECOMPUTE
#include "riecoin-rlow-e2e-deepqueue64.cu"
