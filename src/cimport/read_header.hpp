// Reads C headers with libclang.
#pragma once

#include "sema/c_header.hpp"

#include <string>
#include <vector>

namespace gijk {

// False when gijk was built without libclang. Then `read_header` gives only an error.
bool can_read_headers();

// `folders` come from -I and are searched after `folder`.
CHeader read_header(const std::string& name, const std::string& folder, const std::vector<std::string>& folders);

} // namespace gijk
