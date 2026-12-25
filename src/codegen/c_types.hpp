// The C side of types: their names, their definitions, and the small functions that end, copy, print and change them.
#pragma once

#include "core/interner.hpp"
#include "core/source.hpp"
#include "sema/program.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gijk::c {

// ---- C expressions as text ----
//
// Every expression is one that `.` could follow, or starts with `*`, `&` or another prefix, or stands in parentheses.

std::string address(const std::string& place);            // "x" gives "&x", "*p" gives "p"
std::string follow(const std::string& pointer);           // "p" gives "*p", "&x" gives "x"
std::string member(const std::string& place, std::string_view name); // "x.name" or "p->name"
std::string quoted(std::string_view text);                // a C text literal
std::string declare(const std::string& type, const std::string& name); // "int x", "char *x"

// Names that C and its library do not use for something else.
std::string safe_name(std::string_view name);

class Types {
public:
    Types(Program& program, const SourceManager& sources, const Interner& names) : program_(program), types_(program.types), sources_(sources), names_(names) {}

    // Forgets what was emitted, but keeps every name.
    void restart();

    // A name for the whole file. The same key always gets the same name.
    std::string global(const std::string& key, const std::string& wish);
    bool is_global(const std::string& name) const { return taken_.contains(name); }

    std::string type(TypeId t);    // "int64_t", "const Point *"
    std::string name_of(TypeId t); // for use inside other names: "i64", "List_i64"
    std::string field_name(SymId name) const {
        const std::string out = safe_name(names_.text(name));
        return macros_.contains(out) ? out + '_' : out;
    }
    // Names that a C header uses. A macro even changes the names of fields.
    void reserve(const std::set<std::string>& names, const std::set<std::string>& macros) {
        taken_.insert(names.begin(), names.end());
        macros_.insert(macros.begin(), macros.end());
    }
    std::string case_name(TypeId owner, std::uint32_t index); // the constant that says which case it is
    std::string tag(TypeId t, const std::string& place) const; // the case of an enum value

    bool is_pointer(TypeId t) const; // is a view or inout a C pointer? Slices are not
    bool needs_drop(TypeId t) { return !program_.is_copy(t); }

    // The name of a function for a type, which is written when it is used for the first time:
    // drop, copy, show, clear, pop, get, slice, insert, ...
    std::string helper(TypeId t, std::string_view what);
    // Statements and expressions that use them.
    std::string drop(TypeId t, const std::string& place);
    std::string copy(TypeId t, const std::string& place, const std::string& region, const std::string& here);
    std::string show(TypeId t, const std::string& to, const std::string& place, const std::string& here, bool inside);
    // For values that C code made. `valid` gives a condition; only for types that can be invalid.
    bool can_be_invalid(TypeId t);
    std::string valid(TypeId t, const std::string& place);
    std::string failed_allocation(TypeId result); // an AllocError as a result

    // The user's `fn drop`, given by the emitter: the C name for a struct type.
    virtual std::string user_drop(TypeId owner) = 0;

    std::string definitions();
    // For a library. These types, and the types inside them, belong into its header.
    void put_in_header(TypeId t);
    // Only the names of the cases of an enum with values. They are the error numbers that C gets.
    void put_cases_in_header(TypeId t) { header_cases_.insert(t); use(t); }
    const std::string& header_types() const { return header_types_; } // after definitions()
    const std::string& helper_prototypes() const { return prototypes_; }
    const std::string& helpers() const { return helpers_; }

    // The comment lines directly above a place, and a comment as C.
    std::string comments_above(std::uint32_t module, std::uint32_t start, int depth) const;
    std::string comment(const Module& m, const Comment& c, int depth) const;

protected:
    ~Types() = default;

    Program& program_;
    TypeTable& types_;
    const SourceManager& sources_;
    const Interner& names_;

private:
    void use(TypeId t);
    void define(TypeId t);
    std::string struct_name(TypeId t);
    std::string enum_definition(TypeId t, const std::string& name);
    std::string body(TypeId t, std::string_view what, const std::string& name, std::string& signature);

    std::map<std::string, std::string> globals_;
    std::set<std::string> taken_, macros_;
    std::vector<TypeId> used_;
    std::set<TypeId> seen_;
    std::set<TypeId> defined_;
    std::set<TypeId> in_header_, header_cases_;
    std::set<std::string> written_;
    std::string forwards_, own_types_, header_types_, entries_, functions_;
    std::string prototypes_, helpers_;
};

} // namespace gijk::c
