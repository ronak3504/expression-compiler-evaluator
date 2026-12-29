#include <unistd.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <optional>

#include "pipeline.hpp"

using namespace exprc;

namespace {

constexpr int kExitOk = 0;
constexpr int kExitFailed = 1;  // an expression did not evaluate
constexpr int kExitUsage = 2;

constexpr const char* kUsage = R"(exprc - expression compiler and evaluator

Usage:
  exprc [options] EXPRESSION      evaluate one expression
  exprc [options] --batch FILE    evaluate each line of FILE ('-' for stdin)
  exprc [options]                 start the interactive REPL

Options:
  -v, --var NAME=VALUE   bind a variable; VALUE is a constant expression (repeatable)
  -b, --batch FILE       batch mode; blank lines and lines starting with # are skipped
  -i, --repl             start the REPL
  -j, --json             print the full report as JSON (one object per expression)
      --no-opt           execute the unoptimized program
      --dump-ast         print the AST before and after optimization
      --dump-bytecode    print the bytecode before and after optimization
      --dump             both of the above, plus the list of rewrites
      --profile          print instruction counts and execution time
      --runs N           timed runs for profiling (default 1000, max 1000000)
  -h, --help             show this help
  --                     treat what follows as the expression, e.g. exprc -- -5+3

Exit status: 0 on success, 1 if an expression failed, 2 on bad usage.
)";

struct Settings {
    Bindings bindings;
    bool optimize = true;
    bool json = false;
    bool dumpAst = false;
    bool dumpBytecode = false;
    bool dumpRewrites = false;
    bool profile = false;
    std::uint64_t runs = 1000;
};

std::string trim(const std::string& text) {
    const char* const blanks = " \t\r\n";
    const std::size_t start = text.find_first_not_of(blanks);
    if (start == std::string::npos) return "";
    return text.substr(start, text.find_last_not_of(blanks) - start + 1);
}

void bind(Bindings& bindings, const std::string& name, const Value& value) {
    for (auto& entry : bindings) {
        if (entry.first == name) {
            entry.second = value;
            return;
        }
    }
    bindings.emplace_back(name, value);
}

void printDiagnostics(const Report& report) {
    for (const auto& d : report.diagnostics) std::cerr << render(d, report.source);
}

void printBeforeAfter(const char* title, const std::string& before, const std::string& after) {
    std::cout << "== " << title << " before optimization ==\n" << before
              << "== " << title << " after optimization ==\n" << after;
}

void printProfile(const char* name, const Execution& run) {
    std::printf("%-12s %8llu instructions  %10.1f ns/run (mean of %llu runs)\n", name,
                static_cast<unsigned long long>(run.instructionCount), run.nanosPerRun,
                static_cast<unsigned long long>(run.runs));
    std::printf("            ");
    for (std::size_t i = 0; i < kOpCount; ++i) {
        if (run.opcodeCounts[i] > 0) {
            std::printf(" %s:%llu", opName(static_cast<Op>(i)),
                        static_cast<unsigned long long>(run.opcodeCounts[i]));
        }
    }
    std::printf("\n");
}

Report run(const std::string& source, const Settings& settings) {
    Options options;
    options.optimize = settings.optimize;
    options.compare = settings.json || settings.profile;
    options.timedRuns = options.compare ? settings.runs : 0;
    return evaluate(source, settings.bindings, options);
}

void printDetails(const Report& report, const Settings& settings) {
    if (!report.optimized) return;
    const Variant& before = *report.unoptimized;
    const Variant& after = *report.optimized;
    if (settings.dumpAst) printBeforeAfter("AST", dumpTree(before.ast), dumpTree(after.ast));
    if (settings.dumpBytecode) {
        printBeforeAfter("Bytecode", disassemble(*before.chunk), disassemble(*after.chunk));
    }
    if (settings.dumpRewrites) {
        std::cout << "== Rewrites ==\n";
        for (const auto& r : report.rewrites) {
            std::cout << r.pass << ": " << r.before << "  =>  " << r.after << "\n";
        }
    }
    if (settings.profile) {
        std::cout << "== Profile ==\n" << std::flush;
        printProfile("unoptimized", *before.execution);
        printProfile("optimized", *after.execution);
        std::fflush(stdout);
    }
}

// Evaluates and prints one expression; `prefix` precedes a successful result.
Report evaluateAndPrint(const std::string& source, const Settings& settings,
                        const std::string& prefix = "") {
    Report report = run(source, settings);
    if (settings.json) {
        std::cout << toJson(report) << "\n";
        return report;
    }
    printDetails(report, settings);
    if (report.ok()) std::cout << prefix << toString(report.execution()->value) << "\n";
    std::cout.flush();
    printDiagnostics(report);
    return report;
}

int runBatch(const std::string& path, const Settings& settings) {
    std::ifstream file;
    if (path != "-") {
        file.open(path);
        if (!file) {
            std::cerr << "exprc: cannot open '" << path << "'\n";
            return kExitUsage;
        }
    }
    std::istream& input = path == "-" ? std::cin : file;
    std::size_t lineNumber = 0;
    std::size_t passed = 0;
    std::size_t failed = 0;
    std::string line;
    while (std::getline(input, line)) {
        ++lineNumber;
        const std::string source = trim(line);
        if (source.empty() || source[0] == '#') continue;
        const Report report = evaluateAndPrint(
            source, settings, std::to_string(lineNumber) + ": " + source + "  =>  ");
        if (report.ok()) {
            ++passed;
        } else {
            ++failed;
            if (!settings.json) std::cerr << "  in " << path << ", line " << lineNumber << "\n";
        }
    }
    if (input.bad()) {
        std::cerr << "exprc: error while reading '" << path << "'\n";
        return kExitUsage;
    }
    std::cerr << passed << " succeeded, " << failed << " failed\n";
    return failed == 0 ? kExitOk : kExitFailed;
}

constexpr const char* kReplHelp = R"(Enter an expression, or:
  NAME = EXPRESSION      bind a session variable ('let NAME = ...' works too)
  :vars                  list variables
  :unset NAME            remove a variable
  :opt | :dump | :profile   toggle optimization, dumps, profiling
  :help, :quit
)";

struct Assignment {
    std::string name;
    std::string value;
};

// Recognises `x = expr` and `let x = expr`, but not `let x = 1; x + 1`.
std::optional<Assignment> parseAssignment(const std::string& line) {
    Diagnostics ignored;
    const auto tokens = lex(line, ignored);
    const std::size_t i = tokens[0].kind == TokenKind::Let ? 1 : 0;
    if (tokens.size() < i + 3 || tokens[i].kind != TokenKind::Identifier ||
        tokens[i + 1].kind != TokenKind::Assign) {
        return std::nullopt;
    }
    std::size_t end = line.size();
    for (std::size_t j = i + 2; j < tokens.size(); ++j) {
        if (tokens[j].kind != TokenKind::Semicolon) continue;
        if (tokens[j + 1].kind != TokenKind::End) return std::nullopt;
        end = tokens[j].span.start;
    }
    const std::size_t start = tokens[i + 1].span.end;
    return Assignment{tokens[i].text, trim(line.substr(start, end - start))};
}

void toggle(bool& flag, const char* name) {
    flag = !flag;
    std::cout << name << " " << (flag ? "on" : "off") << "\n";
}

// Returns false when the session should end.
bool replCommand(const std::string& line, Settings& settings) {
    const std::size_t space = line.find(' ');
    const std::string command = line.substr(0, space);
    const std::string argument = space == std::string::npos ? "" : trim(line.substr(space));
    auto& bindings = settings.bindings;

    if (command == ":quit" || command == ":q") return false;
    if (command == ":help") {
        std::cout << kReplHelp;
    } else if (command == ":vars") {
        for (const auto& [name, value] : bindings) {
            std::cout << name << " = " << toString(value) << " : " << typeName(value.type) << "\n";
        }
    } else if (command == ":unset") {
        const auto found = std::find_if(bindings.begin(), bindings.end(),
                                        [&](const auto& entry) { return entry.first == argument; });
        if (found == bindings.end()) std::cerr << "no variable named '" << argument << "'\n";
        else bindings.erase(found);
    } else if (command == ":opt") {
        toggle(settings.optimize, "optimization");
    } else if (command == ":dump") {
        toggle(settings.dumpAst, "dump");
        settings.dumpBytecode = settings.dumpRewrites = settings.dumpAst;
    } else if (command == ":profile") {
        toggle(settings.profile, "profile");
    } else {
        std::cerr << "unknown command '" << command << "'; try :help\n";
    }
    return true;
}

int runRepl(Settings settings) {
    const bool interactive = isatty(STDIN_FILENO) != 0;
    if (interactive) std::cout << "exprc REPL - :help for commands, :quit to exit\n";
    std::string line;
    while (true) {
        if (interactive) std::cout << "> " << std::flush;
        if (!std::getline(std::cin, line)) break;
        line = trim(line);
        if (line.empty()) continue;
        if (line[0] == ':') {
            if (!replCommand(line, settings)) return kExitOk;
        } else if (const auto assignment = parseAssignment(line)) {
            const Report report =
                evaluateAndPrint(assignment->value, settings, assignment->name + " = ");
            if (report.ok()) bind(settings.bindings, assignment->name, report.execution()->value);
        } else {
            evaluateAndPrint(line, settings);
        }
    }
    if (interactive) std::cout << "\n";
    return kExitOk;
}

int usageError(const std::string& message) {
    std::cerr << "exprc: " << message << "\nTry 'exprc --help'.\n";
    return kExitUsage;
}

}  // namespace

int main(int argc, char** argv) {
    Settings settings;
    std::optional<std::string> expression;
    std::optional<std::string> batchFile;
    bool repl = false;
    bool optionsEnded = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto is = [&](const char* shortName, const char* longName) {
            return arg == shortName || arg == longName;
        };
        if (optionsEnded || arg.empty() || arg[0] != '-') {
            if (expression) return usageError("more than one expression given; quote the expression");
            expression = arg;
        } else if (arg == "--") {
            optionsEnded = true;
        } else if (is("-h", "--help")) {
            std::cout << kUsage;
            return kExitOk;
        } else if (is("-j", "--json")) {
            settings.json = true;
        } else if (is("-i", "--repl")) {
            repl = true;
        } else if (arg == "--no-opt") {
            settings.optimize = false;
        } else if (arg == "--dump-ast") {
            settings.dumpAst = true;
        } else if (arg == "--dump-bytecode") {
            settings.dumpBytecode = true;
        } else if (arg == "--dump") {
            settings.dumpAst = settings.dumpBytecode = settings.dumpRewrites = true;
        } else if (arg == "--profile") {
            settings.profile = true;
        } else if (is("-v", "--var") || is("-b", "--batch") || arg == "--runs") {
            if (++i == argc) return usageError("missing value after " + arg);
            const std::string value = argv[i];
            if (is("-b", "--batch")) {
                batchFile = value;
            } else if (arg == "--runs") {
                const char* const end = value.data() + value.size();
                const auto parsed = std::from_chars(value.data(), end, settings.runs);
                if (parsed.ec != std::errc() || parsed.ptr != end || settings.runs < 1 ||
                    settings.runs > 1000000) {
                    return usageError("--runs needs a number from 1 to 1000000");
                }
            } else {
                const std::size_t equals = value.find('=');
                const std::string name = trim(value.substr(0, equals));
                if (equals == std::string::npos || !isIdentifier(name)) {
                    return usageError("--var needs NAME=VALUE, got '" + value + "'");
                }
                const Report report = evaluate(value.substr(equals + 1), {});
                if (!report.ok()) {
                    std::cerr << "exprc: bad value for variable '" << name << "'\n";
                    printDiagnostics(report);
                    return kExitUsage;
                }
                bind(settings.bindings, name, report.execution()->value);
            }
        } else {
            return usageError("unknown option '" + arg +
                              "' (put -- before an expression that starts with '-')");
        }
    }

    if ((expression ? 1 : 0) + (batchFile ? 1 : 0) + (repl ? 1 : 0) > 1) {
        return usageError("choose one of EXPRESSION, --batch and --repl");
    }
    if (batchFile) return runBatch(*batchFile, settings);
    if (expression) return evaluateAndPrint(*expression, settings).ok() ? kExitOk : kExitFailed;
    return runRepl(std::move(settings));
}
