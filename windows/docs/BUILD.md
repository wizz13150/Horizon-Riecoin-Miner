# Rebuilding Riecoin GPU on Debian

Builds are independent of Qt, the GUI, other miners and any personal account. The shipped binaries are built in Debian 12 (GCC12 / glibc2.36 baseline); runtime compatibility is also tested in a fresh Debian13 userland.

## Install development dependencies

```sh
bash setup-debian.sh build
```

The script uses Debian12's Boost.JSON1.81 development package or Debian13's default Boost.JSON development package. It does not install a driver or add NVIDIA repositories. Boost.JSON links statically, eliminating a version-specific Boost shared-library requirement at runtime. GMP and OpenSSL remain distro-managed runtime libraries.

Install CUDA12.8 toolkit using [NVIDIA's Debian instructions](https://docs.nvidia.com/cuda/archive/12.8.0/cuda-installation-guide-linux/index.html). Never mix an Ubuntu repository into Debian. Under WSL, install a toolkit only; the GPU driver belongs to Windows.

## Clean build and test

```sh
export CUDACXX=/usr/local/cuda-12.8/bin/nvcc
"$CUDACXX" --version
BUILD_JOBS=2 bash build-gpu.sh
python3 -m unittest discover -s tests -v
python3 tests/check_terminal.py
```

A fresh extraction has no build directory or build-machine paths. The script creates local build directories, runs backend fixtures and host-side GPU-boundary tests, stages the three binaries, records their SHA256 values and runs backend self-tests again. It can run on a compiler-only machine without a GPU; that does not qualify GPU execution.

Default code generation is native SM86 plus compute86 PTX for forward JIT. `CUDA_ARCHITECTURES` may override this for supported devices. A newer compiler, architecture selection or source change creates a new build requiring its own live test. Compilation success alone does not qualify another card.

Build targets:

1. `source/riecoin-network-backend-silver/src/network`: network/proof backend.
2. `source/riecoin-silver-r346`: GPU stage and three host tests.
3. `source/data-tools/data_generator.cpp`: deterministic table generator.

On a supported NVIDIA GPU, also run the dedicated canonical bridge test (no pool/account needed):

```sh
cmake --build build/gpu --target r346-canonical-gpu-test
./build/gpu/r346-canonical-gpu-test
```

It checks P107 through P114 on the GPU and confirms rejection of a corrupted multiplier. It is deliberately not part of the compiler-only default test suite.

After rebuilding, run `--self-test`, `--list-devices`, `--check`, and a finite live mining test. Review errors, accepted shares and graceful shutdown. Build output is excluded from downloadable archives.

The CUDA static runtime is linked into the stage, but the real NVIDIA driver (`libcuda.so.1`) must be supplied by the system. Do not substitute toolkit stub libraries at runtime.
