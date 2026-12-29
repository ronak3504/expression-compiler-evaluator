#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace exprc {

// Half-open byte range [start, end) into the source text.
struct Span {
    std::size_t start = 0;
    std::size_t end = 0;
};

// Error is the type given to ill-typed nodes so that one mistake is reported once.
enum class Type { Int, Float, Bool, Error };

const char* typeName(Type type);

struct Value {
    Type type = Type::Int;
    union {
        std::int64_t i;
        double f;
        bool b;
    };

    Value() : i(0) {}
    static Value ofInt(std::int64_t v) { Value r; r.type = Type::Int; r.i = v; return r; }
    static Value ofFloat(double v) { Value r; r.type = Type::Float; r.f = v; return r; }
    static Value ofBool(bool v) { Value r; r.type = Type::Bool; r.b = v; return r; }
};

// Shortest text that reads back as the same value; floats always look like floats.
std::string toString(const Value& value);

// Bitwise identity: distinguishes 0.0 from -0.0 and treats equal NaNs as identical.
bool identical(const Value& a, const Value& b);

using Bindings = std::vector<std::pair<std::string, Value>>;

}  // namespace exprc
