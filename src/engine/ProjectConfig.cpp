#include "engine/ProjectConfig.h"

#include "core/PathUtil.h"
#include "engine/DiamondProject.h"
#include "engine/FileList.h"
#include "engine/FuseSocProject.h"
#include "engine/GowinProject.h"
#include "engine/QuartusProject.h"
#include "engine/VivadoProject.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>

namespace opencdc::engine {

namespace {

using nlohmann::json;

Diagnostic projectError(std::string code, std::string message, const std::filesystem::path& file = {}) {
    Diagnostic d{std::move(code), Severity::Error, std::move(message), {}, {}};
    if (!file.empty())
        d.location.file = toUtf8(file);
    return d;
}

std::filesystem::path resolve(const std::filesystem::path& baseDir, const std::string& p) {
    std::filesystem::path path = fromUtf8(p);
    if (path.is_relative())
        path = baseDir / path;
    return path.lexically_normal();
}

/// Reads an optional array of strings; returns an error message or empty string.
std::string readPathArray(const json& root, const char* key, const std::filesystem::path& baseDir,
                          std::vector<std::filesystem::path>& out, bool required) {
    auto it = root.find(key);
    if (it == root.end())
        return required ? std::string("missing required field '") + key + "'" : std::string();
    if (!it->is_array())
        return std::string("field '") + key + "' must be an array of strings";
    for (const auto& item : *it) {
        if (!item.is_string())
            return std::string("field '") + key + "' must contain only strings";
        out.push_back(resolve(baseDir, item.get<std::string>()));
    }
    return {};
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

frontend::FrontendInput ProjectConfig::toFrontendInput() const {
    frontend::FrontendInput in;
    in.sourceFiles = sources;
    in.includeDirs = includeDirs;
    in.defines = defines;
    in.top = top;
    in.language = language;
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
    const std::string verilog(frontend::toString(language));
    if (vhdl == 0)
        return verilog;
    if (static_cast<std::size_t>(vhdl) == sources.size())
        return "vhdl";
    return verilog + " + vhdl";
}

Result<ProjectConfig> parseProjectJson(std::string_view jsonText, const std::filesystem::path& baseDir) {
    json root;
    try {
        root = json::parse(jsonText);
    }
    catch (const json::parse_error& e) {
        return projectError("PRJ-PARSE", std::string("invalid JSON: ") + e.what());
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
    else if (it->get<int>() != kProjectFormatVersion) {
        return projectError("PRJ-VERSION", "unsupported project format version " +
                                               std::to_string(it->get<int>()) + " (supported: " +
                                               std::to_string(kProjectFormatVersion) + ")");
    }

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
    }
    if (auto it = root.find("verilogFilesSystemVerilog"); it != root.end()) {
        if (!it->is_boolean())
            return projectError("PRJ-SCHEMA", "field 'verilogFilesSystemVerilog' must be true or false");
        cfg.verilogFilesSystemVerilog = it->get<bool>();
    }

    std::set<std::filesystem::path> fileListSeen;
    std::size_t fileLists = 0;
    std::size_t fileListSources = 0;
    std::vector<std::filesystem::path> fileListIncludes;
    std::vector<frontend::MacroDefine> fileListDefines;
    std::vector<std::string> fileListIgnored;
    if (auto it = root.find("sources"); it == root.end()) {
        return projectError("PRJ-SCHEMA", "missing required field 'sources'");
    }
    else if (!it->is_array()) {
        return projectError("PRJ-SCHEMA", "field 'sources' must be an array");
    }
    else {
        // "file.v" or {"file": "x.vhd", "library": "olo"} (VHDL logical library);
        // "list.f": the sources of a file list (engine/FileList.h)
        for (const auto& item : *it) {
            if (item.is_string()) {
                const auto path = resolve(baseDir, item.get<std::string>());
                if (isFileList(path)) {
                    auto r = readFileList(path, fileListSeen);
                    if (!r.error.empty())
                        return projectError("PRJ-FILELIST", r.error, path);
                    ++fileLists;
                    fileListSources += r.sources.size();
                    for (auto& src : r.sources) {
                        cfg.sources.push_back(std::move(src));
                        cfg.sourceLibraries.emplace_back();
                    }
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
            if (!item.is_object() || !item.contains("file") || !item["file"].is_string())
                return projectError("PRJ-SCHEMA",
                                    "entries of 'sources' must be strings or objects {\"file\": ..., \"library\": ...}");
            cfg.sources.push_back(resolve(baseDir, item["file"].get<std::string>()));
            std::string lib;
            if (auto l = item.find("library"); l != item.end()) {
                if (!l->is_string())
                    return projectError("PRJ-SCHEMA", "'library' of a source entry must be a string");
                lib = l->get<std::string>();
            }
            cfg.sourceLibraries.push_back(std::move(lib));
        }
    }
    if (cfg.sources.empty())
        return projectError("PRJ-SCHEMA", "field 'sources' must list at least one file");
    if (auto err = readPathArray(root, "includeDirs", baseDir, cfg.includeDirs, false); !err.empty())
        return projectError("PRJ-SCHEMA", err);
    if (auto it = root.find("constraints"); it != root.end()) {
        if (!it->is_array())
            return projectError("PRJ-SCHEMA", "field 'constraints' must be an array");
        // "x.xdc" or {"file": "x.tcl", "ref": "module"} (scoped constraints)
        for (const auto& item : *it) {
            if (item.is_string()) {
                cfg.constraints.push_back(resolve(baseDir, item.get<std::string>()));
                cfg.constraintScopes.emplace_back();
                continue;
            }
            if (!item.is_object() || !item.contains("file") || !item["file"].is_string() ||
                (item.contains("ref") && !item["ref"].is_string()))
                return projectError("PRJ-SCHEMA",
                                    "entries of 'constraints' must be strings or objects {\"file\": ..., \"ref\": ...}");
            cfg.constraints.push_back(resolve(baseDir, item["file"].get<std::string>()));
            cfg.constraintScopes.push_back(item.contains("ref") ? item["ref"].get<std::string>() : std::string());
        }
    }
    if (auto err = readPathArray(root, "waivers", baseDir, cfg.waivers, false); !err.empty())
        return projectError("PRJ-SCHEMA", err);
    if (auto err = readPathArray(root, "tclSourceDirs", baseDir, cfg.tclSourceDirs, false); !err.empty())
        return projectError("PRJ-SCHEMA", err);
    if (auto err = readPathArray(root, "vivadoClockReports", baseDir, cfg.vivadoClockReports, false); !err.empty())
        return projectError("PRJ-SCHEMA", err);
    if (auto err = readPathArray(root, "ipRepositories", baseDir, cfg.ipRepositories, false); !err.empty())
        return projectError("PRJ-SCHEMA", err);

    if (auto it = root.find("defines"); it != root.end()) {
        if (!it->is_object())
            return projectError("PRJ-SCHEMA", "field 'defines' must be an object of name -> string|null");
        for (const auto& [name, value] : it->items()) {
            if (value.is_null())
                cfg.defines.push_back({name, std::nullopt});
            else if (value.is_string())
                cfg.defines.push_back({name, value.get<std::string>()});
            else if (value.is_number_integer())
                cfg.defines.push_back({name, std::to_string(value.get<long long>())});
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
                cfg.parameters.emplace_back(name, std::to_string(value.get<long long>()));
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
                if (!value.is_number_integer() || value.get<int>() < 1 || value.get<int>() > 8)
                    return projectError("PRJ-SCHEMA", "options.minSyncStages must be an integer between 1 and 8");
                cfg.options.minSyncStages = value.get<std::uint32_t>();
            }
            else if (key == "reconvergenceDepth") {
                if (!value.is_number_integer() || value.get<int>() < 0 || value.get<int>() > 8)
                    return projectError("PRJ-SCHEMA", "options.reconvergenceDepth must be an integer between 0 and 8");
                cfg.options.reconvergenceDepth = value.get<std::uint32_t>();
            }
            else if (key == "waiverExpiryWarningDays") {
                if (!value.is_number_integer() || value.get<long long>() < 0 || value.get<long long>() > 3650)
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

    if (fileLists > 0) {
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
        for (auto& d : fileListIncludes)
            if (std::ranges::find(cfg.includeDirs, d) == cfg.includeDirs.end())
                cfg.includeDirs.push_back(std::move(d));
        for (auto& d : fileListDefines)
            cfg.defines.push_back(std::move(d));
        Diagnostic note{"PRJ-FILELIST", Severity::Info,
                        std::to_string(fileListSources) + " source(s) read from " + std::to_string(fileLists) +
                            " file list(s)",
                        {}, {}};
        if (!fileListIgnored.empty()) {
            note.message += "; " + std::to_string(fileListIgnored.size()) + " option(s) not read";
            for (std::size_t i = 0; i < fileListIgnored.size() && i < 5; ++i)
                note.notes.push_back(fileListIgnored[i]);
        }
        cfg.importNotes.push_back(std::move(note));
    }
    if (cfg.name.empty())
        cfg.name = "unnamed";
    // No "language": SystemVerilog sources (.sv/.svh) select IEEE 1800-2017.
    if (root.find("language") == root.end()) {
        const bool sv = std::ranges::any_of(cfg.sources, [](const std::filesystem::path& f) {
            auto ext = f.extension().string();
            std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return ext == ".sv" || ext == ".svh";
        });
        if (sv)
            cfg.language = frontend::LanguageStd::SystemVerilog2017;
    }
    return cfg;
}

bool isVendorProjectFile(const std::filesystem::path& file) {
    return isVivadoProjectFile(file) || isQuartusProjectFile(file) || isGowinProjectFile(file) ||
           isDiamondProjectFile(file) || isFuseSocCoreFile(file);
}

bool isQuartusProject(const ProjectConfig& config) {
    return !config.importedFrom.empty() && isQuartusProjectFile(config.importedFrom);
}

Result<ProjectConfig> loadProjectFile(const std::filesystem::path& file, const std::string& coreTarget,
                                      std::span<const std::filesystem::path> gowinNetlists) {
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
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return projectError("PRJ-OPEN", "cannot open project file", file);
    std::ostringstream text;
    text << in.rdbuf();

    std::error_code ec;
    auto absFile = std::filesystem::absolute(file, ec).lexically_normal();
    auto result = parseProjectJson(text.str(), absFile.parent_path());
    if (!result) {
        Diagnostic d = std::move(result).error();
        d.location.file = toUtf8(absFile);
        return d;
    }
    ProjectConfig cfg = std::move(result).value();
    cfg.projectFile = absFile;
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
    j["language"] = std::string(frontend::toString(cfg.language));
    if (cfg.verilogFilesSystemVerilog)
        j["verilogFilesSystemVerilog"] = true;
    auto sources = nlohmann::ordered_json::array();
    for (std::size_t i = 0; i < cfg.sources.size(); ++i) {
        const std::string file = relativeText(cfg.sources[i], baseDir);
        const std::string lib = i < cfg.sourceLibraries.size() ? cfg.sourceLibraries[i] : std::string();
        if (lib.empty())
            sources.push_back(file);
        else
            sources.push_back({{"file", file}, {"library", lib}});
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
    paths("includeDirs", cfg.includeDirs);
    if (!cfg.defines.empty()) {
        auto d = nlohmann::ordered_json::object();
        for (const auto& m : cfg.defines)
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
    paths("waivers", cfg.waivers);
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
        if (cfg.options.blackBoxUnknownModules)
            j["options"]["unknownModules"] = "blackbox";
        if (cfg.options.deepestRootTop)
            j["options"]["topSelection"] = "deepest";
        if (cfg.options.gowinPrimitives)
            j["options"]["gowinPrimitives"] = true;
        if (cfg.options.waiverExpiryWarningDays != defaults.waiverExpiryWarningDays)
            j["options"]["waiverExpiryWarningDays"] = cfg.options.waiverExpiryWarningDays;
    }
    return j.dump(2) + "\n";
}

std::optional<Diagnostic> saveProjectFile(const ProjectConfig& cfg, const std::filesystem::path& file) {
    std::error_code ec;
    const auto abs = std::filesystem::absolute(file, ec).lexically_normal();
    const std::string text = projectToJson(cfg, abs.parent_path());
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
}

} // namespace opencdc::engine
