#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "ast.hpp"

namespace exprc {

// X(enumerator, mnemonic). Typed operator blocks follow the order of BinaryOp.
#define EXPRC_OPCODES(X)                                                          \
    X(Const, "CONST") X(Load, "LOAD") X(Store, "STORE")                           \
    X(ToFloat, "TO_FLOAT") X(NegI, "NEG_I") X(NegF, "NEG_F") X(Not, "NOT")        \
    X(AddI, "ADD_I") X(SubI, "SUB_I") X(MulI, "MUL_I") X(DivI, "DIV_I")           \
    X(ModI, "MOD_I") X(EqI, "EQ_I") X(NeI, "NE_I") X(LtI, "LT_I")                 \
    X(LeI, "LE_I") X(GtI, "GT_I") X(GeI, "GE_I")                                  \
    X(AddF, "ADD_F") X(SubF, "SUB_F") X(MulF, "MUL_F") X(DivF, "DIV_F")           \
    X(ModF, "MOD_F") X(EqF, "EQ_F") X(NeF, "NE_F") X(LtF, "LT_F")                 \
    X(LeF, "LE_F") X(GtF, "GT_F") X(GeF, "GE_F")                                  \
    X(EqB, "EQ_B") X(NeB, "NE_B")                                                 \
    X(Jump, "JUMP") X(JumpIfFalse, "JUMP_IF_FALSE")                               \
    X(JumpIfFalseOrPop, "JUMP_IF_FALSE_OR_POP")                                   \
    X(JumpIfTrueOrPop, "JUMP_IF_TRUE_OR_POP") X(Halt, "HALT")

enum class Op : std::uint8_t {
#define X(name, text) name,
    EXPRC_OPCODES(X)
#undef X
};

constexpr std::size_t kOpCount = static_cast<std::size_t>(Op::Halt) + 1;

const char* opName(Op op);

struct Instruction {
    Op op = Op::Halt;
    std::uint32_t arg = 0;  // constant index, slot or jump target
    Span span;              // source that produced it, for runtime errors
};

struct Chunk {
    std::vector<Instruction> code;
    std::vector<Value> constants;
    std::vector<std::string> slotNames;
    std::size_t inputCount = 0;
    std::size_t maxStack = 0;
};

enum class ArgKind { None, Constant, Slot, Target };
ArgKind argKind(Op op);

// Human-readable operand: a constant's value, a variable's name, "-> 7", or "".
std::string operandText(const Chunk& chunk, const Instruction& instruction);
std::string disassemble(const Chunk& chunk);

// Requires a program that passed the type checker.
Chunk compile(const Program& program);

}  // namespace exprc
