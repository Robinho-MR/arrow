cmake_minimum_required(VERSION 3.5...3.29)

# Set extension name here
set(TARGET_NAME arrow)

project(${TARGET_NAME})

set(CMAKE_CXX_STANDARD
    "17"
    CACHE STRING "C++ standard to enforce")
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The extension is written against DuckDB's stable C++ API only: it includes
# nothing but duckdb_cpp.hpp (and duckdb_cpp_extension.hpp for its entrypoint),
# and links the C++ API archive. It does not depend on the internals of the
# DuckDB it is loaded into.

set(EXTENSION_SOURCES src/arrow_extension.cpp src/arrow_stream_buffer.cpp
                      src/arrow_scan_ipc.cpp src/arrow_to_ipc.cpp)

if(NOT "${OSX_BUILD_ARCH}" STREQUAL "")
  set(OSX_ARCH_FLAG -DCMAKE_OSX_ARCHITECTURES=${OSX_BUILD_ARCH})
else()
  set(OSX_ARCH_FLAG "")
endif()

# Do they actually work?
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
set(ENV{CMAKE_POLICY_VERSION_MINIMUM} 3.5)

# Building Arrow
include(ExternalProject)
ExternalProject_Add(
  ARROW_EP
  GIT_REPOSITORY "https://github.com/apache/arrow"
  GIT_TAG ea6875fd2a3ac66547a9a33c5506da94f3ff07f2
  PREFIX "${CMAKE_BINARY_DIR}/third_party/arrow"
  INSTALL_DIR "${CMAKE_BINARY_DIR}/third_party/arrow/install"
  BUILD_BYPRODUCTS <INSTALL_DIR>/lib/libarrow.a
  CONFIGURE_COMMAND
    ${CMAKE_COMMAND} -G${CMAKE_GENERATOR} ${OSX_ARCH_FLAG}
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_INSTALL_PREFIX=${CMAKE_BINARY_DIR}/third_party/arrow/install
    -DCMAKE_INSTALL_LIBDIR=lib -DARROW_BUILD_STATIC=ON -DARROW_BUILD_SHARED=OFF
    -DARROW_NO_DEPRECATED_API=ON -DARROW_POSITION_INDEPENDENT_CODE=ON
    -DARROW_SIMD_LEVEL=NONE -DARROW_ENABLE_TIMING_TESTS=OFF -DARROW_IPC=ON
    -DARROW_JEMALLOC=OFF -DARROW_DEPENDENCY_SOURCE=BUNDLED
    -DARROW_VERBOSE_THIRDPARTY_BUILD=OFF -DARROW_DEPENDENCY_USE_SHARED=OFF
    -DARROW_BOOST_USE_SHARED=OFF -DARROW_BROTLI_USE_SHARED=OFF
    -DARROW_BZ2_USE_SHARED=OFF -DARROW_GFLAGS_USE_SHARED=OFF
    -DARROW_GRPC_USE_SHARED=OFF -DARROW_JEMALLOC_USE_SHARED=OFF
    -DARROW_LZ4_USE_SHARED=OFF -DARROW_OPENSSL_USE_SHARED=OFF
    -DARROW_PROTOBUF_USE_SHARED=OFF -DARROW_SNAPPY_USE_SHARED=OFF
    -DARROW_THRIFT_USE_SHARED=OFF -DARROW_UTF8PROC_USE_SHARED=OFF
    -DARROW_ZSTD_USE_SHARED=OFF -DARROW_USE_GLOG=OFF -DARROW_WITH_BACKTRACE=OFF
    -DARROW_WITH_OPENTELEMETRY=OFF -DARROW_WITH_BROTLI=OFF -DARROW_WITH_BZ2=OFF
    -DARROW_WITH_LZ4=OFF -DARROW_WITH_SNAPPY=OFF -DARROW_WITH_ZLIB=OFF
    -DARROW_WITH_ZSTD=OFF -DARROW_WITH_UCX=OFF -DARROW_WITH_UTF8PROC=OFF
    -DARROW_WITH_RE2=OFF <SOURCE_DIR>/cpp -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  CMAKE_ARGS -Wno-dev
  UPDATE_COMMAND "")

# Both the stable C++ API and Arrow are linked into the loadable extension
ExternalProject_Get_Property(ARROW_EP install_dir)
add_library(arrow STATIC IMPORTED GLOBAL)
if(WIN32)
  set_target_properties(arrow PROPERTIES IMPORTED_LOCATION
                                         ${install_dir}/lib/arrow_static.lib)
else()
  set_target_properties(arrow PROPERTIES IMPORTED_LOCATION
                                         ${install_dir}/lib/libarrow.a)
endif()

build_loadable_extension_capi_unstable(${TARGET_NAME} "" ${EXTENSION_SOURCES})
add_dependencies(${TARGET_NAME}_loadable_extension ARROW_EP)
target_compile_definitions(${TARGET_NAME}_loadable_extension
                           PRIVATE DUCKDB_CPP_API_LOADABLE)
target_include_directories(
  ${TARGET_NAME}_loadable_extension
  PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src/include ${install_dir}/include
          ${DUCKDB_MODULE_BASE_DIR}/tools/cpp)
target_link_libraries(${TARGET_NAME}_loadable_extension duckdb_cpp_api_loadable
                      arrow)
if(WIN32)
  target_compile_definitions(${TARGET_NAME}_loadable_extension
                             PUBLIC ARROW_STATIC)
endif()
