#pragma once
#include "ast.hpp"
#include "diagnostics.hpp"

namespace exprc {

// Resolves names to slots, assigns a type to every node and makes int -> float
// promotion explicit by inserting ToFloat nodes. Reports every independent error.
void check(Program& program, const Bindings& inputs, Diagnostics& diagnostics);

}  // namespace exprc
