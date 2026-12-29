#include "pipeline.hpp"

#include "checker.hpp"
#include "parser.hpp"

namespace exprc {

const Execution* Report::execution() const {
    const auto& selected = options.optimize ? optimized : unoptimized;
    return selected && selected->execution ? &*selected->execution : nullptr;
}

Report evaluate(std::string_view source, const Bindings& inputs, const Options& options) {
    Report report;
    report.source = std::string(source);
    report.options = options;

    report.tokens = lex(source, report.diagnostics);
    if (!report.ok()) return report;

    auto program = parse(report.tokens, report.diagnostics);
    if (!program) return report;

    check(*program, inputs, report.diagnostics);
    report.unoptimized = Variant{std::move(*program), std::nullopt, std::nullopt};
    if (!report.ok()) return report;

    Variant& plain = *report.unoptimized;
    plain.chunk = compile(plain.ast);

    report.optimized = Variant{clone(plain.ast), std::nullopt, std::nullopt};
    Variant& optimized = *report.optimized;
    report.rewrites = optimize(optimized.ast);
    optimized.chunk = compile(optimized.ast);

    for (Variant* variant : {&plain, &optimized}) {
        const bool selected = (variant == &optimized) == options.optimize;
        if (selected || options.compare) {
            variant->execution = execute(*variant->chunk, inputs, options.timedRuns);
        }
    }

    const Execution& run = *report.execution();
    if (run.trap != Trap::None) {
        report.diagnostics.push_back(
            {Severity::Error, Stage::Runtime, run.trapSpan, trapMessage(run.trap), ""});
    }
    return report;
}

}  // namespace exprc
