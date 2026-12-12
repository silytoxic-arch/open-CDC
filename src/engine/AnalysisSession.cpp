#include "engine/AnalysisSession.h"

#include "engine/VivadoClocks.h"

#include "engine/WaiverFile.h"
#include "rules/Waiver.h"

#include "cdc/CdcAnalyzer.h"
#include "clock/ClockAnalyzer.h"
#include "rules/RuleEngine.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <chrono>
#include <ctime>
#include <utility>

namespace opencdc::engine {

std::string_view toString(StageStatus status) noexcept {
    switch (status) {
        case StageStatus::Completed: return "completed";
        case StageStatus::Failed: return "failed";
        case StageStatus::Cancelled: return "cancelled";
        case StageStatus::NotImplemented: return "not-implemented";
    }
    return "unknown";
}

bool AnalysisResult::hasErrors() const noexcept {
    return std::ranges::any_of(diagnostics, [](const Diagnostic& d) { return d.isError(); });
}

bool AnalysisResult::wasCancelled() const noexcept {
    return std::ranges::any_of(stages, [](const StageReport& stage) { return stage.status == StageStatus::Cancelled; });
}

std::size_t AnalysisResult::violations(Severity severity) const noexcept {
    if (!cdc)
        return 0;
    std::size_t n = 0;
    for (const auto& p : cdc->paths)
        for (const auto& h : p.hits)
            if (h.status == cdc::AnalysisStatus::Violation && h.severity == severity && h.waiver.empty())
                ++n;
    return n;
}

std::size_t AnalysisResult::waivedHits() const noexcept {
    return cdc ? cdc->stats.waivedHits : 0;
}

std::size_t AnalysisResult::pathsWithStatus(cdc::AnalysisStatus status) const noexcept {
    if (!cdc)
        return 0;
    return static_cast<std::size_t>(
        std::ranges::count_if(cdc->paths, [status](const cdc::CdcPath& p) { return p.status == status; }));
}

std::size_t AnalysisResult::pathsWithReviewStatus(cdc::AnalysisStatus status) const noexcept {
    return cdc ? static_cast<std::size_t>(std::ranges::count_if(cdc->paths, [status](const cdc::CdcPath& p) {
        return p.reviewStatus() == status;
    })) : 0;
}

std::size_t AnalysisResult::count(Severity severity) const noexcept {
    return static_cast<std::size_t>(std::ranges::count_if(
        diagnostics, [severity](const Diagnostic& d) { return d.severity == severity; }));
}

namespace {

/// Append directly to the session's diagnostics and roll back unfinished stages.
class DiagnosticStage {
public:
    explicit DiagnosticStage(CollectingDiagnosticSink& sink) noexcept
        : sink_(sink), start_(sink.diagnostics().size()) {}

    DiagnosticStage(const DiagnosticStage&) = delete;
    DiagnosticStage& operator=(const DiagnosticStage&) = delete;

    ~DiagnosticStage() {
        if (!committed_)
            sink_.truncate(start_);
    }

    void commit() noexcept { committed_ = true; }

private:
    CollectingDiagnosticSink& sink_;
    std::size_t start_;
    bool committed_ = false;
};

/// Today's date (UTC) as YYYY-MM-DD, for waiver expiry.
std::string todayUtc() {
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    char buf[16];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", &tm);
    return buf;
}

std::string utcNowIso8601() {
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

/// Stages that exist in the architecture but are not implemented yet.
/// They are reported explicitly so no output can be mistaken for real
/// analysis. Since stage 7 every planned stage is implemented.
const std::vector<std::pair<std::string, std::string>>& pendingStages() {
    static const std::vector<std::pair<std::string, std::string>> stages;
    return stages;
}

} // namespace

AnalysisSession::AnalysisSession() : AnalysisSession(frontend::makeDefaultFrontend()) {}

AnalysisSession::AnalysisSession(std::unique_ptr<frontend::IFrontend> frontend)
    : frontend_(std::move(frontend)) {}

std::shared_ptr<const AnalysisResult> AnalysisSession::run(const ProjectConfig& config,
                                                           ProgressSink& progress,
                                                           const CancellationToken& cancel) {
    auto result = std::make_shared<AnalysisResult>();
    result->project = config;
    result->startedAtUtc = utcNowIso8601();
    const auto t0 = std::chrono::steady_clock::now();
    // Stages are recorded right after their work: the time since the
    // previous record is the stage's wall time.
    auto pushStage = [&result, last = t0](StageReport stage) mutable {
        const auto now = std::chrono::steady_clock::now();
        stage.seconds = std::chrono::duration<double>(now - last).count();
        last = now;
        result->stages.push_back(std::move(stage));
    };

    constexpr std::array cdcStages{"CDC path analysis", "Synchronizer recognition", "Advanced CDC analysis",
                                   "CDC rule checks", "Waiver application"};
    std::size_t completedCdcStages = 0;
    auto pushCdcStage = [&](std::string detail) {
        pushStage({cdcStages[completedCdcStages++], StageStatus::Completed, std::move(detail)});
    };

    CollectingDiagnosticSink sink;
    for (const auto& d : config.importNotes)
        sink.report(d);

    // ---- Stage: frontend (parse + elaborate) ----
    const std::string frontendStage = "Parse & elaborate (frontend)";
    if (cancel.cancelled()) {
        pushStage({frontendStage, StageStatus::Cancelled, "cancelled before start"});
    }
    else {
        try {
            progress.update(frontendStage, 0.0);
            cancel.checkpoint();
            auto input = config.toFrontendInput();
            input.cancellation = &cancel;
            input.frontendInputs = &result->frontendInputs;
            DiagnosticStage frontendDiagnostics(sink);
            auto elab = frontend_->elaborate(input, sink);
            cancel.checkpoint();
            frontendDiagnostics.commit();
            if (elab) {
                auto output = std::move(elab).value();
                result->elaboration = std::move(output.summary);
                result->design = std::move(output.design);
                const bool errors = sink.hasErrors();
                pushStage({frontendStage, errors ? StageStatus::Failed : StageStatus::Completed,
                           std::to_string(result->elaboration->definitions.size()) + " definitions, " +
                               std::to_string(result->elaboration->instanceCount) + " instances" +
                               (errors ? "; frontend reported errors" : "")});
            }
            else {
                sink.report(std::move(elab).error());
                pushStage({frontendStage, StageStatus::Failed, "frontend could not run"});
            }
        }
        catch (const OperationCancelled&) {
            pushStage({frontendStage, StageStatus::Cancelled, "analysis cancelled"});
        }
        if (result->stages.back().status != StageStatus::Cancelled)
            progress.update(frontendStage, 1.0);
    }

    // ---- Stage: RTL extraction (performed by the frontend) ----
    const std::string irStage = "RTL extraction (Design IR)";
    if (result->design) {
        const auto st = result->design->stats();
        pushStage(
            {irStage, StageStatus::Completed,
             std::to_string(st.uniqueBodies) + " module bodies, " + std::to_string(st.registers) + " registers (" +
                 std::to_string(st.registerBits) + " bits), " + std::to_string(st.latches) + " latches, " +
                 std::to_string(st.unsupported) + " unsupported construct(s)"});
    }
    else {
        pushStage({irStage, cancel.cancelled() ? StageStatus::Cancelled : StageStatus::Failed,
                                  "not available (HDL errors or frontend failure)"});
    }

    // ---- Stages: constraints + clock domain analysis ----
    const std::string conStage = "Constraint reading (SDC/XDC subset)";
    const std::string clkStage = "Clock domain analysis";
    if (result->design && !cancel.cancelled()) {
        try {
            progress.update(conStage, 0.0);
            cancel.checkpoint();
            DiagnosticStage constraintDiagnostics(sink);
            auto view = std::make_shared<graph::DesignView>(*result->design, cancel);
            auto cons = std::make_shared<constraints::ConstraintSet>();
            const bool readIpClocks = config.vivadoIpClockConfigs.empty() ||
                constraints::readVivadoIpClockConfigs(config.vivadoIpClockConfigs, *view, *cons, sink, cancel);
            std::size_t readFiles = 0;
            if (!config.constraints.empty()) {
                // Procedures and variables carry over across the files.
                constraints::SdcOptions options{config.tclSourceDirs};
                options.quartus = config.constraintDialect == ConstraintDialect::Quartus;
                options.cancellation = &cancel;
                options.unverifiedClockControl = [&](const constraints::ConstraintSet& current,
                                                  std::size_t definition, std::size_t master) {
                    return clock::generatedClockHasUnverifiedControl(*view, current, definition, master, cancel);
                };
                options.traceClockBindings = [&](const constraints::ConstraintSet& current) {
                    return clock::traceTclClockBindings(*view, current, cancel);
                };
                const constraints::ConstraintSet initial = *cons;
                std::set<constraints::TclClockRead> invalidated;
                constraints::TclReplayScopes discardedScopes;
                const bool keepRelationScopes = config.options.unknownClockRelation == UnknownClockPolicy::AssumeSync;
                options.invalidatedClockReads = &invalidated;
                for (unsigned attempt = 0; ; ++attempt) {
                    DiagnosticStage attemptDiagnostics(sink);
                    readFiles = 0;
                    {
                        constraints::DesignObjectResolver resolver(*view, config.options.gowinPrimitives);
                        constraints::SdcReader reader(resolver, *cons, sink, options);
                        for (std::size_t i = 0; i < config.constraints.size(); ++i) {
                            cancel.checkpoint();
                            const std::string ref =
                                i < config.constraintScopes.size() ? config.constraintScopes[i] : std::string();
                            if (reader.readFile(config.constraints[i], ref))
                                ++readFiles;
                        }
                    }
                    const auto changed = clock::invalidatedTclClockReads(*view, *cons, cancel, &discardedScopes,
                                                                         keepRelationScopes);
                    if (changed.empty()) {
                        attemptDiagnostics.commit();
                        break;
                    }
                    invalidated.insert(changed.begin(), changed.end());
                    // A changed branch can reveal other property reads. Bound
                    // re-evaluation by deferring all tracked reads on the last pass.
                    options.deferAllClockReads = attempt >= 1;
                    cons = std::make_shared<constraints::ConstraintSet>(initial);
                }
                cons->discardedTclScopes = std::move(discardedScopes);
                std::vector<std::string> periodNotes;
                std::vector<std::string> shapeNotes;
                std::vector<std::string> metadataNotes;
                for (const auto& read : invalidated) {
                    using Property = constraints::TclClockReadProperty;
                    if (read.property == Property::Period) {
                        if (periodNotes.size() < 5)
                            periodNotes.push_back("Clock '" + read.name + "' had a different or unverified final period");
                    }
                    else if (read.property == Property::Waveform || read.property == Property::DutyCycle) {
                        const std::string property = read.property == Property::Waveform ? "waveform" : "duty cycle";
                        if (shapeNotes.size() < 5)
                            shapeNotes.push_back("Clock '" + read.name + "' had a different or unverified final " + property);
                    }
                    else if (metadataNotes.size() < 5) {
                        const std::string property(constraints::tclClockReadPropertyName(read.property));
                        metadataNotes.push_back("Clock '" + read.name + "' had a different or unverified final " + property);
                    }
                }
                if (!periodNotes.empty())
                    sink.report({"CON-TCL-DEFERRED-PERIOD", Severity::Warning,
                                 "Tcl clock period reads were invalidated by later declarations. "
                                 "The constraints were evaluated again with those reads deferred.",
                                 {}, std::move(periodNotes)});
                if (!shapeNotes.empty())
                    sink.report({"CON-TCL-DEFERRED-CLOCK-SHAPE", Severity::Warning,
                                 "Tcl clock waveform or duty-cycle reads were invalidated by later declarations. "
                                 "The constraints were evaluated again with those reads deferred.",
                                 {}, std::move(shapeNotes)});
                if (!metadataNotes.empty())
                    sink.report({"CON-TCL-DEFERRED-CLOCK-PROPERTY", Severity::Warning,
                                 "Tcl clock name, classification, or master-clock reads were invalidated by later declarations. "
                                 "The constraints were evaluated again with those reads deferred.",
                                 {}, std::move(metadataNotes)});
                constraints::reportUnreferencedPortDelays(*cons, *view, sink, cancel);
            }
            cancel.checkpoint();
            pushStage({conStage, readIpClocks && readFiles == config.constraints.size()
                                    ? StageStatus::Completed : StageStatus::Failed,
                       std::to_string(readFiles) + "/" + std::to_string(config.constraints.size()) + " file(s), " +
                           std::to_string(cons->clocks.size()) + " clock definition(s), " +
                           std::to_string(cons->groups.size()) + " clock group constraint(s)"});
            constraintDiagnostics.commit();
            result->view = std::move(view);
            result->constraints = std::move(cons);

            progress.update(clkStage, 0.5);
            cancel.checkpoint();
            DiagnosticStage clockDiagnostics(sink);
            auto clocks = clock::analyzeClocks(*result->view, *result->constraints, sink, cancel);
            std::size_t unknownPairs = 0;
            for (std::size_t i = 0; i < clocks->clocks.size(); ++i) {
                cancel.checkpoint();
                for (std::size_t j = i + 1; j < clocks->clocks.size(); ++j)
                    if (clocks->hasUnknownRelation(clock::ClockId{static_cast<std::uint32_t>(i)},
                                                   clock::ClockId{static_cast<std::uint32_t>(j)}))
                        ++unknownPairs;
            }
            cancel.checkpoint();
            pushStage({clkStage, StageStatus::Completed,
                       std::to_string(clocks->clocks.size()) + " clock(s), " +
                           std::to_string(clocks->resolvedRegisters()) + "/" +
                           std::to_string(clocks->registers.size()) + " registers resolved, " +
                           std::to_string(unknownPairs) + " clock pair(s) with unknown relation (policy: " +
                           std::string(toString(config.options.unknownClockRelation)) + ")"});
            clockDiagnostics.commit();
            result->clocks = std::move(clocks);
        }
        catch (const OperationCancelled&) {
            if (!result->constraints)
                pushStage({conStage, StageStatus::Cancelled, "analysis cancelled"});
            pushStage({clkStage, StageStatus::Cancelled, "not completed (analysis cancelled)"});
        }
    }
    else {
        const auto status = cancel.cancelled() ? StageStatus::Cancelled : StageStatus::Failed;
        pushStage({conStage, status, "not run (no Design IR)"});
        pushStage({clkStage, status, "not run (no Design IR)"});
    }

    if (result->clocks) {
        const auto& view = result->view;
        const auto& cons = result->constraints;
        const auto& clocks = result->clocks;
        progress.update(clkStage, 1.0);

        // ---- Stage: comparison with Vivado's clock list (optional) ----
        if (!config.vivadoClockReports.empty()) {
            const std::string reportStage = "Vivado clock report check";
            try {
                DiagnosticStage comparisonDiagnostics(sink);
                const auto& d = *result->design;
                const std::string top = d.tops.empty() ? std::string() : d.instances[d.tops.front().index()].hierPath;
                std::size_t read = 0;
                VivadoClockCheck total;
                for (const auto& f : config.vivadoClockReports) {
                    cancel.checkpoint();
                    if (const auto c = checkVivadoClockReport(*clocks, top, f, sink)) {
                        ++read;
                        total.vivadoClocks += c->vivadoClocks;
                        total.matched += c->matched;
                        total.mismatched += c->mismatched;
                        total.unmatched += c->unmatched;
                    }
                }
                cancel.checkpoint();
                pushStage({reportStage,
                           read == config.vivadoClockReports.size() ? StageStatus::Completed : StageStatus::Failed,
                           std::to_string(read) + "/" + std::to_string(config.vivadoClockReports.size()) + " report(s), " +
                               std::to_string(total.vivadoClocks) + " Vivado clock(s), " +
                               std::to_string(total.matched) + " matched, " + std::to_string(total.mismatched) +
                               " period mismatch(es), " + std::to_string(total.unmatched) + " unmatched"});
                comparisonDiagnostics.commit();
            }
            catch (const OperationCancelled&) {
                pushStage({reportStage, StageStatus::Cancelled, "analysis cancelled"});
            }
        }

        // ---- Stages: CDC paths, synchronizers, rules and waivers ----
        try {
            cancel.checkpoint();
            progress.update(cdcStages[0], 0.0);
            DiagnosticStage cdcDiagnostics(sink);
            cdc::CdcOptions opt;
            opt.minSyncStages = config.options.minSyncStages;
            opt.reconvergenceDepth = config.options.reconvergenceDepth;
            switch (config.options.unknownClockRelation) {
                case UnknownClockPolicy::Report: opt.unknownRelation = cdc::UnknownRelationPolicy::Report; break;
                case UnknownClockPolicy::AssumeAsync:
                    opt.unknownRelation = cdc::UnknownRelationPolicy::AssumeAsync;
                    break;
                case UnknownClockPolicy::AssumeSync: opt.unknownRelation = cdc::UnknownRelationPolicy::AssumeSync; break;
            }
            auto cdcResult = cdc::analyzeCdc(*view, *clocks, *cons, opt, sink, cancel);
            const auto& st = cdcResult->stats;
            pushCdcStage(std::to_string(st.paths) + " crossing path(s), " + std::to_string(st.unknownRelation) +
                         " with unknown clock relation; " + std::to_string(st.excludedNoDomainSources) +
                         " source(s) without clock domain not checked; " + std::to_string(st.asyncResetCrossings) +
                         " asynchronous reset connection(s) crossing domains");
            std::map<std::string, std::size_t> byType;
            for (const auto& structure : cdcResult->structures)
                ++byType[std::string(cdc::toString(structure.type))];
            std::string types;
            for (const auto& [type, n] : byType)
                types += (types.empty() ? "" : ", ") + type + " x" + std::to_string(n);
            pushCdcStage(std::to_string(cdcResult->structures.size()) + " synchronizer structure(s)" +
                         (types.empty() ? "" : " (" + types + ")") + "; " +
                         std::to_string(st.synchronized) + " synchronized and " +
                         std::to_string(st.unsynchronized) + " unsynchronized path(s)");
            pushCdcStage(std::to_string(st.resetSynchronizers) + " reset synchronizer(s), " +
                         std::to_string(st.reconvergencePoints) + " reconvergence point(s) (depth " +
                         std::to_string(opt.reconvergenceDepth) + ")");

            progress.update(cdcStages[3], 0.8);
            cancel.checkpoint();
            const auto registry = rules::RuleRegistry::standard();
            rules::applyRules(registry, *cdcResult, *clocks, opt, cancel);
            std::string hits;
            for (const auto& [id, n] : rules::countHits(*cdcResult, cancel))
                hits += (hits.empty() ? "" : ", ") + id + " x" + std::to_string(n);
            std::string ids;
            for (const auto& rule : registry.rules())
                ids += (ids.empty() ? "" : ", ") + rule->meta().id;
            cancel.checkpoint();
            pushCdcStage(std::to_string(registry.rules().size()) + " rules (" + ids + "); hits: " +
                         (hits.empty() ? "none" : hits));

            progress.update(cdcStages[4], 0.95);
            cancel.checkpoint();
            auto waivers = readProjectWaivers(config.waivers, sink, cancel);
            const std::size_t defined = waivers.size();
            rules::applyWaivers(std::move(waivers), *cdcResult, todayUtc(), sink,
                                config.options.waiverExpiryWarningDays, cancel);
            rules::reportOutputCrossings(*cdcResult, sink, cancel);
            std::size_t expired = 0, unused = 0, expiring = 0;
            for (const auto& w : cdcResult->waivers) {
                expired += w.expired ? 1 : 0;
                expiring += w.expiresInDays >= 0 ? 1 : 0;
                unused += !w.expired && w.uses == 0 ? 1 : 0;
            }
            cancel.checkpoint();
            pushCdcStage(config.waivers.empty()
                             ? std::string("no waiver file in the project")
                             : std::to_string(defined) + " waiver(s) from " + std::to_string(config.waivers.size()) +
                                   " file(s); " + std::to_string(cdcResult->stats.waivedHits) + " rule hit(s) waived, " +
                                   std::to_string(expired) + " expired, " +
                                   (expiring > 0 ? std::to_string(expiring) + " expiring soon, " : std::string()) +
                                   std::to_string(unused) + " unused");
            cdcDiagnostics.commit();
            result->cdc = std::move(cdcResult);
        }
        catch (const OperationCancelled&) {
            // The frontend and clocks are complete. CDC is published only after waivers finish.
        }
        if (result->cdc)
            progress.update(cdcStages.back(), 1.0);
    }
    if (!result->cdc) {
        const auto status = cancel.cancelled() ? StageStatus::Cancelled : StageStatus::Failed;
        const char* detail = status == StageStatus::Cancelled ? "not completed (analysis cancelled)"
                                                              : "not run (no clock analysis)";
        for (std::size_t i = completedCdcStages; i < cdcStages.size(); ++i)
            pushStage({cdcStages[i], status, detail});
    }

    for (const auto& [name, detail] : pendingStages())
        pushStage({name, StageStatus::NotImplemented, detail});

    result->diagnostics = sink.take();
    result->elapsedSeconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return result;
}

} // namespace opencdc::engine
