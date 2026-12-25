#include "cimport/read_header.hpp"

namespace gijk {

bool can_read_headers() { return false; }

CHeader read_header(const std::string&, const std::string&, const std::vector<std::string>&) {
    CHeader out;
    out.error = "this gijk cannot read headers: build it with `-DGIJK_ENABLE_LIBCLANG=ON`";
    return out;
}

} // namespace gijk
