#include "rules/Waiver.h"

#include <algorithm>
#include <unordered_map>

namespace opencdc::rules {

using namespace opencdc::cdc;

bool globMatch(std::string_view pattern, std::string_view text) noexcept {
    // Iterative matcher with backtracking to the last '*'.
    std::size_t p = 0, t = 0, star = std::string_view::npos, mark = 0;
    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
            ++p;
            ++t;
        }
        else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = t;
        }
        else if (star != std::string_view::npos) {
            p = star + 1;
            t = ++mark;
        }
        else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*')
        ++p;
    return p == pattern.size();
}

static bool matchesTimingException(std::string_view pattern, const CdcPath& path) {
    const auto [first, second] = path.timingExceptionClauses();
    if (first.empty())
        return false;
    if (second.empty())
        return globMatch(pattern, first);
    if (globMatch(pattern, first) && globMatch(pattern, second))
        return true;
    // A saved joint selector can name both clauses explicitly.
    constexpr std::string_view boundary = ") and ";
    for (auto at = pattern.find(boundary); at != std::string_view::npos; at = pattern.find(boundary, at + 1))
        if (globMatch(pattern.substr(0, at + 1), first) &&
            globMatch(pattern.substr(at + boundary.size()), second))
            return true;
    return false;
}

bool covers(const WaiverRecord& w, const CdcPath& p, const RuleHit& hit, std::span<const SourceNode> nodes,
            const CancellationToken& cancel) {
    if (!w.rule.empty() && !globMatch(w.rule, hit.ruleId))
        return false;
    if (!w.fingerprint.empty() && (!p.fingerprintVerified || w.fingerprint != p.fingerprint))
        return false;
    if (!w.source.empty() && !globMatch(w.source, p.srcName))
        return false;
    if (!w.timingException.empty() && !matchesTimingException(w.timingException, p))
        return false;
    if (w.destination.empty())
        return true;
    const auto matches = [&](std::string_view name) { return globMatch(w.destination, name); };
    if (!matches(p.dstName))
        return false;
    if (p.groupSize <= 1)
        return true;
    return p.groupSize - 1 == p.groupMemberNodes.size() &&
           std::ranges::all_of(p.groupMemberNodes, [&](std::uint32_t node) {
               cancel.checkpoint();
               return node < nodes.size() && matches(nodes[node].name);
           });
}

namespace {
/// Days since 1970-01-01 of a civil date (H. Hinnant's days_from_civil).
std::int64_t daysFromCivil(std::int64_t y, unsigned m, unsigned d) noexcept {
    y -= m <= 2 ? 1 : 0;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const auto yoe = static_cast<unsigned>(y - era * 400);
    const unsigned mp = m > 2 ? m - 3 : m + 9; // March = 0
    const unsigned doy = (153 * mp + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

std::optional<std::int64_t> dayNumber(std::string_view s) noexcept {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-')
        return std::nullopt;
    auto num = [&](std::size_t at, std::size_t n) -> std::optional<unsigned> {
        unsigned v = 0;
        for (std::size_t i = at; i < at + n; ++i) {
            if (s[i] < '0' || s[i] > '9')
                return std::nullopt;
            v = v * 10 + static_cast<unsigned>(s[i] - '0');
        }
        return v;
    };
    const auto y = num(0, 4), m = num(5, 2), d = num(8, 2);
    if (!y || !m || !d || *m < 1 || *m > 12 || *d < 1)
        return std::nullopt;
    constexpr unsigned daysInMonth[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = *y % 4 == 0 && (*y % 100 != 0 || *y % 400 == 0);
    const unsigned maxDay = daysInMonth[*m - 1] + (*m == 2 && leap ? 1u : 0u);
    if (*d > maxDay)
        return std::nullopt;
    return daysFromCivil(*y, *m, *d);
}

class WaiverCandidates {
public:
    // Add active records in the order of their positions in the same vector.
    void add(WaiverRecord& waiver) {
        if (waiver.fingerprint.empty())
            general_.push_back(&waiver);
        else
            byFingerprint_[waiver.fingerprint].push_back(&waiver);
    }

    WaiverRecord* firstMatching(std::string_view fingerprint, const CancellationToken& cancel,
                               const auto& matches) const {
        std::span<WaiverRecord* const> exact;
        if (!byFingerprint_.empty() && !fingerprint.empty()) {
            if (const auto it = byFingerprint_.find(fingerprint); it != byFingerprint_.end())
                exact = it->second;
        }
        auto general = general_.begin();
        auto specific = exact.begin();
        while (general != general_.end() || specific != exact.end()) {
            cancel.checkpoint();
            // Compare positions in the original vector to preserve first-match precedence.
            const bool useSpecific =
                general == general_.end() || (specific != exact.end() && *specific < *general);
            auto* waiver = useSpecific ? *specific++ : *general++;
            if (matches(*waiver))
                return waiver;
        }
        return nullptr;
    }

private:
    std::vector<WaiverRecord*> general_;
    std::unordered_map<std::string_view, std::vector<WaiverRecord*>> byFingerprint_;
};
} // namespace

std::string_view waiverState(const WaiverRecord& w) noexcept {
    if (w.expired)
        return "expired";
    if (w.uses == 0)
        return "unused";
    return w.expiresInDays >= 0 ? "expiring" : "active";
}

bool isValidWaiverDate(std::string_view date) noexcept {
    return dayNumber(date).has_value();
}

std::optional<std::int64_t> daysBetween(std::string_view from, std::string_view to) noexcept {
    const auto a = dayNumber(from), b = dayNumber(to);
    if (!a || !b)
        return std::nullopt;
    return *b - *a;
}

void applyWaivers(std::vector<WaiverRecord> waivers, CdcResult& result, std::string_view today,
                  DiagnosticSink& sink, std::uint32_t expiryWarningDays, const CancellationToken& cancel) {
    WaiverCandidates candidates;
    for (auto& w : waivers) {
        cancel.checkpoint();
        w.uses = 0;
        w.expiresInDays = -1;
        w.expired = !w.expires.empty() && !today.empty() && w.expires < today;
        if (!w.expired && expiryWarningDays > 0 && !w.expires.empty() && !today.empty())
            if (const auto left = daysBetween(today, w.expires); left && *left >= 0 && *left <= expiryWarningDays) {
                w.expiresInDays = static_cast<std::int32_t>(*left);
                sink.report({"WAIVER-EXPIRING", Severity::Warning,
                             "waiver '" + w.id + "' expires on " + w.expires +
                                 (*left == 0 ? std::string(" (today)") : " (in " + std::to_string(*left) + " day(s))") +
                                 ": review it, renew its date or fix the crossing",
                             w.loc, {}});
            }
        if (w.expired)
            sink.report({"WAIVER-EXPIRED", Severity::Warning,
                         "waiver '" + w.id + "' expired on " + w.expires + " and is not applied", w.loc, {}});
        else
            candidates.add(w);
    }
    result.stats.waivedHits = 0;
    for (auto& p : result.paths) {
        cancel.checkpoint();
        bool any = false;
        const std::string_view fingerprint = p.fingerprintVerified ? p.fingerprint : std::string_view{};
        for (auto& h : p.hits) {
            h.waiver.clear();
            if (auto* w = candidates.firstMatching(fingerprint, cancel, [&](const WaiverRecord& candidate) {
                    return covers(candidate, p, h, result.nodes, cancel);
                })) {
                h.waiver = w->id;
                ++w->uses;
                ++result.stats.waivedHits;
                any = true;
            }
        }
        p.waived = !p.hits.empty() && std::ranges::all_of(p.hits, [](const RuleHit& h) { return !h.waiver.empty(); });
        if (!any)
            continue;
        // Waiving a rule hit leaves independent protocol conditions open.
        AnalysisStatus status = p.hasUnverifiedProtocol() ? AnalysisStatus::NeedsReview : AnalysisStatus::Safe;
        for (const auto& h : p.hits)
            if (h.waiver.empty())
                status = std::max(status, h.status);
        p.status = status;
    }
    // An output record groups all dependencies for one constraint and source clock.
    const auto coversAll = [&](const std::string& pattern, const std::vector<std::string>& names) {
        return pattern.empty() || std::ranges::all_of(names, [&](const std::string& name) {
            cancel.checkpoint();
            return globMatch(pattern, name);
        });
    };
    for (auto& o : result.outputs) {
        cancel.checkpoint();
        o.waiver.clear();
        const std::string_view fingerprint = o.fingerprintVerified ? o.fingerprint : std::string_view{};
        if (auto* w = candidates.firstMatching(fingerprint, cancel, [&](const WaiverRecord& candidate) {
                return candidate.timingException.empty() &&
                       (candidate.rule.empty() || globMatch(candidate.rule, "CDC-OUTPUT-CLOCK")) &&
                       coversAll(candidate.source, o.sources) && coversAll(candidate.destination, o.ports);
            })) {
            o.waiver = w->id;
            ++w->uses;
            ++result.stats.waivedHits;
        }
    }
    for (const auto& w : waivers) {
        cancel.checkpoint();
        if (!w.expired && w.uses == 0)
            sink.report({"WAIVER-UNUSED", Severity::Warning,
                         "waiver '" + w.id + "' does not match any rule hit (stale or too narrow?)", w.loc, {}});
    }
    result.waivers = std::move(waivers);
}

void reportOutputCrossings(CdcResult& result, DiagnosticSink& sink, const CancellationToken& cancel) {
    auto listOf = [](const std::vector<std::string>& v) {
        std::string t;
        for (std::size_t i = 0; i < v.size() && i < 4; ++i)
            t += (i ? ", " : "") + ("'" + v[i] + "'");
        if (v.size() > 4)
            t += " (+" + std::to_string(v.size() - 4) + " more)";
        return t;
    };
    result.stats.outputCrossings = 0;
    for (const auto& o : result.outputs) {
        cancel.checkpoint();
        if (!o.waiver.empty())
            continue;
        ++result.stats.outputCrossings;
        const bool unknown = o.relation == clock::ClockRelation::Unknown;
        sink.report({"CDC-OUTPUT-CLOCK", Severity::Warning,
                     "output " + listOf(o.ports) + " is timed against clock '" + o.outClock +
                         "' (set_output_delay) but driven by " + listOf(o.sources) + " of clock '" + o.srcClock + "' (" +
                         (unknown ? "relation unknown" : "asynchronous") +
                         "): the receiver samples data that changes asynchronously to its clock",
                     o.loc,
                     {unknown ? "relate the clocks (create_generated_clock, set_clock_groups) if they are synchronous, "
                                "or synchronize the output"
                              : "drive the output from the clock it is timed against, or exempt it with set_false_path "
                                "-to (or a waiver for rule CDC-OUTPUT-CLOCK) if the receiver synchronizes it",
                      (o.fingerprintVerified ? "fingerprint " + o.fingerprint
                                             : "The output source bits could not be fully verified for a fingerprint waiver")}});
    }
}

} // namespace opencdc::rules
