// Every message the compiler can show, in one table. tests/test_messages.cpp reads all of them.
//
// In a text, $0 to $9 are the values given to report(), and $F is the source line after the fixes.
// Write for a Python user: plain words first, then the fixed line when it is known.
#pragma once

#include <array>
#include <cstdint>
#include <cstdlib>
#include <string_view>

namespace gijk {

// When a learner meets the feature (plan section 2.2). Messages of stages 1 and 2 never use a stage 3 word.
enum class Stage : std::uint8_t { FirstDay = 1, FirstWeeks = 2, WhenNeeded = 3 };

struct CodeInfo {
    std::string_view code; // "E0302" is an error, "W0001" is a warning
    Stage stage;
    std::string_view title;
    std::string_view label; // next to the main span
    std::array<std::string_view, 3> notes;
    std::string_view help;

    constexpr bool is_error() const { return code.starts_with('E'); }
};

inline constexpr std::array kMessages{
    // $0 value, $1 container, $2 region of the container, $3 region of the value, $4 fixed expression
    CodeInfo{
        "E0302",
        Stage::WhenNeeded,
        "`$0` may be stored in `$1`, which lives longer",
        "this value would be freed while `$1` still holds it",
        {"`$1` lives in region `$2`", "`$0` lives in region `$3`, which ends first", ""},
        "build it in the longer region: `$4`",
    },
};

// msg("E0302") is looked up while the compiler is built, so an unknown code does not compile.
consteval const CodeInfo& msg(std::string_view code) {
    for (const CodeInfo& info : kMessages)
        if (info.code == code) return info;
    std::abort(); // not a constant expression: this code is missing from kMessages
}

} // namespace gijk
