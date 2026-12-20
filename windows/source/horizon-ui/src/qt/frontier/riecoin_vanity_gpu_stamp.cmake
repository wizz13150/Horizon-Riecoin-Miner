# Build metadata only; the CUDA compiler must already have succeeded.
if(NOT EXISTS "${IMAGE}" OR NOT EXISTS "${SOURCE}/riecoin_vanity_gpu_kernel.cu")
  message(FATAL_ERROR "Missing CUDA image or sources")
endif()
file(SHA256 "${IMAGE}" image_sha)
file(SHA256 "${SOURCE}/riecoin_vanity_gpu_kernel.cu" kernel_sha)
file(SHA256 "${SOURCE}/riecoin_vanity_gpu_math.h" math_sha)
file(WRITE "${IMAGE}.manifest" "${image_sha}\n${kernel_sha}\n${math_sha}\n")
