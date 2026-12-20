cmake_minimum_required(VERSION 3.24)
# CMake's generated CUDA compiler file requires slash-normalized Windows paths.
# Accept an explicitly supplied nvcc.exe path containing spaces/backslashes.
if(DEFINED CMAKE_CUDA_COMPILER)
  file(TO_CMAKE_PATH "${CMAKE_CUDA_COMPILER}" normalized_nvcc)
  set(CMAKE_CUDA_COMPILER "${normalized_nvcc}" CACHE FILEPATH "CUDA compiler" FORCE)
endif()
# Never use the build machine's device ordinal or UUID as a source default.
# Native SASS plus forward-JIT PTX reproduces the qualified 8.6 minimum.
if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
  set(CMAKE_CUDA_ARCHITECTURES "86-real;86-virtual" CACHE STRING "CUDA architectures")
endif()
project(RiecoinSilverR346 LANGUAGES CXX)
include(CTest)
option(R322_BUILD_CUDA "Build the R322 GPU engine" ON)
set(GMP_ROOT "" CACHE PATH "GMP prefix: include/gmp.h and lib/gmp.lib (Windows) or libgmp")
if(WIN32 AND NOT GMP_ROOT)
  set(GMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/windows-deps")
endif()
find_path(GMP_INCLUDE_DIR gmp.h HINTS "${GMP_ROOT}/include" REQUIRED)
find_library(GMP_LIBRARY NAMES gmp libgmp HINTS "${GMP_ROOT}/lib" REQUIRED)
add_library(r322_gmp INTERFACE)
target_include_directories(r322_gmp INTERFACE "${GMP_INCLUDE_DIR}")
target_link_libraries(r322_gmp INTERFACE "${GMP_LIBRARY}")
add_executable(r322-bounds-test r322-bounds-test.cpp)
target_compile_features(r322-bounds-test PRIVATE cxx_std_17)
target_link_libraries(r322-bounds-test PRIVATE r322_gmp)
add_test(NAME r322-bounds COMMAND r322-bounds-test)
add_executable(r322-direct-basis-test r322-direct-basis-test.cpp)
target_compile_features(r322-direct-basis-test PRIVATE cxx_std_17)
target_include_directories(r322-direct-basis-test PRIVATE r312-extra r184-deps)
target_link_libraries(r322-direct-basis-test PRIVATE r322_gmp)
if(WIN32)
  target_link_libraries(r322-direct-basis-test PRIVATE bcrypt)
else()
  find_package(OpenSSL REQUIRED COMPONENTS Crypto)
  target_link_libraries(r322-direct-basis-test PRIVATE OpenSSL::Crypto)
endif()
add_test(NAME r322-direct-basis COMMAND r322-direct-basis-test)
if(WIN32 AND EXISTS "${GMP_ROOT}/bin/libgmp-10.dll")
  add_custom_command(TARGET r322-bounds-test POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${GMP_ROOT}/bin/libgmp-10.dll" "$<TARGET_FILE_DIR:r322-bounds-test>")
endif()
if(NOT R322_BUILD_CUDA)
  return()
endif()
enable_language(CUDA)
find_package(CUDAToolkit REQUIRED)
find_package(Threads REQUIRED)
# Exclude the Windows-specific GMP ABI header from the inherited include tree.
# The dependency selected above is authoritative on each target OS.
file(GLOB inherited_headers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/r178-deps/*")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/r178-headers")
foreach(header IN LISTS inherited_headers)
  get_filename_component(name "${header}" NAME)
  if(NOT IS_DIRECTORY "${header}" AND NOT name STREQUAL "gmp.h")
    configure_file("${header}" "${CMAKE_CURRENT_BINARY_DIR}/r178-headers/${name}" COPYONLY)
  endif()
endforeach()
add_executable(riecoin-r346
  A20Worker.cu
  r346-source/r251_miner.cu r346-source/r259_executor.cpp
  r289-sos.cu r294-sos.cu r297-sos.cu claude36/claude36-kernel.cu
  claude38/claude38-kernel.cu claude40/claude40-kernel.cu claude20/claude20-kernel.cu claude22/claude22-kernel.cu claude24/claude24-kernel.cu claude26/claude26-kernel.cu claude28/claude28-kernel.cu claude30/claude30-kernel.cu claude32/claude32-kernel.cu claude34/claude34-kernel.cu)
# Claude, 10 decembre : limite de registres par fil pour les noyaux de test a largeur exacte (vide = choix du compilateur).
# Mesure de carte : avec le choix par defaut la 3090 ne loge que 2 blocs de 128 fils par processeur de flux.
set(CLAUDE_TEST_MAXRREG "" CACHE STRING "Register limit per thread for the Claude test kernels")
if(CLAUDE_TEST_MAXRREG)
  set_source_files_properties(claude36/claude36-kernel.cu claude38/claude38-kernel.cu claude40/claude40-kernel.cu
    PROPERTIES COMPILE_OPTIONS "-maxrregcount=${CLAUDE_TEST_MAXRREG}")
endif()
option(R60_CONTINUOUS_LAB "Private closed-session independently owned producer packets" OFF)
if(R60_CONTINUOUS_LAB)
  target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_R60_CONTINUOUS=1 RIECOIN_R96_SUBMITTED_PACKET=1)
endif()
option(R100_BANK_DEPENDENCIES_LAB "Private mature-HIT GPU bank dependencies" OFF)
if(R100_BANK_DEPENDENCIES_LAB)
  if(NOT R60_CONTINUOUS_LAB)
    message(FATAL_ERROR "R100 requires the closed continuous lab")
  endif()
  target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_R100_BANK_DEPENDENCIES=1)
endif()
option(R101_PACKET_Q0_LAB "Private packet-owned eager native Q0 submission" OFF)
if(R101_PACKET_Q0_LAB)
  if(NOT R60_CONTINUOUS_LAB OR NOT R100_BANK_DEPENDENCIES_LAB)
    message(FATAL_ERROR "R101 requires the owned continuous pipeline and reviewed bank dependencies")
  endif()
  target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_R101_PACKET_Q0=1)
endif()
option(R61_NATIVE_ALL7_BASE "Private full-seven 1B base sieve plus native mandatory extra admission" ON)
option(R103_OBSERVER_BOUNDARY_LAB "Private separately fenced host observers with explicit header binding" OFF)
if(R103_OBSERVER_BOUNDARY_LAB)
  if(NOT R101_PACKET_Q0_LAB)
    message(FATAL_ERROR "R103 requires the owned R101 packet route")
  endif()
  target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_R103_OBSERVERS=1)
endif()
if(R61_NATIVE_ALL7_BASE)
  target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_R61_NATIVE_ALL7_BASE=1)
endif()
option(R62_ALL7_DEEP_LAB "Private all-seven native1B..8B with compact affine carrier" ON)
if(R62_ALL7_DEEP_LAB)
  if(NOT R61_NATIVE_ALL7_BASE)
    message(FATAL_ERROR "R62 requires full-seven base conditioning")
  endif()
  target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_R62_ALL7_DEEP=1)
endif()
option(R64_CYCLIC_ORDERED_LAB "Private exact cyclic ordering of native deep prime events" OFF)
if(R64_CYCLIC_ORDERED_LAB)
  if(NOT R62_ALL7_DEEP_LAB)
    message(FATAL_ERROR "R64 requires the exact native all-seven deep calendar")
  endif()
  target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_R64_CYCLIC_ORDERED=1)
endif()
option(R347_WIDTH_LAB "Compile opt-in closed-session dynamic40 limb route" OFF)
option(R104_PREFIX_CARRIER_LAB "Private guarded prefix carrier, same-image host-selected kernel entries" OFF)
if(R104_PREFIX_CARRIER_LAB)
  if(NOT R64_CYCLIC_ORDERED_LAB)
    message(FATAL_ERROR "R104 requires the exact source-bound R64 cyclic route")
  endif()
  # Bind the cold whole-cell licence and its ACTUAL included representations.
  # A free-standing preprocessor definition alone is not this source binding.
  foreach(_r104_pin
      "CyclicAffinePrimeCarrier.hpp|522B8285C4B17A628E68D993F15EF8CA79803B26E92309DE25E88E2BDB08F6CA"
      "OrderedCyclicAffinePrimeCarrier.hpp|B7C1E7A6326A7047E968F4AF5FDD490EF06C4C5DBC54AD001AB371D150B39750"
      "PrefixCyclicAffinePrimeCarrier.hpp|77F9E813CB8B74E4215AE9EA2E95487F1A80BF03D7D42FF6BE72CC1D32AA0676"
      "cyclic-rotation-table-proof.receipt.json|9676372476D02EC420939FB957B233808E0C283F7E9DCC23F98CA743B2E3B9E4")
    string(REPLACE "|" ";" _r104_fields "${_r104_pin}")
    list(GET _r104_fields 0 _r104_file)
    list(GET _r104_fields 1 _r104_expected)
    file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/${_r104_file}" _r104_actual)
    string(TOUPPER "${_r104_actual}" _r104_actual)
    if(NOT _r104_actual STREQUAL _r104_expected)
      message(FATAL_ERROR "R104 source/table licence mismatch: ${_r104_file}")
    endif()
  endforeach()
  target_compile_definitions(riecoin-r346 PRIVATE
    RIECOIN_R104_CARRIER_PREFIX=1 M101_R64_SOURCE_TABLE_LICENSE_96763724=1)
endif()
if(R347_WIDTH_LAB)
  target_sources(riecoin-r346 PRIVATE r347-width/width-kernel.cu)
  target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_R347_WIDTH_LAB=1)
endif()
option(M188_OPTIONAL_DEPTH1B_LAB "Private offline optional-depth-only 1B experiment" OFF)
if(M188_OPTIONAL_DEPTH1B_LAB)
  if(NOT R60_CONTINUOUS_LAB OR NOT R101_PACKET_Q0_LAB)
    message(FATAL_ERROR "M188 requires the existing detached native packet pipeline")
  endif()
  if(R61_NATIVE_ALL7_BASE OR R62_ALL7_DEEP_LAB OR R64_CYCLIC_ORDERED_LAB OR R104_PREFIX_CARRIER_LAB OR R347_WIDTH_LAB)
    message(FATAL_ERROR "M188 is an isolated depth-only experiment; legacy R61/R62/R64/R104/R347 must remain OFF")
  endif()
  target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_M188_OPTIONAL_DEPTH1B_LAB=1)
endif()
option(M193_LOW_BAND_CALENDAR_LAB "Private same-selection low-band event-calendar experiment" OFF)
if(M193_LOW_BAND_CALENDAR_LAB)
  if(NOT M188_OPTIONAL_DEPTH1B_LAB OR NOT R60_CONTINUOUS_LAB OR NOT R101_PACKET_Q0_LAB OR NOT R103_OBSERVER_BOUNDARY_LAB)
    message(FATAL_ERROR "M193 low calendar requires the sole M1881B detached lab")
  endif()
  if(R61_NATIVE_ALL7_BASE OR R62_ALL7_DEEP_LAB OR R64_CYCLIC_ORDERED_LAB OR R104_PREFIX_CARRIER_LAB OR R347_WIDTH_LAB)
    message(FATAL_ERROR "M193 low calendar cannot enable the coupled legacy paths")
  endif()
  target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_M193_LOWBAND_CALENDAR_LAB=1)
endif()
set_target_properties(riecoin-r346 PROPERTIES CUDA_STANDARD 17 CUDA_STANDARD_REQUIRED YES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
target_include_directories(riecoin-r346 PRIVATE
  r346-source
  r312-extra "${CMAKE_CURRENT_SOURCE_DIR}" r184-deps
  "${CMAKE_CURRENT_BINARY_DIR}/r178-headers"
  a54-source a19-wizz-closure-20260907 r281-cgbn)
target_compile_options(riecoin-r346 PRIVATE
  "$<$<COMPILE_LANGUAGE:CUDA>:--default-stream=per-thread>"
  "$<$<AND:$<COMPILE_LANGUAGE:CUDA>,$<CONFIG:Release>>:-O3>")
if(MSVC)
  target_compile_options(riecoin-r346 PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:/EHsc;/Zc:preprocessor>"
    "$<$<COMPILE_LANGUAGE:CUDA>:-Xcompiler=/EHsc,/Zc:preprocessor>")
  target_link_libraries(riecoin-r346 PRIVATE bcrypt)
endif()
target_link_libraries(riecoin-r346 PRIVATE r322_gmp CUDA::cudart_static CUDA::cuda_driver Threads::Threads)
if(NOT WIN32)
  find_package(OpenSSL REQUIRED COMPONENTS Crypto)
  target_link_libraries(riecoin-r346 PRIVATE OpenSSL::Crypto)
  # Claude, RC8: POSIX stand-in for the few Win32 host calls (linux-compat/windows.h); never used on Windows.
  target_include_directories(riecoin-r346 BEFORE PRIVATE linux-compat)
  target_compile_definitions(riecoin-r346 PRIVATE CLAUDE_LINUX_WIN32_SHIM=1)
  # Claude, RC9 : en-tetes POSIX/OpenSSL pour la lecture des bandes profondes A16 (r346-source/A16Depth.cuh).
  target_compile_options(riecoin-r346 PRIVATE
    "$<$<COMPILE_LANGUAGE:CUDA>:--pre-include=${CMAKE_CURRENT_SOURCE_DIR}/linux-compat/claude-posix.h>"
    "$<$<COMPILE_LANGUAGE:CXX>:-include;${CMAKE_CURRENT_SOURCE_DIR}/linux-compat/claude-posix.h>")
endif()
if(WIN32 AND EXISTS "${GMP_ROOT}/bin/libgmp-10.dll")
  add_custom_command(TARGET riecoin-r346 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${GMP_ROOT}/bin/libgmp-10.dll" "$<TARGET_FILE_DIR:riecoin-r346>")
endif()
install(TARGETS riecoin-r346 RUNTIME DESTINATION bin)

if(WIN32)
  add_executable(r346-owner r346-source/r346_atlas_owner-v2.cu)
  set_target_properties(r346-owner PROPERTIES CUDA_STANDARD 17)
  target_include_directories(r346-owner PRIVATE r346-source "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/r178-headers")
  target_link_libraries(r346-owner PRIVATE r322_gmp CUDA::cudart_static CUDA::cuda_driver bcrypt)
  target_compile_options(r346-owner PRIVATE "$<$<COMPILE_LANGUAGE:CUDA>:-Xcompiler=/EHsc,/Zc:preprocessor>")
endif()

# R105 private construction: default-off runtime opt-in, unchanged legacy path.
if(NOT R101_PACKET_Q0_LAB)
  message(FATAL_ERROR "R105 constructed overlay requires owned native packet route")
endif()
target_link_libraries(riecoin-r346 PRIVATE CUDA::cuda_driver)
include("${CMAKE_CURRENT_SOURCE_DIR}/M157NativeTrace.cmake")

# Independent safety option; it does not compile or enable dual-Q0/early segments.
option(M193_LOWBAND_TRACKED_MEMORY_LAB "Bound explicit RT allocations in isolated low-calendar lab" OFF)
if(M193_LOWBAND_TRACKED_MEMORY_LAB)
  if(NOT M193_LOW_BAND_CALENDAR_LAB OR NOT M188_OPTIONAL_DEPTH1B_LAB)
    message(FATAL_ERROR "Low-calendar memory guard requires its own sole-M188 lab")
  endif()
  target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_M193_TRACKED_MEMORY_LAB=1)
  target_compile_options(riecoin-r346 PRIVATE
    "$<$<COMPILE_LANGUAGE:CUDA>:--pre-include=${CMAKE_CURRENT_SOURCE_DIR}/M193DeviceBudget.cuh>"
    "$<$<COMPILE_LANGUAGE:CXX>:/FI${CMAKE_CURRENT_SOURCE_DIR}/M193DeviceBudget.cuh>")
endif()

# R161 private grouped-admission candidate; no graph runtime.
target_compile_definitions(riecoin-r346 PRIVATE RIECOIN_R161_DENSE_GROUP8=1)

# R168 private fixed-work filter. Only the main TU consumes primesieve headers.
# Claude, RC8: both primesieve 12.16 paths are settable (defaults = the Windows build host) so Linux can build.
set(R168_PRIMESIEVE_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/primesieve-src-v12.16/include" CACHE PATH "primesieve 12.16 include directory")
set(R168_PRIMESIEVE_LIBRARY "" CACHE FILEPATH "primesieve 12.16 static library (BUILD-WINDOWS.ps1 / build-gpu.sh build it)")
if(NOT R168_PRIMESIEVE_LIBRARY)
  message(FATAL_ERROR "Set R168_PRIMESIEVE_LIBRARY to a primesieve 12.16 static library built from source/third_party")
endif()
set_property(SOURCE r346-source/r251_miner.cu APPEND PROPERTY INCLUDE_DIRECTORIES
  "${R168_PRIMESIEVE_INCLUDE}")
set_property(SOURCE r346-source/r251_miner.cu APPEND PROPERTY COMPILE_DEFINITIONS PRIMESIEVE_STATIC)
target_link_libraries(riecoin-r346 PRIVATE
  "${R168_PRIMESIEVE_LIBRARY}")
# Claude : trace complete par noyau a la demande (-DCLAUDE_CUPTI_FULL=ON), sinon comportement d'origine.
option(CLAUDE_CUPTI_FULL "Full CUPTI activity trace instead of status only" OFF)
if(CLAUDE_CUPTI_FULL)
  set_property(SOURCE M157NativeTrace/NativeTrace.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS RIECOIN_CUPTI_STATUS_ONLY=0)
else()
  set_property(SOURCE M157NativeTrace/NativeTrace.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS RIECOIN_CUPTI_STATUS_ONLY=1)
endif()
