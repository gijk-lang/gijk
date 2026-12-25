// `gijk fix`: makes the changes that a message suggests, when they cannot do harm and there is no other choice.
#pragma once

#include "sema/resolver.hpp"

#include <string>

namespace gijk::verify {

// Changes `text`, the program in the file `path`, until it passes every check. It may
// - add `.copy()`
// - make a `let` a `var`
// - add `inout` in a call
// - correct a line of an `extern` block, or add one
// - add `from` to the first line of a function
// - move a new value to a region that lives long enough, when there is only one
// Other files stay as they are. Empty when mistakes are left that these changes cannot remove.
std::optional<std::string> fix(const std::string& path, std::string text, const FileReader& read,
                               const HeaderReader& read_header);

} // namespace gijk::verify
