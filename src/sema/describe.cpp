#include "sema/describe.hpp"

#include <algorithm>
#include <span>
#include <string_view>

namespace gijk {

namespace {

std::string generics(const Program& p, const Interner& names, std::span<const TypeId> params) {
    std::string out;
    for (const TypeId t : params) out += (out.empty() ? "<" : ", ") + type_name(p, names, t);
    return out.empty() ? out : out + '>';
}

} // namespace

std::vector<std::string> comment_above(const Module& m, const SourceFile& file, std::uint32_t start) {
    std::vector<std::string> out;
    const std::string_view text = file.text();
    std::uint32_t next = start;
    for (std::size_t i = m.tokens.comments.size(); i-- > 0;) {
        const Comment& c = m.tokens.comments[i];
        if (c.end > start) continue;
        const std::string_view gap = text.substr(c.end, next - c.end);
        if (!c.own_line || gap.find_first_not_of(" \t\r\n") != std::string_view::npos || std::count(gap.begin(), gap.end(), '\n') > 1) break;
        std::string_view words = text.substr(c.start, c.end - c.start);
        if (words.ends_with("*/")) words.remove_suffix(2);
        words.remove_prefix(std::min(words.find_first_not_of("/* \t"), words.size()));
        while (!words.empty() && (words.back() == ' ' || words.back() == '\r' || words.back() == '\n')) words.remove_suffix(1);
        if (!words.empty()) out.insert(out.begin(), std::string(words));
        next = c.start;
    }
    return out;
}

std::string describe(const Program& program, const Interner& names, const FnDecl& f) {
    std::span<const TypeId> own = f.type_params;
    if (f.owner != kNoIndex) own = own.subspan(std::min(own.size(), program.structs[f.owner].params.size()));
    std::string out = "fn " + std::string(names.text(f.name)) + generics(program, names, own) + '(';
    for (std::size_t i = 0; i < f.params.size(); ++i) {
        const ParamDecl& p = f.params[i];
        if (i != 0) out += ", ";
        out += std::string(names.text(p.name)) + ": " + type_name(program, names, p.type);
    }
    out += ')';
    if (f.result != type::Void || f.error != type::None) out += " -> " + type_name(program, names, f.result);
    if (f.error != type::None) out += " ! " + type_name(program, names, f.error);
    for (std::size_t i = 0; i < f.from.size(); ++i) out += (i == 0 ? " from " : ", ") + std::string(names.text(f.params[f.from[i]].name));
    return out;
}

std::string describe(const Program& program, const Interner& names, const StructDecl& s, bool all) {
    std::string out = "struct " + std::string(names.text(s.name)) + generics(program, names, s.params), fields;
    for (const Field& f : s.fields)
        if (all || f.pub) fields += "\n    " + std::string(names.text(f.name)) + ": " + type_name(program, names, f.type);
    return fields.empty() ? out : out + ':' + fields;
}

std::string describe(const Program& program, const Interner& names, const EnumCase& c) {
    std::string out(names.text(c.name)), fields;
    for (const Field& f : c.fields) fields += (fields.empty() ? "" : ", ") + std::string(names.text(f.name)) + ": " + type_name(program, names, f.type);
    return fields.empty() ? out : out + '(' + fields + ')';
}

std::string describe(const Program& program, const Interner& names, const EnumDecl& e) {
    std::string out = "enum " + std::string(names.text(e.name)) + generics(program, names, e.params) + ':';
    for (const EnumCase& c : e.cases) out += "\n    " + describe(program, names, c);
    return out;
}

} // namespace gijk
