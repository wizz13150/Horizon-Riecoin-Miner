# Included only by a NEW private composite source. No installation or execution.
# The component is the exact already-qualified CUDA12.8 activity collector.
option(M157_NATIVE_TRACE_CAPABLE "Build the opt-in native CUDA activity adapter" OFF)
if(M157_NATIVE_TRACE_CAPABLE)
  if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "M157 trace adapter is scoped to the qualified Windows/MSVC host")
  endif()
  if(NOT CUDAToolkit_VERSION MATCHES "^12\\.8($|\\.)")
    message(FATAL_ERROR "M157 trace collector requires its qualified CUDA12.8 record ABI")
  endif()
  get_target_property(_m157_sources riecoin-r346 SOURCES)
  set(_m157_main_count 0)
  foreach(_m157_source IN LISTS _m157_sources)
    if(_m157_source STREQUAL "r346-source/r251_miner.cu")
      math(EXPR _m157_main_count "${_m157_main_count}+1")
    endif()
  endforeach()
  if(NOT _m157_main_count EQUAL 1)
    message(FATAL_ERROR "M157 requires exactly one actual r251 wrapper TU including r178")
  endif()
  # Restrict the rename to the actual main TU, not all CUDA arithmetic TUs.
  set_property(SOURCE r346-source/r251_miner.cu APPEND PROPERTY
    COMPILE_DEFINITIONS RIECOIN_M157_NATIVE_TRACE_ENTRY=1)
  target_sources(riecoin-r346 PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/M157NativeTrace/TraceMain.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/M157NativeTrace/NativeTrace.cpp")
  get_filename_component(_m157_cuda_root "${CUDAToolkit_BIN_DIR}/.." ABSOLUTE)
  # Only this C++ component needs CUPTI headers. Source-local quoted headers
  # resolve in their own directory. Do not invalidate every arithmetic CUDA
  # object's compile command merely to add diagnostic host sources.
  set_property(SOURCE "${CMAKE_CURRENT_LIST_DIR}/M157NativeTrace/NativeTrace.cpp"
    APPEND PROPERTY INCLUDE_DIRECTORIES
    "${_m157_cuda_root}/extras/CUPTI/include")
  find_library(M157_CUPTI_LIBRARY NAMES cupti PATHS
    "${_m157_cuda_root}/extras/CUPTI/lib64" REQUIRED NO_DEFAULT_PATH)
  target_link_libraries(riecoin-r346 PRIVATE "${M157_CUPTI_LIBRARY}" delayimp)
  # No eager CUPTI initialization when both trace-path variables are absent.
  target_link_options(riecoin-r346 PRIVATE "/DELAYLOAD:cupti64_2025.1.0.dll")
endif()
