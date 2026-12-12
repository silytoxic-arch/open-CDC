#pragma once

#include "cdc/CdcModel.h"
#include "core/Diagnostic.h"
#include "core/Progress.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace opencdc::rules {

/// Glob match: `*` matches any sequence (including dots), `?` one character.
[[nodiscard]] bool globMatch(std::string_view pattern, std::string_view text) noexcept;

/// Does the waiver cover this hit of this path? Empty fields match anything;
/// `rule`, `source`, `destination` are globs, `fingerprint` is exact.
/// A destination glob must cover every member of an asynchronous reset group.
[[nodiscard]] bool covers(const cdc::WaiverRecord& w, const cdc::CdcPath& p, const cdc::RuleHit& hit,
                          std::span<const cdc::SourceNode> nodes, const CancellationToken& cancel = {});

/// Applies waivers to a rule-checked result (after applyRules): the first
/// matching, not expired waiver covers a hit (RuleHit::waiver). Path status
/// is recomputed from the hits that are not waived; a path whose hits are
/// all waived is marked `waived` and retains any independent protocol review. Waivers whose expiry date
/// (YYYY-MM-DD) is before `today` are not applied (WAIVER-EXPIRED); waivers
/// that cover nothing are reported (WAIVER-UNUSED). The records, with their
/// use counts, are stored in result.waivers.
/// Waivers still applied that expire within `expiryWarningDays` days of
/// `today` (0 = no warning) are reported (WAIVER-EXPIRING) and get
/// WaiverRecord::expiresInDays.
void applyWaivers(std::vector<cdc::WaiverRecord> waivers, cdc::CdcResult& result, std::string_view today,
                  DiagnosticSink& sink, std::uint32_t expiryWarningDays = 0, const CancellationToken& cancel = {});

/// State of an applied waiver: "expired" (not applied), "unused" (covers
/// nothing), "expiring" (used, expires within the warning period) or "active".
[[nodiscard]] std::string_view waiverState(const cdc::WaiverRecord& w) noexcept;

/// Validates a proleptic Gregorian expiry date in YYYY-MM-DD format.
[[nodiscard]] bool isValidWaiverDate(std::string_view date) noexcept;

/// Days from date `from` to date `to` (both YYYY-MM-DD, proleptic
/// Gregorian); nullopt if either is malformed.
[[nodiscard]] std::optional<std::int64_t> daysBetween(std::string_view from, std::string_view to) noexcept;

/// Reports the output crossings that no waiver covers (CDC-OUTPUT-CLOCK,
/// warning) and counts them in result.stats.outputCrossings. Call after
/// applyWaivers (or after the analysis when there are no waivers).
void reportOutputCrossings(cdc::CdcResult& result, DiagnosticSink& sink, const CancellationToken& cancel = {});

} // namespace opencdc::rules
