// R201 closes the exact R200 consumer boundary exposed by the P109 gate.
// R200 correctly built and verified the compressed device-resident root table,
// while the inherited R194 private-macro sieve still indexed roots as a dense
// seven-word table. The only additional source dependency in this candidate is
// the compressed-root-aware private-macro consumer; the productive R194 engine
// and the canonical P114 representation remain otherwise unchanged.
#include "riecoin-rlow-e2e-r200-canonicalp114-min109-devicecompressed-width1148-asyncexact.cu"
