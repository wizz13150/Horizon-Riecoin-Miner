#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")" && pwd)"
jobs=${BUILD_JOBS:-2}
nvcc=${CUDACXX:-$(command -v nvcc || true)}
test -n "$nvcc" || { echo 'Set CUDACXX to your CUDA 12.8 nvcc compiler.' >&2; exit 1; }
arch=${CUDA_ARCHITECTURES:-86-real;86-virtual}
build="$root/build-linux"
mkdir -p "$build"
for engine in gpu; do
  source=riecoin-network-backend-silver
  cmake -S "$root/source/$source/src/network" -B "$build/network-$engine" -G Ninja -DCMAKE_BUILD_TYPE=Release
  cmake --build "$build/network-$engine" --parallel "$jobs"
  ctest --test-dir "$build/network-$engine" --output-on-failure
  cp "$build/network-$engine/bin/riecoin-network-backend" "$root/cli/riecoin-$engine/bin/"
done
cmake -S "$root/source/riecoin-silver-r346" -B "$build/riecoin-gpu" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CUDA_COMPILER="$nvcc" -DCMAKE_CUDA_ARCHITECTURES="$arch"
cmake --build "$build/riecoin-gpu" --parallel "$jobs"
ctest --test-dir "$build/riecoin-gpu" --output-on-failure
cp "$build/riecoin-gpu/riecoin-r346" "$root/cli/riecoin-gpu/bin/"
BUILD_DIR="$build/native-cpu" bash "$root/source/riecoin-cpu-native-ifma/build-linux.sh"
mkdir -p "$root/app/native-cpu"
cp "$build/native-cpu/horizon-riecoin-cpu" "$root/app/native-cpu/"
g++ -std=c++17 -O3 -pthread "$root/source/data-tools/data_generator.cpp" -lgmp -lcrypto -o "$root/cli/riecoin-gpu/bin/data-generator"
python3 "$root/tools/write-linux-manifests.py"
python3 "$root/tools/pin-linux-payloads.py" "$root"
cmake -S "$root/source/horizon-ui/src/qt/frontier" -B "$build/ui" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$build/ui" --target horizon-riecoin --parallel "$jobs"
cp "$build/ui/bin/GapMiner-Horizon" "$root/app/"
echo 'Build complete. Run runtime preflight and finite live qualification.'
