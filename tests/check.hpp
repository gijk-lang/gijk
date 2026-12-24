// The smallest test helper that works: CHECK records a failure and goes on.
#pragma once

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace check {

inline int failures = 0;

inline void that(bool ok, const char* what, const char* file, int line) {
    if (ok) return;
    ++failures;
    std::printf("%s:%d: failed: %s\n", file, line, what);
}

inline void same(std::string_view got, std::string_view want, const char* file, int line) {
    if (got == want) return;
    ++failures;
    std::printf("%s:%d: texts differ\n--- got ---\n%.*s\n--- want ---\n%.*s\n-----------\n", file, line,
                static_cast<int>(got.size()), got.data(), static_cast<int>(want.size()), want.data());
}

// A path below tests/.
inline std::string read(const std::string& path) {
    std::ifstream in(std::string(GIJK_TEST_DIR "/") + path, std::ios::binary);
    if (!in) {
        ++failures;
        std::printf("cannot open tests/%s\n", path.c_str());
        return {};
    }
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

inline int result() {
    if (failures == 0) std::puts("all checks passed");
    return failures == 0 ? 0 : 1;
}

} // namespace check

#define CHECK(condition) check::that((condition), #condition, __FILE__, __LINE__)
#define CHECK_SAME(got, want) check::same((got), (want), __FILE__, __LINE__)
