# Rebuilding the RC8 Debian CPU/GPU CLIs

Use the standalone source path, not the inherited GUI/other-coin build.sh. Qt and the sibling Windows/Ubuntu application are not prerequisites for these CLIs.

## Dependencies and rebuild

```sh
bash setup-debian.sh build
export CUDACXX=/usr/local/cuda-12.8/bin/nvcc
BUILD_JOBS=2 bash build-gpu.sh
python3 -m unittest discover -s tests -v
python3 tests/check_terminal.py
```

The helper supports Debian12/13 package installation, but this is not proof that the shipped binaries run on both versions. CUDA12.8 is a separate toolkit prerequisite for rebuilding the GPU stage; no driver is installed by this helper. Use NVIDIA's Debian toolkit instructions, never an Ubuntu repository. Under WSL the GPU driver belongs to Windows.

build-gpu.sh also rebuilds CPU, refreshes package manifests, builds the network backend/GPU stage/data generator and runs closed host/backend tests. Compiler-only tests do not execute a live miner or qualify GPU throughput. BUILD_JOBS limits parallel build processes, not mining threads.

CPU-only source compilation:
```sh
CXX=g++ BUILD_DIR="$PWD/build/native-cpu" bash source/riecoin-cpu-native-ifma/build-linux.sh
```
A manually replaced executable requires its package manifest to be regenerated before integrity checks can pass. The matching Bronze IFMA header is a source dependency. The Debian science macro must remain enabled in build-linux.sh and the GPU backend CMake target.

## Runtime link contract

The corrected CPU ELF requires libcurl.so.4, GMP/GMPXX and the C++ runtime. The corrected GPU backend links Boost.JSON statically and requires libcrypto.so.3, GMP and the C++ runtime. Its CMake target requests static Boost libraries. Inspect the final package's dependency qualification; a historical Debian13 fixture run does not certify the new corrected build.

The CUDA stage needs a real libcuda.so.1 from the system driver. Never substitute toolkit stub libraries at runtime. The binaries' actual loader dependencies and target driver remain required even when host fixtures pass.

Default GPU generation is SM86 plus compute86 PTX; CUDA_ARCHITECTURES can select a supported rebuild target. A changed compiler/architecture/profile creates a new binary requiring its own qualification.

## Optional actual-device test

The host-only default suite does not run this GPU test:
```sh
cmake --build build/gpu --target r346-canonical-gpu-test
./build/gpu/r346-canonical-gpu-test
```

Run it only when intentionally qualifying a supported GPU. It verifies P107..P114 and rejects a corrupted multiplier; it does not establish pool yield. Keep live pool and wallet-solo outcomes separate, with exact binary/profile/driver identities and graceful-drain results.
