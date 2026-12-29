#include "checker.hpp"

#include <algorithm>
#include <map>
#include <numeric>

namespace exprc {

namespace {

bool isNumeric(Type type) { return type == Type::Int || type == Type::Float; }

std::size_t editDistance(const std::string& a, const std::string& b) {
    std::vector<std::size_t> row(b.size() + 1);
    std::iota(row.begin(), row.end(), std::size_t{0});
    for (std::size_t i = 1; i <= a.size(); ++i) {
        std::size_t diagonal = row[0];
        row[0] = i;
        for (std::size_t j = 1; j <= b.size(); ++j) {
            const std::size_t substitute = diagonal + (a[i - 1] == b[j - 1] ? 0 : 1);
            diagonal = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, substitute});
        }
    }
    return row[b.size()];
}

class Checker {
public:
    Checker(Program& program, Diagnostics& diagnostics)
        : program_(program), diagnostics_(diagnostics) {}

    void run(const Bindings& inputs) {
        for (const auto& [name, value] : inputs) declare(name, value.type);
        program_.inputCount = inputs.size();

        std::vector<std::string> letNames;
        for (auto& let : program_.lets) {
            // Visit first: `let x = x + 1;` reads the outer x.
            const Type type = visit(let.value);
            if (std::find(letNames.begin(), letNames.end(), let.name) != letNames.end()) {
                report(Severity::Error, let.nameSpan, "'" + let.name + "' is already defined",
                       "let bindings cannot be reassigned; pick another name");
            }
            letNames.push_back(let.name);
            let.slot = declare(let.name, type);
        }
        visit(program_.body);

        for (const auto& let : program_.lets) {
            if (!used_[let.slot] && let.name[0] != '_') {
                report(Severity::Warning, let.nameSpan, "'" + let.name + "' is never used",
                       "remove it, or prefix the name with '_'");
            }
        }
    }

private:
    struct Symbol {
        std::size_t slot;
        Type type;
    };

    std::size_t declare(const std::string& name, Type type) {
        const std::size_t slot = program_.slotNames.size();
        program_.slotNames.push_back(name);
        used_.push_back(false);
        scope_[name] = {slot, type};
        return slot;
    }

    void report(Severity severity, Span span, std::string message, std::string hint = "") {
        diagnostics_.push_back(
            {severity, Stage::Type, span, std::move(message), std::move(hint)});
    }

    Type error(Span span, std::string message, std::string hint = "") {
        report(Severity::Error, span, std::move(message), std::move(hint));
        return Type::Error;
    }

    Type visit(ExprPtr& e) {
        for (auto& kid : e->kids) visit(kid);
        e->type = typeOf(*e);
        return e->type;
    }

    Type typeOf(Expr& e) {
        for (const auto& kid : e.kids) {
            if (kid->type == Type::Error) return Type::Error;  // already reported
        }
        switch (e.kind) {
            case NodeKind::Literal: return e.value.type;
            case NodeKind::Variable: return variable(e);
            case NodeKind::Unary: return unary(e);
            case NodeKind::Binary: return binary(e);
            case NodeKind::Conditional: return conditional(e);
            case NodeKind::ToFloat: return Type::Float;
        }
        return Type::Error;
    }

    Type variable(Expr& e) {
        const auto found = scope_.find(e.name);
        if (found == scope_.end()) {
            return error(e.span, "undefined variable '" + e.name + "'", suggestion(e.name));
        }
        e.slot = found->second.slot;
        used_[e.slot] = true;
        return found->second.type;
    }

    std::string suggestion(const std::string& name) const {
        std::string best;
        std::size_t bestDistance = std::min<std::size_t>(3, name.size());
        for (const auto& entry : scope_) {
            const std::size_t distance = editDistance(name, entry.first);
            if (distance < bestDistance) {
                bestDistance = distance;
                best = entry.first;
            }
        }
        return best.empty() ? "" : "did you mean '" + best + "'?";
    }

    Type unary(const Expr& e) {
        const Type operand = e.kids[0]->type;
        if (e.unaryOp == UnaryOp::Neg) {
            if (isNumeric(operand)) return operand;
            return error(e.span, "operator '-' needs a number, got bool",
                         "use '!' to negate a bool");
        }
        if (operand == Type::Bool) return Type::Bool;
        return error(e.span, std::string("operator '!' needs a bool, got ") + typeName(operand),
                     "compare explicitly, e.g. x == 0");
    }

    Type binary(Expr& e) {
        const Type left = e.kids[0]->type;
        const Type right = e.kids[1]->type;
        const std::string op = std::string("operator '") + symbol(e.binaryOp) + "'";
        const std::string got =
            std::string(", got ") + typeName(left) + " and " + typeName(right);

        if (isLogical(e.binaryOp)) {
            if (left == Type::Bool && right == Type::Bool) return Type::Bool;
            return error(e.span, op + " needs two bools" + got, "compare explicitly, e.g. x != 0");
        }
        const bool equality = e.binaryOp == BinaryOp::Eq || e.binaryOp == BinaryOp::Ne;
        if (equality && left == Type::Bool && right == Type::Bool) return Type::Bool;
        if (!isNumeric(left) || !isNumeric(right)) {
            if (equality) return error(e.span, op + " needs operands of the same kind" + got);
            const bool chained = !isArithmetic(e.binaryOp) && e.kids[0]->kind == NodeKind::Binary &&
                                 !isArithmetic(e.kids[0]->binaryOp);
            return error(e.span, op + " needs two numbers" + got,
                         chained ? "comparisons do not chain; write a < b && b < c" : "");
        }
        const Type common = unify(e.kids[0], e.kids[1]);
        return isArithmetic(e.binaryOp) ? common : Type::Bool;
    }

    Type conditional(Expr& e) {
        const Type condition = e.kids[0]->type;
        if (condition != Type::Bool) {
            return error(e.kids[0]->span,
                         std::string("condition must be a bool, got ") + typeName(condition),
                         "compare explicitly, e.g. x != 0");
        }
        const Type a = e.kids[1]->type;
        const Type b = e.kids[2]->type;
        if (a == b) return a;
        if (isNumeric(a) && isNumeric(b)) return unify(e.kids[1], e.kids[2]);
        return error(e.span, std::string("branches have incompatible types ") + typeName(a) +
                                 " and " + typeName(b));
    }

    // Both operands must be numeric; promotes the int side of a mixed pair.
    static Type unify(ExprPtr& a, ExprPtr& b) {
        if (a->type == b->type) return a->type;
        ExprPtr& integer = a->type == Type::Int ? a : b;
        const Span span = integer->span;
        integer = makeNode(NodeKind::ToFloat, span, kidList(std::move(integer)));
        integer->type = Type::Float;
        return Type::Float;
    }

    Program& program_;
    Diagnostics& diagnostics_;
    std::map<std::string, Symbol> scope_;
    std::vector<bool> used_;
};

}  // namespace

void check(Program& program, const Bindings& inputs, Diagnostics& diagnostics) {
    Checker(program, diagnostics).run(inputs);
}

}  // namespace exprc
