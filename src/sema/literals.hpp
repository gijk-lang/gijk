// The values of numbers and texts, as they are written in a file.
#pragma once

#include "core/diag.hpp"
#include "sema/program.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace gijk {

// `text` is a Number of the lexer. Reports numbers without digits and numbers that no type can hold.
ConstValue number_value(std::string_view text, Span at, DiagnosticEngine& diag);

// The characters of a TextPart, with its quotes and braces, or of a RawText. Reports unknown `\` codes.
std::string text_value(std::string_view part, bool raw, Span at, DiagnosticEngine& diag);

// ---- Whole numbers with a sign ----

inline ConstValue whole(std::uint64_t magnitude, bool negative = false) {
    ConstValue v;
    v.kind = ConstValue::Kind::Int;
    v.negative = negative && magnitude != 0;
    v.magnitude = magnitude;
    return v;
}

// Can the integer type hold this whole number? usize and isize count as 64 bits.
bool fits(const ConstValue& v, TypeId integer);
std::string lowest(TypeId integer);
std::string highest(TypeId integer);
std::string to_text(const ConstValue& whole_number);

// + - * / % on whole numbers. Empty when the result has no 64-bit form, or for a division by zero.
std::optional<ConstValue> calculate(Tok op, const ConstValue& a, const ConstValue& b);

} // namespace gijk
