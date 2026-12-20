# Ubuntu 24.04 source build

```sh
sudo apt-get update
sudo apt-get install build-essential clang cmake ninja-build python3 python3-zmq python3-protobuf qt6-base-dev libsqlite3-dev libboost-json1.83-dev libgmp-dev libmpfr-dev libssl-dev libcurl4-openssl-dev libjansson-dev
```

Install CUDA toolkit 12.8 using NVIDIA's distribution-specific instructions. Confirm `nvcc --version`. Set `CUDACXX` to the installed compiler path instead of relying on a particular shell's PATH. Do not mix Debian and Ubuntu repository packages. On WSL, use toolkit-only packages; the Windows NVIDIA driver supplies GPU access.

```sh
export CUDACXX=/usr/local/cuda-12.8/bin/nvcc
BUILD_JOBS=2 bash build.sh
```

The component commands used by `build.sh` were run on Ubuntu 24.04. The script emits binaries into this snapshot, then regenerates the exact native payload pins before building the GUI. Changing a pinned executable without regenerating and rebuilding the UI correctly makes the UI reject it. This is intentional, not a missing DLL.

The runtime target is x86-64 generic for host code, CUDA 8.6 with PTX for GPU code. Availability on another GPU is not proof of correctness/performance on that GPU. Run preflight and real finite mining tests after compiling.

Historical revision names in `source/riecoin-silver-r346` compose the live engine. They are not safe to delete as unused code.
