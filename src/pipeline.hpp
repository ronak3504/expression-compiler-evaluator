#pragma once
#include <optional>
#include <string>
#include <string_view>

#include "bytecode.hpp"
#include "lexer.hpp"
#include "optimizer.hpp"
#include "vm.hpp"

namespace exprc {

struct Options {
    bool optimize = true;   // which of the two programs supplies the result
    bool compare = false;   // execute both programs, not just the selected one
    std::uint64_t timedRuns = 0;
};

// One program at a given optimisation level.
struct Variant {
    Program ast;
    std::optional<Chunk> chunk;          // absent if type checking failed
    std::optional<Execution> execution;  // absent if not run
};

struct Report {
    std::string source;
    Options options;
    std::vector<Token> tokens;
    Diagnostics diagnostics;
    std::optional<Variant> unoptimized;  // absent if parsing failed
    std::optional<Variant> optimized;    // absent if type checking failed
    std::vector<Rewrite> rewrites;

    bool ok() const { return !hasErrors(diagnostics); }
    // The selected program's execution, or nullptr if nothing ran.
    const Execution* execution() const;
};

// Runs every stage, stopping at the first one that reports an error.
Report evaluate(std::string_view source, const Bindings& inputs, const Options& options = {});

std::string toJson(const Report& report);  // single line, no trailing newline

}  // namespace exprc
