#include <cmath>
#include <cstdio>

#include "pipeline.hpp"

namespace exprc {

namespace {

// Length of the valid UTF-8 sequence at `pos`, or 0 if malformed.
std::size_t utf8Length(std::string_view s, std::size_t pos) {
    const auto byte = [&](std::size_t i) -> unsigned {
        return pos + i < s.size() ? static_cast<unsigned char>(s[pos + i]) : 0U;
    };
    const auto continues = [&](std::size_t i) { return (byte(i) & 0xC0U) == 0x80U; };
    const unsigned lead = byte(0);
    if (lead < 0x80) return 1;
    if (lead >= 0xC2 && lead <= 0xDF) return continues(1) ? 2 : 0;
    if (lead >= 0xE0 && lead <= 0xEF) {
        if (lead == 0xE0 && byte(1) < 0xA0) return 0;  // overlong
        if (lead == 0xED && byte(1) > 0x9F) return 0;  // surrogate
        return continues(1) && continues(2) ? 3 : 0;
    }
    if (lead >= 0xF0 && lead <= 0xF4) {
        if (lead == 0xF0 && byte(1) < 0x90) return 0;
        if (lead == 0xF4 && byte(1) > 0x8F) return 0;
        return continues(1) && continues(2) && continues(3) ? 4 : 0;
    }
    return 0;
}

class JsonWriter {
public:
    JsonWriter& open(char bracket) {
        separate();
        out_ += bracket;
        first_ = true;
        return *this;
    }
    JsonWriter& close(char bracket) {
        out_ += bracket;
        first_ = false;
        return *this;
    }
    JsonWriter& key(std::string_view name) {
        string(name);
        out_ += ':';
        first_ = true;  // the value needs no comma
        return *this;
    }
    void raw(std::string_view text) {
        separate();
        out_ += text;
    }
    void null() { raw("null"); }
    void boolean(bool value) { raw(value ? "true" : "false"); }
    void number(std::uint64_t value) { raw(std::to_string(value)); }
    void string(std::string_view text) {
        separate();
        out_ += '"';
        for (std::size_t i = 0; i < text.size();) {
            const char c = text[i];
            const std::size_t length = utf8Length(text, i);
            if (length == 0) {
                out_ += "\\ufffd";
                ++i;
                continue;
            }
            if (c == '"' || c == '\\') {
                out_ += '\\';
                out_ += c;
            } else if (length == 1 && (static_cast<unsigned char>(c) < 0x20 || c == 0x7F)) {
                char escape[8];
                std::snprintf(escape, sizeof escape, "\\u%04x", static_cast<unsigned>(c));
                out_ += escape;
            } else {
                out_ += text.substr(i, length);
            }
            i += length;
        }
        out_ += '"';
    }
    std::string take() { return std::move(out_); }

private:
    void separate() {
        if (!first_) out_ += ',';
        first_ = false;
    }

    std::string out_;
    bool first_ = true;
};

void writeSpan(JsonWriter& w, Span span) {
    w.key("start").number(span.start);
    w.key("end").number(span.end);
}

// "value" is null for inf/nan, which JSON cannot express; "text" is always exact.
void writeValue(JsonWriter& w, const Value& value) {
    w.open('{');
    w.key("type").string(typeName(value.type));
    w.key("value");
    if (value.type == Type::Float && !std::isfinite(value.f)) w.null();
    else w.raw(toString(value));
    w.key("text").string(toString(value));
    w.close('}');
}

void writeExpr(JsonWriter& w, const Expr& e) {
    w.open('{');
    w.key("label").string(label(e));
    w.key("type").string(typeName(e.type));
    writeSpan(w, e.span);
    w.key("children").open('[');
    for (const auto& kid : e.kids) writeExpr(w, *kid);
    w.close(']').close('}');
}

void writeAst(JsonWriter& w, const Program& program) {
    w.open('{');
    w.key("label").string("Program");
    w.key("type").string(typeName(program.body->type));
    writeSpan(w, {program.lets.empty() ? program.body->span.start : program.lets[0].span.start,
                  program.body->span.end});
    w.key("children").open('[');
    for (const auto& let : program.lets) {
        w.open('{');
        w.key("label").string("Let " + let.name);
        w.key("type").string(typeName(let.value->type));
        writeSpan(w, let.span);
        w.key("children").open('[');
        writeExpr(w, *let.value);
        w.close(']').close('}');
    }
    writeExpr(w, *program.body);
    w.close(']').close('}');
}

void writeChunk(JsonWriter& w, const Chunk& chunk) {
    w.open('[');
    for (std::size_t i = 0; i < chunk.code.size(); ++i) {
        const Instruction& in = chunk.code[i];
        w.open('{');
        w.key("offset").number(i);
        w.key("op").string(opName(in.op));
        w.key("arg");
        if (argKind(in.op) == ArgKind::None) w.null();
        else w.number(in.arg);
        w.key("operand").string(operandText(chunk, in));
        writeSpan(w, in.span);
        w.close('}');
    }
    w.close(']');
}

std::string nanosText(double nanos) {
    char text[64];
    std::snprintf(text, sizeof text, "%.1f", nanos);
    return text;
}

void writeExecution(JsonWriter& w, const Execution& run) {
    w.open('{');
    w.key("instruction_count").number(run.instructionCount);
    w.key("runtime_ns").raw(nanosText(run.nanosPerRun));
    w.key("timed_runs").number(run.runs);
    w.key("opcodes").open('{');
    for (std::size_t i = 0; i < kOpCount; ++i) {
        if (run.opcodeCounts[i] > 0) {
            w.key(opName(static_cast<Op>(i))).number(run.opcodeCounts[i]);
        }
    }
    w.close('}').close('}');
}

template <typename Write>
void writeBoth(JsonWriter& w, const char* name, const Report& report, Write write) {
    w.key(name).open('{');
    w.key("unoptimized");
    if (!report.unoptimized || !write(*report.unoptimized)) w.null();
    w.key("optimized");
    if (!report.optimized || !write(*report.optimized)) w.null();
    w.close('}');
}

}  // namespace

std::string toJson(const Report& report) {
    JsonWriter w;
    const Execution* run = report.execution();
    w.open('{');
    w.key("ok").boolean(report.ok());
    w.key("expression").string(report.source);
    w.key("optimize").boolean(report.options.optimize);

    w.key("result");
    if (run && run->trap == Trap::None) writeValue(w, run->value);
    else w.null();
    w.key("instruction_count");
    if (run) w.number(run->instructionCount);
    else w.null();
    w.key("runtime_ns");
    if (run) w.raw(nanosText(run->nanosPerRun));
    else w.null();

    w.key("diagnostics").open('[');
    for (const auto& d : report.diagnostics) {
        const LineColumn at = locate(report.source, d.span.start);
        w.open('{');
        w.key("severity").string(severityName(d.severity));
        w.key("stage").string(stageName(d.stage));
        w.key("message").string(d.message);
        w.key("hint").string(d.hint);
        writeSpan(w, d.span);
        w.key("line").number(at.line);
        w.key("column").number(at.column);
        w.close('}');
    }
    w.close(']');

    w.key("tokens").open('[');
    for (const auto& token : report.tokens) {
        if (token.kind == TokenKind::End) continue;
        w.open('{');
        w.key("kind").string(tokenKindName(token.kind));
        w.key("text").string(token.text);
        writeSpan(w, token.span);
        w.close('}');
    }
    w.close(']');

    writeBoth(w, "ast", report, [&](const Variant& v) {
        writeAst(w, v.ast);
        return true;
    });
    writeBoth(w, "bytecode", report, [&](const Variant& v) {
        if (v.chunk) writeChunk(w, *v.chunk);
        return v.chunk.has_value();
    });
    w.key("rewrites").open('[');
    for (const auto& rewrite : report.rewrites) {
        w.open('{');
        w.key("pass").string(rewrite.pass);
        w.key("before").string(rewrite.before);
        w.key("after").string(rewrite.after);
        w.close('}');
    }
    w.close(']');
    writeBoth(w, "profile", report, [&](const Variant& v) {
        if (v.execution) writeExecution(w, *v.execution);
        return v.execution.has_value();
    });
    w.close('}');
    return w.take();
}

}  // namespace exprc
