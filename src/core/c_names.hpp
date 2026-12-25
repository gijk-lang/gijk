// Which names C and C++ keep for themselves.
#pragma once

#include <algorithm>
#include <array>
#include <string_view>

namespace gijk {

// Keywords of C and C++, old keywords of their compilers, macros and types of the headers in gijk_rt.h, and every name
// that looks like a macro, a type of the C library or something of the Gijk runtime.
constexpr bool is_c_word(std::string_view name) {
    constexpr std::array kWords = std::to_array<std::string_view>({
        "alignas", "alignof", "and", "and_eq", "asm", "assert", "auto", "bitand", "bitor", "bool", "break", "case", "catch", "char",
        "class", "co_await", "co_return", "co_yield", "compl", "concept", "const", "const_cast", "consteval", "constexpr",
        "constinit", "continue", "decltype", "default", "delete", "do", "double", "dynamic_cast", "else", "enum", "environ",
        "errno", "explicit", "export", "extern", "false", "far", "float", "for", "friend", "goto", "huge", "if", "inline", "int",
        "interface", "linux", "long", "main", "mutable", "namespace", "near", "new", "noexcept", "not", "not_eq", "nullptr",
        "operator", "or", "or_eq", "pascal", "private", "protected", "public", "register", "reinterpret_cast", "requires",
        "restrict", "return", "short", "signed", "signgam", "sizeof", "small", "static", "static_assert", "static_cast", "stderr",
        "stdin", "stdout", "struct", "switch", "template", "this", "thread_local", "throw", "true", "try", "typedef", "typeid",
        "typename", "typeof", "typeof_unqual", "union", "unix", "unsigned", "using", "va_list", "virtual", "void", "volatile",
        "while", "xor", "xor_eq"});
    static_assert(std::is_sorted(kWords.begin(), kWords.end()));
    const bool macro = name.size() > 1 && std::none_of(name.begin(), name.end(), [](char c) { return c >= 'a' && c <= 'z'; });
    const bool ours = name.starts_with("gijk") || name.starts_with("GIJK") || name.starts_with("Gijk") || name.starts_with("__");
    return macro || ours || name.ends_with("_t") || std::binary_search(kWords.begin(), kWords.end(), name);
}

} // namespace gijk
