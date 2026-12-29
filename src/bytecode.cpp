#include "bytecode.hpp"

#include <algorithm>
#include <map>
#include <cstring>

namespace exprc {

const char* opName(Op op) {
    static const char* const names[] = {
#define X(name, text) text,
        EXPRC_OPCODES(X)
#undef X
    };
    return names[static_cast<std::size_t>(op)];
}

ArgKind argKind(Op op) {
    switch (op) {
        case Op::Const: return ArgKind::Constant;
        case Op::Load:
        case Op::Store: return ArgKind::Slot;
        case Op::Jump:
        case Op::JumpIfFalse:
        case Op::JumpIfFalseOrPop:
        case Op::JumpIfTrueOrPop: return ArgKind::Target;
        default: return ArgKind::None;
    }
}

std::string operandText(const Chunk& chunk, const Instruction& instruction) {
    switch (argKind(instruction.op)) {
        case ArgKind::Constant: return toString(chunk.constants[instruction.arg]);
        case ArgKind::Slot: return chunk.slotNames[instruction.arg];
        case ArgKind::Target: return "-> " + std::to_string(instruction.arg);
        case ArgKind::None: break;
    }
    return "";
}

std::string disassemble(const Chunk& chunk) {
    std::string out;
    for (std::size_t i = 0; i < chunk.code.size(); ++i) {
        const std::string offset = std::to_string(i);
        out += std::string(offset.size() < 4 ? 4 - offset.size() : 0, '0') + offset + "  ";
        std::string line = opName(chunk.code[i].op);
        const std::string operand = operandText(chunk, chunk.code[i]);
        if (!operand.empty()) {
            line.resize(std::max<std::size_t>(line.size(), 21), ' ');
            line += " " + operand;
        }
        out += line + "\n";
    }
    return out;
}

namespace {

class Compiler {
public:
    explicit Compiler(const Program& program) : program_(program) {}

    Chunk run() {
        chunk_.slotNames = program_.slotNames;
        chunk_.inputCount = program_.inputCount;
        for (const auto& let : program_.lets) {
            expression(*let.value);
            emit(Op::Store, let.span, -1, let.slot);
        }
        expression(*program_.body);
        emit(Op::Halt, program_.body->span, -1);
        return std::move(chunk_);
    }

private:
    // `effect` is the net change in stack depth on the fall-through path.
    std::size_t emit(Op op, Span span, int effect, std::size_t arg = 0) {
        chunk_.code.push_back({op, static_cast<std::uint32_t>(arg), span});
        depth_ += effect;
        chunk_.maxStack = std::max(chunk_.maxStack, static_cast<std::size_t>(depth_));
        return chunk_.code.size() - 1;
    }

    void patchToHere(std::size_t jump) {
        chunk_.code[jump].arg = static_cast<std::uint32_t>(chunk_.code.size());
    }

    std::size_t constant(const Value& value) {
        std::uint64_t bits = 0;
        if (value.type == Type::Float) std::memcpy(&bits, &value.f, sizeof bits);
        else bits = value.type == Type::Bool ? value.b : static_cast<std::uint64_t>(value.i);
        const auto [entry, inserted] =
            constantIndex_.try_emplace({value.type, bits}, chunk_.constants.size());
        if (inserted) chunk_.constants.push_back(value);
        return entry->second;
    }

    static Op typedOp(BinaryOp op, Type operands) {
        if (operands == Type::Bool) return op == BinaryOp::Eq ? Op::EqB : Op::NeB;
        const Op base = operands == Type::Int ? Op::AddI : Op::AddF;
        return static_cast<Op>(static_cast<int>(base) + static_cast<int>(op));
    }

    void expression(const Expr& e) {
        switch (e.kind) {
            case NodeKind::Literal: emit(Op::Const, e.span, +1, constant(e.value)); break;
            case NodeKind::Variable: emit(Op::Load, e.span, +1, e.slot); break;
            case NodeKind::ToFloat:
                expression(*e.kids[0]);
                emit(Op::ToFloat, e.span, 0);
                break;
            case NodeKind::Unary:
                expression(*e.kids[0]);
                if (e.unaryOp == UnaryOp::Not) emit(Op::Not, e.span, 0);
                else emit(e.type == Type::Int ? Op::NegI : Op::NegF, e.span, 0);
                break;
            case NodeKind::Binary: {
                expression(*e.kids[0]);
                if (isLogical(e.binaryOp)) {
                    const Op op =
                        e.binaryOp == BinaryOp::And ? Op::JumpIfFalseOrPop : Op::JumpIfTrueOrPop;
                    const std::size_t skip = emit(op, e.span, -1);
                    expression(*e.kids[1]);
                    patchToHere(skip);
                } else {
                    expression(*e.kids[1]);
                    emit(typedOp(e.binaryOp, e.kids[0]->type), e.span, -1);
                }
                break;
            }
            case NodeKind::Conditional: {
                expression(*e.kids[0]);
                const std::size_t toElse = emit(Op::JumpIfFalse, e.span, -1);
                expression(*e.kids[1]);
                const std::size_t toEnd = emit(Op::Jump, e.span, -1);
                patchToHere(toElse);
                expression(*e.kids[2]);
                patchToHere(toEnd);
                break;
            }
        }
    }

    const Program& program_;
    Chunk chunk_;
    std::map<std::pair<Type, std::uint64_t>, std::size_t> constantIndex_;
    std::ptrdiff_t depth_ = 0;
};

}  // namespace

Chunk compile(const Program& program) { return Compiler(program).run(); }

}  // namespace exprc
