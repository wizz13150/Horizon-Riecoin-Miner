# Third-party runtime notices

Horizon contains components with separate licenses. The presence of this folder does not relicense third-party code. Preserve these notices when redistributing the package.

| Components | Included license / notice location |
|---|---|
| GapMiner and CGBN | `GapMiner-LICENSE`, `CGBN-LICENSE`; corresponding source notices also remain in `source/` |
| Qt 6 and its bundled third-party components | `msys2/qt6-base/` |
| GCC runtime and Windows threading library | `msys2/gcc-libs/`, `msys2/libwinpthread/` |
| GMP | `gmp/` |
| MPFR | `msys2/mpfr/` |
| ICU | `msys2/icu/` |
| OpenSSL, curl, Jansson and networking libraries | Their named subdirectories in `msys2/` |
| Compression, font, image and text libraries | Their named subdirectories in `msys2/` |
| CPython | `../app/python/LICENSE.txt` |
| pyzmq and bundled ZeroMQ/libsodium | `../app/python-libs/pyzmq-27.2.0.dist-info/licenses/` |
| rich (terminal dashboard of `cli/riecoin-gpu`, in its `vendor/`) | `rich-LICENSE.txt` (MIT) |
| Protocol Buffers | `../app/python-libs/protobuf-7.36.1.dist-info/LICENSE` |
| NVIDIA CUDA redistributables | `NVIDIA-CUDA-EULA.txt` |

Qt and other shared runtime libraries are distributed as replaceable DLLs, not folded into the Horizon executable. Build instructions identify external dependencies; the miner/UI sources in this package are not a claim that every third-party library's complete source tree is included.

The NVIDIA display driver is not bundled. Microsoft Visual C++ runtime DLLs remain Microsoft components; use the official installer described in `docs/PREREQUISITES.md` when repair is required.

This candidate's final redistribution/source-compliance audit is still open. Do not describe it as publicly release-qualified until that audit and the remaining checks in `docs/VALIDATION.md` are closed.
