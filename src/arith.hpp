#pragma once
// Operator semantics, shared by the VM and the constant folder so that folding
// can never disagree with execution.
#include <cmath>
#include <cstdint>
#include <limits>

namespace exprc {

enum class Trap { None, Overflow, DivideByZero };

inline const char* trapMessage(Trap trap) {
    switch (trap) {
        case Trap::None: return "no error";
        case Trap::Overflow: return "integer overflow";
        case Trap::DivideByZero: return "integer division by zero";
    }
    return "unknown trap";
}

inline Trap addInt(std::int64_t a, std::int64_t b, std::int64_t& out) {
    return __builtin_add_overflow(a, b, &out) ? Trap::Overflow : Trap::None;
}
inline Trap subInt(std::int64_t a, std::int64_t b, std::int64_t& out) {
    return __builtin_sub_overflow(a, b, &out) ? Trap::Overflow : Trap::None;
}
inline Trap mulInt(std::int64_t a, std::int64_t b, std::int64_t& out) {
    return __builtin_mul_overflow(a, b, &out) ? Trap::Overflow : Trap::None;
}
inline Trap divInt(std::int64_t a, std::int64_t b, std::int64_t& out) {
    if (b == 0) return Trap::DivideByZero;
    if (b == -1) return subInt(0, a, out);  // INT64_MIN / -1 overflows
    out = a / b;
    return Trap::None;
}
inline Trap modInt(std::int64_t a, std::int64_t b, std::int64_t& out) {
    if (b == 0) return Trap::DivideByZero;
    out = b == -1 ? 0 : a % b;  // INT64_MIN % -1 is undefined in C++
    return Trap::None;
}

}  // namespace exprc
