// R194/C5: remove prime/root construction from the productive job boundary.
// The immutable SHA-verified prime/inverse cache is loaded once per process;
// exact roots are constructed directly into their final device-resident table.
// R172 arithmetic, complete <=1148-bit routing and async exact verification
// remain unchanged.  This wrapper is isolated and is not a Silver mutation.
#include <gmp.h>
#include "riecoin-cuda-prp1152.cuh"

#define RIECOIN_RLOW_FAST_PRECOMPUTE
#define RIECOIN_RLOW_PRIME_ROOT_CACHE
#define RIECOIN_RLOW_DEVICE_ROOTS

// Preserve the CPU implementation as an exact oracle while selecting the
// device-resident producer at the queued engine boundary.
#define roots_for cpu_roots_for
#include "riecoin_prime_root_cache.hpp"
#undef roots_for
#undef small
#include "riecoin_gpu_root_builder.cuh"

#define RIECOIN_RLOW_NARROW_MAX_INPUT_BITS 1148u
#define RIECOIN_RLOW_NARROW_LAZY_Q0
#define RIECOIN_RLOW_ASYNC_EXACT_VERIFY
#include "riecoin-rlow-e2e-deeproot64.cu"
