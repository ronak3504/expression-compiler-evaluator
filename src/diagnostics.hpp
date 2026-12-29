#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "value.hpp"

namespace exprc {

enum class Severity { Error, Warning };
enum class Stage { Lex, Parse, Type, Runtime };

struct Diagnostic {
    Severity severity = Severity::Error;
    Stage stage = Stage::Lex;
    Span span;
    std::string message;
    std::string hint;  // may be empty
};

using Diagnostics = std::vector<Diagnostic>;

struct LineColumn {
    std::size_t line = 1;    // 1-based
    std::size_t column = 1;  // 1-based, in code points
};

const char* severityName(Severity severity);
const char* stageName(Stage stage);
bool hasErrors(const Diagnostics& diagnostics);
LineColumn locate(std::string_view source, std::size_t offset);

// Renders a diagnostic with the offending source line and a caret underline.
std::string render(const Diagnostic& diagnostic, std::string_view source);

}  // namespace exprc
