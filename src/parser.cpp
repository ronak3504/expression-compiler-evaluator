#include "parser.hpp"

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace exprc {

namespace {

struct SyntaxError {
    Diagnostic diagnostic;
};

struct OperatorInfo {
    BinaryOp op;
    int precedence;
};

std::optional<OperatorInfo> binaryOperator(TokenKind kind) {
    switch (kind) {
        case TokenKind::OrOr: return OperatorInfo{BinaryOp::Or, 1};
        case TokenKind::AndAnd: return OperatorInfo{BinaryOp::And, 2};
        case TokenKind::EqEq: return OperatorInfo{BinaryOp::Eq, 3};
        case TokenKind::BangEq: return OperatorInfo{BinaryOp::Ne, 3};
        case TokenKind::Less: return OperatorInfo{BinaryOp::Lt, 4};
        case TokenKind::LessEq: return OperatorInfo{BinaryOp::Le, 4};
        case TokenKind::Greater: return OperatorInfo{BinaryOp::Gt, 4};
        case TokenKind::GreaterEq: return OperatorInfo{BinaryOp::Ge, 4};
        case TokenKind::Plus: return OperatorInfo{BinaryOp::Add, 5};
        case TokenKind::Minus: return OperatorInfo{BinaryOp::Sub, 5};
        case TokenKind::Star: return OperatorInfo{BinaryOp::Mul, 6};
        case TokenKind::Slash: return OperatorInfo{BinaryOp::Div, 6};
        case TokenKind::Percent: return OperatorInfo{BinaryOp::Mod, 6};
        default: return std::nullopt;
    }
}

class Parser {
public:
    explicit Parser(const std::vector<Token>& tokens) : tokens_(tokens) {}

    Program program() {
        Program result;
        while (peek().kind == TokenKind::Let) {
            const Token& keyword = advance();
            const Token& name = expect(TokenKind::Identifier, "a variable name after 'let'");
            expect(TokenKind::Assign, "'=' after the variable name");
            ExprPtr value = expression();
            const Token& end = expect(TokenKind::Semicolon, "';' after the let binding");
            result.lets.push_back(
                {name.text, name.span, {keyword.span.start, end.span.end}, 0, std::move(value)});
        }
        result.body = expression();
        if (peek().kind != TokenKind::End) {
            fail(peek(), "unexpected " + describe(peek()) + " after the expression", hintFor(peek()));
        }
        return result;
    }

private:
    class DepthGuard {
    public:
        explicit DepthGuard(Parser& parser) : parser_(parser) {
            if (++parser_.depth_ > kMaxDepth) parser_.failTooDeep(parser_.peek().span);
        }
        ~DepthGuard() { --parser_.depth_; }
        DepthGuard(const DepthGuard&) = delete;
        DepthGuard& operator=(const DepthGuard&) = delete;

    private:
        Parser& parser_;
    };

    const Token& peek() const { return tokens_[pos_]; }

    // The End token is never consumed, so peek() is always valid.
    const Token& advance() {
        const Token& token = tokens_[pos_];
        if (token.kind != TokenKind::End) ++pos_;
        return token;
    }

    static std::string describe(const Token& token) {
        return token.kind == TokenKind::End ? "end of input" : "'" + token.text + "'";
    }

    static std::string hintFor(const Token& token) {
        if (token.kind == TokenKind::Assign) return "use '==' to compare values";
        if (token.kind == TokenKind::RParen) return "there is no matching '('";
        return "";
    }

    [[noreturn]] static void fail(const Token& token, std::string message, std::string hint = "") {
        throw SyntaxError{{Severity::Error, Stage::Parse, token.span, std::move(message),
                           std::move(hint)}};
    }

    [[noreturn]] static void failTooDeep(Span span) {
        throw SyntaxError{{Severity::Error, Stage::Parse, span,
                           "expression is nested too deeply (limit " + std::to_string(kMaxDepth) +
                               ")",
                           "split it up with let bindings"}};
    }

    const Token& expect(TokenKind kind, const std::string& what) {
        if (peek().kind != kind) {
            fail(peek(), "expected " + what + ", found " + describe(peek()));
        }
        return advance();
    }

    // Long operator chains build tall trees without recursing in the parser.
    ExprPtr node(NodeKind kind, Span span, std::vector<ExprPtr> kids) {
        ExprPtr result = makeNode(kind, span, std::move(kids));
        if (result->height > kMaxDepth) failTooDeep(span);
        return result;
    }

    ExprPtr expression() {
        const DepthGuard guard(*this);
        ExprPtr condition = binary(1);
        if (peek().kind != TokenKind::Question) return condition;
        advance();
        ExprPtr thenBranch = expression();
        expect(TokenKind::Colon, "':' in the conditional expression");
        ExprPtr elseBranch = expression();
        const Span span{condition->span.start, elseBranch->span.end};
        return node(NodeKind::Conditional, span,
                    kidList(std::move(condition), std::move(thenBranch), std::move(elseBranch)));
    }

    ExprPtr binary(int minPrecedence) {
        ExprPtr left = unary();
        while (const auto info = binaryOperator(peek().kind)) {
            if (info->precedence < minPrecedence) break;
            advance();
            ExprPtr right = binary(info->precedence + 1);
            const Span span{left->span.start, right->span.end};
            left = node(NodeKind::Binary, span, kidList(std::move(left), std::move(right)));
            left->binaryOp = info->op;
        }
        return left;
    }

    ExprPtr unary() {
        const DepthGuard guard(*this);
        const Token& token = peek();
        if (token.kind != TokenKind::Minus && token.kind != TokenKind::Bang) return primary();
        advance();
        // 9223372036854775808 is only representable once negated.
        if (token.kind == TokenKind::Minus && peek().kind == TokenKind::Int &&
            magnitude(peek()) == kMinMagnitude) {
            const Span span{token.span.start, advance().span.end};
            return makeLiteral(Value::ofInt(std::numeric_limits<std::int64_t>::min()), span);
        }
        ExprPtr operand = unary();
        const Span span{token.span.start, operand->span.end};
        ExprPtr result = node(NodeKind::Unary, span, kidList(std::move(operand)));
        result->unaryOp = token.kind == TokenKind::Minus ? UnaryOp::Neg : UnaryOp::Not;
        return result;
    }

    ExprPtr primary() {
        const Token& token = peek();
        switch (token.kind) {
            case TokenKind::Int: {
                const std::uint64_t value = magnitude(token);
                if (value >= kMinMagnitude) failIntRange(token);
                advance();
                return makeLiteral(Value::ofInt(static_cast<std::int64_t>(value)), token.span);
            }
            case TokenKind::Float: {
                const double value = std::strtod(token.text.c_str(), nullptr);
                if (std::isinf(value)) fail(token, "float literal is out of range");
                advance();
                return makeLiteral(Value::ofFloat(value), token.span);
            }
            case TokenKind::True:
            case TokenKind::False:
                advance();
                return makeLiteral(Value::ofBool(token.kind == TokenKind::True), token.span);
            case TokenKind::Identifier: {
                advance();
                ExprPtr variable = makeNode(NodeKind::Variable, token.span, {});
                variable->name = token.text;
                return variable;
            }
            case TokenKind::LParen: {
                advance();
                ExprPtr inner = expression();
                if (peek().kind != TokenKind::RParen) {
                    fail(peek(), "expected ')', found " + describe(peek()),
                         "the '(' at offset " + std::to_string(token.span.start) +
                             " is never closed");
                }
                // Widen the span so diagnostics underline the parentheses too.
                inner->span = {token.span.start, advance().span.end};
                return inner;
            }
            default:
                fail(token, "expected an expression, found " + describe(token),
                     token.kind == TokenKind::Let
                         ? "let bindings are only allowed at the start of the program"
                         : "");
        }
    }

    [[noreturn]] static void failIntRange(const Token& token) {
        fail(token, "integer literal is out of range for a 64-bit int",
             "write it as a float, e.g. " + token.text + ".0");
    }

    static std::uint64_t magnitude(const Token& token) {
        std::uint64_t value = 0;
        const char* const end = token.text.data() + token.text.size();
        if (std::from_chars(token.text.data(), end, value).ec != std::errc()) failIntRange(token);
        return value;
    }

    static constexpr std::uint64_t kMinMagnitude = std::uint64_t{1} << 63;

    const std::vector<Token>& tokens_;
    std::size_t pos_ = 0;
    std::size_t depth_ = 0;
};

}  // namespace

std::optional<Program> parse(const std::vector<Token>& tokens, Diagnostics& diagnostics) {
    try {
        return Parser(tokens).program();
    } catch (const SyntaxError& error) {
        diagnostics.push_back(error.diagnostic);
        return std::nullopt;
    }
}

}  // namespace exprc
