#include "lexer.hpp"

namespace exprc {

namespace {

// ASCII-only on purpose: <cctype> is locale-dependent.
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isNameStart(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool isNameChar(char c) { return isNameStart(c) || isDigit(c); }

class Lexer {
public:
    Lexer(std::string_view source, Diagnostics& diagnostics)
        : source_(source), diagnostics_(diagnostics) {}

    std::vector<Token> run() {
        while (pos_ < source_.size()) {
            const char c = source_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++pos_;
            } else if (isDigit(c) || (c == '.' && isDigit(peek(1)))) {
                number();
            } else if (isNameStart(c)) {
                name();
            } else {
                symbol();
            }
        }
        tokens_.push_back({TokenKind::End, "", {source_.size(), source_.size()}});
        return std::move(tokens_);
    }

private:
    char peek(std::size_t ahead) const {
        return pos_ + ahead < source_.size() ? source_[pos_ + ahead] : '\0';
    }

    void push(TokenKind kind, std::size_t length) {
        tokens_.push_back({kind, std::string(source_.substr(pos_, length)), {pos_, pos_ + length}});
        pos_ += length;
    }

    void error(std::size_t length, std::string message, std::string hint = "") {
        diagnostics_.push_back({Severity::Error, Stage::Lex, {pos_, pos_ + length},
                                std::move(message), std::move(hint)});
        pos_ += length;
    }

    void number() {
        std::size_t n = 0;
        bool isFloat = false;
        bool valid = true;
        while (isDigit(peek(n))) ++n;
        if (peek(n) == '.') {
            isFloat = true;
            ++n;
            valid = isDigit(peek(n));
            while (isDigit(peek(n))) ++n;
        }
        if (peek(n) == 'e' || peek(n) == 'E') {
            isFloat = true;
            ++n;
            if (peek(n) == '+' || peek(n) == '-') ++n;
            valid = valid && isDigit(peek(n));
            while (isDigit(peek(n))) ++n;
        }
        // Swallow the rest of things like `12abc` or `1.2.3` into one error.
        while (isNameChar(peek(n)) || peek(n) == '.') {
            valid = false;
            ++n;
        }
        if (valid) {
            push(isFloat ? TokenKind::Float : TokenKind::Int, n);
        } else {
            error(n, "malformed number '" + std::string(source_.substr(pos_, n)) + "'",
                  "numbers look like 42, 3.14 or 1.5e-3");
        }
    }

    void name() {
        std::size_t n = 1;
        while (isNameChar(peek(n))) ++n;
        const std::string_view text = source_.substr(pos_, n);
        TokenKind kind = TokenKind::Identifier;
        if (text == "true") kind = TokenKind::True;
        else if (text == "false") kind = TokenKind::False;
        else if (text == "let") kind = TokenKind::Let;
        push(kind, n);
    }

    void symbol() {
        const char next = peek(1);
        switch (source_[pos_]) {
            case '+': return push(TokenKind::Plus, 1);
            case '-': return push(TokenKind::Minus, 1);
            case '*': return push(TokenKind::Star, 1);
            case '/': return push(TokenKind::Slash, 1);
            case '%': return push(TokenKind::Percent, 1);
            case '?': return push(TokenKind::Question, 1);
            case ':': return push(TokenKind::Colon, 1);
            case ';': return push(TokenKind::Semicolon, 1);
            case '(': return push(TokenKind::LParen, 1);
            case ')': return push(TokenKind::RParen, 1);
            case '=': return next == '=' ? push(TokenKind::EqEq, 2) : push(TokenKind::Assign, 1);
            case '!': return next == '=' ? push(TokenKind::BangEq, 2) : push(TokenKind::Bang, 1);
            case '<': return next == '=' ? push(TokenKind::LessEq, 2) : push(TokenKind::Less, 1);
            case '>':
                return next == '=' ? push(TokenKind::GreaterEq, 2) : push(TokenKind::Greater, 1);
            case '&':
                if (next == '&') return push(TokenKind::AndAnd, 2);
                return error(1, "unexpected character '&'", "use '&&' for logical and");
            case '|':
                if (next == '|') return push(TokenKind::OrOr, 2);
                return error(1, "unexpected character '|'", "use '||' for logical or");
            default: break;
        }
        // Report a multi-byte UTF-8 character as one unit.
        std::size_t n = 1;
        while ((static_cast<unsigned char>(peek(n)) & 0xC0) == 0x80) ++n;
        error(n, "unexpected character '" + std::string(source_.substr(pos_, n)) + "'");
    }

    std::string_view source_;
    Diagnostics& diagnostics_;
    std::vector<Token> tokens_;
    std::size_t pos_ = 0;
};

}  // namespace

const char* tokenKindName(TokenKind kind) {
    switch (kind) {
        case TokenKind::Int: return "int";
        case TokenKind::Float: return "float";
        case TokenKind::Identifier: return "identifier";
        case TokenKind::True:
        case TokenKind::False: return "bool";
        case TokenKind::Let: return "keyword";
        case TokenKind::End: return "end";
        case TokenKind::Assign:
        case TokenKind::Semicolon:
        case TokenKind::LParen:
        case TokenKind::RParen: return "punctuation";
        default: return "operator";
    }
}

std::vector<Token> lex(std::string_view source, Diagnostics& diagnostics) {
    return Lexer(source, diagnostics).run();
}

bool isIdentifier(std::string_view text) {
    Diagnostics diagnostics;
    const auto tokens = lex(text, diagnostics);
    return diagnostics.empty() && tokens.size() == 2 && tokens[0].kind == TokenKind::Identifier &&
           tokens[0].text.size() == text.size();
}

}  // namespace exprc
