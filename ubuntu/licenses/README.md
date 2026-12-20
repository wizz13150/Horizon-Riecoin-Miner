# Third-party notices — Ubuntu

Components retain their own licenses. This folder does not relicense third-party code. Preserve corresponding source notices when redistributing the package.

| Components | Included license / notice location |
|---|---|
| GapMiner and CGBN | `GapMiner-LICENSE`, `CGBN-LICENSE`; corresponding source notices also remain in `source/` |
| rich (terminal dashboard of `cli/riecoin-gpu`, in its `vendor/`) | `rich-LICENSE.txt` (MIT) |
| Qt 6 | Ubuntu package notices; historical shared-source notices in `msys2/qt6-base/` |
| GCC runtime | Ubuntu package notices; historical shared-source notices in `msys2/gcc-libs/` |
| GMP | `gmp/` |
| MPFR | `msys2/mpfr/` |
| ICU | `msys2/icu/` |
| OpenSSL, curl, Jansson and networking libraries | Their named subdirectories in `msys2/` |
| Compression, font, image and text libraries | Their named subdirectories in `msys2/` |
| CPython, pyzmq, ZeroMQ and Protocol Buffers | Installed from Ubuntu packages; `/usr/share/doc/<package>/copyright` |
| NVIDIA CUDA redistributables | `NVIDIA-CUDA-EULA.txt` |

Qt, Python and other system dependencies are installed through Ubuntu's package manager, not bundled as Windows DLLs in the Ubuntu runtime. Their distribution notices are under `/usr/share/doc/<package>/copyright`; corresponding sources come from the distribution's source packages. Historical `msys2/` notices are retained from the shared source snapshot and do not describe the Ubuntu runtime installation. The miner/UI sources are not a claim that every third-party library's complete source tree is included.

NVRTC is bundled with its matching builtins. The NVIDIA driver and CUDA compiler are not bundled. Use `../docs/PREREQUISITES-UBUNTU.md` and `../docs/BUILD-UBUNTU.md` for runtime and build requirements. Shared cross-platform source files may mention Windows components; those references are not Ubuntu runtime dependencies.

This inventory is not a completed redistribution or source-compliance audit. Publication remains review-gated; test boundaries are in `../docs/NEXT-VALIDATION-NOTES.md`.
