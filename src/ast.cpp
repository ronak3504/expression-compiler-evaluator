#include "ast.hpp"

#include <algorithm>

namespace exprc {

const char* symbol(BinaryOp op) {
    static const char* const names[] = {"+",  "-", "*",  "/", "%",  "==", "!=",
                                        "<", "<=", ">", ">=", "&&", "||"};
    return names[static_cast<std::size_t>(op)];
}

const char* symbol(UnaryOp op) { return op == UnaryOp::Neg ? "-" : "!"; }

ExprPtr makeLiteral(Value value, Span span) {
    auto node = std::make_unique<Expr>();
    node->span = span;
    node->type = value.type;
    node->value = value;
    return node;
}

ExprPtr makeNode(NodeKind kind, Span span, std::vector<ExprPtr> kids) {
    auto node = std::make_unique<Expr>();
    node->kind = kind;
    node->span = span;
    for (const auto& kid : kids) node->height = std::max(node->height, kid->height + 1);
    node->kids = std::move(kids);
    return node;
}

ExprPtr clone(const Expr& e) {
    auto copy = std::make_unique<Expr>();
    copy->kind = e.kind;
    copy->span = e.span;
    copy->type = e.type;
    copy->value = e.value;
    copy->name = e.name;
    copy->slot = e.slot;
    copy->unaryOp = e.unaryOp;
    copy->binaryOp = e.binaryOp;
    copy->height = e.height;
    for (const auto& kid : e.kids) copy->kids.push_back(clone(*kid));
    return copy;
}

Program clone(const Program& program) {
    Program copy;
    for (const auto& let : program.lets) {
        copy.lets.push_back({let.name, let.nameSpan, let.span, let.slot, clone(*let.value)});
    }
    copy.body = clone(*program.body);
    copy.slotNames = program.slotNames;
    copy.inputCount = program.inputCount;
    return copy;
}

std::string label(const Expr& e) {
    switch (e.kind) {
        case NodeKind::Literal: return "Literal " + toString(e.value);
        case NodeKind::Variable: return "Variable " + e.name;
        case NodeKind::Unary: return std::string("Unary ") + symbol(e.unaryOp);
        case NodeKind::Binary: return std::string("Binary ") + symbol(e.binaryOp);
        case NodeKind::Conditional: return "Conditional ?:";
        case NodeKind::ToFloat: return "ToFloat";
    }
    return "?";
}

std::string toSource(const Expr& e) {
    const auto kid = [&](std::size_t i) {
        const Expr& k = *e.kids[i];
        const bool compound = k.kind == NodeKind::Binary || k.kind == NodeKind::Conditional;
        return compound ? "(" + toSource(k) + ")" : toSource(k);
    };
    switch (e.kind) {
        case NodeKind::Literal: return toString(e.value);
        case NodeKind::Variable: return e.name;
        case NodeKind::Unary: return symbol(e.unaryOp) + kid(0);
        case NodeKind::Binary: return kid(0) + " " + symbol(e.binaryOp) + " " + kid(1);
        case NodeKind::Conditional: return kid(0) + " ? " + kid(1) + " : " + kid(2);
        case NodeKind::ToFloat: return "float(" + toSource(*e.kids[0]) + ")";
    }
    return "?";
}

namespace {

void dump(const Expr& e, const std::string& prefix, bool last, std::string& out) {
    out += prefix + (last ? "└─ " : "├─ ") + label(e) + " : " + typeName(e.type) + "\n";
    const std::string inner = prefix + (last ? "   " : "│  ");
    for (std::size_t i = 0; i < e.kids.size(); ++i) {
        dump(*e.kids[i], inner, i + 1 == e.kids.size(), out);
    }
}

}  // namespace

std::string dumpTree(const Program& program) {
    std::string out = "Program\n";
    for (const auto& let : program.lets) {
        out += "├─ Let " + let.name + "\n";
        dump(*let.value, "│  ", true, out);
    }
    dump(*program.body, "", true, out);
    return out;
}

}  // namespace exprc
