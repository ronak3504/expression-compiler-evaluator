#pragma once
#include <string>
#include <vector>

#include "ast.hpp"

namespace exprc {

struct Rewrite {
    std::string pass;
    std::string before;
    std::string after;
};

// Rewrites a type-checked program in place until nothing changes:
//   - constant folding and propagation of constant lets
//   - algebraic simplification (only identities that hold for every input)
//   - dead-subexpression elimination (unreachable branches, unused lets)
//
// Behaviour is preserved exactly, including runtime errors: an operation that
// could trap is never folded away or discarded.
std::vector<Rewrite> optimize(Program& program);

}  // namespace exprc
