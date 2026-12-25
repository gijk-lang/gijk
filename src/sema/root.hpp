// Finds the folder where the imports of a file start.
#pragma once

#include "sema/resolver.hpp"

#include <string>
#include <string_view>

namespace gijk {

std::string folder_of(std::string_view path); // with its "/", or empty

// A program starts in one folder, and `import tools.math` counts from there. For tools/math.gijk itself, that is the
// nearest folder above it, but not above `top`, where all its imports can be found. Otherwise its own folder.
std::string find_root(const std::string& path, const std::string& text, const std::string& top, const FileReader& read);

} // namespace gijk
