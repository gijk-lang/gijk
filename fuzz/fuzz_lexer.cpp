#include "lexer_check.hpp"

#include <cstdio>
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const char* problem = gijk::lexer_problem({reinterpret_cast<const char*>(data), size});
    if (problem != nullptr) {
        std::fprintf(stderr, "%s\n", problem);
        std::abort();
    }
    return 0;
}
