#include "value.hpp"

#include <charconv>
#include <cmath>
#include <cstring>

namespace exprc {

const char* typeName(Type type) {
    switch (type) {
        case Type::Int: return "int";
        case Type::Float: return "float";
        case Type::Bool: return "bool";
        case Type::Error: return "error";
    }
    return "error";
}

std::string toString(const Value& value) {
    switch (value.type) {
        case Type::Int: return std::to_string(value.i);
        case Type::Bool: return value.b ? "true" : "false";
        case Type::Error: return "<error>";
        case Type::Float: break;
    }
    if (std::isnan(value.f)) return "nan";
    if (std::isinf(value.f)) return value.f < 0 ? "-inf" : "inf";
    char buffer[64];
    const auto end = std::to_chars(buffer, buffer + sizeof buffer, value.f).ptr;
    std::string text(buffer, end);
    if (text.find_first_of(".e") == std::string::npos) text += ".0";
    return text;
}

bool identical(const Value& a, const Value& b) {
    if (a.type != b.type) return false;
    switch (a.type) {
        case Type::Int: return a.i == b.i;
        case Type::Bool: return a.b == b.b;
        case Type::Float: return std::memcmp(&a.f, &b.f, sizeof a.f) == 0;
        case Type::Error: return true;
    }
    return false;
}

}  // namespace exprc
