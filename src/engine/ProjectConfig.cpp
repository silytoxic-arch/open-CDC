#include "engine/ProjectConfig.h"

#include "core/PathUtil.h"
#include "engine/DiamondProject.h"
#include "engine/FileList.h"
#include "engine/FuseSocProject.h"
#include "engine/GowinProject.h"
#include "engine/QuartusProject.h"
#include "engine/VivadoProject.h"

#define JSON_DIAGNOSTIC_POSITIONS 1
#include "engine/JsonDocument.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <initializer_list>
#include <set>
#include <sstream>

#if defined(__APPLE__)
#    include "core/AtomicFile.h"
#    include "core/DirectoryLock.h"
#    include "engine/ReportPaths.h"
#endif

namespace opencdc::engine {

namespace {

using nlohmann::json;

Diagnostic projectError(std::string code, std::string message, const std::filesystem::path& file = {}) {
    Diagnostic d{std::move(code), Severity::Error, std::move(message), {}, {}};
    if (!file.empty())
        d.location.file = toUtf8(file);
    return d;
}

bool integerInRange(const json& value, std::uint32_t low, std::uint32_t high) {
    if (value.is_number_unsigned()) {
        const auto number = value.get<json::number_unsigned_t>();
        return number >= low && number <= high;
    }
    if (!value.is_number_integer())
        return false;
    const auto number = value.get<json::number_integer_t>();
    return number >= low && number <= high;
}

std::filesystem::path resolve(const std::filesystem::path& baseDir, const std::string& p) {
    std::filesystem::path path = fromUtf8(p);
    if (path.is_relative())
        path = baseDir / path;
    return path.lexically_normal();
}

#if defined(__APPLE__)
std::filesystem::path manifestDirectory(const std::filesystem::path& entry, const std::filesystem::path& target) {
    const auto parent = entry.parent_path();
    const auto targetParent = target.parent_path();
    if (targetParent.empty() || parent == targetParent)
        return parent;
    std::error_code ec;
    const auto physicalParent = std::filesystem::canonical(parent, ec);
    if (ec)
        return targetParent;
    if (physicalParent == targetParent)
        return parent;
    // Keep a common directory alias such as /var when it still names the target directory.
    const auto sibling = (parent / targetParent.lexically_relative(physicalParent)).lexically_normal();
    return std::filesystem::equivalent(sibling, targetParent, ec) ? sibling : targetParent;
}
#endif

std::optional<Diagnostic> invalidPath(const json& value, const std::string& field, std::string_view text) {
    if (value.get_ref<const std::string&>().find(char{}) == std::string::npos)
        return std::nullopt;
    auto error = projectError("PRJ-SCHEMA", "path field '" + field + "' contains an embedded NUL (U+0000)");
    error.location = detail::jsonDocumentLocation("", text, value.start_pos());
    return error;
}

/// Reads an optional array of paths, preserving the location of invalid values.
std::optional<Diagnostic> readPathArray(const json& root, const char* key, const std::filesystem::path& baseDir,
                          std::vector<std::filesystem::path>& out, bool required, std::string_view text) {
    auto it = root.find(key);
    if (it == root.end()) {
        if (required)
            return projectError("PRJ-SCHEMA", std::string("missing required field '") + key + "'");
        return std::nullopt;
    }
    if (!it->is_array())
        return projectError("PRJ-SCHEMA", std::string("field '") + key + "' must be an array of strings");
    for (const auto& [index, item] : it->items()) {
        if (!item.is_string())
            return projectError("PRJ-SCHEMA", std::string("field '") + key + "' must contain only strings");
        if (auto error = invalidPath(item, std::string(key) + "[" + index + "]", text))
            return error;
        out.push_back(resolve(baseDir, item.get<std::string>()));
    }
    return std::nullopt;
}

} // namespace

std::string_view toString(UnknownClockPolicy p) noexcept {
    switch (p) {
        case UnknownClockPolicy::Report: return "report";
        case UnknownClockPolicy::AssumeAsync: return "assume_async";
        case UnknownClockPolicy::AssumeSync: return "assume_sync";
    }
    return "?";
}

void ProjectConfig::recordConfigurationInput(const std::filesystem::path& file) {
    std::error_code error;
    auto path = std::filesystem::canonical(file, error);
    if (error)
        path = std::filesystem::absolute(file, error);
    configurationInputs.push_back(error ? file.lexically_normal() : path.lexically_normal());
#if defined(__APPLE__)
    auto entry = std::filesystem::absolute(file, error);
    if (!error && entry != configurationInputs.back())
        configurationInputs.push_back(std::move(entry));
#endif
}

std::filesystem::path ProjectConfig::projectDirectory() const {
#if defined(__APPLE__)
    if (manifestRevision && manifestRevision->entry == projectFile)
        return manifestDirectory(projectFile, manifestRevision->target);
#endif
    return projectFile.parent_path();
}

frontend::LanguageStd ProjectConfig::effectiveLanguage() const {
    if (!automaticLanguage)
        return language;
    const auto isSystemVerilogExtension = [](std::string extension) {
        std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return extension == ".sv" || extension == ".svh";
    };
    const auto isSystemVerilog = [&](const auto& source) {
        return isSystemVerilogExtension(source.extension().string());
    };
    const auto& search = verilogLibrarySearch;
    const bool usesSystemVerilog = std::ranges::any_of(sources, isSystemVerilog) ||
                                   std::ranges::any_of(verilogLibraryFiles, isSystemVerilog) ||
                                   (!search.directories.empty() &&
                                    (search.extensions.empty() ||
                                     std::ranges::any_of(search.extensions, isSystemVerilogExtension)));
    return usesSystemVerilog ? frontend::LanguageStd::SystemVerilog2017 : frontend::LanguageStd::Verilog2001;
}

frontend::FrontendInput ProjectConfig::toFrontendInput() const {
    frontend::FrontendInput in;
    in.sourceFiles = sources;
    in.verilogLibraryFiles = verilogLibraryFiles;
    in.verilogLibrarySearch = verilogLibrarySearch;
    in.includeDirs = includeDirs;
    in.projectDirectory = projectFile.empty() ? importedFrom.parent_path() : projectDirectory();
    in.defines = defines;
    in.top = top;
    in.language = effectiveLanguage();
    in.sourceLibraries = sourceLibraries;
    in.topParameters = parameters;
    in.blackBoxUnknownModules = options.blackBoxUnknownModules;
    in.deepestRootTop = options.deepestRootTop;
    in.gowinPrimitives = options.gowinPrimitives;
    in.ipRepositories = ipRepositories;
    in.verilogFilesSystemVerilog = verilogFilesSystemVerilog;
    return in;
}

std::string ProjectConfig::languageSummary() const {
    const auto vhdl = std::ranges::count_if(sources, frontend::isVhdlFile);
    const std::string verilog(frontend::toString(effectiveLanguage()));
    if (vhdl == 0)
        return verilog;
    if (static_cast<std::size_t>(vhdl) == sources.size() && verilogLibraryFiles.empty() &&
        verilogLibrarySearch.directories.empty())
        return "vhdl";
    return verilog + " + vhdl";
}

Result<ProjectConfig> parseProjectJson(std::string_view jsonText, const std::filesystem::path& baseDir,
                                       const ProjectInputReader* reader) {
    json root;
    if (auto problem = detail::parseUniqueJson(jsonText, root, reader ? *reader : ProjectInputReader{});
        !problem.message.empty()) {
        auto error = projectError(problem.duplicateField ? "PRJ-SCHEMA" : "PRJ-PARSE", std::move(problem.message));
        error.location = detail::jsonDocumentLocation("", jsonText, problem.offset);
        return error;
    }
    if (!root.is_object())
        return projectError("PRJ-SCHEMA", "project file must contain a JSON object");

    if (auto it = root.find("format"); it == root.end() || !it->is_string() ||
                                       it->get<std::string>() != kProjectFormatName) {
        return projectError("PRJ-SCHEMA", std::string("field 'format' must be \"") + kProjectFormatName + "\"");
    }
    if (auto it = root.find("version"); it == root.end() || !it->is_number_integer()) {
        return projectError("PRJ-SCHEMA", "field 'version' must be an integer");
    }
    else if (!integerInRange(*it, kProjectFormatVersion, kProjectFormatVersion)) {
        return projectError("PRJ-VERSION", "unsupported project format version " +
                                               it->dump() + " (supported: " +
                                               std::to_string(kProjectFormatVersion) + ")");
    }

    const auto unknownField = [&](const json& object, std::initializer_list<std::string_view> allowed,
                                  const std::string& prefix = std::string{}) -> std::optional<Diagnostic> {
        for (auto field = object.begin(); field != object.end(); ++field) {
            if (reader)
                reader->checkpoint();
            if (std::ranges::find(allowed, std::string_view(field.key())) == allowed.end()) {
                auto error = projectError("PRJ-SCHEMA", "unknown project field '" + prefix + field.key() + "'");
                error.location = detail::jsonDocumentLocation("", jsonText, field.value().start_pos());
                return error;
            }
        }
        return std::nullopt;
    };
    if (auto error = unknownField(root, {"format", "version", "name", "top", "language",
            "verilogFilesSystemVerilog", "constraintDialect", "sources", "includeDirs", "constraints", "defines",
            "parameters", "options", "waivers", "tclSourceDirs", "vivadoIpClockConfigs", "vivadoClockReports",
            "ipRepositories"}))
        return std::move(*error);

    ProjectConfig cfg;
    if (auto it = root.find("name"); it != root.end()) {
        if (!it->is_string())
            return projectError("PRJ-SCHEMA", "field 'name' must be a string");
        cfg.name = it->get<std::string>();
    }
    if (auto it = root.find("top"); it != root.end()) {
        if (!it->is_string())
            return projectError("PRJ-SCHEMA", "field 'top' must be a string");
        cfg.top = it->get<std::string>();
    }
    if (auto it = root.find("language"); it != root.end()) {
        if (!it->is_string())
            return projectError("PRJ-SCHEMA", "field 'language' must be a string");
        auto lang = frontend::parseLanguageStd(it->get<std::string>());
        if (!lang) {
            return projectError("PRJ-SCHEMA", "unknown language '" + it->get<std::string>() +
                                                  "' (expected verilog-2001, verilog-2005 or systemverilog-2017)");
        }
        cfg.language = *lang;
    } else
        cfg.automaticLanguage = true;
    if (auto it = root.find("verilogFilesSystemVerilog"); it != root.end()) {
        if (!it->is_boolean())
            return projectError("PRJ-SCHEMA", "field 'verilogFilesSystemVerilog' must be true or false");
        cfg.verilogFilesSystemVerilog = it->get<bool>();
    }
    if (auto it = root.find("constraintDialect"); it != root.end()) {
        if (*it != "auto" && *it != "quartus")
            return projectError("PRJ-SCHEMA", "constraintDialect must be auto or quartus");
        cfg.constraintDialect = *it == "quartus" ? ConstraintDialect::Quartus : ConstraintDialect::Auto;
    }

    const auto sourceRoot = root.find("sources");
    if (sourceRoot == root.end())
        return projectError("PRJ-SCHEMA", "missing required field 'sources'");
    if (!sourceRoot->is_array())
        return projectError("PRJ-SCHEMA", "field 'sources' must be an array");
    for (const auto& [index, item] : sourceRoot->items()) {
        if (reader)
            reader->checkpoint();
        if (item.is_string()) {
            if (auto error = invalidPath(item, "sources[" + index + "]", jsonText))
                return std::move(*error);
            continue;
        }
        if (!item.is_object() || !item.contains("file") || !item["file"].is_string())
            return projectError("PRJ-SCHEMA",
                                "entries of 'sources' must be strings or objects {\"file\": ..., \"library\": ...}");
        if (auto error = unknownField(item, {"file", "library"}, "sources[" + index + "]."))
            return std::move(*error);
        if (auto error = invalidPath(item["file"], "sources[" + index + "].file", jsonText))
            return std::move(*error);
        if (auto library = item.find("library"); library != item.end() && !library->is_string())
            return projectError("PRJ-SCHEMA", "'library' of a source entry must be a string");
    }

    if (auto err = readPathArray(root, "includeDirs", baseDir, cfg.includeDirs, false, jsonText))
        return std::move(*err);
    if (auto it = root.find("constraints"); it != root.end()) {
        if (!it->is_array())
            return projectError("PRJ-SCHEMA", "field 'constraints' must be an array");
        // "x.xdc" or {"file": "x.tcl", "ref": "module"} (scoped constraints)
        for (const auto& [index, item] : it->items()) {
            if (item.is_string()) {
                if (auto error = invalidPath(item, "constraints[" + index + "]", jsonText))
                    return std::move(*error);
                cfg.constraints.push_back(resolve(baseDir, item.get<std::string>()));
                cfg.constraintScopes.emplace_back();
                continue;
            }
            if (!item.is_object() || !item.contains("file") || !item["file"].is_string() ||
                (item.contains("ref") && !item["ref"].is_string()))
                return projectError("PRJ-SCHEMA",
                                    "entries of 'constraints' must be strings or objects {\"file\": ..., \"ref\": ...}");
            if (auto error = unknownField(item, {"file", "ref"}, "constraints[" + index + "]."))
                return std::move(*error);
            if (auto error = invalidPath(item["file"], "constraints[" + index + "].file", jsonText))
                return std::move(*error);
            cfg.constraints.push_back(resolve(baseDir, item["file"].get<std::string>()));
            cfg.constraintScopes.push_back(item.contains("ref") ? item["ref"].get<std::string>() : std::string());
        }
    }
    if (auto err = readPathArray(root, "waivers", baseDir, cfg.waivers, false, jsonText))
        return std::move(*err);
    if (auto err = readPathArray(root, "tclSourceDirs", baseDir, cfg.tclSourceDirs, false, jsonText))
        return std::move(*err);
    if (auto err = readPathArray(root, "vivadoIpClockConfigs", baseDir, cfg.vivadoIpClockConfigs, false, jsonText))
        return std::move(*err);
    if (auto err = readPathArray(root, "vivadoClockReports", baseDir, cfg.vivadoClockReports, false, jsonText))
        return std::move(*err);
    if (auto err = readPathArray(root, "ipRepositories", baseDir, cfg.ipRepositories, false, jsonText))
        return std::move(*err);

    if (auto it = root.find("defines"); it != root.end()) {
        if (!it->is_object())
            return projectError("PRJ-SCHEMA", "field 'defines' must be an object of name -> string|null");
        for (const auto& [name, value] : it->items()) {
            if (value.is_null())
                cfg.defines.push_back({name, std::nullopt});
            else if (value.is_string())
                cfg.defines.push_back({name, value.get<std::string>()});
            else if (value.is_number_integer())
                cfg.defines.push_back({name, value.dump()});
            else
                return projectError("PRJ-SCHEMA", "define '" + name + "' must be a string, integer or null");
        }
    }

    if (auto it = root.find("parameters"); it != root.end()) {
        if (!it->is_object())
            return projectError("PRJ-SCHEMA", "field 'parameters' must be an object of name -> string|integer");
        for (const auto& [name, value] : it->items()) {
            if (value.is_string())
                cfg.parameters.emplace_back(name, value.get<std::string>());
            else if (value.is_number_integer())
                cfg.parameters.emplace_back(name, value.dump());
            else
                return projectError("PRJ-SCHEMA", "parameter '" + name + "' must be a string or an integer");
        }
    }

    if (auto it = root.find("options"); it != root.end()) {
        if (!it->is_object())
            return projectError("PRJ-SCHEMA", "field 'options' must be an object");
        for (const auto& [key, value] : it->items()) {
            if (key == "unknownClockRelation") {
                const std::string v = value.is_string() ? value.get<std::string>() : std::string();
                if (v == "report")
                    cfg.options.unknownClockRelation = UnknownClockPolicy::Report;
                else if (v == "assume_async")
                    cfg.options.unknownClockRelation = UnknownClockPolicy::AssumeAsync;
                else if (v == "assume_sync")
                    cfg.options.unknownClockRelation = UnknownClockPolicy::AssumeSync;
                else
                    return projectError("PRJ-SCHEMA",
                                        "options.unknownClockRelation must be report, assume_async or assume_sync");
            }
            else if (key == "minSyncStages") {
                if (!integerInRange(value, 1, 8))
                    return projectError("PRJ-SCHEMA", "options.minSyncStages must be an integer between 1 and 8");
                cfg.options.minSyncStages = value.get<std::uint32_t>();
            }
            else if (key == "reconvergenceDepth") {
                if (!integerInRange(value, 0, 8))
                    return projectError("PRJ-SCHEMA", "options.reconvergenceDepth must be an integer between 0 and 8");
                cfg.options.reconvergenceDepth = value.get<std::uint32_t>();
            }
            else if (key == "waiverExpiryWarningDays") {
                if (!integerInRange(value, 0, 3650))
                    return projectError("PRJ-SCHEMA",
                                        "options.waiverExpiryWarningDays must be an integer between 0 and 3650");
                cfg.options.waiverExpiryWarningDays = value.get<std::uint32_t>();
            }
            else if (key == "unknownModules") {
                if (!value.is_string() || (value.get<std::string>() != "error" && value.get<std::string>() != "blackbox"))
                    return projectError("PRJ-SCHEMA", "options.unknownModules must be error or blackbox");
                cfg.options.blackBoxUnknownModules = value.get<std::string>() == "blackbox";
            }
            else if (key == "gowinPrimitives") {
                if (!value.is_boolean())
                    return projectError("PRJ-SCHEMA", "options.gowinPrimitives must be true or false");
                cfg.options.gowinPrimitives = value.get<bool>();
            }
            else if (key == "topSelection") {
                if (!value.is_string() || (value.get<std::string>() != "all" && value.get<std::string>() != "deepest"))
                    return projectError("PRJ-SCHEMA", "options.topSelection must be all or deepest");
                cfg.options.deepestRootTop = value.get<std::string>() == "deepest";
            }
            else {
                return projectError("PRJ-SCHEMA", "unknown option '" + key + "'");
            }
        }
    }

    std::set<std::filesystem::path> fileListSeen;
    std::size_t fileLists = 0;
    std::size_t fileListSources = 0;
    std::vector<std::filesystem::path> fileListIncludes;
    std::vector<frontend::MacroDefine> fileListDefines;
    std::vector<IgnoredFileListOption> fileListIgnored;
    ProjectFileListInputs declared;
    {
        // Expand sources only after the complete project schema has been checked.
        for (const auto& item : *sourceRoot) {
            if (reader)
                reader->checkpoint();
            if (item.is_string()) {
                const auto path = resolve(baseDir, item.get<std::string>());
                const bool fileList = isFileList(path);
                declared.sources.push_back({path, {}, fileList});
                if (fileList) {
                    auto r = readFileList(path, fileListSeen, reader);
                    if (!r.error.empty()) {
                        auto error = projectError(kFileListCode, std::move(r.error));
                        error.location = std::move(r.errorLocation);
                        return error;
                    }
                    ++fileLists;
                    fileListSources += r.sources.size();
                    for (auto& list : r.lists)
                        cfg.configurationInputs.push_back(std::move(list));
                    for (auto& src : r.sources) {
                        cfg.sources.push_back(std::move(src));
                        cfg.sourceLibraries.emplace_back();
                    }
                    for (auto& library : r.verilogLibraryFiles)
                        cfg.verilogLibraryFiles.push_back(std::move(library));
                    auto& search = cfg.verilogLibrarySearch;
                    for (auto& directory : r.verilogLibrarySearch.directories)
                        if (std::ranges::find(search.directories, directory) == search.directories.end())
                            search.directories.push_back(std::move(directory));
                    for (auto& extension : r.verilogLibrarySearch.extensions)
                        if (std::ranges::find(search.extensions, extension) == search.extensions.end())
                            search.extensions.push_back(std::move(extension));
                    for (auto& d : r.includeDirs)
                        fileListIncludes.push_back(std::move(d));
                    for (auto& d : r.defines)
                        fileListDefines.push_back(std::move(d));
                    for (auto& ig : r.ignored)
                        fileListIgnored.push_back(std::move(ig));
                    continue;
                }
                cfg.sources.push_back(path);
                cfg.sourceLibraries.emplace_back();
                continue;
            }
            cfg.sources.push_back(resolve(baseDir, item["file"].get<std::string>()));
            const auto lib = item.value("library", std::string{});
            declared.sources.push_back({cfg.sources.back(), lib, false});
            cfg.sourceLibraries.push_back(std::move(lib));
        }
    }
    if (cfg.sources.empty() && cfg.verilogLibraryFiles.empty() &&
        (cfg.verilogLibrarySearch.directories.empty() || cfg.top.empty()))
        return projectError("PRJ-SCHEMA", "field 'sources' must list at least one file");
    if (fileLists > 0) {
        declared.includeDirs = cfg.includeDirs;
        declared.defines = cfg.defines;
        cfg.fileListInputs = std::move(declared);
        // a file named directly and by a list (taxi: taxi_sync_reset.sv in the Makefile and in
        // taxi_eth_mac_1g_rgmii_fifo.f) is read once, where it is first named
        std::set<std::filesystem::path> seenSources;
        std::size_t out = 0;
        for (std::size_t i = 0; i < cfg.sources.size(); ++i) {
            std::error_code ec;
            auto c = std::filesystem::weakly_canonical(cfg.sources[i], ec);
            if (ec)
                c = cfg.sources[i].lexically_normal();
            if (!seenSources.insert(c).second)
                continue;
            // Self-move may clear a path/string (notably with Apple libc++).
            if (out != i) {
                cfg.sources[out] = std::move(cfg.sources[i]);
                cfg.sourceLibraries[out] = std::move(cfg.sourceLibraries[i]);
            }
            ++out;
        }
        cfg.sources.resize(out);
        cfg.sourceLibraries.resize(out);
        // A direct input takes precedence over a library entry for the same file.
        std::erase_if(cfg.verilogLibraryFiles, [&](const auto& file) {
            std::error_code error;
            auto canonical = std::filesystem::weakly_canonical(file, error);
            return !seenSources.insert(error ? file.lexically_normal() : canonical).second;
        });
        for (auto& d : fileListIncludes)
            if (std::ranges::find(cfg.includeDirs, d) == cfg.includeDirs.end())
                cfg.includeDirs.push_back(std::move(d));
        for (auto& d : fileListDefines)
            cfg.defines.push_back(std::move(d));
        Diagnostic note{kFileListCode, Severity::Info,
                        std::to_string(fileListSources) + " source(s) read from " + std::to_string(fileLists) +
                            " file list(s)",
                        {}, {}};
        if (!cfg.verilogLibraryFiles.empty())
            note.message += ", " + std::to_string(cfg.verilogLibraryFiles.size()) + " Verilog library file(s)";
        if (!cfg.verilogLibrarySearch.directories.empty())
            note.message += ", " + std::to_string(cfg.verilogLibrarySearch.directories.size()) +
                            " Verilog library search path(s)";
        if (!fileListIgnored.empty()) {
            note.message += "; " + std::to_string(fileListIgnored.size()) + " option(s) not read";
            for (std::size_t i = 0; i < fileListIgnored.size() && i < 5; ++i) {
                const auto& option = fileListIgnored[i];
                note.notes.push_back(toUtf8(fromUtf8(option.location.file).filename()) + ":" +
                                     std::to_string(option.location.line) + ": " + option.text);
            }
        }
        cfg.importNotes.push_back(std::move(note));
        for (auto& option : fileListIgnored)
            cfg.importNotes.push_back({kIgnoredFileListOptionCode, Severity::Info,
                                       "File list option requires review: " + option.text, std::move(option.location), {}});
    }
    if (cfg.name.empty())
        cfg.name = "unnamed";
    cfg.language = cfg.effectiveLanguage();
    return cfg;
}

bool isVendorProjectFile(const std::filesystem::path& file) {
    return isVivadoProjectFile(file) || isQuartusProjectFile(file) || isGowinProjectFile(file) ||
           isDiamondProjectFile(file) || isFuseSocCoreFile(file);
}

Result<ProjectConfig> loadProjectFile(const std::filesystem::path& file, const std::string& coreTarget,
                                      std::span<const std::filesystem::path> gowinNetlists,
                                      [[maybe_unused]] const DirectoryLock* heldLocks,
                                      const ProjectInputReader* reader) {
    if (isGowinProjectFile(file))
        return projectFromGprjFile(file, gowinNetlists);
    if (!gowinNetlists.empty())
        return projectError("PRJ-GPRJ-NETLIST", "netlist selection requires a Gowin project (.gprj)", file);
    if (isVivadoProjectFile(file))
        return projectFromXprFile(file);
    if (isQuartusProjectFile(file))
        return projectFromQuartusFile(file);
    if (isDiamondProjectFile(file))
        return projectFromLdfFile(file);
    if (isFuseSocCoreFile(file))
        return projectFromCoreFile(file, coreTarget);
#if defined(__APPLE__)
    auto resolved = recoverProjectManifest(file, heldLocks);
    if (!resolved)
        return std::move(resolved).error();
    auto target = std::move(resolved).value();
#else
    const auto& target = file;
#endif
    std::string contents;
    if (reader) {
        auto bytes = reader->read(target);
        if (!bytes)
            return std::move(bytes).error();
        contents = std::move(bytes).value();
    }
    else {
        std::ifstream in(target, std::ios::binary);
        if (!in)
            return projectError("PRJ-OPEN", "cannot open project file", file);
        std::ostringstream text;
        text << in.rdbuf();
        contents = std::move(text).str();
    }

    std::error_code ec;
    auto absFile = std::filesystem::absolute(file, ec).lexically_normal();
#if defined(__APPLE__)
    std::error_code targetError;
    if (std::filesystem::canonical(absFile, targetError) != target || targetError)
        return projectError("PRJ-STALE", "project target changed while it was being opened. Reopen the project.", file);
    const auto baseDir = manifestDirectory(absFile, target);
#else
    const auto baseDir = absFile.parent_path();
#endif
    auto result = parseProjectJson(contents, baseDir, reader);
    if (!result) {
        Diagnostic d = std::move(result).error();
        if (d.location.file.empty())
            d.location.file = toUtf8(absFile);
        return d;
    }
    ProjectConfig cfg = std::move(result).value();
    cfg.projectFile = absFile;
#if defined(__APPLE__)
    cfg.manifestRevision = std::make_shared<ManifestRevision>(
        ManifestRevision{std::move(absFile), std::move(target), std::move(contents)});
#endif
    return cfg;
}

namespace {

std::string relativeText(const std::filesystem::path& p, const std::filesystem::path& baseDir) {
    std::filesystem::path out = p;
    if (!baseDir.empty() && p.has_root_path()) { // rooted (on Windows "/x" is rooted, not absolute)
        const auto rel = p.lexically_normal().lexically_relative(baseDir.lexically_normal());
        if (!rel.empty() && !rel.has_root_path())
            out = rel;
    }
    std::string text = toUtf8(out);
    std::ranges::replace(text, '\\', '/');
    return text;
}

std::string_view policyText(UnknownClockPolicy p) {
    switch (p) {
        case UnknownClockPolicy::Report: return "report";
        case UnknownClockPolicy::AssumeAsync: return "assume_async";
        case UnknownClockPolicy::AssumeSync: return "assume_sync";
    }
    return "report";
}

} // namespace

std::string projectToJson(const ProjectConfig& cfg, const std::filesystem::path& baseDir) {
    nlohmann::ordered_json j;
    j["format"] = kProjectFormatName;
    j["version"] = kProjectFormatVersion;
    j["name"] = cfg.name;
    if (!cfg.top.empty())
        j["top"] = cfg.top;
    if (!cfg.automaticLanguage)
        j["language"] = std::string(frontend::toString(cfg.language));
    if (cfg.verilogFilesSystemVerilog)
        j["verilogFilesSystemVerilog"] = true;
    auto sources = nlohmann::ordered_json::array();
    if (cfg.fileListInputs) {
        for (const auto& entry : cfg.fileListInputs->sources) {
            const auto file = relativeText(entry.file, baseDir);
            if (entry.library.empty() && (entry.fileList || !isFileList(entry.file)))
                sources.push_back(file);
            else
                sources.push_back({{"file", file}, {"library", entry.library}});
        }
    } else {
        for (std::size_t i = 0; i < cfg.sources.size(); ++i) {
            const std::string file = relativeText(cfg.sources[i], baseDir);
            const std::string lib = i < cfg.sourceLibraries.size() ? cfg.sourceLibraries[i] : std::string();
            if (lib.empty())
                sources.push_back(file);
            else
                sources.push_back({{"file", file}, {"library", lib}});
        }
    }
    j["sources"] = std::move(sources);
    auto paths = [&](const char* key, const std::vector<std::filesystem::path>& list) {
        if (list.empty())
            return;
        auto a = nlohmann::ordered_json::array();
        for (const auto& p : list)
            a.push_back(relativeText(p, baseDir));
        j[key] = std::move(a);
    };
    paths("includeDirs", cfg.fileListInputs ? cfg.fileListInputs->includeDirs : cfg.includeDirs);
    const auto& defines = cfg.fileListInputs ? cfg.fileListInputs->defines : cfg.defines;
    if (!defines.empty()) {
        auto d = nlohmann::ordered_json::object();
        for (const auto& m : defines)
            d[m.name] = m.value ? nlohmann::ordered_json(*m.value) : nlohmann::ordered_json(nullptr);
        j["defines"] = std::move(d);
    }
    if (!cfg.parameters.empty()) {
        auto d = nlohmann::ordered_json::object();
        for (const auto& [name, value] : cfg.parameters)
            d[name] = value;
        j["parameters"] = std::move(d);
    }
    if (!cfg.constraints.empty()) {
        auto a = nlohmann::ordered_json::array();
        for (std::size_t i = 0; i < cfg.constraints.size(); ++i) {
            const std::string file = relativeText(cfg.constraints[i], baseDir);
            const std::string ref = i < cfg.constraintScopes.size() ? cfg.constraintScopes[i] : std::string();
            if (ref.empty())
                a.push_back(file);
            else
                a.push_back({{"file", file}, {"ref", ref}});
        }
        j["constraints"] = std::move(a);
    }
    if (cfg.constraintDialect == ConstraintDialect::Quartus)
        j["constraintDialect"] = "quartus";
    paths("waivers", cfg.waivers);
    paths("vivadoIpClockConfigs", cfg.vivadoIpClockConfigs);
    paths("vivadoClockReports", cfg.vivadoClockReports);
    paths("tclSourceDirs", cfg.tclSourceDirs);
    paths("ipRepositories", cfg.ipRepositories);
    const AnalysisOptions defaults;
    if (cfg.options.unknownClockRelation != defaults.unknownClockRelation ||
        cfg.options.minSyncStages != defaults.minSyncStages ||
        cfg.options.reconvergenceDepth != defaults.reconvergenceDepth ||
        cfg.options.blackBoxUnknownModules != defaults.blackBoxUnknownModules ||
        cfg.options.deepestRootTop != defaults.deepestRootTop ||
        cfg.options.gowinPrimitives != defaults.gowinPrimitives ||
        cfg.options.waiverExpiryWarningDays != defaults.waiverExpiryWarningDays) {
        j["options"] = {{"unknownClockRelation", std::string(policyText(cfg.options.unknownClockRelation))},
                        {"minSyncStages", cfg.options.minSyncStages},
                        {"reconvergenceDepth", cfg.options.reconvergenceDepth}};
        if (cfg.options.blackBoxUnknownModules != defaults.blackBoxUnknownModules)
            j["options"]["unknownModules"] = cfg.options.blackBoxUnknownModules ? "blackbox" : "error";
        if (cfg.options.deepestRootTop)
            j["options"]["topSelection"] = "deepest";
        if (cfg.options.gowinPrimitives)
            j["options"]["gowinPrimitives"] = true;
        if (cfg.options.waiverExpiryWarningDays != defaults.waiverExpiryWarningDays)
            j["options"]["waiverExpiryWarningDays"] = cfg.options.waiverExpiryWarningDays;
    }
    return j.dump(2) + "\n";
}

Result<std::optional<ProjectConfig>> resolveProjectFileListDraft(const ProjectConfig& draft, std::string_view text,
                                                                 const std::filesystem::path& baseDir) {
    if (!draft.fileListInputs && !std::ranges::any_of(draft.sources, isFileList))
        return std::optional<ProjectConfig>{};
    auto parsed = parseProjectJson(text, baseDir);
    if (!parsed)
        return std::move(parsed).error();
    auto expanded = std::move(parsed).value();
    auto resolved = draft;
    resolved.sources = std::move(expanded.sources);
    resolved.sourceLibraries = std::move(expanded.sourceLibraries);
    resolved.verilogLibraryFiles = std::move(expanded.verilogLibraryFiles);
    resolved.verilogLibrarySearch = std::move(expanded.verilogLibrarySearch);
    resolved.language = expanded.language;
    resolved.includeDirs = std::move(expanded.includeDirs);
    resolved.defines = std::move(expanded.defines);
    resolved.fileListInputs = std::move(expanded.fileListInputs);
    std::set<std::filesystem::path> inputs(resolved.configurationInputs.begin(), resolved.configurationInputs.end());
    for (auto& input : expanded.configurationInputs)
        if (inputs.insert(input).second)
            resolved.configurationInputs.push_back(std::move(input));
    std::erase_if(resolved.importNotes, isFileListDiagnostic);
    for (auto& note : expanded.importNotes)
        resolved.importNotes.push_back(std::move(note));
    return std::optional(std::move(resolved));
}

#if defined(__APPLE__)
namespace {

struct EditedManifest {
    const ProjectConfig* active;
    const AnalysisResult* analysis;
    ManifestRevision& writtenRevision;
    std::optional<ProjectConfig> resolvedFileLists;
};

std::optional<Diagnostic> saveMacProject(const std::filesystem::path& file, const ProjectConfig& draft, FileWriteMode mode,
                                         EditedManifest* editor = nullptr) {
    if (pathContainsNul(file))
        return projectError("PRJ-WRITE", "project save path contains NUL", file);
    std::error_code ec;
    const auto entries = resolveProjectWriteEntries(file, mode, ec);
    if (ec)
        return projectError("PRJ-WRITE", "cannot resolve project file: " + ec.message(), file);
    const auto& target = entries.back();
    std::vector<std::filesystem::path> directories;
    directories.reserve(entries.size());
    for (const auto& entry : entries)
        directories.push_back(entry.parent_path());
    const DirectoryLock lock(directories, DirectoryLockPolicy::Try);
    if (lock.error()) {
        const std::string message = lock.error() == std::errc::resource_unavailable_try_again
            ? "another OpenCDC operation is writing in the project directory"
            : "cannot lock project directories: " + lock.error().message();
        return projectError("PRJ-WRITE", message, file);
    }
    const auto stale = [&] {
        return projectError("PRJ-STALE", "project changed after it was opened. Reopen it before saving.", file);
    };
    if (resolveProjectWriteEntries(file, mode, ec) != entries || ec)
        return stale();
    for (const auto& location : entries) {
        if (hasPendingFilePair(location, ec))
            return projectError("PRJ-RECOVER", "project has an unfinished waiver attachment. Reopen the project to recover it.",
                                location);
        if (ec)
            return projectError("PRJ-RECOVER", "cannot inspect the attachment journal: " + ec.message(), location);
    }
    if (editor)
        if (auto error = projectSavePathError(target, draft, editor->active, editor->analysis))
            return projectError("PRJ-WRITE", std::move(*error), file);

    FileWriteCheck check{target, {}};
    if (editor && draft.manifestRevision) {
        const auto& revision = *draft.manifestRevision;
        if (revision.entry == file || revision.target == target) {
            if (revision.target != target)
                return stale();
            check.contents = revision.contents;
        }
    }
    const auto baseDir = manifestDirectory(file, target);
    auto text = projectToJson(draft, baseDir);
    if (editor) {
        auto resolved = resolveProjectFileListDraft(draft, text, baseDir);
        if (!resolved)
            return std::move(resolved).error();
        editor->resolvedFileLists = std::move(resolved).value();
        if (editor->resolvedFileLists)
            if (auto error = projectSavePathError(target, *editor->resolvedFileLists, nullptr, nullptr))
                return projectError("PRJ-WRITE", std::move(*error), file);
        editor->writtenRevision.entry = file;
        editor->writtenRevision.target = target;
    }
    if (const auto failure = writeFileAtomically(file, [&](std::ostream& out) { out << text; }, mode, check)) {
        if (editor && failure->action == "replace changed")
            return stale();
        std::string message = "cannot " + std::string(failure->action) + " project file";
        if (failure->detail)
            message += ": " + failure->detail.message();
        return projectError("PRJ-WRITE", std::move(message), file);
    }
    if (editor)
        editor->writtenRevision.contents = std::move(text);
    return std::nullopt;
}

} // namespace

std::optional<Diagnostic> saveEditedProject(ProjectConfig& cfg, const std::filesystem::path& file,
                                            const ProjectConfig* active, const AnalysisResult* analysis) {
    if (pathContainsNul(file))
        return projectError("PRJ-WRITE", "project save path contains NUL", file);
    std::error_code ec;
    const auto absolute = std::filesystem::absolute(file, ec).lexically_normal();
    if (ec)
        return projectError("PRJ-WRITE", "cannot resolve project file: " + ec.message(), file);
    auto revision = std::make_shared<ManifestRevision>();
    EditedManifest edit{active, analysis, *revision, {}};
    if (auto error = saveMacProject(absolute, cfg, FileWriteMode::ReplaceTarget, &edit))
        return error;
    if (edit.resolvedFileLists) {
        if (!cfg.fileListInputs)
            cfg = std::move(*edit.resolvedFileLists);
        else
            cfg.configurationInputs = std::move(edit.resolvedFileLists->configurationInputs);
    }
    cfg.manifestRevision = std::move(revision);
    return std::nullopt;
}
#endif

std::optional<Diagnostic> saveProjectFile(const ProjectConfig& cfg, const std::filesystem::path& file,
                                          ProjectSaveMode mode) {
    if (pathContainsNul(file))
        return projectError("PRJ-WRITE", "project save path contains NUL", file);
    std::error_code ec;
    const auto abs = std::filesystem::absolute(file, ec).lexically_normal();
    if (ec)
        return projectError("PRJ-WRITE", "cannot resolve project file: " + ec.message(), file);
#if defined(__APPLE__)
    const auto writeMode = mode == ProjectSaveMode::Create ? FileWriteMode::CreateEntry : FileWriteMode::ReplaceEntry;
    return saveMacProject(abs, cfg, writeMode);
#else
    const std::string text = projectToJson(cfg, abs.parent_path());
    if (mode == ProjectSaveMode::Create && std::filesystem::exists(std::filesystem::symlink_status(abs, ec)))
        return projectError("PRJ-WRITE", "project file already exists", abs);
    auto tmp = abs;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out)
            return projectError("PRJ-WRITE", "cannot write project file", abs);
        out << text;
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(tmp, ec);
            return projectError("PRJ-WRITE", "cannot write project file", abs);
        }
    }
    std::filesystem::rename(tmp, abs, ec);
    if (ec) {
        // Windows refuses to rename over a file another program holds open;
        // copying over it still works then
        std::error_code copyEc, rmEc;
        std::filesystem::copy_file(tmp, abs, std::filesystem::copy_options::overwrite_existing, copyEc);
        std::filesystem::remove(tmp, rmEc);
        if (copyEc)
            return projectError("PRJ-WRITE", "cannot replace project file: " + ec.message(), abs);
    }
    return std::nullopt;
#endif
}

} // namespace opencdc::engine
