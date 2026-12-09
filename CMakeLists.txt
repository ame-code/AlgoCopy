cmake_minimum_required(VERSION 3.20)

# 唯一版本来源：仓库根 version.txt。打包与安装脚本也读同一个文件。
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/version.txt" ALGOCOPY_VERSION LIMIT_COUNT 1)
string(STRIP "${ALGOCOPY_VERSION}" ALGOCOPY_VERSION)
if(NOT ALGOCOPY_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
  message(FATAL_ERROR "version.txt must contain a plain x.y.z version, got '${ALGOCOPY_VERSION}'")
endif()

project(AlgoCopy VERSION ${ALGOCOPY_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# LLVM / Clang locations (override with -DLLVM_ROOT=... / -DZLIB_LIB=... / -DZSTD_LIB=...)
# ---------------------------------------------------------------------------
if(NOT LLVM_ROOT)
  if(DEFINED ENV{LLVM_ROOT})
    set(LLVM_ROOT $ENV{LLVM_ROOT})
  else()
    message(FATAL_ERROR "LLVM_ROOT is not set. Pass -DLLVM_ROOT=<dir of the extracted LLVM release>")
  endif()
endif()
file(TO_CMAKE_PATH "${LLVM_ROOT}" LLVM_ROOT)

set(LLVM_DIR "${LLVM_ROOT}/lib/cmake/llvm")
set(Clang_DIR "${LLVM_ROOT}/lib/cmake/clang")

# External dependencies referenced by LLVMExports.cmake but not shipped with the
# release. Declare empty placeholders so the imported targets can resolve.
find_package(Threads REQUIRED)
if(NOT TARGET ZLIB::ZLIB)
  add_library(ZLIB::ZLIB INTERFACE IMPORTED)
endif()
if(NOT TARGET zstd::libzstd_shared)
  add_library(zstd::libzstd_shared INTERFACE IMPORTED)
endif()
if(NOT TARGET zstd::libzstd_static)
  add_library(zstd::libzstd_static INTERFACE IMPORTED)
endif()
if(NOT TARGET DIASDK::Diaguids)
  add_library(DIASDK::Diaguids INTERFACE IMPORTED)
endif()

find_package(LLVM REQUIRED CONFIG)
find_package(Clang REQUIRED CONFIG)

message(STATUS "Found LLVM ${LLVM_PACKAGE_VERSION} at ${LLVM_DIR}")

# ---------------------------------------------------------------------------
# zlib / zstd are required by LLVMSupport at link time.
# ---------------------------------------------------------------------------
if(NOT ZLIB_LIB)
  set(ZLIB_LIB "${CMAKE_SOURCE_DIR}/third_party/dist/zlib.lib")
endif()
if(NOT ZSTD_LIB)
  set(ZSTD_LIB "${CMAKE_SOURCE_DIR}/third_party/dist/zstd.lib")
endif()
if(NOT ZSTD_INCLUDE)
  set(ZSTD_INCLUDE "${CMAKE_SOURCE_DIR}/third_party/zstd/include")
endif()
if(NOT EXISTS "${ZLIB_LIB}" OR NOT EXISTS "${ZSTD_LIB}")
  message(FATAL_ERROR "zlib/zstd static libraries not found. Run scripts/build-deps.ps1 first (expected ${ZLIB_LIB} and ${ZSTD_LIB}).")
endif()

# ---------------------------------------------------------------------------
# AlgoCopy core library
# ---------------------------------------------------------------------------
file(GLOB_RECURSE ALGOCOPY_SOURCES CONFIGURE_DEPENDS src/*.cpp)

add_executable(algocopy ${ALGOCOPY_SOURCES})
target_compile_definitions(algocopy PRIVATE ALGOCOPY_VERSION="${PROJECT_VERSION}")
target_include_directories(algocopy PRIVATE src)

# Clang needs its builtin headers (float.h, stddef.h, ...). Ship them next to
# the executable so the tool does not depend on an installed LLVM.
file(GLOB CLANG_RESOURCE_INCLUDES "${LLVM_ROOT}/lib/clang/*/include")
if(CLANG_RESOURCE_INCLUDES)
  list(SORT CLANG_RESOURCE_INCLUDES)
  list(GET CLANG_RESOURCE_INCLUDES -1 CLANG_RESOURCE_INCLUDE)
  get_filename_component(CLANG_RESOURCE_DIR "${CLANG_RESOURCE_INCLUDE}" DIRECTORY)
  message(STATUS "Clang resource dir: ${CLANG_RESOURCE_DIR}")
  target_compile_definitions(algocopy PRIVATE ALGOCOPY_RESOURCE_DIR="${CLANG_RESOURCE_DIR}")
endif()
add_definitions(${LLVM_DEFINITIONS})
# The official Windows release is built with dllimport annotations in the headers
# but ships static component archives. Widening makes the `dllimport` attribute a
# no-op so those archives can be linked directly (see tools/README).
if(MSVC)
  add_compile_options(/Zc:dllimportSearch)
endif()
target_include_directories(algocopy SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${CLANG_INCLUDE_DIRS})

# Match the LLVM release build: no RTTI, no exceptions, static CRT.
if(MSVC)
  target_compile_options(algocopy PRIVATE /EHsc /GR- /MT /W4 /utf-8 /Zc:preprocessor)
  # Clang's headers warn under MSVC; keep our own warnings meaningful.
  target_compile_options(algocopy PRIVATE /wd4100)
else()
  target_compile_options(algocopy PRIVATE -fno-rtti -fno-exceptions -Wall -Wextra)
  # Ubuntu 的 gcc 默认启用 --as-needed。CMake 会把 clang/LLVM 的接口依赖
  # （含 libLLVMSupport.a）排到链接命令末尾，而 zlib/zstd 作为显式项排在它之前；
  # 于是 libz.so/libzstd.so 在「此刻还没有 undefined 符号」时被丢弃，最终
  # libLLVMSupport.a 里的 compressBound/ZSTD_*/crc32 全部 undefined。
  # 关闭 --as-needed 后这些 .so 会被保留，其符号即可解析后面 archive 的引用。
  # 该选项只有 GNU ld/lld 支持；Apple 的 ld64 不接受，所以在 macOS（APPLE）跳过，
  # 避免把「未实测」变成「必然链接失败」。
  if(UNIX AND NOT APPLE)
    target_link_options(algocopy PRIVATE -Wl,--no-as-needed)
  endif()
endif()

target_link_libraries(algocopy PRIVATE
  ${LLVM_SYSTEM_LIBS}
  clangTooling
  clangFrontend
  clangDriver
  clangSerialization
  clangParse
  clangSema
  clangAnalysis
  clangASTMatchers
  clangEdit
  clangAST
  clangLex
  clangBasic
  # zlib/zstd 必须排在引用它们的 LLVM 静态库之后：ld 是顺序解析，放在前面时
  # libLLVMSupport.a 里对 compressBound/ZSTD_*/crc32 的引用尚未出现，这些 .so
  # 会被 --as-needed 丢弃，最终报一堆 undefined reference。Windows 的 MSVC 链接器
  # 多趟解析，顺序不敏感，移到末尾同样安全。
  "${ZLIB_LIB}"
  "${ZSTD_LIB}"
)
target_include_directories(algocopy PRIVATE "${ZSTD_INCLUDE}")

# Keep the resource headers beside the binary for local runs.
if(CLANG_RESOURCE_DIR)
  add_custom_command(TARGET algocopy POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CLANG_RESOURCE_DIR}/include"
            "$<TARGET_FILE_DIR:algocopy>/clang-resource/include"
    COMMENT "Copying clang builtin headers")
endif()

# ---------------------------------------------------------------------------
# Pure-text unit tests. These deliberately do NOT link LLVM/Clang: src/util/text.cpp
# only uses the standard library, so the reminder/escaping logic can be tested with
# a plain compiler on any platform (the only Clang-independent test target here).
# ---------------------------------------------------------------------------
enable_testing()
add_executable(algocopy_text_tests
  tests/unit/text_test.cpp
  src/util/text.cpp)
target_include_directories(algocopy_text_tests PRIVATE src)
if(MSVC)
  target_compile_options(algocopy_text_tests PRIVATE /EHsc /W4 /utf-8 /Zc:preprocessor)
else()
  target_compile_options(algocopy_text_tests PRIVATE -Wall -Wextra)
endif()
add_test(NAME text_unit COMMAND algocopy_text_tests)
