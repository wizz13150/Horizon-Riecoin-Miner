// Minimal causal hotfix: keep the exact GMP verifier and durable result journal
// unchanged, but drain them on one bounded CPU worker so the CUDA launch loop
// no longer waits after each discovered exact constellation.
#define RIECOIN_RLOW_ASYNC_EXACT_VERIFY
#include "riecoin-rlow-e2e-narrow1152.cu"
