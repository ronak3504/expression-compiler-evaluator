#pragma once
#include <optional>
#include <vector>

#include "ast.hpp"
#include "lexer.hpp"

namespace exprc {

// Bounds recursion here and in every later pass that walks the tree.
constexpr std::size_t kMaxDepth = 1000;

// Recursive-descent parser. Grammar, loosest binding first:
//
//   program     := ("let" NAME "=" expression ";")* expression
//   expression  := binary(||) ("?" expression ":" expression)?
//   binary      := || , && , == != , < <= > >= , + - , * / %   (left-assoc)
//   unary       := ("-" | "!") unary | primary
//   primary     := INT | FLOAT | "true" | "false" | NAME | "(" expression ")"
//
// Returns nullopt after reporting the first syntax error.
std::optional<Program> parse(const std::vector<Token>& tokens, Diagnostics& diagnostics);

}  // namespace exprc
