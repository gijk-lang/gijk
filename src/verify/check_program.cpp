#include "verify/check_program.hpp"

#include "verify/region_checker.hpp"

namespace gijk::verify {

std::vector<hir::Function> check_program(Program& program, const SourceManager& sources, const Interner& names, DiagnosticEngine& diag) {
    std::vector<hir::Function> functions = hir::lower(program, sources, names);
    hir::check_moves(program, names, functions, diag);
    if (check_stored_views(program, names, functions, diag)) check_regions(program, sources, names, functions, diag);
    if (!diag.has_errors()) hir::check_moves(program, names, functions, diag); // decides the drops that came with the regions
    return functions;
}

} // namespace gijk::verify
