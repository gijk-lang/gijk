#include "codegen/c_types.hpp"

#include "core/c_names.hpp"

#include <algorithm>
#include <array>

namespace gijk::c {

// ---- Expressions ----

std::string address(const std::string& place) { return place[0] == '*' ? place.substr(1) : '&' + place; }
std::string follow(const std::string& pointer) { return pointer[0] == '&' ? pointer.substr(1) : '*' + pointer; }
std::string member(const std::string& place, std::string_view name) {
    return (place[0] == '*' ? place.substr(1) + "->" : place + '.') + std::string(name);
}
std::string declare(const std::string& type, const std::string& name) { return type + (type.back() == '*' ? "" : " ") + name; }

std::string quoted(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == '"' || c == '\\') (out += '\\') += c;
        else if (c == '?' && out.back() == '?') out += "\\?"; // old compilers give ?? a meaning
        else if (byte < 0x20 || byte == 0x7F) {
            out += '\\'; // always three digits, so that the next character cannot join them
            out += static_cast<char>('0' + (byte >> 6));
            out += static_cast<char>('0' + ((byte >> 3) & 7));
            out += static_cast<char>('0' + (byte & 7));
        } else out += c;
    }
    return out + '"';
}

std::string safe_name(std::string_view name) {
    std::string out(name);
    if (out == "_") return "unused";
    if (is_c_word(name)) out += '_';
    return out;
}

// ---- Names ----

std::string Types::global(const std::string& key, const std::string& wish) {
    if (const auto it = globals_.find(key); it != globals_.end()) return it->second;
    std::string name = safe_name(wish);
    for (int i = 2; !taken_.insert(name).second; ++i) name = wish + '_' + std::to_string(i);
    return globals_[key] = name;
}

void Types::restart() {
    used_.clear();
    seen_.clear();
    defined_.clear();
    written_.clear();
    for (std::string* s : {&forwards_, &own_types_, &header_types_, &entries_, &functions_, &prototypes_, &helpers_}) s->clear();
}

namespace {
constexpr std::array kScalars = std::to_array<std::pair<std::string_view, std::string_view>>({
    {"none", "void"}, {"none", "void"}, {"never", "void"}, {"void", "void"}, {"bool", "bool"},
    {"i8", "int8_t"}, {"i16", "int16_t"}, {"i32", "int32_t"}, {"i64", "int64_t"}, {"isize", "ptrdiff_t"},
    {"u8", "uint8_t"}, {"u16", "uint16_t"}, {"u32", "uint32_t"}, {"u64", "uint64_t"}, {"usize", "size_t"},
    {"f32", "float"}, {"f64", "double"}, {"str", "GijkStr"}, {"String", "GijkString"}, {"Region", "GijkRegion"},
    {"Pieces", "GijkPieces"}, {"rawptr", "void *"}, {"c_str", "const char *"}});
static_assert(kScalars.size() == type::LastPlain + 1);
} // namespace

bool Types::is_pointer(TypeId t) const {
    const TypeKind k = types_.kind(t);
    return (k == TypeKind::View || k == TypeKind::Inout) && types_.kind(types_.arg(t)) != TypeKind::Slice;
}

std::string Types::name_of(TypeId t) {
    if (t < kScalars.size()) return std::string(kScalars[t].first);
    switch (types_.kind(t)) {
    case TypeKind::View: case TypeKind::Inout:
        if (!is_pointer(t)) return struct_name(types_.arg(t));
        return (types_.kind(t) == TypeKind::View ? "View_" : "Inout_") + name_of(types_.arg(t));
    case TypeKind::Handle: return "Handle_" + name_of(types_.arg(t));
    default: return struct_name(t);
    }
}

std::string Types::struct_name(TypeId t) {
    const std::string key = "type " + std::to_string(t);
    if (const auto it = globals_.find(key); it != globals_.end()) return it->second;
    std::string wish;
    switch (types_.kind(t)) {
    case TypeKind::Optional: wish = "Optional"; break;
    case TypeKind::Result: wish = "Result"; break;
    case TypeKind::Slice: wish = "Slice"; break;
    case TypeKind::Array: wish = "Array" + std::to_string(types_.data(t)); break;
    case TypeKind::Tuple: wish = "Tuple"; break;
    case TypeKind::List: wish = "List"; break;
    case TypeKind::Map: wish = program_.is_set(t) ? "Set" : "Map"; break;
    case TypeKind::Pool: wish = "Pool"; break;
    case TypeKind::Struct: wish = names_.text(program_.structs[types_.data(t)].name); break;
    default: wish = names_.text(program_.enums[types_.data(t)].name); break;
    }
    for (std::size_t i = 0; i < types_.args(t).size(); ++i) wish += '_' + name_of(types_.arg(t, i));
    if (wish.size() > 100) wish = wish.substr(0, 100); // the number that global() adds keeps them apart
    return global(key, wish);
}

std::string Types::case_name(TypeId owner, std::uint32_t index) {
    const EnumDecl& e = program_.enums[types_.data(owner)];
    return global("case " + std::to_string(owner) + ' ' + std::to_string(index),
                  struct_name(owner) + '_' + std::string(names_.text(e.cases[index].name)));
}

std::string Types::tag(TypeId t, const std::string& place) const { return program_.is_plain_enum(t) ? place : member(place, "tag"); }

std::string Types::type(TypeId t) {
    if (t < kScalars.size()) return std::string(kScalars[t].second);
    switch (types_.kind(t)) {
    case TypeKind::View: case TypeKind::Inout: {
        if (!is_pointer(t)) return type(types_.arg(t));
        const std::string to = type(types_.arg(t));
        return (types_.kind(t) == TypeKind::View ? "const " : "") + declare(to, "*");
    }
    case TypeKind::Handle: return "GijkHandle";
    default:
        use(t);
        return struct_name(t);
    }
}

// ---- Definitions ----

void Types::use(TypeId t) {
    if (seen_.insert(t).second) used_.push_back(t);
}

std::string Types::definitions() {
    for (std::size_t i = 0; i < used_.size(); ++i) define(used_[i]); // the list grows while it runs
    return forwards_ + '\n' + own_types_ + entries_ + '\n' + functions_;
}

void Types::put_in_header(TypeId t) {
    if (t < kScalars.size() || !in_header_.insert(t).second) return;
    for (const TypeId a : std::vector<TypeId>(types_.args(t).begin(), types_.args(t).end())) put_in_header(a);
    if (types_.kind(t) == TypeKind::Struct)
        for (const Field& f : program_.structs[types_.data(t)].fields) put_in_header(program_.field_type(t, f));
    use(t);
}

std::string Types::enum_definition(TypeId t, const std::string& name) {
    const EnumDecl& d = program_.enums[types_.data(t)];
    const Ast& ast = program_.modules[d.module].ast;
    std::string cases;
    for (std::uint32_t i = 0; i < d.cases.size(); ++i)
        cases += comments_above(d.module, ast.span(d.cases[i].node).start, 1) + "    " + case_name(t, i) + (i == 0 ? " = 1" : "") + ",\n";
    return "enum " + name + " {\n" + cases + "}";
}

void Types::define(TypeId t) {
    if (t < kScalars.size() || !defined_.insert(t).second) return;
    const TypeKind k = types_.kind(t);
    if (k == TypeKind::View || k == TypeKind::Inout) {
        type(t);
        if (!is_pointer(t)) define(types_.arg(t));
        return;
    }
    if (k == TypeKind::Handle) return;
    const std::string name = struct_name(t);
    const std::vector<TypeId> args(types_.args(t).begin(), types_.args(t).end());
    use(t);
    for (const TypeId a : args) // a typedef of a number, which has no form that can come before it
        if (program_.is_plain_enum(a)) define(a);
    std::string& out_types = in_header_.contains(t) ? header_types_ : own_types_;
    if (program_.is_plain_enum(t)) {
        const EnumDecl& d = program_.enums[types_.data(t)];
        out_types += comments_above(d.module, program_.modules[d.module].ast.span(d.node).start, 0) + "typedef " + enum_definition(t, name) + ' ' + name + ";\n\n";
        return;
    }
    (in_header_.contains(t) ? header_types_ : forwards_) += "typedef struct " + name + ' ' + name + ";\n";
    const auto part = [&](TypeId of, const std::string& field) { // a value inside must be defined before
        define(of);
        return "    " + declare(type(of), field) + ";\n";
    };
    std::string out;
    switch (k) {
    case TypeKind::List: case TypeKind::Slice: {
        const std::string both = name + ", " + type(args[0]) + ")\n", what = k == TypeKind::List ? "LIST" : "SLICE";
        out_types += "GIJK_" + what + "_TYPE(" + both + '\n';
        functions_ += "GIJK_" + what + "_FUNCTIONS(" + both;
        return;
    }
    case TypeKind::Pool: {
        const std::string both = name + ", " + type(args[0]) + ")\n";
        out_types += "GIJK_POOL_TYPE(" + both + '\n';
        entries_ += "GIJK_POOL_SLOT(" + both;
        functions_ += "GIJK_POOL_FUNCTIONS(" + both;
        return;
    }
    case TypeKind::Map: {
        const std::string all = name + ", " + type(args[0]) + ", " + (args[1] == type::Void ? "GijkNothing" : type(args[1]));
        out_types += "GIJK_MAP_TYPE(" + all + ")\n\n";
        entries_ += "GIJK_MAP_ENTRY(" + all + ")\n";
        const bool text = args[0] == type::String || args[0] == type::Str;
        functions_ += "GIJK_MAP_FUNCTIONS(" + all + ", " + (text ? "GijkStr" : type(args[0])) + ", " + (text ? "gijk_hash_str" : "GIJK_HASH_NUMBER") +
                      ", " + (args[0] == type::String ? "GIJK_SAME_STRING" : text ? "GIJK_SAME_STR" : "GIJK_SAME_NUMBER") + ")\n";
        return;
    }
    case TypeKind::Optional: out = "    bool has;\n" + part(args[0], "value"); break;
    case TypeKind::Result: {
        const std::string good = args[0] == type::Void ? "" : "    " + part(args[0], "value");
        out = "    bool ok;\n    union {\n" + good + "    " + part(args[1], "error") + "    };\n";
        break;
    }
    case TypeKind::Array: out = part(args[0], "items[" + std::to_string(std::max(1u, types_.data(t))) + ']'); break;
    case TypeKind::Tuple:
        for (std::size_t i = 0; i < args.size(); ++i) out += part(args[i], '_' + std::to_string(i));
        break;
    case TypeKind::Struct: {
        const StructDecl& d = program_.structs[types_.data(t)];
        const Ast& ast = program_.modules[d.module].ast;
        for (const Field& f : d.fields) {
            out += comments_above(d.module, ast.span(f.node).start, 1);
            out += part(program_.field_type(t, f), field_name(f.name));
        }
        if (d.c_type.empty()) out_types += comments_above(d.module, ast.span(d.node).start, 0);
        else {
            std::string same = "sizeof(" + name + ") == sizeof(" + d.c_type + ')';
            for (std::size_t i = 0; i < d.fields.size(); ++i)
                same += " &&\n              offsetof(" + name + ", " + field_name(d.fields[i].name) + ") == offsetof(" + d.c_type + ", " + d.c_fields[i] + ')';
            functions_ += "static_assert(" + same + ", \"another layout than in C\");\n";
        }
        break;
    }
    default: {
        const EnumDecl& d = program_.enums[types_.data(t)];
        const Ast& ast = program_.modules[d.module].ast;
        std::string parts;
        for (const EnumCase& c : d.cases) {
            if (c.fields.empty()) continue;
            parts += "        struct {\n";
            for (const Field& f : c.fields) parts += "        " + part(program_.field_type(t, f), field_name(f.name));
            parts += "        } " + field_name(c.name) + ";\n";
        }
        const std::string cases = global("cases " + std::to_string(t), name + "_case");
        (header_cases_.contains(t) ? header_types_ : out_types) += enum_definition(t, cases) + ";\n\n";
        out = "    enum " + cases + " tag;\n    union {\n" + parts + "    } as;\n";
        out_types += comments_above(d.module, ast.span(d.node).start, 0);
        break;
    }
    }
    out_types += "struct " + name + " {\n" + out + "};\n\n";
}

// ---- Comments ----

std::string Types::comment(const Module& m, const Comment& c, int depth) const {
    std::string_view text = sources_.file(m.file).text().substr(c.start, c.end - c.start);
    if (text.starts_with("/*")) text = text.substr(2, text.size() - (text.ends_with("*/") ? 4 : 2));
    else text = text.substr(2);
    std::string out;
    while (true) {
        const std::size_t end = text.find('\n');
        std::string line(text.substr(0, end));
        while (!line.empty() && (line.back() == ' ' || line.back() == '\r' || line.back() == '\\')) {
            if (line.back() == '\\') { // C would make the next line a part of the comment
                line += '.';
                break;
            }
            line.pop_back();
        }
        for (char& ch : line)
            if (static_cast<unsigned char>(ch) < 0x20) ch = ' ';
        out += std::string(static_cast<std::size_t>(depth) * 4, ' ') + "//" + line + '\n';
        if (end == std::string_view::npos) return out;
        text = text.substr(end + 1);
    }
}

std::string Types::comments_above(std::uint32_t module, std::uint32_t start, int depth) const {
    const Module& m = program_.modules[module];
    const std::string_view text = sources_.file(m.file).text();
    std::string out;
    std::uint32_t next = start;
    for (std::size_t i = m.tokens.comments.size(); i-- > 0;) {
        const Comment& c = m.tokens.comments[i];
        if (c.end > start) continue;
        const std::string_view gap = text.substr(c.end, next - c.end);
        const bool close = gap.find_first_not_of(" \t\r\n") == std::string_view::npos && std::count(gap.begin(), gap.end(), '\n') <= 1;
        if (!close || !c.own_line) break;
        out.insert(0, comment(m, c, depth));
        next = c.start;
    }
    return out;
}

// ---- Functions for types ----

std::string Types::helper(TypeId t, std::string_view what) {
    const std::string wish = name_of(t) + '_' + std::string(what);
    const std::string name = global("helper " + std::to_string(t) + ' ' + std::string(what), wish);
    if (!written_.insert(name).second) return name;
    std::string signature;
    const std::string code = body(t, what, name, signature);
    prototypes_ += signature + ";\n";
    helpers_ += signature + " {\n" + code + "}\n\n";
    return name;
}

std::string Types::drop(TypeId t, const std::string& place) {
    if (t == type::String) return "gijk_string_drop(" + address(place) + ");";
    if (t == type::Region) return "gijk_region_close(" + address(place) + ");";
    return helper(t, "drop") + '(' + address(place) + ");";
}

std::string Types::copy(TypeId t, const std::string& place, const std::string& region, const std::string& here) {
    if (!needs_drop(t)) return place;
    if (t == type::String) return "gijk_str_copy(gijk_as_str(" + address(place) + "), " + region + ", " + here + ')';
    return helper(t, "copy") + '(' + address(place) + ", " + region + ", " + here + ')';
}

std::string Types::show(TypeId t, const std::string& to, const std::string& place, const std::string& here, bool inside) {
    const auto call = [&](const char* f, const std::string& value) { return std::string(f) + '(' + to + ", " + value + ", " + here + ");"; };
    if (is_pointer(t)) return show(types_.arg(t), to, follow(place), here, inside);
    if (is_integer(t)) return call(is_signed(t) ? "gijk_show_i64" : "gijk_show_u64", place);
    switch (types_.kind(t)) {
    case TypeKind::Bool: return call("gijk_show_bool", place);
    case TypeKind::F32: return call("gijk_show_f32", place);
    case TypeKind::F64: return call("gijk_show_f64", place);
    case TypeKind::Str: return call(inside ? "gijk_show_quoted" : "gijk_show_str", place);
    case TypeKind::String: return call(inside ? "gijk_show_quoted" : "gijk_show_str", "gijk_as_str(" + address(place) + ')');
    case TypeKind::View: case TypeKind::Inout: return helper(types_.arg(t), "show") + '(' + to + ", " + place + ", " + here + ");"; // a slice
    case TypeKind::Optional: {
        const TypeId item = types_.arg(t), seen = is_pointer(item) ? types_.arg(item) : item;
        const bool plain = !inside && (seen == type::Str || seen == type::String); // without quotes
        return helper(t, plain ? "show_plain" : "show") + '(' + to + ", " + address(place) + ", " + here + ");";
    }
    default: return helper(t, "show") + '(' + to + ", " + address(place) + ", " + here + ");";
    }
}

bool Types::can_be_invalid(TypeId t) {
    if (t == type::Bool || program_.is_plain_enum(t)) return true;
    if (types_.kind(t) == TypeKind::Array || types_.kind(t) == TypeKind::Slice) return can_be_invalid(types_.arg(t));
    if (types_.kind(t) != TypeKind::Struct) return false;
    for (const Field& f : program_.structs[types_.data(t)].fields)
        if (can_be_invalid(program_.field_type(t, f))) return true;
    return false;
}

std::string Types::valid(TypeId t, const std::string& place) {
    if (t == type::Bool) return "gijk_is_bool(" + address(place) + ')';
    if (types_.kind(t) == TypeKind::Enum) // the numbers start at 1
        return "((uint32_t)" + place + " - 1 < " + std::to_string(program_.enums[types_.data(t)].cases.size()) + ')';
    return helper(t, "valid") + '(' + address(place) + ')';
}

std::string Types::failed_allocation(TypeId result) {
    return '(' + type(result) + "){.ok = false, .error = " + case_name(types_.arg(result, 1), 0) + "}";
}

std::string Types::body(TypeId t, std::string_view what, const std::string& name, std::string& signature) {
    const TypeKind k = types_.kind(t);
    const std::vector<TypeId> args(types_.args(t).begin(), types_.args(t).end());
    const std::string self = type(t), at = ", const char *file, uint32_t line)", here = "file, line";
    const TypeId item = args.empty() ? TypeId{type::None} : args[0];
    const auto start = [&](const std::string& result, const std::string& params) { signature = "GIJK_FN " + declare(result, name) + '(' + params; };
    const auto optional = [&](TypeId of) { return types_.make(TypeKind::Optional, {of}); };
    const auto some = [&](TypeId of, const std::string& value) { return '(' + type(optional(of)) + "){true, " + value + '}'; };
    const auto none = [&](TypeId of) { return '(' + type(optional(of)) + "){}"; };
    // A view of a plain value is the value.
    const auto seen = [&](TypeId of, const std::string& place) { return types_.view(of) == of ? place : address(place); };
    const std::string each = "    for (size_t i = 0; i < value->len; ++i)";

    // Ends every item, but keeps the memory.
    const auto drop_items = [&](const std::string& last) -> std::string {
        if (k == TypeKind::Map) {
            std::string out;
            for (std::size_t i = 0; i < 2; ++i)
                if (args[i] != type::Void && needs_drop(args[i])) out += "        " + drop(args[i], i == 0 ? "value->entries[i].key" : "value->entries[i].value") + '\n';
            return (out.empty() ? "" : each + " {\n" + out + "    }\n") + last;
        }
        if (k == TypeKind::Pool) {
            const std::string end = needs_drop(item) ? "        if (value->slots[i].used) " + drop(item, "value->slots[i].item") + '\n' : "";
            const std::string free_it = what == "clear" ? "        if (value->slots[i].used) " + self + "_free_slot(value, (uint32_t)i);\n" : "";
            if (end.empty() && free_it.empty()) return last;
            return "    for (size_t i = 0; i < value->slot_count; ++i) {\n" + end + free_it + "    }\n" + last;
        }
        return (needs_drop(item) ? each + ' ' + drop(item, "value->items[i]") + '\n' : "") + last;
    };

    if (what == "drop") {
        start("void", self + " *value)");
        switch (k) {
        case TypeKind::List: case TypeKind::Map: case TypeKind::Pool: return drop_items("    " + self + "_release(value);\n");
        case TypeKind::Optional: return "    if (value->has) " + drop(item, "value->value") + '\n';
        case TypeKind::Result: {
            std::string out;
            if (needs_drop(args[0]) && args[0] != type::Void) out += "    if (value->ok) " + drop(args[0], "value->value") + '\n';
            if (needs_drop(args[1])) out += "    if (!value->ok) " + drop(args[1], "value->error") + '\n';
            return out;
        }
        case TypeKind::Array: return "    for (size_t i = " + std::to_string(types_.data(t)) + "; i-- > 0;) " + drop(item, "value->items[i]") + '\n';
        case TypeKind::Tuple: {
            std::string out;
            for (std::size_t i = args.size(); i-- > 0;)
                if (needs_drop(args[i])) out += "    " + drop(args[i], "value->_" + std::to_string(i)) + '\n';
            return out;
        }
        case TypeKind::Struct: {
            const StructDecl& d = program_.structs[types_.data(t)];
            std::string out;
            if (d.drop != kNoIndex) out += "    " + user_drop(t) + "(value);\n";
            for (std::size_t i = d.fields.size(); i-- > 0;) { // the last one first, as everywhere
                const TypeId f = program_.field_type(t, d.fields[i]);
                if (needs_drop(f)) out += "    " + drop(f, "value->" + field_name(d.fields[i].name)) + '\n';
            }
            return out;
        }
        default: {
            const EnumDecl& d = program_.enums[types_.data(t)];
            std::string out = "    switch (" + tag(t, "*value") + ") {\n";
            for (std::uint32_t c = 0; c < d.cases.size(); ++c) {
                out += "    case " + case_name(t, c) + ":\n";
                for (std::size_t i = d.cases[c].fields.size(); i-- > 0;) {
                    const Field& f = d.cases[c].fields[i];
                    const TypeId ft = program_.field_type(t, f);
                    if (needs_drop(ft)) out += "        " + drop(ft, "value->as." + field_name(d.cases[c].name) + '.' + field_name(f.name)) + '\n';
                }
                out += "        break;\n";
            }
            return out + "    }\n";
        }
        }
    }

    if (what == "copy") {
        const std::string end = ", GijkRegion *region" + at;
        if (k == TypeKind::Slice) {
            const std::string list = type(types_.make(TypeKind::List, {item}));
            start(list, self + " value" + end);
            return "    " + list + " result = " + list + "_with_capacity(value.len, region, file, line);\n    for (size_t i = 0; i < value.len; ++i) result.items[i] = " +
                   copy(item, "value.items[i]", "region", here) + ";\n    result.len = value.len;\n    return result;\n";
        }
        start(self, "const " + self + " *value" + end);
        switch (k) {
        case TypeKind::List:
            return "    " + self + " result = " + self + "_with_capacity(value->len, region, file, line);\n" + each + " result.items[i] = " +
                   copy(item, "value->items[i]", "region", here) + ";\n    result.len = value->len;\n    return result;\n";
        case TypeKind::Map: {
            const std::string key = copy(args[0], "value->entries[i].key", "region", here),
                              v = args[1] == type::Void ? "(GijkNothing){}" : copy(args[1], "value->entries[i].value", "region", here);
            const std::string look = args[0] == type::String ? "gijk_as_str(&value->entries[i].key)" : "value->entries[i].key";
            return "    " + self + " result = " + self + "_with_capacity(value->len, region, file, line);\n" + each + "\n        if (!" + self + "_try_put(&result, " + key + ", " + look + ", " + v +
                   ")) gijk_trap_memory(file, line);\n    return result;\n";
        }
        case TypeKind::Pool: // every handle works for the copy too
            return "    " + self + " result = " + self + "_with_capacity(value->slot_count, region, file, line);\n    for (size_t i = 0; i < value->slot_count; ++i) {\n        result.slots[i] = value->slots[i];\n"
                   "        if (value->slots[i].used) result.slots[i].item = " + copy(item, "value->slots[i].item", "region", here) +
                   ";\n    }\n    result.slot_count = value->slot_count;\n    result.len = value->len;\n    result.free = value->free;\n    return result;\n";
        default: break;
        }
        // The plain parts first, then everything that owns something.
        std::string out = "    " + self + " result = *value;\n";
        const auto part = [&](TypeId of, const std::string& path) {
            return needs_drop(of) ? "result" + path + " = " + copy(of, "value->" + path.substr(1), "region", here) + ";\n" : std::string();
        };
        if (k == TypeKind::Optional) out += "    if (value->has) " + part(item, ".value");
        else if (k == TypeKind::Array) out += "    for (size_t i = 0; i < " + std::to_string(types_.data(t)) + "; ++i) " + part(item, ".items[i]");
        else if (k == TypeKind::Tuple) {
            for (std::size_t i = 0; i < args.size(); ++i)
                if (needs_drop(args[i])) out += "    " + part(args[i], "._" + std::to_string(i));
        } else if (k == TypeKind::Struct) {
            for (const Field& f : program_.structs[types_.data(t)].fields)
                if (const TypeId ft = program_.field_type(t, f); needs_drop(ft)) out += "    " + part(ft, '.' + field_name(f.name));
        } else {
            const EnumDecl& d = program_.enums[types_.data(t)];
            out += "    switch (" + tag(t, "*value") + ") {\n";
            for (std::uint32_t c = 0; c < d.cases.size(); ++c) {
                out += "    case " + case_name(t, c) + ":\n";
                for (const Field& f : d.cases[c].fields)
                    if (const TypeId ft = program_.field_type(t, f); needs_drop(ft)) out += "        " + part(ft, ".as." + field_name(d.cases[c].name) + '.' + field_name(f.name));
                out += "        break;\n";
            }
            out += "    }\n";
        }
        return out + "    return result;\n";
    }

    if (what == "valid") { // does every bool and every enum have one of its values? C code may have written them
        start("bool", "const " + self + " *value)");
        std::string out;
        const auto fields = [&](const std::string& test) { out += (out.empty() ? "    return " : " &&\n           ") + test; };
        if (k == TypeKind::Array || k == TypeKind::Slice)
            return "    for (size_t i = 0; i < " + (k == TypeKind::Slice ? "value->len" : std::to_string(types_.data(t))) + "; ++i)\n        if (!" + valid(item, "value->items[i]") + ") return false;\n    return true;\n";
        if (k == TypeKind::Struct)
            for (const Field& f : program_.structs[types_.data(t)].fields)
                if (const TypeId ft = program_.field_type(t, f); can_be_invalid(ft)) fields(valid(ft, "value->" + field_name(f.name)));
        return out + ";\n";
    }

    if (what == "of_c") { // ?String of a text from C. None when it is null or not UTF-8
        start(self, "const char *c, const char *file, uint32_t line)");
        return "    if (c == nullptr) return " + none(type::String) + ";\n    const GijkStr text = {c, __builtin_strlen(c)};\n    if (!gijk_is_utf8(text)) return " +
               none(type::String) + ";\n    return " + some(type::String, "gijk_str_copy(text, nullptr, file, line)") + ";\n";
    }
    if (what == "of_raw") { // List<u8>
        start(self, "const void *c, size_t len, const char *file, uint32_t line)");
        return "    if (c == nullptr && len != 0) gijk_trap(\"there is nothing to copy: the address is null\", file, line);\n    return " + self + "_of((uint8_t *)c, len, nullptr, file, line);\n";
    }

    if (what == "show" || what == "show_plain") {
        start("void", "GijkString *to, " + (k == TypeKind::Slice ? self + " value" : "const " + self + " *value") + at);
        const auto text = [&](std::string_view s) { return "gijk_show_str(to, GIJK_STR(" + quoted(s) + "), file, line);"; };
        const auto fields = [&](const std::vector<Field>& all, const std::string& path, const std::string& indent) {
            std::string out;
            bool first = true;
            for (const Field& f : all) {
                out += indent + text((first ? "" : ", ") + std::string(names_.text(f.name)) + ": ") + '\n';
                out += indent + show(program_.field_type(t, f), "to", path + field_name(f.name), here, true) + '\n';
                first = false;
            }
            return out;
        };
        const std::string comma = "        if (i > 0) " + text(", ") + '\n';
        switch (k) {
        case TypeKind::List: case TypeKind::Slice: case TypeKind::Array: {
            const std::string arrow = k == TypeKind::Slice ? "value." : "value->";
            const std::string count = k == TypeKind::Array ? std::to_string(types_.data(t)) : arrow + "len";
            return "    " + text("[") + "\n    for (size_t i = 0; i < " + count + "; ++i) {\n" + comma + "        " +
                   show(item, "to", arrow + "items[i]", here, true) + "\n    }\n    " + text("]") + '\n';
        }
        case TypeKind::Map:
            if (args[1] == type::Void)
                return "    " + text("{") + '\n' + each + " {\n" + comma + "        " + show(args[0], "to", "value->entries[i].key", here, true) + "\n    }\n    " + text("}") + '\n';
            return "    " + text("{") + '\n' + each + " {\n" + comma + "        " + show(args[0], "to", "value->entries[i].key", here, true) + "\n        " +
                   text(": ") + "\n        " + show(args[1], "to", "value->entries[i].value", here, true) + "\n    }\n    " + text("}") + '\n';
        case TypeKind::Optional:
            return "    if (value->has) {\n        " + show(item, "to", "value->value", here, what == "show") + "\n    } else {\n        " + text("none") + "\n    }\n";
        case TypeKind::Tuple: {
            std::string out = "    " + text("(") + '\n';
            for (std::size_t i = 0; i < args.size(); ++i)
                out += (i == 0 ? "" : "    " + text(", ") + '\n') + "    " + show(args[i], "to", "value->_" + std::to_string(i), here, true) + '\n';
            return out + "    " + text(")") + '\n';
        }
        case TypeKind::Struct: {
            const StructDecl& d = program_.structs[types_.data(t)];
            const std::string word(names_.text(d.name));
            if (types_.data(t) == program_.date_time) {
                std::string parts;
                for (const Field& f : d.fields) parts += (parts.empty() ? "value->" : ", value->") + field_name(f.name);
                return "    gijk_show_date(to, (int64_t[]){" + parts + "}, file, line);\n";
            }
            if (program_.is_general_error(t)) return "    gijk_show_str(to, gijk_as_str(&value->message), file, line);\n";
            if (d.fields.empty()) return "    (void)value;\n    " + text(word + ".{}") + '\n';
            return "    " + text(word + ".{ ") + '\n' + fields(d.fields, "value->", "    ") + "    " + text(" }") + '\n';
        }
        default: {
            const EnumDecl& d = program_.enums[types_.data(t)];
            std::string out = "    switch (" + tag(t, "*value") + ") {\n";
            for (std::uint32_t c = 0; c < d.cases.size(); ++c) {
                const std::string word = std::string(names_.text(d.name)) + '.' + std::string(names_.text(d.cases[c].name));
                out += "    case " + case_name(t, c) + ":\n";
                if (types_.data(t) == program_.input_error || types_.data(t) == program_.number_error) {
                    // These are for people who type something, so they get a sentence. The order is that of std.hpp.
                    static constexpr const char* kInput[] = {"the input has ended", "the input is not text in UTF-8", "the input could not be read"};
                    static constexpr const char* kNumber[] = {"not_number", "too_large"};
                    if (types_.data(t) == program_.input_error) out += "        " + text(kInput[c]) + '\n';
                    else out += std::string("        gijk_show_") + kNumber[c] + "(to, gijk_as_str(&value->as." + field_name(d.cases[c].name) + ".text), file, line);\n";
                    out += "        break;\n";
                    continue;
                }
                if (d.cases[c].fields.empty()) out += "        " + text(word) + '\n';
                else out += "        " + text(word + '(') + '\n' + fields(d.cases[c].fields, "value->as." + field_name(d.cases[c].name) + '.', "        ") + "        " + text(")") + '\n';
                out += "        break;\n";
            }
            return out + "    }\n";
        }
        }
    }

    if (what == "clear") {
        start("void", self + " *value)");
        return drop_items(k == TypeKind::Map ? "    " + self + "_forget(value);\n" : k == TypeKind::Pool ? "" : "    value->len = 0;\n");
    }

    // ---- Lists ----

    if (what == "slice") {
        const std::string slice = type(types_.make(TypeKind::Slice, {item}));
        start(slice, "const " + self + " *value)");
        if (k == TypeKind::Array) return "    return (" + slice + "){(" + declare(type(item), "*") + ")value->items, " + std::to_string(types_.data(t)) + "};\n";
        return "    return (" + slice + "){value->items, value->len};\n";
    }
    if (what == "of_place") { // ?usize of a place, or SIZE_MAX when there is none
        start(self, "size_t at)");
        return "    return at == SIZE_MAX ? (" + self + "){} : (" + self + "){true, at};\n";
    }
    if (what == "sort") {
        // The loop comes from the runtime, once for every type.
        const std::string items = type(item);
        signature.clear();
        functions_ += "GIJK_SORT(" + name + "_items, " + items + ", " + (item == type::String ? "GIJK_LESS_STRING" : item == type::Str ? "GIJK_LESS_STR" : is_float(item) ? "GIJK_LESS_FLOAT" : "GIJK_LESS_NUMBER") + ")\n";
        start("void", self + " value" + at);
        return "    " + name + "_items(value.items, value.len, file, line);\n";
    }
    if (what == "check_equal") {
        start("void", declare(type(t), "got") + ", " + declare(type(t), "want") + at);
        if (t == type::Str) return "    gijk_check_text(got, want, file, line);\n";
        const std::string same = types_.kind(t) == TypeKind::Handle ? "gijk_handle_equal(got, want)" : "got == want";
        std::string out = "    if (" + same + ") return;\n    GijkString text = gijk_string_new(nullptr);\n    gijk_string_push(&text, GIJK_STR(\"the values are not equal\"), file, line);\n";
        if (program_.shows(t))
            out += "    gijk_string_push(&text, GIJK_STR(\"\\n  got:      \"), file, line);\n    " + show(t, "&text", "got", here, true) +
                   "\n    gijk_string_push(&text, GIJK_STR(\"\\n  expected: \"), file, line);\n    " + show(t, "&text", "want", here, true) + '\n';
        return out + "    gijk_check_failed(&text, file, line);\n";
    }
    if (what == "find" && k == TypeKind::Slice) {
        const TypeId place = optional(type::Usize);
        const bool text = item == type::String || item == type::Str;
        start(type(place), self + " value, " + (text ? "GijkStr look)" : declare(type(item), "look)")));
        const std::string same = item == type::String ? "GIJK_SAME_STRING(&value.items[i], look)" : text ? "GIJK_SAME_STR(&value.items[i], look)" :
                                 types_.kind(item) == TypeKind::Handle ? "gijk_handle_equal(value.items[i], look)" : "value.items[i] == look";
        return "    for (size_t i = 0; i < value.len; ++i)\n        if (" + same + ") return " + some(type::Usize, "i") + ";\n    return " + none(type::Usize) + ";\n";
    }
    if (what == "contains" && k == TypeKind::Slice) {
        const bool text = item == type::String || item == type::Str;
        start("bool", self + " value, " + (text ? "GijkStr look)" : declare(type(item), "look)")));
        return "    return " + helper(t, "find") + "(value, look).has;\n";
    }
    if (what == "join") {
        start("GijkString", self + " value, GijkStr between" + at);
        const std::string piece = item == type::String ? "gijk_as_str(&value.items[i])" : "value.items[i]";
        return "    GijkString out = gijk_string_new(nullptr);\n    for (size_t i = 0; i < value.len; ++i) {\n        if (i > 0) gijk_string_push(&out, between, file, line);\n"
               "        gijk_string_push(&out, " + piece + ", file, line);\n    }\n    return out;\n";
    }
    if (what == "get" && k == TypeKind::Slice) {
        const TypeId v = types_.view(item);
        start(type(optional(v)), self + " value, size_t i)");
        return "    if (i >= value.len) return " + none(v) + ";\n    return " + some(v, seen(item, "value.items[i]")) + ";\n";
    }
    if (what == "pop") {
        start(type(optional(item)), self + " *value)");
        return "    if (value->len == 0) return " + none(item) + ";\n    return " + some(item, "value->items[--value->len]") + ";\n";
    }
    if (what == "parse") {
        const TypeId r = types_.make(TypeKind::Result, {t, types_.make(TypeKind::Enum, {}, program_.number_error)});
        start(type(r), "GijkStr text" + at);
        std::string out = "    text = gijk_str_trim(text);\n";
        if (is_float(t)) out += "    double number = 0;\n    const int why = gijk_parse_float(text, " + std::string(t == type::F32 ? "true" : "false") + ", &number);\n";
        else if (is_signed(t)) out += "    const uint64_t most = UINT64_MAX >> (65 - 8 * sizeof(" + self + "));\n    uint64_t number = 0;\n    const int why = gijk_parse_whole(text, most, most + 1, &number);\n";
        else out += "    uint64_t number = 0;\n    const int why = gijk_parse_whole(text, (" + self + ")-1, 0, &number);\n";
        out += "    if (why == 0) return (" + type(r) + "){.ok = true, .value = (" + self + ")number};\n    " + type(r) + " out = {.ok = false};\n";
        const TypeId error = types_.arg(r, 1);
        for (std::uint32_t c = 0; c < 2; ++c) {
            const std::string code = "out.error = (" + type(error) + "){.tag = " + case_name(error, c) + ", .as." + field_name(program_.enums[program_.number_error].cases[c].name) +
                                     ".text = gijk_str_copy(text, nullptr, file, line)};\n";
            out += (c == 0 ? "    if (why == 1) " : "    else ") + code;
        }
        return out + "    return out;\n";
    }
    const TypeId alloc_error = types_.make(TypeKind::Enum, {}, program_.alloc_error);
    if (what == "try_append_item" || what == "try_push") {
        const TypeId r = types_.make(TypeKind::Result, {type::Void, alloc_error});
        const bool text = what == "try_push";
        start(type(r), self + " *value, " + (text ? "GijkStr text)" : declare(type(item), "item)")));
        const std::string end = !text && needs_drop(item) ? "    " + drop(item, "item") + '\n' : "";
        return "    if (" + (text ? "gijk_string_try_push(value, text)" : self + "_try_append(value, item)") + ") return (" + type(r) + "){.ok = true};\n" + end +
               "    return " + failed_allocation(r) + ";\n";
    }

    // ---- Maps ----

    if (k == TypeKind::Map) {
        const TypeId key = args[0], v = args[1];
        const bool text = key == type::String;
        const std::string look = text ? "GijkStr look" : declare(type(key), "look"), looked = text ? "gijk_as_str(&key)" : "key";
        const std::string find = "    const size_t i = " + self + "_find(value, ";
        const std::string entry = "value->entries[i]";
        if (what == "add_item") {
            start("bool", self + " *value, " + declare(type(key), "key") + at);
            const std::string end = needs_drop(key) ? "        " + drop(key, "key") + '\n' : "";
            return find + looked + ");\n    if (i != SIZE_MAX) {\n" + end + "        return false;\n    }\n    if (!" + self + "_try_put(value, key, " + looked +
                   ", (GijkNothing){})) gijk_trap_memory(file, line);\n    return true;\n";
        }
        if (what == "remove_item") {
            start("bool", self + " *value, " + look + ')');
            const std::string take = needs_drop(key) ? "    " + self + "_Entry old = " + self + "_take(value, i);\n    " + drop(key, "old.key") + '\n' : "    " + self + "_take(value, i);\n";
            return find + "look);\n    if (i == SIZE_MAX) return false;\n" + take + "    return true;\n";
        }
        if (what == "union" || what == "common" || what == "without") {
            start(self, "const " + self + " *value, const " + self + " *other" + at);
            const std::string put = "if (!" + self + "_try_put(&out, " + copy(key, "from->entries[i].key", "nullptr", here) + ", KEY, (GijkNothing){})) gijk_trap_memory(file, line);\n";
            const std::string from_key = text ? "gijk_as_str(&from->entries[i].key)" : "from->entries[i].key";
            std::string with_key = put;
            with_key.replace(with_key.find("KEY"), 3, from_key);
            const auto loop = [&](const std::string& test) {
                return "    for (size_t i = 0; i < from->len; ++i)\n        " + (test.empty() ? "" : "if (" + self + "_find(" + test + ' ') + with_key;
            };
            std::string out = "    const " + self + " *from = value;\n    " + self + " out = " + (what == "union" ? copy(t, "*value", "nullptr", here) : self + "_new(nullptr)") + ";\n";
            if (what == "union") return out + "    from = other;\n" + loop("&out, " + from_key + ") == SIZE_MAX)") + "    return out;\n";
            return out + loop("other, " + from_key + (what == "common" ? ") != SIZE_MAX)" : ") == SIZE_MAX)")) + "    return out;\n";
        }
        if (what == "insert" || what == "try_insert") {
            const bool tries = what == "try_insert";
            const TypeId old = optional(v), result = tries ? types_.make(TypeKind::Result, {old, alloc_error}) : old;
            const auto give = [&](const std::string& x) { return "return " + (tries ? '(' + type(result) + "){.ok = true, .value = " + x + '}' : x) + ";\n"; };
            start(type(result), self + " *value, " + declare(type(key), "key") + ", " + declare(type(v), "item") + (tries ? ")" : at));
            std::string out = find + looked + ");\n    if (i != SIZE_MAX) {\n        " + declare(type(v), "old") + " = " + entry + ".value;\n        " + entry + ".value = item;\n";
            if (needs_drop(key)) out += "        " + drop(key, "key") + '\n';
            out += "        " + give(some(v, "old")) + "    }\n    if (!" + self + "_try_put(value, key, " + looked + ", item)) ";
            if (!tries) return out + "gijk_trap_memory(file, line);\n    " + give(none(v));
            out += "{\n";
            if (needs_drop(v)) out += "        " + drop(v, "item") + '\n';
            if (needs_drop(key)) out += "        " + drop(key, "key") + '\n';
            return out + "        return " + failed_allocation(result) + ";\n    }\n    " + give(none(v));
        }
        if (what == "get" || what == "get_mut") {
            const bool changes = what == "get_mut";
            const TypeId of = changes ? types_.make(TypeKind::Inout, {v}) : types_.view(v);
            start(type(optional(of)), "const " + self + " *value, " + look + ')');
            return find + "look);\n    if (i == SIZE_MAX) return " + none(of) + ";\n    return " + some(of, changes ? address(entry + ".value") : seen(v, entry + ".value")) + ";\n";
        }
        if (what == "contains") {
            start("bool", "const " + self + " *value, " + look + ')');
            return "    return " + self + "_find(value, look) != SIZE_MAX;\n";
        }
        if (what == "remove") {
            start(type(optional(v)), self + " *value, " + look + ')');
            return find + "look);\n    if (i == SIZE_MAX) return " + none(v) + ";\n    " + self + "_Entry entry = " + self + "_take(value, i);\n" +
                   (needs_drop(key) ? "    " + drop(key, "entry.key") + '\n' : "") + "    return " + some(v, "entry.value") + ";\n";
        }
        // add: a missing number starts at 0, and the key is copied only when it is new.
        start("void", self + " *value, " + look + ", " + declare(type(v), "n") + at);
        const std::string sum = is_float(v) ? entry + ".value + n" : "gijk_" + name_of(v) + "_add(" + entry + ".value, n, file, line)";
        return find + "look);\n    if (i != SIZE_MAX) {\n        " + entry + ".value = " + sum + ";\n        return;\n    }\n    if (!" + self + "_try_put(value, " +
               (text ? "gijk_str_copy(look, value->region, file, line)" : "look") + ", look, n)) gijk_trap_memory(file, line);\n";
    }

    // ---- Pools ----

    if (what == "remove") {
        start(type(optional(item)), self + " *value, GijkHandle handle)");
        return "    " + declare(type(item), "*slot") + " = " + self + "_find(value, handle);\n    if (slot == nullptr) return " + none(item) + ";\n    " +
               declare(type(item), "item") + " = *slot;\n    " + self + "_free_slot(value, handle.index);\n    return " + some(item, "item") + ";\n";
    }
    const bool changes = what == "get_mut";
    const TypeId of = changes ? types_.make(TypeKind::Inout, {item}) : types_.view(item);
    start(type(optional(of)), "const " + self + " *value, GijkHandle handle)");
    return "    " + declare(type(item), "*slot") + " = " + self + "_find(value, handle);\n    if (slot == nullptr) return " + none(of) + ";\n    return " +
           some(of, changes ? "slot" : seen(item, "*slot")) + ";\n";
}

} // namespace gijk::c
