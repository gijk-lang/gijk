# Use clang and a separate build folder:
#   cmake -S . -B build-fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=RelWithDebInfo \
#         -DGIJK_ENABLE_FUZZING=ON -DGIJK_ENABLE_SANITIZERS=ON
#   cmake --build build-fuzz --target fuzz_lexer
#   mkdir -p build-fuzz/corpus
#   build-fuzz/fuzz/fuzz_lexer -max_total_time=600 -timeout=5 -dict=fuzz/gijk.dict build-fuzz/corpus tests/sources
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "GIJK_ENABLE_FUZZING needs clang: add -DCMAKE_CXX_COMPILER=clang++")
endif()

# The sources are compiled again here, so that the fuzzer sees which lines an input reaches.
add_executable(fuzz_lexer fuzz_lexer.cpp ../src/frontend/lexer.cpp ../src/core/diag.cpp)
target_include_directories(fuzz_lexer PRIVATE ../src)
target_link_libraries(fuzz_lexer PRIVATE gijk_flags)
target_compile_options(fuzz_lexer PRIVATE -fsanitize=fuzzer)
target_link_options(fuzz_lexer PRIVATE -fsanitize=fuzzer)
