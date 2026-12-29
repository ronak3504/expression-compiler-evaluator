#pragma once
#include <memory>
#include <string>
#include <vector>

#include "value.hpp"

namespace exprc {

// Arithmetic and comparison operators keep this order in the opcode table too.
enum class BinaryOp { Add, Sub, Mul, Div, Mod, Eq, Ne, Lt, Le, Gt, Ge, And, Or };
enum class UnaryOp { Neg, Not };

const char* symbol(BinaryOp op);
const char* symbol(UnaryOp op);
inline bool isArithmetic(BinaryOp op) { return op <= BinaryOp::Mod; }
inline bool isLogical(BinaryOp op) { return op >= BinaryOp::And; }

enum class NodeKind {
    Literal,
    Variable,
    Unary,        // kids: operand
    Binary,       // kids: left, right (&& and || short-circuit)
    Conditional,  // kids: condition, then, else
    ToFloat,      // kids: operand; inserted by the type checker, never written by users
};

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

struct Expr {
    NodeKind kind = NodeKind::Literal;
    Span span;
    Type type = Type::Error;  // set by the type checker

    Value value;                         // Literal
    std::string name;                    // Variable
    std::size_t slot = 0;                // Variable, set by the type checker
    UnaryOp unaryOp = UnaryOp::Neg;      // Unary
    BinaryOp binaryOp = BinaryOp::Add;   // Binary
    std::vector<ExprPtr> kids;
    std::size_t height = 1;

    bool isLiteral() const { return kind == NodeKind::Literal; }
};

struct Let {
    std::string name;
    Span nameSpan;
    Span span;
    std::size_t slot = 0;
    ExprPtr value;
};

// `let a = ...; let b = ...; body`
struct Program {
    std::vector<Let> lets;
    ExprPtr body;
    std::vector<std::string> slotNames;  // inputs first, then lets
    std::size_t inputCount = 0;
};

ExprPtr makeLiteral(Value value, Span span);
ExprPtr makeNode(NodeKind kind, Span span, std::vector<ExprPtr> kids);
template <typename... Kids>
std::vector<ExprPtr> kidList(Kids... kids) {
    std::vector<ExprPtr> list;
    (list.push_back(std::move(kids)), ...);
    return list;
}

ExprPtr clone(const Expr& expr);
Program clone(const Program& program);

std::string label(const Expr& expr);        // "Binary +", "Literal 3", ...
std::string toSource(const Expr& expr);     // parenthesised, single line
std::string dumpTree(const Program& program);

}  // namespace exprc
