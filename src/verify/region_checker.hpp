// The memory rules (plan section 2.5): Rule 2 (E0302), Rule 3 (E0303), Rule 4 (E0304) and `from`.
//
// It follows the function `check` of proofs/Model.lean, whose soundness is proved in proofs/Proof.lean. Every function
// is checked once, from the signatures of the functions that it calls. tests/model_diff compares the two.
#pragma once

#include "hir/hir.hpp"

#include <vector>

namespace gijk::verify {

// Rule 1 (E0301): nothing that only looks at a value is stored. Also: regions stay in their block (E0306).
// False when something was reported.
bool check_stored_views(Program& program, const Interner& names, const std::vector<hir::Function>& functions, DiagnosticEngine& diag);

// Rules 2 to 4. Values that end together with a region get their Drop before it, so run check_moves again afterwards.
void check_regions(Program& program, const SourceManager& sources, const Interner& names, std::vector<hir::Function>& functions,
                   DiagnosticEngine& diag);

} // namespace gijk::verify
