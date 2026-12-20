// Keep the exact 100M sieve and every candidate. Aggregate 64 disjoint macros
// before the unchanged Q0 PRP to compensate for the lower survivor density.
// Segment capacity/overflow guards are unchanged; all extra memory/setup/cold
// verification is charged to E2E. This does not alter the residue geometry.
#define RIECOIN_RLOW_QUEUE_MACROS 64u
#define RIECOIN_RLOW_DEFAULT_PRIME_LIMIT 100000000u
#define RIECOIN_RLOW_BATCH_PRODUCER
#define RIECOIN_RLOW_Q1_TAIL_QUEUE
#define RIECOIN_RLOW_Q1_INPUT_BATCH
#define RIECOIN_RLOW_LAZY_BASE2_Q0
#define RIECOIN_RLOW_SPARSE_EVENT_SIEVE
#include "riecoin-rlow-e2e-queued.cu"
