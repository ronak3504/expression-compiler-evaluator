#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "diagnostics.hpp"

namespace exprc {

enum class TokenKind {
    Int, Float, Identifier,
    True, False, Let,
    Plus, Minus, Star, Slash, Percent,
    EqEq, BangEq, Less, LessEq, Greater, GreaterEq,
    AndAnd, OrOr, Bang,
    Assign, Question, Colon, Semicolon, LParen, RParen,
    End,
};

struct Token {
    TokenKind kind = TokenKind::End;
    std::string text;
    Span span;
};

const char* tokenKindName(TokenKind kind);

// Always returns a list terminated by an End token. Problems are appended to
// `diagnostics`; lexing continues past them so that all are reported at once.
std::vector<Token> lex(std::string_view source, Diagnostics& diagnostics);

// True if `text` is exactly one identifier and not a keyword.
bool isIdentifier(std::string_view text);

}  // namespace exprc
