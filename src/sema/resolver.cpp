#include "sema/resolver.hpp"

#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"
#include "sema/literals.hpp"
#include "sema/std.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

namespace gijk {
namespace {

constexpr std::uint32_t kCore = 1; // the module that every file knows

struct Plain {
    std::string_view name;
    TypeId type;
};
constexpr Plain kPlainTypes[] = {
    {"bool", type::Bool}, {"void", type::Void}, {"str", type::Str}, {"String", type::String}, {"Region", type::Region},
    {"i8", id_of(TypeKind::I8)}, {"i16", id_of(TypeKind::I16)}, {"i32", id_of(TypeKind::I32)}, {"i64", type::I64},
    {"isize", id_of(TypeKind::Isize)}, {"u8", type::U8}, {"u16", id_of(TypeKind::U16)}, {"u32", type::U32},
    {"u64", type::U64}, {"usize", type::Usize}, {"f32", type::F32}, {"f64", type::F64}};

struct WithArgs {
    std::string_view name;
    TypeKind kind;
    std::size_t count;
};
constexpr WithArgs kContainers[] = {
    {"List", TypeKind::List, 1}, {"Map", TypeKind::Map, 2}, {"Pool", TypeKind::Pool, 1}, {"Handle", TypeKind::Handle, 1}};

// Types of the plan that come in a later phase.
constexpr std::string_view kLaterTypes[] = {"Set", "vec", "StackRegion", "rawptr", "c_int", "c_str", "Sandbox", "BoxPtr",
                                            "Unchecked", "FastHash", "Mutex", "Atomic", "Channel", "Hasher", "Ordering"};

// Functions of `std.fs` and `std.io` that come in a later step.
constexpr std::string_view kLaterFunctions[] = {"write_text", "append_text", "exists", "remove", "make_dir",
                                                "list_dir",   "glob",        "ask",    "read_line"};

constexpr std::string_view kAttributes[] = {
    "export_c", "export_js", "c_import", "ffi_safe", "trusted", "packed", "align", "without", "baremetal",
    "entry", "interrupt", "cpu", "constant_time", "receipt", "test"};

struct Foreign {
    std::string_view word, gijk;
};
constexpr Foreign kForeign[] = {{"True", "true"}, {"False", "false"}, {"None", "none"}, {"null", "none"}, {"nil", "none"},
                                {"int", "i64"}, {"float", "f64"}, {"double", "f64"}, {"string", "String"}, {"char", "str"},
                                {"list", "List"}, {"dict", "Map"}, {"Dict", "Map"}, {"boolean", "bool"},
                                {"len", "xs.len"}, {"range", "0..n"}, {"println", "print"}, {"this", "self"},
                                {"Option", "?T"}, {"Vec", "List"}, {"HashMap", "Map"}, {"uint", "u64"}, {"byte", "u8"}};

template <std::size_t N> bool one_of(std::string_view word, const std::string_view (&list)[N]) {
    return std::find(std::begin(list), std::end(list), word) != std::end(list);
}

std::size_t distance(std::string_view a, std::string_view b) {
    std::vector<std::size_t> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (std::size_t i = 1; i <= a.size(); ++i) {
        std::size_t corner = row[0];
        row[0] = i;
        for (std::size_t j = 1; j <= b.size(); ++j) {
            const std::size_t old = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, corner + (a[i - 1] == b[j - 1] ? 0 : 1)});
            corner = old;
        }
    }
    return row[b.size()];
}

} // namespace

std::string closest(std::string_view wanted, std::span<const std::string_view> known) {
    std::size_t best = std::max<std::size_t>(1, (wanted.size() + 1) / 3);
    std::string_view found;
    for (const std::string_view k : known) {
        if (k.empty() || k == "_" || k == wanted) continue;
        if (k.size() > wanted.size() + best || wanted.size() > k.size() + best) continue;
        const std::size_t d = distance(wanted, k);
        if (d <= best && d < k.size() && (found.empty() || d < best)) {
            best = d;
            found = k;
        }
    }
    return wanted.size() < 2 ? std::string() : std::string(found);
}

std::string_view Resolver::text(std::uint32_t module, NodeIdx node) const {
    const Span s = ast(module).span(node);
    return sources_.file(s.file).text().substr(s.start, s.end - s.start);
}

// ---- Files ----

void Resolver::read_module(FileId file, std::string name, bool is_std) {
    Module m;
    m.file = file;
    m.name = std::move(name);
    m.is_std = is_std;
    m.tokens = lex(sources_, file, names_, diag_);
    m.ast = parse(sources_, file, m.tokens, diag_);
    m.info.resize(m.ast.size());
    program_.modules.push_back(std::move(m));
}

void Resolver::load(FileId main) {
    const std::string_view path = sources_.file(main).name();
    const std::size_t slash = path.find_last_of("/\\");
    root_ = std::string(path.substr(0, slash == std::string_view::npos ? 0 : slash + 1));
    std::string stem(path.substr(root_.size()));
    done_.emplace(stem, 0);
    if (stem.ends_with(".gijk")) stem.resize(stem.size() - 5);
    read_module(main, stem, false);
    read_module(*sources_.add("<std>", std::string(kStdCore)), "std", true);
    for (std::uint32_t m = 0; m < program_.modules.size(); ++m) imports(m);
    if (diag_.has_errors()) return; // the trees may have holes

    for (std::uint32_t m = 0; m < program_.modules.size(); ++m) declare_all(m);
    for (std::uint32_t i = 0; i < program_.structs.size(); ++i) struct_body(i);
    for (std::uint32_t i = 0; i < program_.enums.size(); ++i) enum_body(i);
    for (std::uint32_t i = 0; i < program_.structs.size(); ++i) {
        const TypeId whole = program_.types.make(TypeKind::Struct, i, std::vector<TypeId>(program_.structs[i].params));
        for (Field& f : program_.structs[i].fields)
            if (contains_itself(f.type, whole, 0)) {
                diag_.report(msg("E0264"), ast(program_.structs[i].module).span(f.node), {name(whole)});
                f.type = type::Error;
            }
    }
    for (std::uint32_t i = 0; i < program_.enums.size(); ++i) {
        const TypeId whole = program_.types.make(TypeKind::Enum, i, std::vector<TypeId>(program_.enums[i].params));
        for (EnumCase& c : program_.enums[i].cases)
            for (Field& f : c.fields)
                if (contains_itself(f.type, whole, 0)) {
                    diag_.report(msg("E0264"), ast(program_.enums[i].module).span(f.node), {name(whole)});
                    f.type = type::Error;
                }
    }
    for (FnDecl& f : program_.functions) signature(f);
    for (std::uint32_t i = 0; i < program_.consts.size(); ++i) constant(i);
}

void Resolver::imports(std::uint32_t module) {
    const std::vector<NodeIdx> top(ast(module).children(ast(module).root).begin(), ast(module).children(ast(module).root).end());
    for (const NodeIdx n : top) {
        if (ast(module).kind(n) != NodeKind::Import) continue;
        const NodeIdx path = ast(module).child(n, 0);
        if (ast(module).kind(path) != NodeKind::Path) continue;
        const Span at = ast(module).span(path);
        std::string file, dotted;
        SymId last = SymId::Empty;
        for (const NodeIdx part : ast(module).children(path)) {
            last = ast(module).name(part);
            file += (file.empty() ? "" : "/") + std::string(names_.text(last));
            dotted += (dotted.empty() ? "" : ".") + std::string(names_.text(last));
        }
        const bool from_std = dotted.starts_with("std.") || dotted == "std";
        const std::string key = from_std ? '<' + dotted + '>' : file + ".gijk";
        auto it = done_.find(key);
        if (it == done_.end()) {
            std::optional<std::string> source;
            if (from_std) {
                if (dotted == "std.fs") source = std::string(kStdFs);
                else if (dotted == "std.io") source = std::string(kStdIo);
                if (!source) {
                    diag_.report(msg("E0207"), at, {dotted});
                    continue;
                }
            } else {
                source = read_(root_ + key);
                if (!source) {
                    diag_.report(msg("E0206"), at, {dotted, root_ + key});
                    continue;
                }
            }
            const std::optional<FileId> id = sources_.add(from_std ? key : root_ + key, std::move(*source));
            if (!id) {
                diag_.report(msg("E0906"), at, {root_ + key});
                continue;
            }
            it = done_.emplace(key, static_cast<std::uint32_t>(program_.modules.size())).first;
            read_module(*id, std::string(names_.text(last)), from_std);
        }
        declare(module, ast(module).children(path).back(), {RefKind::Module, it->second, false, false, at});
    }
}

// ---- Names ----

void Resolver::declare(std::uint32_t module, NodeIdx node, Declared d) {
    const SymId n = ast(module).name(node);
    d.at = ast(module).span(node);
    const auto [it, fresh] = program_.modules[module].names.emplace(n, d);
    if (fresh) return;
    if (d.kind == RefKind::Module && it->second.kind == RefKind::Module && it->second.index == d.index) return; // twice
    diag_.report(msg("E0204"), d.at, {std::string(names_.text(n))}).note(0, it->second.at);
}

void Resolver::attributes(NodeIdx node, const Ast& tree, FnDecl* f) {
    for (const NodeIdx a : tree.children(node)) {
        const NodeIdx n = tree.child(a, 0);
        const std::string word(names_.text(tree.name(n)));
        if (word == "export_c") {
            if (f == nullptr) diag_.report(msg("E0335"), tree.span(a), {'@' + word});
            else if (f->export_c) diag_.report(msg("E0335", "twice"), tree.span(a), {'@' + word});
            else if (tree.has(a, flag::Parens)) diag_.report(msg("E0335", "values"), tree.span(a), {'@' + word}).fix(tree.span(a), '@' + word);
            else f->export_c = true;
        } else if (one_of(word, kAttributes)) {
            not_yet(tree.span(a), '@' + word);
        } else {
            diag_.report(msg("E0209"), tree.span(n), {word});
        }
    }
}

std::vector<TypeId> Resolver::generics(std::uint32_t module, NodeIdx node) {
    std::vector<TypeId> out;
    if (node == kNoNode) return out;
    const Ast& tree = ast(module);
    for (const NodeIdx p : tree.children(node)) {
        if (tree.has(p, flag::Comptime)) {
            not_yet(tree.span(p), "comptime");
            continue;
        }
        if (tree.children(p).size() > 1) not_yet(tree.span(p), "a contract after `:`");
        const SymId n = tree.name(tree.child(p, 0));
        for (const TypeId old : out)
            if (program_.type_params[program_.types.data(old)] == n)
                diag_.report(msg("E0204"), tree.span(p), {std::string(names_.text(n))}).note(0, tree.span(node));
        program_.type_params.push_back(n);
        out.push_back(program_.types.make(TypeKind::Param, {}, static_cast<std::uint32_t>(program_.type_params.size() - 1)));
    }
    return out;
}

std::uint32_t Resolver::function(std::uint32_t module, NodeIdx node, std::uint32_t owner) {
    const Ast& tree = ast(module);
    if (tree.has(node, flag::Comptime)) not_yet(tree.span(node), "comptime");
    const NodeIdx sig = tree.child(node, 1);
    FnDecl f;
    attributes(tree.child(node, 0), tree, owner == kNoIndex ? &f : nullptr);
    f.module = module;
    f.node = node;
    f.name = tree.name(tree.child(sig, 0));
    f.pub = tree.has(node, flag::Pub);
    f.owner = owner;
    if (owner != kNoIndex) f.type_params = program_.structs[owner].params;
    for (const TypeId p : generics(module, tree.child(sig, 1))) f.type_params.push_back(p);
    program_.functions.push_back(std::move(f));
    return static_cast<std::uint32_t>(program_.functions.size() - 1);
}

void Resolver::declare_all(std::uint32_t module) {
    const Ast& tree = ast(module);
    for (const NodeIdx n : tree.children(tree.root)) {
        const bool pub = tree.has(n, flag::Pub);
        const Declared d{RefKind::None, 0, false, pub, {}};
        const auto with = [&](RefKind kind, std::size_t index, bool is_enum = false) {
            Declared made = d;
            made.kind = kind;
            made.index = static_cast<std::uint32_t>(index);
            made.is_enum = is_enum;
            return made;
        };
        switch (tree.kind(n)) {
        case NodeKind::Fn: {
            const std::uint32_t f = function(module, n, kNoIndex);
            declare(module, tree.child(tree.child(n, 1), 0), with(RefKind::Function, f));
            break;
        }
        case NodeKind::Struct: {
            attributes(tree.child(n, 0), tree, nullptr);
            StructDecl s;
            s.module = module;
            s.node = n;
            s.name = tree.name(tree.child(n, 1));
            s.pub = pub;
            s.params = generics(module, tree.child(n, 2));
            if (program_.modules[module].is_std && names_.text(s.name) == "Error")
                program_.general_error = static_cast<std::uint32_t>(program_.structs.size());
            program_.structs.push_back(std::move(s));
            declare(module, tree.child(n, 1), with(RefKind::Type, program_.structs.size() - 1));
            break;
        }
        case NodeKind::Enum: {
            attributes(tree.child(n, 0), tree, nullptr);
            EnumDecl e;
            e.module = module;
            e.node = n;
            e.name = tree.name(tree.child(n, 1));
            e.pub = pub;
            e.params = generics(module, tree.child(n, 2));
            program_.enums.push_back(std::move(e));
            declare(module, tree.child(n, 1), with(RefKind::Type, program_.enums.size() - 1, true));
            break;
        }
        case NodeKind::Const: {
            attributes(tree.child(n, 0), tree, nullptr);
            ConstDecl c;
            c.module = module;
            c.node = n;
            c.name = tree.name(tree.child(n, 1));
            c.pub = pub;
            program_.consts.push_back(std::move(c));
            declare(module, tree.child(n, 1), with(RefKind::Const, program_.consts.size() - 1));
            break;
        }
        case NodeKind::Contract: not_yet(tree.span(tree.child(n, 1)), "contract"); break;
        case NodeKind::Extern: not_yet(tree.span(tree.child(n, 1)), "extern"); break;
        default: break;
        }
    }
}

const Declared* Resolver::find(std::uint32_t module, SymId name) const {
    const auto& own = program_.modules[module].names;
    if (const auto it = own.find(name); it != own.end()) return &it->second;
    if (module == kCore) return nullptr;
    const auto& core = program_.modules[kCore].names;
    const auto it = core.find(name);
    if (it == core.end()) return nullptr;
    // Its functions are only for std.
    return it->second.kind == RefKind::Type || program_.modules[module].is_std ? &it->second : nullptr;
}

const Declared* Resolver::find_in_module(std::uint32_t module, SymId name, std::uint32_t from, Span at) {
    const Module& m = program_.modules[module];
    const auto it = m.names.find(name);
    const std::string word(names_.text(name));
    if (it == m.names.end() || it->second.kind == RefKind::Module) {
        if (m.is_std && one_of(word, kLaterFunctions)) return not_yet(at, m.name + "." + word + "()"), nullptr;
        std::vector<std::string_view> known;
        for (const auto& [n, d] : m.names)
            if (d.pub) known.push_back(names_.text(n));
        std::sort(known.begin(), known.end());
        const std::string near = closest(word, known);
        if (near.empty()) diag_.report(msg("E0270"), at, {m.name, word});
        else diag_.report(msg("E0202"), at, {word, near}).fix(at, near);
        return nullptr;
    }
    if (!it->second.pub && module != from) {
        diag_.report(msg("E0208"), at, {word, m.name}).note(0, it->second.at);
        return nullptr;
    }
    return &it->second;
}

bool Resolver::is_later_type(std::string_view word) { return one_of(word, kLaterTypes); }

void Resolver::unknown_name(std::uint32_t module, SymId name, Span at, std::span<const SymId> locals, bool a_type) {
    const std::string word(names_.text(name));
    if (one_of(word, kLaterTypes)) return not_yet(at, word);
    for (const Foreign& f : kForeign)
        if (f.word == word) return void(diag_.report(msg("E0203"), at, {word, std::string(f.gijk)}));
    std::vector<std::string_view> known;
    for (const SymId l : locals) known.push_back(names_.text(l));
    std::vector<std::string_view> declared;
    for (const std::uint32_t m : {module, kCore})
        for (const auto& [n, d] : program_.modules[m].names)
            if ((d.kind == RefKind::Type || !a_type) && (m == module || d.kind == RefKind::Type)) declared.push_back(names_.text(n));
    std::sort(declared.begin(), declared.end());
    known.insert(known.end(), declared.begin(), declared.end());
    if (a_type) {
        for (const Plain& p : kPlainTypes) known.push_back(p.name);
        for (const WithArgs& c : kContainers) known.push_back(c.name);
    } else {
        known.push_back("print");
    }
    const std::string near = closest(word, known);
    if (near.empty()) diag_.report(a_type ? msg("E0268") : msg("E0201"), at, {word});
    else diag_.report(msg("E0202"), at, {word, near}).fix(at, near);
}

// ---- Types ----

TypeId Resolver::named_type(const Place& place, std::span<const NodeIdx> path, NodeIdx args_node, bool in_value) {
    const Ast& tree = ast(place.module);
    const SymId first = tree.name(path[0]);
    const Span at{tree.file, tree.span(path[0]).start, tree.span(path.back()).end};
    std::vector<TypeId> args;
    const auto read_args = [&](std::size_t count, const std::string& of) {
        if (args_node == kNoNode) {
            if (count > 0 && !in_value) {
                diag_.report(msg("E0265"), at, {of, std::to_string(count), "0"});
                args.assign(count, type::Error);
                return false;
            }
            for (std::size_t i = 0; i < count; ++i) args.push_back(program_.types.new_var(VarKind::Any));
            return true;
        }
        const std::vector<NodeIdx> nodes(tree.children(args_node).begin(), tree.children(args_node).end());
        for (const NodeIdx a : nodes) {
            if (tree.kind(a) == NodeKind::Number) {
                diag_.report(msg("E0268"), tree.span(a), {std::string(text(place.module, a))});
                args.push_back(type::Error);
            } else {
                args.push_back(type_of(place, a));
            }
        }
        if (args.size() == count) return true;
        diag_.report(msg("E0265"), tree.span(args_node), {of, std::to_string(count), std::to_string(args.size())});
        args.resize(count, type::Error);
        return false;
    };

    const Declared* d = nullptr;
    if (path.size() == 1) {
        for (const TypeId p : place.params)
            if (program_.type_params[program_.types.data(p)] == first) {
                read_args(0, name(p));
                return p;
            }
        d = find(place.module, first);
        if (d == nullptr) {
            const std::string_view word = names_.text(first);
            for (const Plain& p : kPlainTypes)
                if (p.name == word) {
                    read_args(0, std::string(word));
                    return p.type;
                }
            for (const WithArgs& c : kContainers)
                if (c.name == word) {
                    read_args(c.count, std::string(word));
                    if (c.kind == TypeKind::Map && !in_value) {
                        const TypeId key = program_.types.shallow(args[0]);
                        if (is_float(key) || program_.types.kind(key) > TypeKind::Pieces || key == type::Void || key == type::Region) {
                            const TypeKind k = program_.types.kind(key);
                            if (k != TypeKind::Var && key != type::Error)
                                diag_.report(msg("E0260"), at, {name(key)});
                        }
                    }
                    return program_.types.make(c.kind, 0, args);
                }
            return type::None;
        }
    } else if (path.size() == 2) {
        const Declared* m = find(place.module, first);
        if (m == nullptr || m->kind != RefKind::Module) return type::None;
        d = find_in_module(m->index, tree.name(path[1]), place.module, tree.span(path[1]));
        if (d == nullptr) return type::Error;
    }
    if (d == nullptr || d->kind != RefKind::Type) return type::None;
    const std::uint32_t index = d->index;
    const bool is_enum = d->is_enum;
    const std::vector<TypeId> params = is_enum ? program_.enums[index].params : program_.structs[index].params;
    if (args_node == kNoNode && !is_enum && index == place.owner) args = params; // `Box` inside Box<T>
    else read_args(params.size(), std::string(names_.text(tree.name(path.back()))));
    return program_.types.make(is_enum ? TypeKind::Enum : TypeKind::Struct, index, args);
}

TypeId Resolver::type_of(const Place& place, NodeIdx node) {
    const Ast& tree = ast(place.module);
    TypeTable& types = program_.types;
    const auto inner = [&](std::size_t i = 0) { return type_of(place, tree.child(node, i)); };
    const auto no_slice = [&](TypeId t, std::size_t i = 0) {
        if (types.kind(t) != TypeKind::Slice) return t;
        const Span at = tree.span(tree.child(node, i));
        diag_.report(msg("E0266"), at, {name(t)}).fix({at.file, at.start, at.start}, "view ");
        return type::Error;
    };
    switch (tree.kind(node)) {
    case NodeKind::OptionalType: return types.make(TypeKind::Optional, {no_slice(inner())});
    case NodeKind::ViewType: return types.view(inner());
    case NodeKind::InoutType: return types.make(TypeKind::Inout, {inner()});
    case NodeKind::SliceType: return types.make(TypeKind::Slice, {no_slice(inner())});
    case NodeKind::ArrayType: {
        const TypeId t = no_slice(inner());
        return types.make(TypeKind::Array, {t}, length(place, tree.child(node, 1)));
    }
    case NodeKind::TupleType: {
        std::vector<TypeId> items;
        for (std::size_t i = 0; i < tree.children(node).size(); ++i) items.push_back(no_slice(inner(i), i));
        return items.size() == 1 ? items[0] : types.make(TypeKind::Tuple, 0, items);
    }
    case NodeKind::ErrorType:
        diag_.report(msg("E0267"), tree.span(node));
        return type::Error;
    case NodeKind::NamedType: {
        const NodeIdx path = tree.child(node, 0);
        const std::vector<NodeIdx> parts(tree.children(path).begin(), tree.children(path).end());
        const TypeId t = named_type(place, parts, tree.child(node, 1), false);
        if (t != type::None) return t;
        const Declared* d = find(place.module, tree.name(parts[0]));
        if (parts.size() > 1 && d == nullptr) unknown_name(place.module, tree.name(parts[0]), tree.span(parts[0]), {}, false);
        else if (d != nullptr) diag_.report(msg("E0268"), tree.span(path), {std::string(text(place.module, path))});
        else unknown_name(place.module, tree.name(parts[0]), tree.span(parts[0]), {}, true);
        return type::Error;
    }
    case NodeKind::AnyType: not_yet(tree.span(node), "any"); return type::Error;
    case NodeKind::FnType: not_yet(tree.span(node), "a function as a type"); return type::Error;
    default: return type::Error;
    }
}

bool Resolver::contains_itself(TypeId t, TypeId whole, unsigned depth) {
    if (t == whole) return true;
    if (depth > program_.structs.size() + program_.enums.size() + 64) return false; // another type repeats; it reports it
    TypeTable& types = program_.types;
    switch (types.kind(t)) {
    case TypeKind::Optional: case TypeKind::Array: case TypeKind::Tuple:
        for (std::size_t i = 0; i < types.args(t).size(); ++i)
            if (contains_itself(types.arg(t, i), whole, depth + 1)) return true;
        return false;
    case TypeKind::Struct:
        if (types.data(t) == types.data(whole) && types.kind(whole) == TypeKind::Struct) return true;
        for (const Field& f : std::vector<Field>(program_.structs[types.data(t)].fields))
            if (contains_itself(program_.field_type(t, f), whole, depth + 1)) return true;
        return false;
    case TypeKind::Enum:
        if (types.data(t) == types.data(whole) && types.kind(whole) == TypeKind::Enum) return true;
        for (const EnumCase& c : std::vector<EnumCase>(program_.enums[types.data(t)].cases))
            for (const Field& f : c.fields)
                if (contains_itself(program_.field_type(t, f), whole, depth + 1)) return true;
        return false;
    default: return false;
    }
}

void Resolver::struct_body(std::uint32_t index) {
    const std::uint32_t module = program_.structs[index].module;
    const Ast& tree = ast(module);
    const std::vector<TypeId> params = program_.structs[index].params;
    const NodeIdx node = program_.structs[index].node;
    const Place place{module, params, index};
    std::unordered_map<SymId, Span> seen;
    for (const NodeIdx m : tree.children(tree.child(node, 3))) {
        const bool is_fn = tree.kind(m) == NodeKind::Fn;
        const NodeIdx n = is_fn ? tree.child(tree.child(m, 1), 0) : tree.child(m, 0);
        const auto [it, fresh] = seen.emplace(tree.name(n), tree.span(n));
        if (!fresh) diag_.report(msg("E0204"), tree.span(n), {std::string(text(module, n))}).note(0, it->second);
        if (is_fn) {
            const std::uint32_t f = function(module, m, index);
            program_.structs[index].methods.push_back(f);
            if (names_.text(tree.name(n)) == "drop") program_.structs[index].drop = f;
            continue;
        }
        Field f;
        f.name = tree.name(n);
        f.node = m;
        f.type = type_of(place, tree.child(m, 1));
        if (program_.types.kind(f.type) == TypeKind::Slice) {
            diag_.report(msg("E0266"), tree.span(tree.child(m, 1)), {name(f.type)});
            f.type = type::Error;
        }
        f.value = tree.child(m, 2);
        f.pub = tree.has(m, flag::Pub);
        program_.structs[index].fields.push_back(f);
    }
}

void Resolver::enum_body(std::uint32_t index) {
    const std::uint32_t module = program_.enums[index].module;
    const Ast& tree = ast(module);
    const std::vector<TypeId> params = program_.enums[index].params;
    std::unordered_map<SymId, Span> seen;
    for (const NodeIdx c : tree.children(tree.child(program_.enums[index].node, 3))) {
        EnumCase made;
        made.node = c;
        const NodeIdx n = tree.child(c, 0);
        made.name = tree.name(n);
        const auto [it, fresh] = seen.emplace(made.name, tree.span(n));
        if (!fresh) diag_.report(msg("E0204"), tree.span(n), {std::string(text(module, n))}).note(0, it->second);
        for (const NodeIdx p : tree.children(c).subspan(1)) {
            Field f;
            f.name = tree.name(tree.child(p, 0));
            f.node = p;
            f.type = type_of({module, params, kNoIndex}, tree.child(p, 1));
            f.pub = true;
            made.fields.push_back(f);
        }
        program_.enums[index].cases.push_back(std::move(made));
    }
}

void Resolver::signature(FnDecl& f) {
    const Ast& tree = ast(f.module);
    TypeTable& types = program_.types;
    const NodeIdx sig = tree.child(f.node, 1);
    const Place place{f.module, f.type_params, f.owner};
    const auto slice = [&](TypeId t, NodeIdx at) {
        if (types.kind(t) != TypeKind::Slice) return t;
        diag_.report(msg("E0266"), tree.span(at), {name(t)}).fix({tree.file, tree.span(at).start, tree.span(at).start}, "view ");
        return type::Error;
    };
    const std::string fn_name(names_.text(f.name));
    std::unordered_map<SymId, Span> seen;
    for (const NodeIdx p : tree.children(tree.child(sig, 2))) {
        const NodeIdx n = tree.child(p, 0), t = tree.child(p, 1);
        ParamDecl made;
        made.name = tree.name(n);
        made.node = p;
        const auto [it, fresh] = seen.emplace(made.name, tree.span(n));
        if (!fresh) diag_.report(msg("E0204"), tree.span(n), {std::string(text(f.module, n))}).note(0, it->second);
        if (tree.has(p, flag::Comptime)) not_yet(tree.span(p), "comptime");
        const bool is_self = f.params.empty() && f.owner != kNoIndex && names_.text(made.name) == "self";
        if (is_self) f.has_self = true;
        if (t != kNoNode) {
            made.type = slice(type_of(place, t), t);
        } else if (is_self) {
            made.type = types.view(types.make(TypeKind::Struct, f.owner, std::vector<TypeId>(program_.structs[f.owner].params)));
        } else if (f.pub || !f.type_params.empty()) {
            diag_.report(msg("E0220"), tree.span(n), {std::string(names_.text(made.name)), f.pub ? "`pub`" : "generic"});
        } else {
            made.type = types.new_var(VarKind::Any);
            made.inferred = true;
            f.infers_params = true;
        }
        f.params.push_back(made);
    }
    if (const NodeIdx r = tree.child(sig, 3); r != kNoNode) {
        NodeIdx value = r;
        if (tree.kind(r) == NodeKind::ErrorType) {
            value = tree.child(r, 0);
            const NodeIdx e = tree.child(r, 1);
            f.error = slice(type_of(place, e), e);
        }
        f.result = slice(type_of(place, value), value);
        if (f.error != type::None && f.error != type::Error && f.error == f.result)
            diag_.report(msg("E0277"), tree.span(r), {name(f.error)});
    } else if (!f.pub && f.type_params.empty()) {
        f.result = types.new_var(VarKind::Any);
        f.infers_result = true;
    }
    if (const NodeIdx from = tree.child(sig, 4); from != kNoNode) {
        for (const NodeIdx n : tree.children(from)) {
            const auto p = std::find_if(f.params.begin(), f.params.end(), [&](const ParamDecl& x) { return x.name == tree.name(n); });
            if (p == f.params.end()) diag_.report(msg("E0320"), tree.span(n), {std::string(text(f.module, n))});
            else f.from.push_back(static_cast<std::uint32_t>(p - f.params.begin()));
        }
    }
    if (f.owner != kNoIndex && fn_name == "drop") {
        const TypeId self = types.make(TypeKind::Struct, f.owner, std::vector<TypeId>(program_.structs[f.owner].params));
        if (f.infers_result) {
            f.infers_result = false;
            f.result = type::Void;
        }
        if (f.params.size() != 1 || !f.has_self || f.params[0].type != types.make(TypeKind::Inout, {self}) ||
            f.result != type::Void || f.error != type::None)
            diag_.report(msg("E0275"), tree.span(tree.child(sig, 0)), {name(self)});
    }
}

// ---- Constants ----

const ConstDecl& Resolver::constant(std::uint32_t index) {
    ConstDecl& c = program_.consts[index];
    const Ast& tree = ast(c.module);
    if (c.state == ConstDecl::State::Done) return c;
    const Span at = tree.span(tree.child(c.node, 1));
    if (c.state == ConstDecl::State::Busy) {
        diag_.report(msg("E0263"), at, {std::string(names_.text(c.name))});
        return c;
    }
    c.state = ConstDecl::State::Busy;
    const Place place{c.module, {}, kNoIndex};
    const NodeIdx t = tree.child(c.node, 2);
    TypeId want = t == kNoNode ? type::None : type_of(place, t);
    if (want == type::String) {
        diag_.report(msg("E0261"), tree.span(t));
        want = type::Error;
    }
    Value v = constant_value(place, tree.child(c.node, 3), want);
    if (v.type == type::None) v = fit(v, v.value.kind == ConstValue::Kind::Float ? type::F64 : type::I64, tree.span(tree.child(c.node, 3)));
    c.type = v.type;
    c.value = v.value;
    c.state = ConstDecl::State::Done;
    return c;
}

std::uint32_t Resolver::length(const Place& place, NodeIdx node) {
    const Value v = fit(constant_value(place, node, type::Usize), type::Usize, ast(place.module).span(node));
    if (v.type == type::Error) return 0;
    if (v.value.magnitude > 0xFFFFFFFF) {
        diag_.report(msg("E0255"), ast(place.module).span(node), {to_text(v.value), "the length of an array", "0", "4294967295"});
        return 0;
    }
    return static_cast<std::uint32_t>(v.value.magnitude);
}

// Gives a plain number the type it is needed as.
Resolver::Value Resolver::fit(Value v, TypeId want, Span at) {
    if (want == type::None || want == type::Error || v.type == type::Error) return v;
    if (v.type != type::None) {
        if (v.type == want) return v;
        diag_.report(msg("E0210"), at, {name(want), name(v.type)});
        return {};
    }
    if (v.value.kind == ConstValue::Kind::Int && is_integer(want)) {
        if (!fits(v.value, want)) {
            diag_.report(msg("E0255"), at, {to_text(v.value), name(want), lowest(want), highest(want)});
            return {};
        }
        v.type = want;
        return v;
    }
    if (is_float(want)) {
        if (v.value.kind == ConstValue::Kind::Int) {
            v.value.number = static_cast<double>(v.value.magnitude) * (v.value.negative ? -1 : 1);
            v.value.kind = ConstValue::Kind::Float;
        }
        if (want == type::F32) v.value.number = static_cast<double>(static_cast<float>(v.value.number));
        v.type = want;
        return v;
    }
    diag_.report(msg("E0210"), at, {name(want), v.value.kind == ConstValue::Kind::Float ? "f64" : "i64"});
    return {};
}

Resolver::Value Resolver::constant_value(const Place& place, NodeIdx node, TypeId want) {
    const Ast& tree = ast(place.module);
    const Span at = tree.span(node);
    const auto truth = [](bool b) {
        Value v{type::Bool, {}};
        v.value.kind = ConstValue::Kind::Bool;
        v.value.truth = b;
        return v;
    };
    const auto from_decl = [&](const Declared* d) -> Value {
        if (d == nullptr) return {};
        if (d->kind != RefKind::Const) {
            diag_.report(msg("E0261"), at);
            return {};
        }
        const ConstDecl& c = constant(d->index);
        return fit({c.type, c.value}, want, at);
    };
    switch (tree.kind(node)) {
    case NodeKind::Paren: return constant_value(place, tree.child(node, 0), want);
    case NodeKind::Number: return fit({type::None, number_value(text(place.module, node), at, diag_)}, want, at);
    case NodeKind::Literal:
        if (tree.op(node) == Tok::KwNone) break;
        return fit(truth(tree.op(node) == Tok::KwTrue), want, at);
    case NodeKind::RawText: case NodeKind::Text: {
        if (tree.children(node).size() > 1) break;
        const bool raw = tree.kind(node) == NodeKind::RawText;
        const NodeIdx part = raw ? node : tree.child(node, 0);
        Value v{type::Str, {}};
        v.value.kind = ConstValue::Kind::Text;
        v.value.text = text_value(text(place.module, part), raw, tree.span(part), diag_);
        return fit(v, want, at);
    }
    case NodeKind::Name: {
        const Declared* d = find(place.module, tree.name(node));
        if (d == nullptr) unknown_name(place.module, tree.name(node), at, {}, false);
        return from_decl(d);
    }
    case NodeKind::Member: {
        const NodeIdx base = tree.child(node, 0);
        if (tree.kind(base) != NodeKind::Name) break;
        const Declared* m = find(place.module, tree.name(base));
        if (m == nullptr || m->kind != RefKind::Module) break;
        return from_decl(find_in_module(m->index, tree.name(tree.child(node, 1)), place.module, tree.span(tree.child(node, 1))));
    }
    case NodeKind::Unary: {
        const Tok op = tree.op(node);
        if (op == Tok::KwNot) {
            const Value v = constant_value(place, tree.child(node, 0), type::Bool);
            return v.type == type::Bool ? fit(truth(!v.value.truth), want, at) : Value{};
        }
        if (op != Tok::Minus) break;
        Value v = constant_value(place, tree.child(node, 0), type::None);
        if (v.type == type::Error) return v;
        const TypeId t = v.type;
        if (v.value.kind == ConstValue::Kind::Int) v.value = whole(v.value.magnitude, !v.value.negative);
        else if (v.value.kind == ConstValue::Kind::Float) v.value.number = -v.value.number;
        else break;
        v.type = type::None;
        return fit(fit(v, t, at), want, at);
    }
    case NodeKind::Binary: {
        const Tok op = tree.op(node);
        const NodeIdx l = tree.child(node, 0), r = tree.child(node, 1);
        if (op == Tok::KwAnd || op == Tok::KwOr) {
            const Value a = constant_value(place, l, type::Bool), b = constant_value(place, r, type::Bool);
            if (a.type != type::Bool || b.type != type::Bool) return {};
            return fit(truth(op == Tok::KwAnd ? a.value.truth && b.value.truth : a.value.truth || b.value.truth), want, at);
        }
        if (op != Tok::Plus && op != Tok::Minus && op != Tok::Star && op != Tok::Slash && op != Tok::Percent) break;
        Value a = constant_value(place, l, type::None), b = constant_value(place, r, type::None);
        if (a.type == type::Error || b.type == type::Error) return {};
        if (a.value.kind != ConstValue::Kind::Int && a.value.kind != ConstValue::Kind::Float) break;
        if (b.value.kind != ConstValue::Kind::Int && b.value.kind != ConstValue::Kind::Float) break;
        TypeId t = a.type != type::None ? a.type : b.type;
        if (t == type::None && (a.value.kind != b.value.kind || is_float(want))) t = is_float(want) ? want : type::F64;
        a = fit(a, t, tree.span(l));
        b = fit(b, t, tree.span(r));
        if (a.type == type::Error || b.type == type::Error) return {};
        Value v{type::None, {}};
        if (a.value.kind == ConstValue::Kind::Float) {
            const double x = a.value.number, y = b.value.number;
            v.value.kind = ConstValue::Kind::Float;
            v.value.number = op == Tok::Plus ? x + y : op == Tok::Minus ? x - y : op == Tok::Star ? x * y
                             : y == 0        ? NAN
                             : op == Tok::Slash ? x / y : std::fmod(x, y);
            if (!std::isfinite(v.value.number)) {
                diag_.report(msg("E0262"), at);
                return {};
            }
        } else {
            const std::optional<ConstValue> result = calculate(op, a.value, b.value);
            if (!result) {
                diag_.report(msg("E0262"), at);
                return {};
            }
            v.value = *result;
        }
        return fit(fit(v, t, at), want, at);
    }
    default: break;
    }
    diag_.report(msg("E0261"), at);
    return {};
}

} // namespace gijk
