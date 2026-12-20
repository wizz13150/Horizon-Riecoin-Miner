cmake_minimum_required(VERSION 3.22)

# Horizon Riecoin: the Riecoin workspace of Horizon RC9 as its own window.
# Gapcoin and Primecoin are not part of this program.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(HorizonRiecoin VERSION 9.0.0 LANGUAGES CXX)
  find_package(Qt6 6.2 REQUIRED COMPONENTS Core Gui Network Widgets)
endif()

# Vanity addresses reuse Core's audited curve implementation (static, no node).
if(NOT TARGET secp256k1)
  enable_language(C)
  set(SECP256K1_BUILD_BENCHMARK OFF CACHE BOOL "" FORCE)
  set(SECP256K1_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(SECP256K1_BUILD_EXHAUSTIVE_TESTS OFF CACHE BOOL "" FORCE)
  set(SECP256K1_BUILD_CTIME_TESTS OFF CACHE BOOL "" FORCE)
  set(SECP256K1_INSTALL OFF CACHE BOOL "" FORCE)
  set(SECP256K1_ENABLE_MODULE_EXTRAKEYS ON CACHE BOOL "" FORCE)
  set(SECP256K1_ENABLE_MODULE_SCHNORRSIG ON CACHE BOOL "" FORCE)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../secp256k1"
                   "${CMAKE_CURRENT_BINARY_DIR}/vanity-secp256k1" EXCLUDE_FROM_ALL)
endif()
add_library(horizon-riecoin-vanity STATIC
  riecoin_vanity.cpp riecoin_vanity.h
  riecoin_vanity_cuda.cpp riecoin_vanity_cuda.h riecoin_vanity_gpu_math.h
  "${CMAKE_CURRENT_SOURCE_DIR}/../../bech32.cpp"
)
target_include_directories(horizon-riecoin-vanity PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_compile_features(horizon-riecoin-vanity PUBLIC cxx_std_20)
target_link_libraries(horizon-riecoin-vanity PUBLIC Qt6::Core PRIVATE secp256k1)
set(RIECOIN_VANITY_CUDA_IMAGE "" CACHE FILEPATH "Offline-built vanity CUDA fatbin; empty keeps CPU-only build")
if(RIECOIN_VANITY_CUDA_IMAGE)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/riecoin_vanity_gpu_kernel.cu"
    "${CMAKE_CURRENT_SOURCE_DIR}/riecoin_vanity_gpu_math.h"
    "${RIECOIN_VANITY_CUDA_IMAGE}.manifest")
  if(NOT EXISTS "${RIECOIN_VANITY_CUDA_IMAGE}.manifest")
    message(FATAL_ERROR "Build the vanity CUDA image with riecoin_vanity_gpu_build.ps1 first")
  endif()
  file(STRINGS "${RIECOIN_VANITY_CUDA_IMAGE}.manifest" vanity_cuda_manifest)
  file(SHA256 "${RIECOIN_VANITY_CUDA_IMAGE}" vanity_cuda_image_sha)
  file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/riecoin_vanity_gpu_kernel.cu" vanity_cuda_kernel_sha)
  file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/riecoin_vanity_gpu_math.h" vanity_cuda_math_sha)
  set(vanity_cuda_expected "${vanity_cuda_image_sha};${vanity_cuda_kernel_sha};${vanity_cuda_math_sha}")
  if(NOT "${vanity_cuda_manifest}" STREQUAL "${vanity_cuda_expected}")
    message(FATAL_ERROR "Stale or changed vanity CUDA image: rebuild its exact sources")
  endif()
  set_source_files_properties("${RIECOIN_VANITY_CUDA_IMAGE}" PROPERTIES QT_RESOURCE_ALIAS kernel.bin)
  qt_add_resources(horizon-riecoin-vanity riecoin_vanity_kernel
    PREFIX "/riecoin/vanity" FILES "${RIECOIN_VANITY_CUDA_IMAGE}")
  target_compile_definitions(horizon-riecoin-vanity PRIVATE RIECOIN_VANITY_PTX_EMBEDDED=1)
endif()
if(WIN32)
  target_link_libraries(horizon-riecoin-vanity PRIVATE bcrypt advapi32)
endif()

# Read-only result journals with a bounded background index; SQLite is linked
# statically on Windows so no QtSql plugin is needed.
if(MINGW)
  find_library(RIECOIN_ARCHIVE_SQLITE NAMES libsqlite3.a REQUIRED)
else()
  find_library(RIECOIN_ARCHIVE_SQLITE NAMES sqlite3 REQUIRED)
endif()
find_path(RIECOIN_ARCHIVE_SQLITE_INCLUDE sqlite3.h REQUIRED)
add_library(horizon-riecoin-archive STATIC
  riecoin_result_archive.cpp riecoin_result_archive.h
  riecoin_constellation_density.cpp riecoin_constellation_density.h
  riecoin_constellation_graph.cpp riecoin_constellation_graph.h
  riecoin_result_archive_workspace.cpp riecoin_result_archive_workspace.h
  riecoin_lens_data.cpp riecoin_lens_data.h
  riecoin_network_data.cpp riecoin_network_data.h)
target_include_directories(horizon-riecoin-archive PRIVATE "${RIECOIN_ARCHIVE_SQLITE_INCLUDE}")
target_compile_features(horizon-riecoin-archive PUBLIC cxx_std_20)
target_link_libraries(horizon-riecoin-archive PUBLIC Qt6::Core Qt6::Gui Qt6::Network Qt6::Widgets PRIVATE ${RIECOIN_ARCHIVE_SQLITE})

add_executable(horizon-riecoin WIN32
  riecoin_main.cpp
  riecoin_assets.qrc
  riecoin_cuda_workspace.cpp
  riecoin_cuda_workspace.h
  riecoin_external_observer.cpp
  riecoin_external_observer.h
  riecoin_vanity_workspace.cpp
  riecoin_vanity_workspace.h
  riecoin_config_profiles.cpp
  riecoin_config_profiles.h
  riecoin_pool_view.cpp
  riecoin_pool_view.h
  riecoin_lens_view.cpp
  riecoin_lens_view.h
  horizon_graph_model.cpp
  horizon_graph_model.h
  telemetry.cpp
  telemetry.h
)
set_target_properties(horizon-riecoin PROPERTIES AUTORCC ON)
target_include_directories(horizon-riecoin PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

if(WIN32)
  set(FRONTIER_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../../../share/pixmaps/Riecoin.ico")
  configure_file(frontier-client.rc.in frontier-client.rc @ONLY)
  target_sources(horizon-riecoin PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/frontier-client.rc")
endif()

target_compile_features(horizon-riecoin PRIVATE cxx_std_20)
target_link_libraries(horizon-riecoin PRIVATE
  horizon-riecoin-vanity
  horizon-riecoin-archive
  Qt6::Core
  Qt6::Gui
  Qt6::Network
  Qt6::Widgets
)
if(MINGW)
  target_link_options(horizon-riecoin PRIVATE -static-libgcc -static-libstdc++)
endif()
if(WIN32)
  target_link_libraries(horizon-riecoin PRIVATE dwmapi)
endif()

# The executable keeps the Horizon RC9 name so every launcher, owner record and
# package check of RC9 stays valid; the window itself is Horizon Riecoin.
set_target_properties(horizon-riecoin PROPERTIES
  OUTPUT_NAME "GapMiner-Horizon"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
install(TARGETS horizon-riecoin RUNTIME DESTINATION bin)
