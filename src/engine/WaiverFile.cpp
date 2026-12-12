#include "engine/WaiverFile.h"

#include "core/PathUtil.h"
#include "engine/ProjectConfig.h"
#include "rules/Waiver.h"

#define JSON_DIAGNOSTIC_POSITIONS 1
#include "engine/JsonDocument.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#if defined(__APPLE__)
#    include "core/AtomicFile.h"
#    include "core/DirectoryLock.h"
#endif

namespace opencdc::engine {

namespace {

template <typename Json>
std::string waiverSchemaProblem(const Json& root) {
    if (!root.is_object() || !root.contains("format") || root["format"] != kWaiverFormatName)
        return std::string("not an OpenCDC waiver file (format \"") + kWaiverFormatName + "\" expected)";
    if (!root.contains("version") || !root["version"].is_number_integer() || root["version"] != kWaiverFormatVersion)
        return "unsupported waiver file version (1 expected)";
    if (!root.contains("waivers") || !root["waivers"].is_array())
        return "field 'waivers' must be an array";
    return {};
}

template <typename Json>
detail::JsonDocumentProblem parseWaiverDocument(std::string_view text, Json& root, const CancellationToken& cancel) {
    auto problem = detail::parseUniqueJson(text, root, cancel);
    if (problem.duplicateField)
        problem.message += " in the waiver file";
    if (problem.message.empty())
        problem.message = waiverSchemaProblem(root);
    return problem;
}

struct ParsedWaiver {
    cdc::WaiverRecord record;
    bool valid;
};

void readWaiverFile(const std::filesystem::path& file, const std::filesystem::path& target,
                    std::vector<ParsedWaiver>& out, DiagnosticSink& sink, const CancellationToken& cancel,
                    bool trackRevision) {
    const std::string name = toUtf8(file);
    std::ifstream in(target, std::ios::binary);
    if (!in) {
        sink.report({"WAIVER-OPEN", Severity::Error, "cannot open waiver file '" + name + "'", {name, 0, 0}, {}});
        return;
    }
    std::stringstream buf;
    buf << in.rdbuf();
    const std::string text = buf.str();
    nlohmann::json root;
    if (auto problem = parseWaiverDocument(text, root, cancel); !problem.message.empty()) {
        sink.report({"WAIVER-SCHEMA", Severity::Error, std::move(problem.message),
                     detail::jsonDocumentLocation(name, text, problem.offset), {}});
        return;
    }
    auto schema = [&](const std::string& msg) {
        sink.report({"WAIVER-SCHEMA", Severity::Error, msg, {name, 1, 1}, {}});
    };

    std::vector<std::size_t> newlines;
    for (auto pos = text.find('\n'); pos != std::string::npos; pos = text.find('\n', pos + 1))
        newlines.push_back(pos);

    for (const auto& w : root["waivers"]) {
        cancel.checkpoint();
        if (!w.is_object()) {
            schema("every waiver must be an object");
            continue;
        }
        const char* invalidField = nullptr;
        auto str = [&](const char* key) {
            const auto f = w.find(key);
            if (f == w.end())
                return std::string{};
            if (f->is_string())
                return f->get<std::string>();
            if (!invalidField)
                invalidField = key;
            return std::string{};
        };
        cdc::WaiverRecord r;
        r.id = str("id");
        r.rule = str("rule");
        r.fingerprint = str("fingerprint");
        r.source = str("source");
        r.destination = str("destination");
        r.timingException = str("timingException");
        r.reason = str("reason");
        r.author = str("author");
        r.expires = str("expires");
        const auto id = w.find("id");
        const auto pos = id == w.end() ? w.start_pos() : id->start_pos();
        const auto line = std::ranges::lower_bound(newlines, pos) - newlines.begin() + 1;
        r.loc = {name, static_cast<std::uint32_t>(line), 1};
        for (const auto& [key, value] : w.items())
            if (key != "id" && key != "rule" && key != "fingerprint" && key != "source" && key != "destination" &&
                key != "timingException" && key != "reason" && key != "author" && key != "expires" && key != "comment")
                sink.report({"WAIVER-SCHEMA", Severity::Warning,
                             "waiver '" + r.id + "': unknown field '" + key + "' ignored", r.loc, {}});
        std::string problem;
        if (invalidField)
            problem = std::string("'") + invalidField + "' must be a string";
        else if (r.id.empty())
            problem = "missing 'id'";
        else if (r.reason.empty())
            problem = "a 'reason' is required";
        else if (r.rule.empty() && r.fingerprint.empty() && r.source.empty() && r.destination.empty() &&
                 r.timingException.empty())
            problem = "it would cover every rule hit: give at least one of rule, fingerprint, source, destination, "
                      "timingException";
        else if (!r.expires.empty() && !rules::isValidWaiverDate(r.expires))
            problem = "'expires' must be a valid date in YYYY-MM-DD format";
        if (!problem.empty())
            sink.report({"WAIVER-INVALID", Severity::Error,
                         "waiver '" + (r.id.empty() ? std::string("?") : r.id) + "' ignored: " + problem, r.loc, {}});
        if (!r.id.empty()) {
            if (trackRevision && problem.empty())
                r.revision = cdc::WaiverRevision{toUtf8(target.lexically_normal()), w.dump()};
            out.push_back({std::move(r), problem.empty()});
        }
    }
}

std::filesystem::path normalizedWaiverPath(const std::filesystem::path& file) {
    if (pathContainsNul(file))
        return file;
    std::error_code ec;
    auto path = std::filesystem::canonical(file, ec);
    return ec ? file.lexically_normal() : std::move(path);
}

std::vector<ParsedWaiver> readWaiverFiles(const std::vector<std::filesystem::path>& files, DiagnosticSink& sink,
                                          const CancellationToken& cancel, bool trackRevision) {
    std::unordered_set<std::filesystem::path> seen;
    std::vector<ParsedWaiver> entries;
    for (const auto& file : files) {
        cancel.checkpoint();
        std::error_code error;
        const auto resolved = std::filesystem::canonical(file, error);
        const auto& target = error ? file : resolved;
        if (seen.insert(target.lexically_normal()).second)
            readWaiverFile(file, target, entries, sink, cancel, trackRevision);
    }
    return entries;
}

} // namespace

std::vector<cdc::WaiverRecord> readProjectWaivers(const std::vector<std::filesystem::path>& files, DiagnosticSink& sink,
                                                 const CancellationToken& cancel) {
    auto entries = readWaiverFiles(files, sink, cancel, true);
    struct Claims {
        const SourceLocation* first = nullptr;
        const SourceLocation* second = nullptr;
    };
    std::unordered_map<std::string, Claims> byId;
    for (const auto& entry : entries) {
        cancel.checkpoint();
        auto& claims = byId[entry.record.id];
        if (!claims.first)
            claims.first = &entry.record.loc;
        else if (!claims.second)
            claims.second = &entry.record.loc;
    }
    std::vector<cdc::WaiverRecord> active;
    for (auto& entry : entries) {
        cancel.checkpoint();
        auto& record = entry.record;
        const auto& claims = byId.at(record.id);
        if (claims.second) {
            const auto& other = &record.loc == claims.first ? *claims.second : *claims.first;
            sink.report({"WAIVER-INVALID", Severity::Error,
                         "waiver '" + record.id + "' ignored: duplicate id", record.loc,
                         {"also defined at " + toString(other)}});
        }
        else if (entry.valid)
            active.push_back(std::move(record));
    }
    return active;
}

std::vector<WaiverDefinition> projectWaiverDefinitions(const std::vector<std::filesystem::path>& files) {
    CollectingDiagnosticSink ignored;
    auto entries = readWaiverFiles(files, ignored, CancellationToken{}, false);
    std::vector<WaiverDefinition> definitions;
    definitions.reserve(entries.size());
    for (auto& entry : entries)
        definitions.push_back({std::move(entry.record.id), std::move(entry.record.loc)});
    return definitions;
}

std::string waiverProblem(const cdc::WaiverRecord& w, const std::vector<std::string>& taken) {
    if (w.id.empty())
        return "the waiver needs an id";
    if (std::ranges::find(taken, w.id) != taken.end())
        return "a waiver with id '" + w.id + "' already exists";
    if (w.reason.empty())
        return "a reason is required";
    if (w.rule.empty() && w.fingerprint.empty() && w.source.empty() && w.destination.empty() &&
        w.timingException.empty())
        return "it would cover every rule hit: give at least one of rule, fingerprint, source, destination, "
               "timingException";
    if (!w.expires.empty() && !rules::isValidWaiverDate(w.expires))
        return "the expiry date must be a valid date in YYYY-MM-DD format";
    return {};
}

namespace {

/// Reads a waiver file for rewriting (field order kept); error text or "".
std::string loadForEdit(const std::filesystem::path& file, nlohmann::ordered_json& root, std::string& text) {
    const std::string name = toUtf8(file);
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return "cannot read '" + name + "'";
    std::stringstream buf;
    buf << in.rdbuf();
    text = std::move(buf).str();
    if (const auto problem = parseWaiverDocument(text, root, CancellationToken{}); !problem.message.empty())
        return toString(detail::jsonDocumentLocation(name, text, problem.offset)) + ": " + problem.message;
    return {};
}

/// Writes next to the file, then renames over it; error text or "".
std::string writeAtomically(const std::filesystem::path& target, const nlohmann::ordered_json& root,
                            [[maybe_unused]] bool creating, [[maybe_unused]] std::optional<std::string_view> contents) {
#if defined(__APPLE__)
    const auto mode = creating ? FileWriteMode::CreateEntry : FileWriteMode::ReplaceEntry;
    const FileWriteCheck check{{}, contents};
    if (const auto failure = writeFileAtomically(target, [&](std::ostream& out) { out << root.dump(2) << '\n'; },
                                                mode, check)) {
        if (failure->action == "replace changed")
            return "waiver file '" + toUtf8(target) + "' changed while it was being saved. Retry the edit.";
        std::string message = "cannot " + std::string(failure->action) + " waiver file '" + toUtf8(target) + "'";
        if (failure->detail)
            message += ": " + failure->detail.message();
        return message;
    }
#else
    auto tmp = target;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out)
            return "cannot write '" + toUtf8(tmp) + "'";
        out << root.dump(2) << '\n';
        if (!out.flush())
            return "cannot write '" + toUtf8(tmp) + "'";
    }
    std::error_code ec;
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        // Windows refuses to rename over a file another program holds open
        // (an editor showing it); copying over it still works then
        std::error_code copyEc, rmEc;
        std::filesystem::copy_file(tmp, target, std::filesystem::copy_options::overwrite_existing, copyEc);
        std::filesystem::remove(tmp, rmEc);
        if (copyEc)
            return "cannot replace '" + toUtf8(target) + "': " + ec.message();
    }
#endif
    return {};
}

std::string editLockedWaiverFile(const std::filesystem::path& target, bool createIfMissing,
                                 const auto& edit, const auto& save) {
    std::error_code ec;
    const auto status = std::filesystem::status(target, ec);
    if (ec && ec != std::errc::no_such_file_or_directory)
        return "cannot inspect waiver file '" + toUtf8(target) + "': " + ec.message();
    if (std::filesystem::exists(status) && !std::filesystem::is_regular_file(status))
        return "waiver file '" + toUtf8(target) + "' must be a regular file";
    const bool creating = createIfMissing && !std::filesystem::exists(status);
    nlohmann::ordered_json root;
    std::string text;
    if (creating) {
        root["format"] = kWaiverFormatName;
        root["version"] = kWaiverFormatVersion;
        root["waivers"] = nlohmann::ordered_json::array();
    }
    else if (auto err = loadForEdit(target, root, text); !err.empty()) {
        return err;
    }
    if (auto err = edit(root["waivers"]); !err.empty())
        return err;
    const auto contents = creating ? std::nullopt : std::optional<std::string_view>(text);
    return save(target, root, creating, contents);
}

std::string waiverChanged(const std::filesystem::path& file) {
    return "waiver definition in '" + toUtf8(file) + "' changed since the last analysis. Analyze again before editing.";
}

std::string editWaiverFile(const std::filesystem::path& file, bool createIfMissing, const auto& edit,
                           const std::optional<cdc::WaiverRevision>& revision = std::nullopt) {
    if (pathContainsNul(file))
        return "cannot use waiver path containing NUL";
    const auto target = normalizedWaiverPath(file);
#if defined(__APPLE__)
    const DirectoryLock lock(target.has_parent_path() ? target.parent_path() : std::filesystem::path("."));
    if (lock.error())
        return "cannot lock waiver directory for '" + toUtf8(file) + "': " + lock.error().message();
#endif
    if (revision && (toUtf8(target) != revision->file || normalizedWaiverPath(file) != target))
        return waiverChanged(file);
    return editLockedWaiverFile(target, createIfMissing, edit, writeAtomically);
}

/// Sets (or, when empty, removes) the selector and text fields of an entry;
/// the id and other fields ("comment") stay where they are.
void setFields(nlohmann::ordered_json& e, const cdc::WaiverRecord& w) {
    for (const auto& [key, value] : {std::pair<const char*, const std::string*>{"rule", &w.rule},
                                     {"fingerprint", &w.fingerprint},
                                     {"source", &w.source},
                                     {"destination", &w.destination},
                                     {"timingException", &w.timingException},
                                     {"reason", &w.reason},
                                     {"author", &w.author},
                                     {"expires", &w.expires}}) {
        if (!value->empty())
            e[key] = *value;
        else
            e.erase(key);
    }
}

auto entryWithId(nlohmann::ordered_json::iterator begin, nlohmann::ordered_json::iterator end,
                 const std::string& id) {
    return std::find_if(begin, end, [&](const auto& entry) {
        return entry.is_object() && entry.contains("id") && entry["id"] == id;
    });
}

std::string appendEntry(nlohmann::ordered_json& list, const std::filesystem::path& file,
                        const cdc::WaiverRecord& w) {
    if (entryWithId(list.begin(), list.end(), w.id) != list.end())
        return "a waiver with id '" + w.id + "' already exists in '" + toUtf8(file) + "'";
    nlohmann::ordered_json e;
    e["id"] = w.id;
    setFields(e, w);
    list.push_back(std::move(e));
    return {};
}

} // namespace

std::string appendWaiver(const std::filesystem::path& file, const cdc::WaiverRecord& w,
                         const std::vector<std::string>& taken) {
    if (auto problem = waiverProblem(w, taken); !problem.empty())
        return problem;
    return editWaiverFile(file, true, [&](auto& list) { return appendEntry(list, file, w); });
}

std::string updateWaiver(const std::filesystem::path& file, const std::string& id, const cdc::WaiverRecord& w,
                         const std::vector<std::string>& taken, const std::optional<cdc::WaiverRevision>& revision) {
    std::vector<std::string> others = taken;
    std::erase(others, id); // keeping its own id is fine
    if (auto problem = waiverProblem(w, others); !problem.empty())
        return problem;
    return editWaiverFile(file, false, [&](auto& list) -> std::string {
        const auto entry = entryWithId(list.begin(), list.end(), id);
        if (entry == list.end())
            return "no waiver with id '" + id + "' in '" + toUtf8(file) + "'";
        if (entryWithId(std::next(entry), list.end(), id) != list.end())
            return "multiple waivers with id '" + id + "' in '" + toUtf8(file) + "'";
        if (revision && nlohmann::json(*entry).dump() != revision->entry)
            return waiverChanged(file);
        if (w.id != id && entryWithId(list.begin(), list.end(), w.id) != list.end())
            return "a waiver with id '" + w.id + "' already exists in '" + toUtf8(file) + "'";
        (*entry)["id"] = w.id;
        setFields(*entry, w);
        return {};
    }, revision);
}

std::string removeWaiver(const std::filesystem::path& file, const std::string& id,
                         const std::optional<cdc::WaiverRevision>& revision) {
    return editWaiverFile(file, false, [&](auto& list) -> std::string {
        const auto entry = entryWithId(list.begin(), list.end(), id);
        if (entry == list.end())
            return "no waiver with id '" + id + "' in '" + toUtf8(file) + "'";
        if (entryWithId(std::next(entry), list.end(), id) != list.end())
            return "multiple waivers with id '" + id + "' in '" + toUtf8(file) + "'";
        if (revision && nlohmann::json(*entry).dump() != revision->entry)
            return waiverChanged(file);
        list.erase(entry);
        return {};
    }, revision);
}

std::string nextWaiverId(const std::vector<std::string>& taken) {
    for (std::size_t n = 1;; ++n) {
        std::string id = "W-" + std::to_string(n);
        if (std::ranges::find(taken, id) == taken.end())
            return id;
    }
}

cdc::WaiverRecord waiverFor(const cdc::CdcPath& path, const cdc::RuleHit& hit) {
    cdc::WaiverRecord w;
    w.rule = hit.ruleId;
    w.fingerprint = path.fingerprint;
    return w;
}

static std::string waiverExceptionSelector(std::string_view e) {
    const auto open = e.find(" (");
    if (open == std::string_view::npos || e.back() != ')')
        return std::string(e);
    auto where = e.substr(open + 2, e.size() - open - 3);
    if (const auto slash = where.find_last_of("/\\"); slash != std::string::npos)
        where.remove_prefix(slash + 1);
    return std::string(e.substr(0, open)) + " (*" + std::string(where) + ")";
}

cdc::WaiverRecord waiverForException(const cdc::CdcPath& path, const cdc::RuleHit& hit) {
    cdc::WaiverRecord w;
    w.rule = hit.ruleId;
    const auto [first, second] = path.timingExceptionClauses();
    w.timingException = waiverExceptionSelector(first);
    if (!second.empty()) {
        w.timingException += cdc::CdcPath::timingExceptionJoin;
        w.timingException += waiverExceptionSelector(second);
    }
    return w;
}

cdc::WaiverRecord waiverFor(const cdc::OutputCrossing& output) {
    cdc::WaiverRecord w;
    w.rule = "CDC-OUTPUT-CLOCK";
    w.fingerprint = output.fingerprint;
    return w;
}

namespace {

std::vector<std::string> assignWaiverId(const ProjectConfig& cfg, cdc::WaiverRecord& w) {
    std::vector<std::string> taken;
    for (auto& definition : projectWaiverDefinitions(cfg.waivers))
        taken.push_back(std::move(definition.id));
    if (w.id.empty())
        w.id = nextWaiverId(taken);
    return taken;
}

std::filesystem::path waiverDestination(const ProjectConfig& cfg, std::filesystem::path file) {
    if (file.empty())
        file = !cfg.waivers.empty() ? cfg.waivers.front()
               : !cfg.importedFrom.empty() ? cfg.importedFrom.parent_path() / "waivers.json"
               : cfg.projectFile.empty()   ? std::filesystem::absolute("waivers.json")
                                         : cfg.projectDirectory() / "waivers.json";
    if (pathContainsNul(file))
        return file;
    if (!file.is_absolute()) {
        std::error_code ec;
        file = std::filesystem::absolute(file, ec);
    }
    return file.lexically_normal();
}

bool listsWaiverFile(const ProjectConfig& cfg, const std::filesystem::path& target) {
    return std::ranges::any_of(cfg.waivers, [&](const auto& listed) { return normalizedWaiverPath(listed) == target; });
}

#if defined(__APPLE__)
std::string describeFailure(const WriteFailure& failure, const char* kind) {
    std::string message = "cannot " + std::string(failure.action) + " " + kind;
    if (failure.detail)
        message += ": " + failure.detail.message();
    return message;
}
#endif

} // namespace

AddedWaiver addProjectWaiver(ProjectConfig& cfg, cdc::WaiverRecord w, std::filesystem::path file) {
    AddedWaiver r;
    const auto taken = assignWaiverId(cfg, w);
    file = waiverDestination(cfg, std::move(file));
    r.error = appendWaiver(file, w, taken);
    if (!r.error.empty())
        return r;
    r.id = w.id;
    r.file = file;
    const auto path = normalizedWaiverPath(file);
    if (!listsWaiverFile(cfg, path)) {
        cfg.waivers.push_back(file);
        r.projectChanged = true;
    }
    return r;
}

AddedWaiver addAndSaveProjectWaiver(ProjectConfig& cfg, cdc::WaiverRecord w, std::filesystem::path file) {
#if defined(__APPLE__)
    namespace fs = std::filesystem;
    AddedWaiver r;
    file = waiverDestination(cfg, std::move(file));
    if (pathContainsNul(file) || pathContainsNul(cfg.projectFile)) {
        r.error = "cannot use project or waiver path containing NUL";
        return r;
    }
    const auto target = normalizedWaiverPath(file);
    std::error_code ec;
    const DirectoryLock lock(cfg.projectFile.parent_path(), target.parent_path());
    if (lock.error()) {
        r.error = "cannot lock project and waiver directories: " + lock.error().message();
        return r;
    }

    auto loaded = loadProjectFile(cfg.projectFile, {}, {}, &lock);
    if (!loaded) {
        r.projectError = std::move(loaded.error());
        return r;
    }
    auto& draft = loaded.value();
    if (cfg.manifestRevision && cfg.manifestRevision->entry == cfg.projectFile &&
        (!draft.manifestRevision || cfg.manifestRevision->target != draft.manifestRevision->target)) {
        r.projectError = Diagnostic{"PRJ-STALE", Severity::Error,
                                    "project target changed after it was opened. Reopen it before saving.",
                                    {toUtf8(cfg.projectFile), 0, 0}, {}};
        return r;
    }
    const auto currentTarget = normalizedWaiverPath(file);
    if (currentTarget != target &&
        !fs::equivalent(currentTarget.parent_path(), target.parent_path(), ec)) {
        r.error = "waiver target changed directories: '" + toUtf8(file) + "'";
        return r;
    }
    const auto taken = assignWaiverId(draft, w);
    r.error = waiverProblem(w, taken);
    if (!r.error.empty())
        return r;
    const bool attach = !listsWaiverFile(draft, currentTarget);
    if (attach)
        draft.waivers.push_back(file);
    r.error = editLockedWaiverFile(currentTarget, true, [&](auto& list) { return appendEntry(list, file, w); },
        [&](const fs::path& destination, const nlohmann::ordered_json& root, bool creating,
            std::optional<std::string_view> contents) -> std::string {
            if (!attach)
                return writeAtomically(destination, root, creating, contents);
            const auto newWaivers = root.dump(2) + '\n';
            auto newProject = projectToJson(draft, draft.projectFile.parent_path());
            const auto failure = writeFilePair(
                {destination, newWaivers, creating ? FileWriteMode::CreateEntry : FileWriteMode::ReplaceEntry},
                {draft.projectFile, newProject, FileWriteMode::ReplaceEntry});
            if (!failure) {
                std::error_code savedError;
                draft.manifestRevision = std::make_shared<ManifestRevision>(
                    ManifestRevision{draft.projectFile, fs::canonical(draft.projectFile, savedError), std::move(newProject)});
                return {};
            }
            if (!failure->second)
                return describeFailure(failure->failure, "waiver file") + " '" + toUtf8(destination) + "'";
            auto message = describeFailure(failure->failure, "project file");
            if (failure->rollback)
                message += ". " + describeFailure(*failure->rollback, "waiver file");
            if (!failure->recoveryFile.empty())
                message += ". The previous waiver file is at '" + toUtf8(failure->recoveryFile) + "'";
            r.projectError = Diagnostic{"PRJ-WRITE", Severity::Error, std::move(message),
                                        {toUtf8(draft.projectFile), 0, 0}, {}};
            return {};
        });
    if (r.error.empty() && !r.projectError) {
        cfg = std::move(draft);
        r.id = w.id;
        r.file = file;
        r.projectChanged = attach;
    }
    return r;
#else
    auto draft = cfg;
    auto r = addProjectWaiver(draft, std::move(w), std::move(file));
    if (r.error.empty() && r.projectChanged)
        r.projectError = saveProjectFile(draft, draft.projectFile);
    if (r.error.empty() && !r.projectError)
        cfg = std::move(draft);
    return r;
#endif
}

} // namespace opencdc::engine
