#include "vm.hpp"

#include <chrono>
#include <cmath>

namespace exprc {

namespace {

struct Outcome {
    Value value;
    Trap trap;
    std::size_t pc;
};

template <bool Counting>
Outcome interpret(const Chunk& chunk, Value* stack, Value* slots, Execution* stats) {
    const Instruction* const code = chunk.code.data();
    Value* top = stack;  // one past the last value
    std::size_t pc = 0;

// Pops b, replaces a with the result.
#define INT_ARITH(name, fn)                                    \
    case Op::name: {                                           \
        --top;                                                 \
        const Trap trap = fn(top[-1].i, top[0].i, top[-1].i);  \
        if (trap != Trap::None) return {Value(), trap, pc};    \
        break;                                                 \
    }
#define FLOAT_ARITH(name, expr)          \
    case Op::name: {                     \
        --top;                           \
        const double a = top[-1].f;      \
        const double b = top[0].f;       \
        top[-1].f = (expr);              \
        break;                           \
    }
#define COMPARE(name, field, op)                                   \
    case Op::name:                                                 \
        --top;                                                     \
        top[-1] = Value::ofBool(top[-1].field op top[0].field);    \
        break;

    for (;; ++pc) {
        const Instruction& in = code[pc];
        if constexpr (Counting) {
            ++stats->instructionCount;
            ++stats->opcodeCounts[static_cast<std::size_t>(in.op)];
        }
        switch (in.op) {
            case Op::Const: *top++ = chunk.constants[in.arg]; break;
            case Op::Load: *top++ = slots[in.arg]; break;
            case Op::Store: slots[in.arg] = *--top; break;
            case Op::ToFloat: top[-1] = Value::ofFloat(static_cast<double>(top[-1].i)); break;
            case Op::NegI: {
                const Trap trap = subInt(0, top[-1].i, top[-1].i);
                if (trap != Trap::None) return {Value(), trap, pc};
                break;
            }
            case Op::NegF: top[-1].f = -top[-1].f; break;
            case Op::Not: top[-1].b = !top[-1].b; break;

            INT_ARITH(AddI, addInt)
            INT_ARITH(SubI, subInt)
            INT_ARITH(MulI, mulInt)
            INT_ARITH(DivI, divInt)
            INT_ARITH(ModI, modInt)
            COMPARE(EqI, i, ==)
            COMPARE(NeI, i, !=)
            COMPARE(LtI, i, <)
            COMPARE(LeI, i, <=)
            COMPARE(GtI, i, >)
            COMPARE(GeI, i, >=)

            FLOAT_ARITH(AddF, a + b)
            FLOAT_ARITH(SubF, a - b)
            FLOAT_ARITH(MulF, a * b)
            FLOAT_ARITH(DivF, a / b)
            FLOAT_ARITH(ModF, std::fmod(a, b))
            COMPARE(EqF, f, ==)
            COMPARE(NeF, f, !=)
            COMPARE(LtF, f, <)
            COMPARE(LeF, f, <=)
            COMPARE(GtF, f, >)
            COMPARE(GeF, f, >=)
            COMPARE(EqB, b, ==)
            COMPARE(NeB, b, !=)

            // The loop increments pc after every instruction, hence the -1.
            case Op::Jump: pc = in.arg - 1; break;
            case Op::JumpIfFalse:
                if (!(--top)->b) pc = in.arg - 1;
                break;
            case Op::JumpIfFalseOrPop:
                if (!top[-1].b) pc = in.arg - 1;
                else --top;
                break;
            case Op::JumpIfTrueOrPop:
                if (top[-1].b) pc = in.arg - 1;
                else --top;
                break;
            case Op::Halt: return {top[-1], Trap::None, pc};
        }
    }
#undef INT_ARITH
#undef FLOAT_ARITH
#undef COMPARE
}

}  // namespace

Execution execute(const Chunk& chunk, const Bindings& inputs, std::uint64_t timedRuns) {
    std::vector<Value> stack(chunk.maxStack);
    std::vector<Value> slots(chunk.slotNames.size());
    for (std::size_t i = 0; i < chunk.inputCount; ++i) slots[i] = inputs[i].second;

    Execution result;
    const Outcome outcome = interpret<true>(chunk, stack.data(), slots.data(), &result);
    result.value = outcome.value;
    result.trap = outcome.trap;
    if (outcome.trap != Trap::None) result.trapSpan = chunk.code[outcome.pc].span;

    if (timedRuns > 0) {
        // Input slots are never written, so runs need no reset between them.
        using Clock = std::chrono::steady_clock;
        volatile std::size_t sink = 0;  // keeps the calls from being optimised out
        const auto start = Clock::now();
        for (std::uint64_t i = 0; i < timedRuns; ++i) {
            sink = interpret<false>(chunk, stack.data(), slots.data(), nullptr).pc;
        }
        const std::chrono::duration<double, std::nano> elapsed = Clock::now() - start;
        static_cast<void>(sink);
        result.runs = timedRuns;
        result.nanosPerRun = elapsed.count() / static_cast<double>(timedRuns);
    }
    return result;
}

}  // namespace exprc
