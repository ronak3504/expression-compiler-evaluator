#include "diagnostics.hpp"

#include <algorithm>

namespace exprc {

namespace {
bool isContinuationByte(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }
}  // namespace

const char* severityName(Severity severity) {
    return severity == Severity::Error ? "error" : "warning";
}

const char* stageName(Stage stage) {
    switch (stage) {
        case Stage::Lex: return "lex";
        case Stage::Parse: return "parse";
        case Stage::Type: return "type";
        case Stage::Runtime: return "runtime";
    }
    return "unknown";
}

bool hasErrors(const Diagnostics& diagnostics) {
    return std::any_of(diagnostics.begin(), diagnostics.end(),
                       [](const Diagnostic& d) { return d.severity == Severity::Error; });
}

LineColumn locate(std::string_view source, std::size_t offset) {
    LineColumn at;
    offset = std::min(offset, source.size());
    for (std::size_t i = 0; i < offset; ++i) {
        if (source[i] == '\n') {
            ++at.line;
            at.column = 1;
        } else if (!isContinuationByte(source[i])) {
            ++at.column;
        }
    }
    return at;
}

std::string render(const Diagnostic& d, std::string_view source) {
    const std::size_t start = std::min(d.span.start, source.size());
    const LineColumn at = locate(source, start);

    std::size_t lineStart = start;
    while (lineStart > 0 && source[lineStart - 1] != '\n') --lineStart;
    const std::size_t lineEnd = std::min(source.find('\n', start), source.size());

    std::string out = std::string(severityName(d.severity)) + "[" + stageName(d.stage) +
                      "]: " + d.message + "\n";
    const std::string gutter = std::to_string(at.line);
    const std::string blank(gutter.size(), ' ');
    out += " " + blank + "--> " + std::to_string(at.line) + ":" + std::to_string(at.column) + "\n";
    out += " " + gutter + " | " + std::string(source.substr(lineStart, lineEnd - lineStart)) + "\n";
    out += " " + blank + " | ";
    for (std::size_t i = lineStart; i < start; ++i) {
        if (!isContinuationByte(source[i])) out += source[i] == '\t' ? '\t' : ' ';
    }
    std::size_t width = 0;
    for (std::size_t i = start; i < std::min(d.span.end, lineEnd); ++i) {
        if (!isContinuationByte(source[i])) ++width;
    }
    out += std::string(std::max<std::size_t>(width, 1), '^') + "\n";
    if (!d.hint.empty()) out += " " + blank + " = hint: " + d.hint + "\n";
    return out;
}

}  // namespace exprc
