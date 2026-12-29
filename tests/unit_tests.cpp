// Self-contained unit tests; no framework required.
#include <cmath>
#include <functional>
#include <iostream>
#include <random>

#include "checker.hpp"
#include "parser.hpp"
#include "pipeline.hpp"

using namespace exprc;

namespace {

int checks = 0;
int failures = 0;

template <typename A, typename B>
void expectEqual(const A& actual, const B& expected, const std::string& what, int line) {
    ++checks;
    if (actual == expected) return;
    ++failures;
    std::cerr << "tests/unit_tests.cpp:" << line << ": " << what << "\n  expected: " << expected
              << "\n  actual:   " << actual << "\n";
}
#define EQ(actual, expected) expectEqual((actual), (expected), #actual, __LINE__)
#define OK(condition) expectEqual(static_cast<bool>(condition), true, #condition, __LINE__)

Report evalWith(const std::string& source, const Bindings& inputs, bool optimize) {
    Options options;
    options.optimize = optimize;
    return evaluate(source, inputs, options);
}

std::string outcome(const Report& report) {
    if (const Execution* run = report.execution()) {
        if (run->trap != Trap::None) return trapMessage(run->trap);
        return std::string(typeName(run->value.type)) + " " + toString(run->value);
    }
    for (const auto& d : report.diagnostics) {
        if (d.severity == Severity::Error) return std::string(stageName(d.stage)) + ": " + d.message;
    }
    return "no outcome";
}

// Evaluates with and without optimization and insists that both agree.
std::string eval(const std::string& source, const Bindings& inputs = {}) {
    const std::string plain = outcome(evalWith(source, inputs, false));
    const std::string optimized = outcome(evalWith(source, inputs, true));
    if (plain != optimized) return "MISMATCH " + plain + " vs " + optimized;
    return plain;
}

std::string parsed(const std::string& source) {
    Diagnostics diagnostics;
    const auto program = parse(lex(source, diagnostics), diagnostics);
    return program ? toSource(*program->body) : diagnostics.at(0).message;
}

std::string optimizedSource(const std::string& source, const Bindings& inputs = {}) {
    const Report report = evalWith(source, inputs, true);
    if (!report.optimized) return outcome(report);
    std::string out;
    for (const auto& let : report.optimized->ast.lets) {
        out += "let " + let.name + " = " + toSource(*let.value) + "; ";
    }
    return out + toSource(*report.optimized->ast.body);
}

const Bindings kInputs = {{"x", Value::ofInt(7)},
                          {"y", Value::ofInt(0)},
                          {"f", Value::ofFloat(2.5)},
                          {"p", Value::ofBool(true)}};

void lexer() {
    Diagnostics diagnostics;
    const auto tokens = lex("ab1 <=\t3.5e-2 && !true", diagnostics);
    OK(diagnostics.empty());
    EQ(tokens.size(), 7U);
    OK(tokens[0].kind == TokenKind::Identifier);
    OK(tokens[1].kind == TokenKind::LessEq);
    EQ(tokens[1].span.start, 4U);
    EQ(tokens[1].span.end, 6U);
    OK(tokens[2].kind == TokenKind::Float);
    EQ(tokens[2].text, "3.5e-2");
    EQ(tokens[2].span.start, 7U);
    OK(tokens[5].kind == TokenKind::True);
    OK(tokens[6].kind == TokenKind::End);

    lex("1.2.3 $ 4x \xC3\xA9 1. 2e &", diagnostics);
    EQ(diagnostics.size(), 7U);  // every problem is reported, not only the first
    EQ(diagnostics.at(0).span.end, 5U);
    EQ(diagnostics.at(3).message, "unexpected character '\xC3\xA9'");

    OK(isIdentifier("_a1"));
    OK(!isIdentifier("let"));
    OK(!isIdentifier("1a"));
    OK(!isIdentifier(" a"));
    OK(!isIdentifier(""));
}

void parser() {
    EQ(parsed("1 + 2 * 3"), "1 + (2 * 3)");
    EQ(parsed("(1 + 2) * 3"), "(1 + 2) * 3");
    EQ(parsed("10 - 4 - 3"), "(10 - 4) - 3");
    EQ(parsed("a || b && c == d < e + f * -g"), "a || (b && (c == (d < (e + (f * -g)))))");
    EQ(parsed("a ? b : c ? d : e"), "a ? b : (c ? d : e)");
    EQ(parsed("a || b ? c : d"), "(a || b) ? c : d");
    EQ(parsed("- - !a"), "--!a");
    EQ(parsed(""), "expected an expression, found end of input");
    EQ(parsed("1 +"), "expected an expression, found end of input");
    EQ(parsed("(1"), "expected ')', found end of input");
    EQ(parsed("1 2"), "unexpected '2' after the expression");
    EQ(parsed("a = 1"), "unexpected '=' after the expression");
    EQ(parsed("a ? 1"), "expected ':' in the conditional expression, found end of input");
    EQ(parsed("let = 1; 2"), "expected a variable name after 'let', found '='");
    EQ(parsed("let a = 1 a"), "expected ';' after the let binding, found 'a'");
    EQ(parsed("9223372036854775808"), "integer literal is out of range for a 64-bit int");
    EQ(parsed("99999999999999999999999"), "integer literal is out of range for a 64-bit int");
    EQ(parsed("1e999"), "float literal is out of range");
}

void nestingLimit() {
    const auto repeat = [](const std::string& text, int n) {
        std::string out;
        for (int i = 0; i < n; ++i) out += text;
        return out;
    };
    const std::string message = "parse: expression is nested too deeply (limit 1000)";
    EQ(eval(repeat("(", 400) + "1" + repeat(")", 400)), "int 1");
    EQ(eval("0" + repeat(" + 1", 900)), "int 900");
    EQ(eval(repeat("(", 100000)), message);
    EQ(eval(repeat("-", 100000) + "1"), message);
    EQ(eval("0" + repeat(" + 1", 100000)), message);
    EQ(eval(repeat("true ? 1 : ", 100000) + "2"), message);
}

void arithmetic() {
    EQ(eval("7 / 2"), "int 3");
    EQ(eval("-7 / 2"), "int -3");
    EQ(eval("-7 % 3"), "int -1");
    EQ(eval("7 / 2.0"), "float 3.5");
    EQ(eval("7.5 % 2"), "float 1.5");
    EQ(eval("1 + 2.0"), "float 3.0");
    EQ(eval("0.1 + 0.2"), "float 0.30000000000000004");
    EQ(eval("1.0 / 0"), "float inf");
    EQ(eval("0.0 / 0 == 0.0 / 0"), "bool false");
    EQ(eval("x * 2 - f", kInputs), "float 11.5");
    EQ(eval("-9223372036854775808"), "int -9223372036854775808");
    EQ(eval("9223372036854775807 + 1"), "integer overflow");
    EQ(eval("-9223372036854775808 - 1"), "integer overflow");
    EQ(eval("4611686018427387904 * 2"), "integer overflow");
    EQ(eval("-(-9223372036854775808)"), "integer overflow");
    EQ(eval("-9223372036854775808 / -1"), "integer overflow");
    EQ(eval("-9223372036854775808 % -1"), "int 0");
    EQ(eval("1 / 0"), "integer division by zero");
    EQ(eval("x % y", kInputs), "integer division by zero");
}

void booleansAndShortCircuit() {
    EQ(eval("1 < 2 && 2 <= 2 && 3 > 2 && 3 >= 3 && 1 != 2"), "bool true");
    EQ(eval("true == !false"), "bool true");
    EQ(eval("1 == 1.0"), "bool true");
    EQ(eval("false && 1 / 0 == 0"), "bool false");
    EQ(eval("true || 1 / 0 == 0"), "bool true");
    EQ(eval("true && 1 / 0 == 0"), "integer division by zero");
    EQ(eval("y != 0 && x / y > 1", kInputs), "bool false");
    EQ(eval("y == 0 || x / y > 1", kInputs), "bool true");
    EQ(eval("p ? x : x / y", kInputs), "int 7");
    EQ(eval("p ? 1 : 2.5", kInputs), "float 1.0");
}

void bindings() {
    EQ(eval("let a = 2; let b = a * a; b + a"), "int 6");
    EQ(eval("let x = x + 1; x * 2", kInputs), "int 16");  // initialiser sees the outer x
    EQ(eval("let a = 1; let a = 2; a"), "type: 'a' is already defined");
    EQ(eval("let a = a; 1"), "type: undefined variable 'a'");
    EQ(eval("let unused = 1 / 0; 5"), "integer division by zero");
}

void typeErrors() {
    EQ(eval("1 && true"), "type: operator '&&' needs two bools, got int and bool");
    EQ(eval("true + 1"), "type: operator '+' needs two numbers, got bool and int");
    EQ(eval("true < false"), "type: operator '<' needs two numbers, got bool and bool");
    EQ(eval("1 == true"), "type: operator '==' needs operands of the same kind, got int and bool");
    EQ(eval("!1"), "type: operator '!' needs a bool, got int");
    EQ(eval("-true"), "type: operator '-' needs a number, got bool");
    EQ(eval("1 ? 2 : 3"), "type: condition must be a bool, got int");
    EQ(eval("true ? 2 : false"), "type: branches have incompatible types int and bool");

    // Independent errors are all reported; errors caused by them are not.
    const Report report = evalWith("(!1 && true) || nope", {}, true);
    EQ(report.diagnostics.size(), 2U);

    const Report typo = evalWith("cuont", {{"count", Value::ofInt(1)}}, true);
    EQ(typo.diagnostics.at(0).hint, "did you mean 'count'?");
    const Report chained = evalWith("1 < 2 < 3", {}, true);
    EQ(chained.diagnostics.at(0).hint, "comparisons do not chain; write a < b && b < c");
    const Report unused = evalWith("let a = 1; let _b = 2; 3", {}, true);
    OK(unused.ok());
    EQ(unused.diagnostics.size(), 1U);
    EQ(unused.diagnostics.at(0).message, "'a' is never used");
}

void diagnosticRendering() {
    const Report report = evalWith("let a = 1;\na + (x / 0)", kInputs, true);
    EQ(render(report.diagnostics.at(0), report.source),
       "error[runtime]: integer division by zero\n"
       "  --> 2:5\n"
       " 2 | a + (x / 0)\n"
       "   |     ^^^^^^^\n");
    const Report atEnd = evalWith("1 +", {}, true);
    EQ(render(atEnd.diagnostics.at(0), atEnd.source),
       "error[parse]: expected an expression, found end of input\n"
       "  --> 1:4\n"
       " 1 | 1 +\n"
       "   |    ^\n");
}

void optimizer() {
    EQ(optimizedSource("1 + 2 * 3 == 7"), "true");
    EQ(optimizedSource("let a = 2; let b = a * 3; x + b", kInputs), "x + 6");
    EQ(optimizedSource("x * 1 + 0", kInputs), "x");
    EQ(optimizedSource("!!p && true", kInputs), "p");
    EQ(optimizedSource("--f * 1.0 - 0.0", kInputs), "f");
    EQ(optimizedSource("x * 0", kInputs), "0");
    EQ(optimizedSource("p ? 3 : 3", kInputs), "3");
    EQ(optimizedSource("false ? x / 0 : x", kInputs), "x");
    EQ(optimizedSource("p && false", kInputs), "false");
    EQ(optimizedSource("let dead = f * 2; let deader = dead + 1; x", kInputs), "x");

    // Rewrites that would change behaviour must not happen.
    EQ(optimizedSource("1 / 0"), "1 / 0");
    EQ(optimizedSource("(x / y) * 0", kInputs), "(x / y) * 0");
    EQ(optimizedSource("(x / y == 1) && false", kInputs), "((x / y) == 1) && false");
    EQ(optimizedSource("let a = x / y; 5", kInputs), "let a = x / y; 5");
    EQ(optimizedSource("--x", kInputs), "--x");
    EQ(optimizedSource("f + 0.0", kInputs), "f + 0.0");
    EQ(optimizedSource("f * 0", kInputs), "f * 0.0");
    EQ(eval("z + 0.0", {{"z", Value::ofFloat(-0.0)}}), "float 0.0");
    EQ(eval("z - 0.0", {{"z", Value::ofFloat(-0.0)}}), "float -0.0");
}

void bytecodeAndProfile() {
    const Report report = evalWith("p && x > 3", kInputs, true);
    EQ(disassemble(*report.optimized->chunk),
       "0000  LOAD                  p\n"
       "0001  JUMP_IF_FALSE_OR_POP  -> 5\n"
       "0002  LOAD                  x\n"
       "0003  CONST                 3\n"
       "0004  GT_I\n"
       "0005  HALT\n");
    EQ(report.optimized->chunk->maxStack, 2U);
    EQ(report.execution()->instructionCount, 6U);

    // Short-circuiting skips the right operand at run time.
    const Report skipped = evalWith("p && x > 3", {{"p", Value::ofBool(false)}, kInputs[0]}, true);
    EQ(skipped.execution()->instructionCount, 3U);

    // Equal constants share a pool entry; 0.0 and -0.0 do not (the latter arises by folding).
    EQ(evalWith("x + 5 + 5", kInputs, false).unoptimized->chunk->constants.size(), 1U);
    EQ(evalWith("p ? 0.0 : -0.0", kInputs, true)
           .optimized->chunk->constants.size(), 2U);

    Options options;
    options.compare = true;
    options.timedRuns = 10;
    const Report both = evaluate("2 * 3 + x", kInputs, options);
    EQ(both.unoptimized->execution->instructionCount, 6U);
    EQ(both.optimized->execution->instructionCount, 4U);
    EQ(both.optimized->execution->runs, 10U);
    OK(both.optimized->execution->nanosPerRun > 0);
}

void json() {
    const std::string text = toJson(evalWith("\"\n\xFF\x01", {}, true));
    OK(text.find(R"("expression":"\"\u000a\ufffd\u0001")") != std::string::npos);
    OK(text.find(R"("ok":false)") != std::string::npos);
    const std::string infinite = toJson(evalWith("1.0 / 0", {}, true));
    OK(infinite.find(R"("result":{"type":"float","value":null,"text":"inf"})") != std::string::npos);
}

// Generates random well-typed expressions, biased towards values that trigger
// overflow, division by zero and algebraic identities.
class Generator {
public:
    explicit Generator(unsigned seed) : random_(seed) {}

    std::string program() {
        names_ = {{"x"}, {"f"}, {"p"}};
        std::string out;
        for (int i = pick(3); i > 0; --i) {
            const int type = pick(3);
            const std::string name = "v" + std::to_string(i);
            out += "let " + name + " = " + expression(type, 3) + "; ";
            names_[static_cast<std::size_t>(type)].push_back(name);
        }
        return out + expression(pick(3), 5);
    }

private:
    enum { kInt, kFloat, kBool };

    int pick(int n) { return static_cast<int>(random_() % static_cast<unsigned>(n)); }
    template <typename List>
    std::string choose(const List& list) {
        return std::string(*(std::begin(list) + pick(static_cast<int>(std::size(list)))));
    }

    std::string leaf(int type) {
        static const char* const ints[] = {"0", "1", "2", "-1", "3", "9223372036854775807",
                                           "(-9223372036854775808)"};
        static const char* const floats[] = {"0.0", "1.0", "(-0.0)", "2.5", "1e308", "-1.5"};
        static const char* const bools[] = {"true", "false"};
        if (pick(2) == 0) return choose(names_[static_cast<std::size_t>(type)]);
        return type == kInt ? choose(ints) : type == kFloat ? choose(floats) : choose(bools);
    }

    std::string expression(int type, int depth) {
        static const char* const arithmetic[] = {" + ", " - ", " * ", " / ", " % "};
        static const char* const comparison[] = {" == ", " != ", " < ", " <= ", " > ", " >= "};
        if (depth == 0 || pick(6) == 0) return leaf(type);
        const auto sub = [&](int t) { return expression(t, depth - 1); };
        const int numeric = pick(2);
        switch (pick(4)) {
            case 0: return "(" + sub(kBool) + " ? " + sub(type) + " : " + sub(type) + ")";
            case 1: return (type == kBool ? "!(" : "-(") + sub(type) + ")";
            default: break;
        }
        std::string left;
        std::string op;
        std::string right;
        if (type != kBool) {
            left = sub(type);
            op = choose(arithmetic);
            right = sub(type == kFloat ? numeric : type);  // sometimes a promotion
        } else if (pick(2) == 0) {
            left = sub(kBool);
            op = pick(2) == 0 ? " && " : " || ";
            right = sub(kBool);
        } else {
            left = sub(numeric);
            op = choose(comparison);
            right = sub(pick(2));
        }
        return "(" + left + op + right + ")";
    }

    std::mt19937 random_;
    std::vector<std::vector<std::string>> names_;
};

void optimizerPreservesBehaviour() {
    Generator generator(20240607);
    const Bindings inputSets[] = {
        {{"x", Value::ofInt(0)}, {"f", Value::ofFloat(-0.0)}, {"p", Value::ofBool(false)}},
        {{"x", Value::ofInt(5)}, {"f", Value::ofFloat(1.5)}, {"p", Value::ofBool(true)}},
        {{"x", Value::ofInt(INT64_MIN)}, {"f", Value::ofFloat(INFINITY)}, {"p", Value::ofBool(true)}},
    };
    int values = 0;
    int traps = 0;
    for (int i = 0; i < 20000; ++i) {
        const std::string source = generator.program();
        const Bindings& inputs = inputSets[i % 3];
        const Report plain = evalWith(source, inputs, false);
        const Report optimized = evalWith(source, inputs, true);
        if (!plain.execution() || !optimized.execution()) {
            expectEqual(outcome(plain), "a well-typed program", source, __LINE__);
            continue;
        }
        expectEqual(outcome(optimized), outcome(plain), source, __LINE__);
        const bool slower =
            optimized.execution()->instructionCount > plain.execution()->instructionCount;
        expectEqual(slower, false, "optimizing adds instructions: " + source, __LINE__);
        plain.execution()->trap == Trap::None ? ++values : ++traps;
    }
    // Guard against the generator degenerating into only one kind of outcome.
    OK(values > 2000);
    OK(traps > 2000);
}

}  // namespace

int main() {
    const std::pair<const char*, std::function<void()>> tests[] = {
        {"lexer", lexer},
        {"parser", parser},
        {"nesting limit", nestingLimit},
        {"arithmetic", arithmetic},
        {"booleans and short-circuit", booleansAndShortCircuit},
        {"bindings", bindings},
        {"type errors", typeErrors},
        {"diagnostic rendering", diagnosticRendering},
        {"optimizer", optimizer},
        {"bytecode and profile", bytecodeAndProfile},
        {"json", json},
        {"optimizer preserves behaviour (20000 random programs)", optimizerPreservesBehaviour},
    };
    int failedTests = 0;
    for (const auto& [name, test] : tests) {
        const int before = failures;
        test();
        const bool passed = failures == before;
        if (!passed) ++failedTests;
        std::cout << (passed ? "PASS  " : "FAIL  ") << name << "\n";
    }
    std::cout << std::size(tests) - static_cast<std::size_t>(failedTests) << "/" << std::size(tests)
              << " tests passed, " << checks << " checks, " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
}
