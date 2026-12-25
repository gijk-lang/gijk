// Finds the files of a program and gives every declaration a meaning: modules, names, signatures and constants.
#pragma once

#include "core/diag.hpp"
#include "core/interner.hpp"
#include "core/source.hpp"
#include "sema/program.hpp"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace gijk {

// Gives the text of a file, or nothing when there is no such file.
using FileReader = std::function<std::optional<std::string>(const std::string& path)>;

class Resolver {
public:
    Resolver(SourceManager& sources, Interner& names, DiagnosticEngine& diag, Program& program, FileReader read, HeaderReader read_header)
        : sources_(sources), names_(names), diag_(diag), program_(program), read_(std::move(read)), read_header_(std::move(read_header)) {}

    // Reads the main file and everything it imports, and declares all names.
    void load(FileId main, std::optional<std::string> root = std::nullopt);

    // ---- Also used for the code inside functions ----

    // Where a type is written: the file, and the type parameters that are known there.
    struct Place {
        std::uint32_t module = 0;
        std::span<const TypeId> params{};
        std::uint32_t owner = kNoIndex; // the struct around it
    };
    TypeId type_of(const Place& place, NodeIdx type_node);
    // The type that a path such as `Order` or `shapes.Point` names, or None. Missing arguments become unknown types.
    // Reports nothing when the first name is not known.
    TypeId named_type(const Place& place, std::span<const NodeIdx> path, NodeIdx type_args, bool in_value);

    // Finds a name of another file through `import`. Reports it when the name is missing or private.
    const Declared* find_in_module(std::uint32_t module, SymId name, std::uint32_t from, Span at);
    const Declared* find(std::uint32_t module, SymId name) const;
    static bool is_later_type(std::string_view word);
    void unknown_name(std::uint32_t module, SymId name, Span at, std::span<const SymId> locals, bool a_type);

    // A name that is not known, but that a C header of this module declares: reports what to do about it.
    bool explain_c_name(std::uint32_t module, SymId name, Span at);

    const ConstDecl& constant(std::uint32_t index);
    // The length of an array.
    std::uint32_t length(const Place& place, NodeIdx node);

private:
    struct Value { // of a constant expression; the type is None for a plain number
        TypeId type = type::Error;
        ConstValue value;
    };

    void read_module(FileId file, std::string name, bool is_std);
    void imports(std::uint32_t module);
    void declare_all(std::uint32_t module);
    void declare(std::uint32_t module, NodeIdx name, Declared d);
    // C headers.
    void headers(std::uint32_t module);
    std::uint32_t header(const std::string& name, std::uint32_t module, Span at);
    void declare_header(std::uint32_t index);
    void declare_extern(std::uint32_t module, NodeIdx node);
    void same_as_header(const FnDecl& f);
    // Reads the attributes of a declaration. `f` is null for everything that is not a normal function.
    void attributes(NodeIdx node, const Ast& ast, FnDecl* f);
    std::vector<TypeId> generics(std::uint32_t module, NodeIdx node);
    std::uint32_t function(std::uint32_t module, NodeIdx node, std::uint32_t owner);
    void signature(FnDecl& f);
    void struct_body(std::uint32_t index);
    void enum_body(std::uint32_t index);
    bool contains_itself(TypeId t, TypeId whole, unsigned depth);

    Value constant_value(const Place& place, NodeIdx node, TypeId want);
    Value fit(Value v, TypeId want, Span at);

    const Ast& ast(std::uint32_t module) const { return program_.modules[module].ast; }
    std::string_view text(std::uint32_t module, NodeIdx node) const;
    std::string name(TypeId t) const { return type_name(program_, names_, t); }
    void not_yet(Span at, std::string what) { diag_.report(msg("E0205"), at, {std::move(what)}); }

    SourceManager& sources_;
    Interner& names_;
    DiagnosticEngine& diag_;
    Program& program_;
    FileReader read_;
    HeaderReader read_header_;
    std::string root_;                                    // the folder of the main file, with its "/"
    std::unordered_map<std::string, std::uint32_t> done_; // path of an import -> module
};

// "did you mean": the closest of some names, or an empty text.
std::string closest(std::string_view wanted, std::span<const std::string_view> known);

} // namespace gijk
