cmake_minimum_required(VERSION 3.20)
project(gijkc VERSION 0.0.1 LANGUAGES CXX)

option(GIJK_ENABLE_SANITIZERS "Build with AddressSanitizer and UBSan (Linux and macOS)" OFF)
option(GIJK_ENABLE_LIBCLANG "Read C headers for @c_import (arrives in step 4.2)" OFF)
option(GIJK_ENABLE_FUZZING "Build the libFuzzer targets in fuzz/ (clang only)" OFF)

if(GIJK_ENABLE_LIBCLANG)
  message(FATAL_ERROR "GIJK_ENABLE_LIBCLANG has nothing to turn on yet. Leave it OFF until step 4.2.")
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Debug or Release" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Flags shared by the compiler and its tests.
add_library(gijk_flags INTERFACE)
if(MSVC)
  target_compile_options(gijk_flags INTERFACE /W4 /WX /GR- /EHsc /utf-8 /permissive-)
  target_link_options(gijk_flags INTERFACE /STACK:8388608) # as on Linux and macOS; Windows has 1 MB otherwise
else()
  target_compile_options(gijk_flags INTERFACE
    -Wall -Wextra -Werror -Wpedantic -Wshadow -Wconversion -fno-rtti -fno-exceptions)
endif()

if(GIJK_ENABLE_SANITIZERS)
  if(MSVC)
    message(WARNING "GIJK_ENABLE_SANITIZERS is ignored with MSVC.")
  else()
    set(sanitize -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    target_compile_options(gijk_flags INTERFACE ${sanitize})
    target_link_options(gijk_flags INTERFACE ${sanitize})
  endif()
endif()

add_library(gijk_core STATIC src/core/diag.cpp)
target_include_directories(gijk_core PUBLIC src)
target_link_libraries(gijk_core PUBLIC gijk_flags)

add_library(gijk_frontend STATIC src/frontend/lexer.cpp src/frontend/ast.cpp src/frontend/parser.cpp)
target_link_libraries(gijk_frontend PUBLIC gijk_core)

add_library(gijk_sema STATIC src/sema/types.cpp src/sema/program.cpp src/sema/literals.cpp src/sema/resolver.cpp
                             src/sema/exports.cpp src/sema/checker.cpp)
target_link_libraries(gijk_sema PUBLIC gijk_frontend)

add_library(gijk_hir STATIC src/hir/lower.cpp src/hir/moves.cpp src/hir/dump.cpp)
target_link_libraries(gijk_hir PUBLIC gijk_sema)

add_library(gijk_verify STATIC src/verify/check_program.cpp src/verify/fix.cpp src/verify/hir_sanity.cpp src/verify/region_checker.cpp src/verify/stored_views.cpp)
target_link_libraries(gijk_verify PUBLIC gijk_hir)

add_library(gijk_fmt STATIC src/fmt/printer.cpp)
target_link_libraries(gijk_fmt PUBLIC gijk_frontend)

# The compiler carries the runtime inside itself and writes it next to the C code that it makes.
set(runtime_file ${CMAKE_SOURCE_DIR}/runtime/gijk_rt.h)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${runtime_file})
file(READ ${runtime_file} runtime_bytes HEX)
string(REPLACE "0d0a" "0a" runtime_bytes "${runtime_bytes}") # a checkout on Windows may end lines with \r\n
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," runtime_bytes "${runtime_bytes}")
string(REPLACE "0x0a," "0x0a,\n" runtime_bytes "${runtime_bytes}") # some compilers have a limit for one line
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated/runtime_bytes.inc CONTENT "@runtime_bytes@\n" @ONLY)

add_library(gijk_codegen STATIC src/codegen/c_types.cpp src/codegen/c_boundary.cpp src/codegen/c23_emitter.cpp)
target_link_libraries(gijk_codegen PUBLIC gijk_verify)

add_library(gijk_driver STATIC src/driver/process.cpp src/driver/c_compiler.cpp)
target_include_directories(gijk_driver PRIVATE ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(gijk_driver PUBLIC gijk_core)

add_executable(gijk src/cli/main.cpp)
target_link_libraries(gijk PRIVATE gijk_fmt gijk_codegen gijk_driver)

add_executable(bench_parse EXCLUDE_FROM_ALL bench/parse.cpp)
target_link_libraries(bench_parse PRIVATE gijk_frontend)

if(GIJK_ENABLE_FUZZING)
  add_subdirectory(fuzz)
endif()

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
