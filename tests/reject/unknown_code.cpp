// Compiled twice by the tests: with KNOWN_CODE it must build, without it it must not.
#include "core/messages.hpp"

#ifdef KNOWN_CODE
const gijk::CodeInfo& info = gijk::msg("E0302");
#else
const gijk::CodeInfo& info = gijk::msg("E9999");
#endif
