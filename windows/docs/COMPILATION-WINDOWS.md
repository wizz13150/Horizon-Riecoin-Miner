# Building the Windows components

Sources are in `source/`, readable runtime controllers in `app/`, and the build entry point is `BUILD-WINDOWS.ps1`. Build outputs remain separate from packaged executables. No build command starts mining.

Running Horizon requires neither a compiler, installed Python nor CUDA Toolkit. Building requires development tools. A compatible NVIDIA driver is needed for GPU mining and is not bundled.

## UI, launcher and Riecoin CPU

Install MSYS2 and use its **UCRT64** environment. In the UCRT64 terminal:

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-clang mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-sqlite3 mingw-w64-ucrt-x86_64-gmp mingw-w64-ucrt-x86_64-curl m4 sed
```

From PowerShell in the package root:

```powershell
.\BUILD-WINDOWS.ps1 -Component launcher -MsysRoot C:\msys64
.\BUILD-WINDOWS.ps1 -Component ui -MsysRoot C:\msys64
.\BUILD-WINDOWS.ps1 -Component riecoin-cpu -MsysRoot C:\msys64
.\BUILD-WINDOWS.ps1 -Component riecoin-network -MsysRoot C:\msys64
```

Set `-MsysRoot` to your installation directory; no personal development path is assumed. Outputs stay in `build/<component>/`. Riecoin CPU uses one native engine in the GUI and CLI: rieMiner 2507-derived sources with Horizon's IFMA52 and worker/sieve extensions. Its network clients are part of the same executable. Runtime CPU/OS checks admit ISA operators; the generic GMP path remains available.

The build generates every Windows assembly object from the distributed sources, including the Win64 register-preservation boundary. It imports no historical object or old R167 executor. The small IFMA header closure retained under the historical source directory is an arithmetic dependency, not a second mineur. `riecoin-network` builds only Silver's GPU pool backend. Do not replace identity-checked runtime components without rebinding and validating their controllers.

## CUDA GPU components

Install Visual Studio 2022 Build Tools with x64 C++ tools, CMake/Ninja and CUDA Toolkit **12.8**, the tested toolchain. Other versions require their own qualification; this guide does not guarantee every future compiler/driver combination.

Open PowerShell from **x64 Native Tools Command Prompt for VS 2022**, then:

```powershell
.\BUILD-WINDOWS.ps1 -Component riecoin-gpu -CudaCompiler "$env:CUDA_PATH\bin\nvcc.exe"
```

This builds the RC9 engine shipped in the package, from `source/riecoin-gpu-a21bk`, with the options of the shipped
binary: primesieve 12.16 is built first from `source/third_party/primesieve-src-v12.16` (static, MSVC), GMP comes from
`source/third_party/gmp` (`-GmpRoot` selects a compatible alternative), static MSVC runtime, compute capability 8.6
(`-CudaArchitectures`, default `86`). Do not use MinGW as NVCC's Windows host compiler.

The result is `build\riecoin-gpu\riecoin-r346.exe`. The packaged engine is not replaced: the interface pins its SHA-256,
so a rebuilt engine must be registered in the package manifests before the interface will start it.
A rebuild is not promised to be bit-identical to the packaged binary (compiler timestamps and the primesieve build differ).

The CUDA engine requires NVIDIA capability 8.6 or newer.

`-Component riecoin-gpu-rc7` builds the earlier RC7 engine from `source/riecoin-silver-r346` (`riecoin-r346` and
`r346-owner`), kept for reference.

## Provenance and regression tests

`source/SOURCE-INTEGRITY.json` records current source hashes. `r346-source-map.json` and `r322-source-map.json` identify historical layers; the current manifest includes later portability fixes. Older revision names can remain active dependencies. No blockchain or large generated table is needed in the source archive.

The CPU build corrects two AVX2 constant references to use RIP-relative addressing instead of absolute 32-bit displacements. The constant and arithmetic operation are unchanged. The included regression compares 160 AVX2/GMP verdicts across 192–1120 bits. Live CPU mining and other instruction paths require separate checks before promotion.

See [DEVELOPER-RIECOIN.md](DEVELOPER-RIECOIN.md) for ownership contracts and the generated code map.
