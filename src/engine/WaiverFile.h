#pragma once

#include "cdc/CdcModel.h"
#include "core/Diagnostic.h"
#include "core/Progress.h"

#include <filesystem>
#include <optional>
#include <vector>

namespace opencdc::engine {

inline constexpr const char* kWaiverFormatName = "opencdc-waivers";
inline constexpr int kWaiverFormatVersion = 1;

/// Reads the project waiver files (JSON):
/// {
///   "format":  "opencdc-waivers",
///   "version": 1,
///   "waivers": [
///     {"id":          "W1",                         (required, unique across all waiver files)
///      "rule":        "CDC-007",                    (glob; at least one of rule/fingerprint/
///      "fingerprint": "4fc20667fa8023be",           ( exact)  source/destination is required)
///      "source":      "top.u_tx.*",                 (glob on the source name)
///      "destination": "top.u_rx.*",                 (glob on the destination name)
///      "reason":      "quasi-static configuration", (required)
///      "author":      "jdoe",                       (optional)
///      "expires":     "2027-06-30"}                 (optional, YYYY-MM-DD)
///   ]
/// }
/// Returns valid, uniquely identified entries in project and file order.
/// Each conflicting id is rejected everywhere, including when a definition is invalid.
[[nodiscard]] std::vector<cdc::WaiverRecord> readProjectWaivers(
    const std::vector<std::filesystem::path>& files, DiagnosticSink& sink, const CancellationToken& cancel = {});

struct WaiverDefinition {
    std::string id;
    SourceLocation loc;
};

/// All named entries in readable project waiver files, including invalid ones.
[[nodiscard]] std::vector<WaiverDefinition> projectWaiverDefinitions(const std::vector<std::filesystem::path>& files);

/// Validates an entry's required fields, date and uniqueness against `taken`.
[[nodiscard]] std::string waiverProblem(const cdc::WaiverRecord& w, const std::vector<std::string>& taken);

/// Appends a waiver to a waiver file. A missing file is created; an existing
/// one keeps its entries, their field order and any other top-level fields.
/// `taken`: ids of the waivers already in the project (ids are unique across
/// all of its waiver files). The file is replaced only once the new text is
/// completely written. Returns an error message, empty on success.
[[nodiscard]] std::string appendWaiver(const std::filesystem::path& file, const cdc::WaiverRecord& w,
                                       const std::vector<std::string>& taken);

/// Replaces waiver `id` in `file` by `w` (its id may change; `taken` as for
/// appendWaiver, `id` itself excluded). Fields other than the waiver's
/// (e.g. "comment") and the entry's position are kept. When supplied, the
/// revision must still match the selected definition. Returns an error
/// message, empty on success.
[[nodiscard]] std::string updateWaiver(const std::filesystem::path& file, const std::string& id,
                                       const cdc::WaiverRecord& w, const std::vector<std::string>& taken,
                                       const std::optional<cdc::WaiverRevision>& revision = std::nullopt);

/// Removes waiver `id` from `file`, checking the revision when supplied.
/// Returns an error message, empty on success.
[[nodiscard]] std::string removeWaiver(const std::filesystem::path& file, const std::string& id,
                                       const std::optional<cdc::WaiverRevision>& revision = std::nullopt);

/// The first id "W-<n>" (n = 1, 2, ...) not in `taken`.
[[nodiscard]] std::string nextWaiverId(const std::vector<std::string>& taken);

/// A waiver for one CDC path's rule hit (rule + path fingerprint) or for one
/// output crossing (CDC-OUTPUT-CLOCK + its fingerprint); id, reason, author
/// and expiry are left to the caller.
[[nodiscard]] cdc::WaiverRecord waiverFor(const cdc::CdcPath& path, const cdc::RuleHit& hit);
[[nodiscard]] cdc::WaiverRecord waiverFor(const cdc::OutputCrossing& output);
/// A waiver for `hit`'s rule on every crossing the same timing exception covers:
/// "set_false_path (*sys_top.sdc:34)" (the file by name, so that the waiver file
/// works on other machines). Empty selector when no exception covers the path.
[[nodiscard]] cdc::WaiverRecord waiverForException(const cdc::CdcPath& path, const cdc::RuleHit& hit);

struct ProjectConfig;

struct AddedWaiver {
    std::string error;          ///< empty on success
    std::string id;             ///< the waiver's id (generated when it had none)
    std::filesystem::path file; ///< the waiver file written
    bool projectChanged = false; ///< the file was added to the project's waiver files (save the project)
    std::optional<Diagnostic> projectError;
};

/// Adds a waiver to a project: to `file`, or (empty) to the project's first
/// waiver file, or to "waivers.json" next to the project file. A file the
/// project does not list yet is added to cfg.waivers. Without an id the
/// waiver gets the next free "W-<n>" (ids are unique across all of the
/// project's waiver files).
[[nodiscard]] AddedWaiver addProjectWaiver(ProjectConfig& cfg, cdc::WaiverRecord w,
                                           std::filesystem::path file = {});

/// Adds a waiver to a saved project and saves a new file reference when needed.
/// On success, cfg holds the current project configuration.
[[nodiscard]] AddedWaiver addAndSaveProjectWaiver(ProjectConfig& cfg, cdc::WaiverRecord w,
                                                 std::filesystem::path file = {});

} // namespace opencdc::engine
