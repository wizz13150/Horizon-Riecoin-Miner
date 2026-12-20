#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")" && pwd)"
out="${BUILD_DIR:-$root/build-linux}"
compiler="${CXX:-clang++}"
mkdir -p "$out"
# Generic baseline plus isolated runtime-admitted IFMA. Presieve uses GMP here;
# no Windows assembly/ABI object is imported into the POSIX executable.
flags=(-std=c++17 -O3 -DNDEBUG -DHORIZON_DEBIAN_CLI_SCIENCE=1 -march=x86-64 -mtune=generic -U__SSE2__ -DHORIZON_EXTERNAL_IFMA -I"$root/third_party" -I"$root" -pthread -fno-pie)
objects=()
for name in main Stella StratumClient GBTClient Client API tools native_ifma_bridge; do
  "$compiler" "${flags[@]}" -DversionShort='"2507"' -DversionString='"Horizon-RC7-CPU"' -c "$root/$name.cpp" -o "$out/$name.o"
  objects+=("$out/$name.o")
done
for name in primetest primetest512; do
  "$compiler" -c "$root/ispc/$name.s" -o "$out/$name.o"
  objects+=("$out/$name.o")
done
"$compiler" "${flags[@]}" -c "$root/ispc/fermat.cpp" -o "$out/fermat.o"
"$compiler" -no-pie -pthread "${objects[@]}" "$out/fermat.o" -lcurl -lgmpxx -lgmp -o "$out/horizon-riecoin-cpu"
printf '🟩 END RC7 CPU LINUX BUILD\n'
