#include "core/interner.hpp"

#include "check.hpp"

using gijk::Interner;
using gijk::SymId;

int main() {
    static_assert(sizeof(SymId) == 4);
    Interner names;
    CHECK(names.intern("") == SymId::Empty);
    CHECK(names.size() == 1);

    std::string text = "count";
    const SymId count = names.intern(text);
    text = "other";
    CHECK(names.text(count) == "count"); // the interner keeps its own copy
    CHECK(names.intern("count") == count);
    CHECK(names.intern(text) != count);
    CHECK(names.intern("Count") != count);
    CHECK(names.intern(std::string_view("a\0b", 3)) != names.intern("a"));

    for (int i = 0; i < 20'000; ++i) names.intern("name" + std::to_string(i));
    CHECK(names.text(count) == "count");
    CHECK(names.text(names.intern("name19999")) == "name19999");
    CHECK(names.size() == 20'006);
    return check::result();
}
