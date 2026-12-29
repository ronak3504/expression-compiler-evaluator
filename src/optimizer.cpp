#include "optimizer.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

#include "arith.hpp"

namespace exprc {

namespace {

constexpr const char* kFold = "constant-folding";
constexpr const char* kPropagate = "constant-propagation";
constexpr const char* kSimplify = "algebraic-simplification";
constexpr const char* kDead = "dead-subexpression";

template <typename T>
bool compare(BinaryOp op, T a, T b) {
    switch (op) {
        case BinaryOp::Eq: return a == b;
        case BinaryOp::Ne: return a != b;
        case BinaryOp::Lt: return a < b;
        case BinaryOp::Le: return a <= b;
        case BinaryOp::Gt: return a > b;
        default: return a >= b;
    }
}

// nullopt when evaluation would trap; the VM then reports it at run time.
std::optional<Value> foldBinary(BinaryOp op, const Value& a, const Value& b) {
    if (a.type == Type::Bool) return Value::ofBool(compare(op, a.b, b.b));
    if (a.type == Type::Float) {
        switch (op) {
            case BinaryOp::Add: return Value::ofFloat(a.f + b.f);
            case BinaryOp::Sub: return Value::ofFloat(a.f - b.f);
            case BinaryOp::Mul: return Value::ofFloat(a.f * b.f);
            case BinaryOp::Div: return Value::ofFloat(a.f / b.f);
            case BinaryOp::Mod: return Value::ofFloat(std::fmod(a.f, b.f));
            default: return Value::ofBool(compare(op, a.f, b.f));
        }
    }
    std::int64_t out = 0;
    Trap trap = Trap::None;
    switch (op) {
        case BinaryOp::Add: trap = addInt(a.i, b.i, out); break;
        case BinaryOp::Sub: trap = subInt(a.i, b.i, out); break;
        case BinaryOp::Mul: trap = mulInt(a.i, b.i, out); break;
        case BinaryOp::Div: trap = divInt(a.i, b.i, out); break;
        case BinaryOp::Mod: trap = modInt(a.i, b.i, out); break;
        default: return Value::ofBool(compare(op, a.i, b.i));
    }
    if (trap != Trap::None) return std::nullopt;
    return Value::ofInt(out);
}

bool isInt(const Expr& e, std::int64_t value) {
    return e.isLiteral() && e.value.type == Type::Int && e.value.i == value;
}
bool isFloat(const Expr& e, double value) {
    return e.isLiteral() && identical(e.value, Value::ofFloat(value));
}
bool isBool(const Expr& e, bool value) {
    return e.isLiteral() && e.value.type == Type::Bool && e.value.b == value;
}

// Conservative: could evaluating this raise a runtime error?
bool mayTrap(const Expr& e) {
    if (std::any_of(e.kids.begin(), e.kids.end(), [](const auto& k) { return mayTrap(*k); })) {
        return true;
    }
    if (e.type != Type::Int) return false;
    if (e.kind == NodeKind::Unary) return true;
    if (e.kind != NodeKind::Binary) return false;
    const Expr& right = *e.kids[1];
    switch (e.binaryOp) {
        case BinaryOp::Div: return !right.isLiteral() || right.value.i == 0 || right.value.i == -1;
        case BinaryOp::Mod: return !right.isLiteral() || right.value.i == 0;
        default: return true;  // + - * can overflow
    }
}

void countUses(const Expr& e, std::vector<std::size_t>& uses) {
    if (e.kind == NodeKind::Variable) ++uses[e.slot];
    for (const auto& kid : e.kids) countUses(*kid, uses);
}

std::string preview(const Expr& e) {
    std::string text = toSource(e);
    if (text.size() > 80) text = text.substr(0, 77) + "...";
    return text;
}

class Optimizer {
public:
    explicit Optimizer(Program& program) : program_(program) {}

    std::vector<Rewrite> run() {
        std::size_t before = 0;
        do {
            before = log_.size();
            for (auto& let : program_.lets) {
                visit(let.value);
                if (let.value->isLiteral()) constants_[let.slot] = let.value->value;
            }
            visit(program_.body);
            removeUnusedLets();
        } while (log_.size() != before);
        return std::move(log_);
    }

private:
    void replace(ExprPtr& e, ExprPtr with, const char* pass) {
        log_.push_back({pass, preview(*e), preview(*with)});
        e = std::move(with);
    }
    void replaceWithKid(ExprPtr& e, std::size_t index, const char* pass) {
        ExprPtr kid = std::move(e->kids[index]);
        e->kids[index] = clone(*kid);  // keep e printable for the log
        replace(e, std::move(kid), pass);
    }
    void replaceWithValue(ExprPtr& e, Value value, const char* pass) {
        const Span span = e->span;
        replace(e, makeLiteral(value, span), pass);
    }

    void visit(ExprPtr& e) {
        // Decide on the condition first so that dead code is dropped, not folded.
        if (!e->kids.empty()) visit(e->kids[0]);
        if (pruneUnreachable(e)) return visit(e);
        for (std::size_t i = 1; i < e->kids.size(); ++i) visit(e->kids[i]);

        switch (e->kind) {
            case NodeKind::Literal: break;
            case NodeKind::Variable: variable(e); break;
            case NodeKind::Unary: unary(e); break;
            case NodeKind::Binary: isLogical(e->binaryOp) ? logical(e) : binary(e); break;
            case NodeKind::Conditional: conditional(e); break;
            case NodeKind::ToFloat:
                if (e->kids[0]->isLiteral()) {
                    const auto value = static_cast<double>(e->kids[0]->value.i);
                    replaceWithValue(e, Value::ofFloat(value), kFold);
                }
                break;
        }
    }

    bool pruneUnreachable(ExprPtr& e) {
        if (e->kids.empty() || !e->kids[0]->isLiteral()) return false;
        const Value& first = e->kids[0]->value;
        if (e->kind == NodeKind::Conditional) {
            replaceWithKid(e, first.b ? 1 : 2, kDead);
            return true;
        }
        if (e->kind == NodeKind::Binary && isLogical(e->binaryOp)) {
            // false && x  and  true || x  never look at x; otherwise the result is x.
            const bool decided = first.b == (e->binaryOp == BinaryOp::Or);
            replaceWithKid(e, decided ? 0 : 1, decided ? kDead : kSimplify);
            return true;
        }
        return false;
    }

    void variable(ExprPtr& e) {
        const auto found = constants_.find(e->slot);
        if (found != constants_.end()) replaceWithValue(e, found->second, kPropagate);
    }

    void unary(ExprPtr& e) {
        const Expr& operand = *e->kids[0];
        if (operand.isLiteral()) {
            if (e->unaryOp == UnaryOp::Not) {
                return replaceWithValue(e, Value::ofBool(!operand.value.b), kFold);
            }
            if (operand.type == Type::Float) {
                return replaceWithValue(e, Value::ofFloat(-operand.value.f), kFold);
            }
            std::int64_t out = 0;
            if (subInt(0, operand.value.i, out) == Trap::None) {
                replaceWithValue(e, Value::ofInt(out), kFold);
            }
            return;
        }
        // Not for ints: -(-x) must still trap when x is INT64_MIN.
        const bool involution = e->unaryOp == UnaryOp::Not || operand.type == Type::Float;
        if (involution && operand.kind == NodeKind::Unary && operand.unaryOp == e->unaryOp) {
            ExprPtr inner = clone(*operand.kids[0]);
            replace(e, std::move(inner), kSimplify);
        }
    }

    void binary(ExprPtr& e) {
        const Expr& a = *e->kids[0];
        const Expr& b = *e->kids[1];
        if (a.isLiteral() && b.isLiteral()) {
            if (const auto value = foldBinary(e->binaryOp, a.value, b.value)) {
                replaceWithValue(e, *value, kFold);
            }
            return;
        }
        // Float x + 0.0 is absent on purpose: it turns -0.0 into 0.0.
        switch (e->binaryOp) {
            case BinaryOp::Add:
                if (isInt(b, 0)) return replaceWithKid(e, 0, kSimplify);
                if (isInt(a, 0)) return replaceWithKid(e, 1, kSimplify);
                break;
            case BinaryOp::Sub:
                if (isInt(b, 0) || isFloat(b, 0.0)) return replaceWithKid(e, 0, kSimplify);
                break;
            case BinaryOp::Mul:
                if (isInt(b, 1) || isFloat(b, 1.0)) return replaceWithKid(e, 0, kSimplify);
                if (isInt(a, 1) || isFloat(a, 1.0)) return replaceWithKid(e, 1, kSimplify);
                if ((isInt(b, 0) && !mayTrap(a)) || (isInt(a, 0) && !mayTrap(b))) {
                    return replaceWithValue(e, Value::ofInt(0), kDead);
                }
                break;
            case BinaryOp::Div:
                if (isInt(b, 1) || isFloat(b, 1.0)) return replaceWithKid(e, 0, kSimplify);
                break;
            case BinaryOp::Mod:
                if (isInt(b, 1) && !mayTrap(a)) return replaceWithValue(e, Value::ofInt(0), kDead);
                break;
            default: break;
        }
    }

    // The left operand is not a literal here; see pruneUnreachable.
    void logical(ExprPtr& e) {
        const Expr& right = *e->kids[1];
        if (!right.isLiteral()) return;
        const bool absorbing = e->binaryOp == BinaryOp::Or;
        if (isBool(right, !absorbing)) {
            replaceWithKid(e, 0, kSimplify);
        } else if (!mayTrap(*e->kids[0])) {
            replaceWithValue(e, Value::ofBool(absorbing), kDead);
        }
    }

    void conditional(ExprPtr& e) {
        const Expr& a = *e->kids[1];
        const Expr& b = *e->kids[2];
        if (a.isLiteral() && b.isLiteral() && identical(a.value, b.value) && !mayTrap(*e->kids[0])) {
            replaceWithValue(e, a.value, kDead);
        }
    }

    void removeUnusedLets() {
        std::vector<std::size_t> uses(program_.slotNames.size());
        countUses(*program_.body, uses);
        // Backwards, so that a let used only by a dead let is dead as well.
        for (std::size_t i = program_.lets.size(); i-- > 0;) {
            const Let& let = program_.lets[i];
            if (uses[let.slot] == 0 && !mayTrap(*let.value)) {
                log_.push_back({kDead, "let " + let.name + " = " + preview(*let.value), "(removed)"});
                program_.lets.erase(program_.lets.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                countUses(*let.value, uses);
            }
        }
    }

    Program& program_;
    std::map<std::size_t, Value> constants_;
    std::vector<Rewrite> log_;
};

}  // namespace

std::vector<Rewrite> optimize(Program& program) { return Optimizer(program).run(); }

}  // namespace exprc
