# Use clang and a separate build folder:
#   cmake -S . -B build-fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=RelWithDebInfo \
#         -DGIJK_ENABLE_FUZZING=ON -DGIJK_ENABLE_SANITIZERS=ON
#   cmake --build build-fuzz --target fuzz_lexer fuzz_parser fuzz_format
#   mkdir -p build-fuzz/corpus
#   build-fuzz/fuzz/fuzz_parser -max_total_time=600 -timeout=5 -dict=fuzz/gijk.dict build-fuzz/corpus tests/syntax/accept
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "GIJK_ENABLE_FUZZING needs clang: add -DCMAKE_CXX_COMPILER=clang++")
endif()

# The sources are compiled again here, so that the fuzzer sees which lines an input reaches.
foreach(name fuzz_lexer fuzz_parser fuzz_format)
  add_executable(${name} ${name}.cpp ../src/core/diag.cpp ../src/frontend/lexer.cpp ../src/frontend/ast.cpp
                         ../src/frontend/parser.cpp ../src/fmt/printer.cpp)
  target_include_directories(${name} PRIVATE ../src)
  target_link_libraries(${name} PRIVATE gijk_flags)
  target_compile_options(${name} PRIVATE -fsanitize=fuzzer)
  target_link_options(${name} PRIVATE -fsanitize=fuzzer)
endforeach()
