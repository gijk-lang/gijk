// What a C header declares, in words of Gijk. src/cimport reads it with libclang; the resolver uses it for @c_import.
#pragma once

#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace gijk {

struct CHeader {
    struct Param {
        std::string name, type; // the type as it is written in Gijk: "c_int", "rawptr"
    };
    struct Function {
        std::vector<Param> params;
        std::string result;  // "" for void
        std::string problem; // not empty: why Gijk cannot call it
    };
    struct Struct {
        std::string name;   // in Gijk
        std::string c_type; // "struct tm"
        std::vector<Param> fields;
        std::vector<std::string> c_fields;
    };
    struct Constant {
        std::string name, type, value; // the value is Gijk code
    };
    struct Skipped {
        std::string name, why;
    };

    std::string error; // not empty: the header cannot be read, and everything else is empty
    std::string file;  // where it was found
    std::map<std::string, Function> functions; // also those of the headers that it includes
    std::vector<Struct> structs; // a struct comes after the structs inside it
    std::vector<Constant> constants;
    std::vector<std::pair<std::string, std::string>> aliases; // name and Gijk type
    std::vector<Skipped> skipped;                             // only from the header itself
    std::set<std::string> names;  // everything that C code after the #include cannot use as a name
    std::set<std::string> macros; // the ones that change even a name after a "."
};

// Reads the header `name` as the C compiler would. `folder` is the one of the Gijk file.
using HeaderReader = std::function<CHeader(const std::string& name, const std::string& folder)>;

} // namespace gijk
