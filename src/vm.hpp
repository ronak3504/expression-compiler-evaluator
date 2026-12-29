#pragma once
#include <array>
#include <cstdint>

#include "arith.hpp"
#include "bytecode.hpp"

namespace exprc {

struct Execution {
    Value value;  // meaningful only when trap == Trap::None
    Trap trap = Trap::None;
    Span trapSpan;

    std::uint64_t instructionCount = 0;
    std::array<std::uint64_t, kOpCount> opcodeCounts{};
    std::uint64_t runs = 0;     // timed runs
    double nanosPerRun = 0.0;   // mean over the timed runs
};

// Executes once with counters on, then `timedRuns` more times with counters off
// to measure speed (a single run is far below clock resolution).
// `inputs` must match the bindings the chunk was compiled against.
Execution execute(const Chunk& chunk, const Bindings& inputs, std::uint64_t timedRuns);

}  // namespace exprc
