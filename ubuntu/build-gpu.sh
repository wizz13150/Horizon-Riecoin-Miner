#!/usr/bin/env bash
# Standalone build: no Qt, Windows installation, private account or local GPU needed.
set -euo pipefail
root="$(cd "$(dirname "$0")" && pwd)"
nvcc="${CUDACXX:-$(command -v nvcc || true)}"
if [ -z "$nvcc" ]; then
  printf 'CUDA nvcc not found. Set CUDACXX=/absolute/path/to/cuda/bin/nvcc.\n' >&2
  exit 1
fi
jobs=${BUILD_JOBS:-2}
BUILD_DIR="$root/build/native-cpu" bash "$root/source/riecoin-cpu-native-ifma/build-linux.sh"
mkdir -p "$root/app/native-cpu"
cp "$root/build/native-cpu/horizon-riecoin-cpu" "$root/app/native-cpu/"
cmake -S "$root/source/riecoin-network-backend-silver/src/network" -B "$root/build/network" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$root/build/network" --parallel "$jobs"
ctest --test-dir "$root/build/network" --output-on-failure
# RC9: the GPU engine is built from source/riecoin-gpu-a21bk (RC8 source kept in source/riecoin-gpu-rc8-r256) (the RC8 engine source stays in source/riecoin-silver-r346).
ps="$root/source/third_party/primesieve-src-v12.16"
cmake -S "$ps" -B "$root/build/primesieve" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_PRIMESIEVE=OFF -DBUILD_TESTS=OFF
cmake --build "$root/build/primesieve" --parallel "$jobs"
cmake -S "$root/source/riecoin-gpu-a21bk" -B "$root/build/gpu" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CUDA_COMPILER="$nvcc" -DCMAKE_CUDA_ARCHITECTURES="${CUDA_ARCHITECTURES:-86-real;86-virtual}" -DR322_BUILD_CUDA=ON -DR60_CONTINUOUS_LAB=ON -DR100_BANK_DEPENDENCIES_LAB=ON -DR101_PACKET_Q0_LAB=ON -DR103_OBSERVER_BOUNDARY_LAB=ON -DR61_NATIVE_ALL7_BASE=ON -DR62_ALL7_DEEP_LAB=ON -DR64_CYCLIC_ORDERED_LAB=OFF -DR104_PREFIX_CARRIER_LAB=OFF -DR347_WIDTH_LAB=ON -DM157_NATIVE_TRACE_CAPABLE=OFF -DM188_OPTIONAL_DEPTH1B_LAB=OFF -DR168_PRIMESIEVE_INCLUDE="$ps/include" -DR168_PRIMESIEVE_LIBRARY="$root/build/primesieve/libprimesieve.a"
cmake --build "$root/build/gpu" --target riecoin-r346 --parallel "$jobs"
mkdir -p "$root/cli/riecoin-gpu/bin"
g++ -std=c++17 -O3 -pthread "$root/source/data-tools/data_generator.cpp" -lgmp -lcrypto -o "$root/cli/riecoin-gpu/bin/data-generator"
cp "$root/build/network/bin/riecoin-network-backend" "$root/cli/riecoin-gpu/bin/"
cp "$root/build/gpu/riecoin-r346" "$root/cli/riecoin-gpu/bin/"
python3 "$root/tools/write-package-manifest.py"
python3 "$root/tools/write-native-cpu-manifest.py"
chmod +x "$root/cli/riecoin-gpu/riecoin-gpu"
"$root/cli/riecoin-gpu/riecoin-gpu" --self-test
