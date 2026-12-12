#include "engine/ProjectConfig.h"
#include "engine/AnalysisSession.h"
#include "engine/WaiverFile.h"
#include "engine/FileList.h"

#if defined(__APPLE__)
#    include "core/DirectoryLock.h"
#    include "core/FilePairRecovery.h"
#endif

#include "../TestUtil.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace opencdc;
using namespace opencdc::engine;
namespace fs = std::filesystem;

namespace {
const fs::path kBase = fs::path("/proj").lexically_normal();
}

TEST_CASE("parseProjectJson accepts a complete project", "[engine][project]") {
    auto r = parseProjectJson(R"({
        "format": "opencdc-project", "version": 1, "name": "demo", "top": "top",
        "language": "verilog-2005",
        "sources": ["rtl/a.v", "rtl/b.v"],
        "includeDirs": ["inc"],
        "defines": {"WIDTH": "8", "FLAG": null, "N": 4},
        "constraints": ["c/clk.sdc"]
    })", kBase);
    REQUIRE(r.ok());
    const auto& c = r.value();
    CHECK(c.name == "demo");
    CHECK(c.top == "top");
    CHECK(c.language == frontend::LanguageStd::Verilog2005);
    REQUIRE(c.sources.size() == 2);
    CHECK(c.sources[0] == (kBase / "rtl/a.v").lexically_normal());
    CHECK(c.includeDirs.at(0) == (kBase / "inc").lexically_normal());
    CHECK(c.constraints.at(0) == (kBase / "c/clk.sdc").lexically_normal());
    REQUIRE(c.defines.size() == 3);
    auto find = [&](const std::string& n) {
        return *std::ranges::find(c.defines, n, &frontend::MacroDefine::name);
    };
    CHECK(find("WIDTH").value == std::optional<std::string>("8"));
    CHECK_FALSE(find("FLAG").value.has_value());
    CHECK(find("N").value == std::optional<std::string>("4"));
}

TEST_CASE("parseProjectJson applies defaults", "[engine][project]") {
    auto r = parseProjectJson(R"({"format":"opencdc-project","version":1,"sources":["a.v"]})", kBase);
    REQUIRE(r.ok());
    CHECK(r.value().name == "unnamed");
    CHECK(r.value().top.empty());
    CHECK(r.value().language == frontend::LanguageStd::Verilog2001);
    CHECK(r.value().constraintDialect == ConstraintDialect::Auto);
}

TEST_CASE("Project JSON preserves the Quartus constraint dialect", "[engine][project]") {
    const auto input = R"({"format":"opencdc-project","version":1,"sources":["a.v"],"constraintDialect":)";
    const auto parse = [&](std::string_view dialect) {
        return parseProjectJson(std::string(input) + std::string(dialect) + "}", kBase);
    };
    auto quartus = parse("\"quartus\"");
    REQUIRE(quartus);
    CHECK(quartus.value().constraintDialect == ConstraintDialect::Quartus);
    auto reloaded = parseProjectJson(projectToJson(quartus.value(), kBase), kBase);
    REQUIRE(reloaded);
    CHECK(reloaded.value().constraintDialect == ConstraintDialect::Quartus);
    auto automatic = parse("\"auto\"");
    REQUIRE(automatic);
    CHECK(automatic.value().constraintDialect == ConstraintDialect::Auto);
    for (const auto* value : {"\"something else\"", "true"}) {
        const auto invalid = parse(value);
        REQUIRE_FALSE(invalid);
        CHECK(invalid.error().code == "PRJ-SCHEMA");
    }
}

TEST_CASE("parseProjectJson reads analysis options", "[engine][project]") {
    auto def = parseProjectJson(R"({"format":"opencdc-project","version":1,"sources":["a.v"]})", kBase);
    REQUIRE(def.ok());
    CHECK(def.value().options.unknownClockRelation == UnknownClockPolicy::Report);
    auto r = parseProjectJson(
        R"({"format":"opencdc-project","version":1,"sources":["a.v"],"options":{"unknownClockRelation":"assume_async"}})",
        kBase);
    REQUIRE(r.ok());
    CHECK(r.value().options.unknownClockRelation == UnknownClockPolicy::AssumeAsync);
}

TEST_CASE("parseProjectJson keeps absolute paths", "[engine][project]") {
    const auto abs = (fs::temp_directory_path() / "x.v").lexically_normal();
    auto json = std::string(R"({"format":"opencdc-project","version":1,"sources":[")") +
                abs.generic_string() + "\"]}";
    auto r = parseProjectJson(json, kBase);
    REQUIRE(r.ok());
    CHECK(r.value().sources.at(0) == abs);
}

TEST_CASE("Project JSON preserves exact integers and locates ambiguous fields", "[engine][project]") {
    auto valid = parseProjectJson(R"json({
  "format":"opencdc-project","version":1,
  "sources":[{"file":"a.v"},{"file":"b.v"}],
  "defines":{"A":-9223372036854775808,"B":18446744073709551615},
  "parameters":{"A":-9223372036854775808,"B":18446744073709551615},
  "options":{"minSyncStages":8,"reconvergenceDepth":0,"waiverExpiryWarningDays":3650}
})json", kBase);
    REQUIRE(valid.ok());
    REQUIRE(valid.value().defines.size() == 2);
    REQUIRE(valid.value().parameters.size() == 2);
    CHECK(valid.value().defines[0].value == "-9223372036854775808");
    CHECK(valid.value().defines[1].value == "18446744073709551615");
    CHECK(valid.value().parameters[0].second == "-9223372036854775808");
    CHECK(valid.value().parameters[1].second == "18446744073709551615");
    CHECK(valid.value().options.minSyncStages == 8);
    CHECK(valid.value().options.reconvergenceDepth == 0);
    CHECK(valid.value().options.waiverExpiryWarningDays == 3650);

    test::TempDir dir;
    const auto path = dir.write("duplicate.ocdc.json", R"json({
  "format":"opencdc-project","version":1,"sources":["a.v"],
  "options":{
    "minSyncStages":2,
    "\u006dinSyncStages":1
  }
})json");
    auto duplicate = loadProjectFile(path);
    REQUIRE_FALSE(duplicate.ok());
    CHECK(duplicate.error().code == "PRJ-SCHEMA");
    CHECK(duplicate.error().message == "duplicate JSON field 'minSyncStages'");
    CHECK(fs::path(duplicate.error().location.file) == fs::absolute(path).lexically_normal());
    CHECK(duplicate.error().location.line == 3);
    CHECK(duplicate.error().location.column == 13);
}

TEST_CASE("parseProjectJson rejects invalid input with specific codes", "[engine][project]") {
    struct Case {
        const char* json;
        const char* code;
    };
    const Case cases[] = {
        {"{not json", "PRJ-PARSE"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"options":{"minSyncStages":1e400}})", "PRJ-PARSE"},
        {R"({"format":"opencdc-project","version":4294967297,"sources":["a.v"]})", "PRJ-VERSION"},
        {R"({"format":"opencdc-project","version":18446744073709551615,"sources":["a.v"]})", "PRJ-VERSION"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"options":{"minSyncStages":4294967297}})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"options":{"reconvergenceDepth":-4294967296}})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"options":{"waiverExpiryWarningDays":18446744073709551615}})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":[{"file":"a.v","file":"b.v"}]})", "PRJ-SCHEMA"},
        {"[1,2]", "PRJ-SCHEMA"},
        {R"({"version":1,"sources":["a.v"]})", "PRJ-SCHEMA"},
        {R"({"format":"other","version":1,"sources":["a.v"]})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":2,"sources":["a.v"]})", "PRJ-VERSION"},
        {R"({"format":"opencdc-project","version":1})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":[]})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":"a.v"})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":[1]})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"language":"vhdl"})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"defines":{"A":[1]}})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"top":3})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"options":{"unknownClockRelation":"maybe"}})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"options":{"bogus":1}})", "PRJ-SCHEMA"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"options":[]})", "PRJ-SCHEMA"},
    };
    for (const auto& c : cases) {
        INFO(c.json);
        auto r = parseProjectJson(c.json, kBase);
        REQUIRE_FALSE(r.ok());
        CHECK(r.error().code == c.code);
        CHECK(r.error().severity == Severity::Error);
    }
}

TEST_CASE("loadProjectFile resolves paths relative to the project file", "[engine][project]") {
    test::TempDir dir;
    auto file = dir.write("sub/p.ocdc.json",
                          R"({"format":"opencdc-project","version":1,"name":"t","sources":["../rtl/x.v"]})");
    auto r = loadProjectFile(file);
    REQUIRE(r.ok());
    CHECK(r.value().projectFile == fs::absolute(file).lexically_normal());
    CHECK(r.value().sources.at(0) == (fs::absolute(dir.path()) / "rtl/x.v").lexically_normal());
}

TEST_CASE("loadProjectFile reports a missing file", "[engine][project]") {
    test::TempDir dir;
    auto r = loadProjectFile(dir.path() / "missing.ocdc.json");
    REQUIRE_FALSE(r.ok());
    CHECK(r.error().code == "PRJ-OPEN");
    CHECK_FALSE(r.error().location.file.empty());
}

TEST_CASE("loadProjectFile reports schema errors with the file location", "[engine][project]") {
    test::TempDir dir;
    auto file = dir.write("bad.ocdc.json", R"({"format":"opencdc-project","version":1})");
    auto r = loadProjectFile(file);
    REQUIRE_FALSE(r.ok());
    CHECK(r.error().code == "PRJ-SCHEMA");
    CHECK(r.error().location.file.find("bad.ocdc.json") != std::string::npos);
}

TEST_CASE("The smoke example project loads", "[engine][project]") {
    auto r = loadProjectFile(test::examplesDir() / "smoke" / "smoke.ocdc.json");
    REQUIRE(r.ok());
    CHECK(r.value().name == "smoke");
    CHECK(r.value().top == "top");
    CHECK(r.value().sources.size() == 4);
    for (const auto& s : r.value().sources)
        CHECK(fs::is_regular_file(s));
}

TEST_CASE("parseProjectJson selects SystemVerilog for .sv sources unless a language is given", "[engine][project]") {
    auto sv = parseProjectJson(R"({"format": "opencdc-project", "version": 1, "sources": ["a.v", "b.SV"]})", kBase);
    REQUIRE(sv.ok());
    CHECK(sv.value().language == frontend::LanguageStd::SystemVerilog2017);
    CHECK(sv.value().automaticLanguage);
    auto v = parseProjectJson(R"({"format": "opencdc-project", "version": 1, "sources": ["a.v", "x.vhd"]})", kBase);
    REQUIRE(v.ok());
    CHECK(v.value().language == frontend::LanguageStd::Verilog2001);
    CHECK(v.value().automaticLanguage);
    auto given = parseProjectJson(
        R"({"format": "opencdc-project", "version": 1, "language": "verilog-2005", "sources": ["b.sv"]})", kBase);
    REQUIRE(given.ok());
    CHECK(given.value().language == frontend::LanguageStd::Verilog2005);
    CHECK_FALSE(given.value().automaticLanguage);
}

TEST_CASE("projectToJson round-trips through parseProjectJson", "[engine][project]") {
    auto r = parseProjectJson(R"({
        "format": "opencdc-project", "version": 1, "name": "demo", "top": "top",
        "sources": ["rtl/a.v", {"file": "rtl/b.vhd", "library": "olo"}, "/abs/c.sv"],
        "includeDirs": ["inc"],
        "defines": {"WIDTH": "8", "FLAG": null},
        "parameters": {"DEPTH": 16, "MODE": "\"FAST\""},
        "constraints": ["c/clk.sdc", {"file": "c/sync2.tcl", "ref": "sync2"}],
        "waivers": ["../w.json"],
        "tclSourceDirs": ["syn/quartus"],
        "vivadoIpClockConfigs": ["ip/pcie.tcl"],
        "ipRepositories": ["../ip_repo"],
        "options": {"unknownClockRelation": "assume_async", "minSyncStages": 3, "unknownModules": "blackbox"}
    })", kBase);
    REQUIRE(r.ok());
    const auto& a = r.value();
    const std::string text = projectToJson(a, kBase);
    CHECK(text.find("\"rtl/a.v\"") != std::string::npos);  // relative, '/' separators
    CHECK(text.find("\"../w.json\"") != std::string::npos);
    CHECK(text.find("\"library\": \"olo\"") != std::string::npos);
    auto r2 = parseProjectJson(text, kBase);
    REQUIRE(r2.ok());
    const auto& b = r2.value();
    CHECK(b.name == a.name);
    CHECK(b.top == a.top);
    CHECK(b.language == a.language);
    CHECK(b.automaticLanguage);
    CHECK(b.sources == a.sources);
    CHECK(b.sourceLibraries == a.sourceLibraries);
    CHECK(b.includeDirs == a.includeDirs);
    CHECK(b.constraints == a.constraints);
    REQUIRE(a.constraintScopes.size() == 2);
    CHECK(a.constraintScopes[0].empty());
    CHECK(a.constraintScopes[1] == "sync2");
    CHECK(b.constraintScopes == a.constraintScopes);
    CHECK(text.find("\"ref\": \"sync2\"") != std::string::npos);
    CHECK(b.waivers == a.waivers);
    REQUIRE(a.tclSourceDirs.size() == 1);
    CHECK(a.tclSourceDirs[0] == (kBase / "syn/quartus").lexically_normal());
    CHECK(b.tclSourceDirs == a.tclSourceDirs);
    REQUIRE(a.vivadoIpClockConfigs.size() == 1);
    CHECK(a.vivadoIpClockConfigs[0] == (kBase / "ip/pcie.tcl").lexically_normal());
    CHECK(b.vivadoIpClockConfigs == a.vivadoIpClockConfigs);
    REQUIRE(a.ipRepositories.size() == 1);
    CHECK(a.ipRepositories[0] == (kBase / "../ip_repo").lexically_normal());
    CHECK(b.ipRepositories == a.ipRepositories);
    CHECK(a.toFrontendInput().ipRepositories == a.ipRepositories);
    CHECK(b.parameters == a.parameters);
    REQUIRE(b.defines.size() == a.defines.size());
    for (std::size_t i = 0; i < a.defines.size(); ++i) {
        CHECK(b.defines[i].name == a.defines[i].name);
        CHECK(b.defines[i].value == a.defines[i].value);
    }
    CHECK(b.options.unknownClockRelation == UnknownClockPolicy::AssumeAsync);
    CHECK(b.options.minSyncStages == 3);
    CHECK(b.options.reconvergenceDepth == 2);
    CHECK(a.options.blackBoxUnknownModules);
    CHECK(b.options.blackBoxUnknownModules);
    auto defaultPolicy = parseProjectJson(R"({"format":"opencdc-project","version":1,"sources":["a.v"]})", kBase);
    REQUIRE(defaultPolicy.ok());
    CHECK(defaultPolicy.value().options.blackBoxUnknownModules);
    auto explicitError = parseProjectJson(R"({"format":"opencdc-project","version":1,"sources":["a.v"],
                                              "options":{"unknownModules":"error"}})", kBase);
    REQUIRE(explicitError.ok());
    const auto restoredError = parseProjectJson(projectToJson(explicitError.value(), kBase), kBase);
    REQUIRE(restoredError.ok());
    CHECK_FALSE(restoredError.value().options.blackBoxUnknownModules);
    // negative: other values are rejected
    auto bad = parseProjectJson(R"({"format": "opencdc-project", "version": 1, "name": "x", "sources": ["a.v"],
                                    "options": {"unknownModules": "ignore"}})", kBase);
    CHECK_FALSE(bad.ok());
}

TEST_CASE("saveProjectFile writes a loadable file; unwritable location is PRJ-WRITE", "[engine][project]") {
    test::TempDir dir;
    ProjectConfig cfg;
    cfg.name = "saved";
    cfg.sources = {dir.write("rtl/top.v", "module top; endmodule\n")};
    cfg.sourceLibraries = {""};
    const fs::path file = dir.path() / "p.ocdc.json";
    CHECK_FALSE(saveProjectFile(cfg, file).has_value());
    auto loaded = loadProjectFile(file);
    REQUIRE(loaded.ok());
    CHECK(loaded.value().name == "saved");
    CHECK(loaded.value().sources == cfg.sources);
    CHECK_FALSE(fs::exists(dir.path() / "p.ocdc.json.tmp"));

    auto err = saveProjectFile(cfg, dir.path() / "no_such_dir" / "p.ocdc.json");
    REQUIRE(err.has_value());
    CHECK(err->code == "PRJ-WRITE");
}

#if defined(__APPLE__)
TEST_CASE("macOS opens a linked project using the manifest directory", "[engine][project]") {
    test::TempDir dir;
    const auto hdl = dir.write("design/rtl/top.v", "module top; endmodule\n");
    const auto sdc = dir.write("design/clocks.sdc", "# design constraints\n");
    const auto waivers = dir.write("design/waivers.json", "[]\n");
    const auto target = dir.write("design/board.ocdc.json",
                                  R"({"format":"opencdc-project","version":1,"top":"top",
                                      "sources":["rtl/top.v"],"constraints":["clocks.sdc"],"waivers":["waivers.json"]})");
    const auto shortcut = dir.path() / "shortcuts" / "board.ocdc.json";
    const auto alias = dir.path() / "links" / "nested.ocdc.json";
    fs::create_directories(shortcut.parent_path());
    fs::create_directories(alias.parent_path());
    fs::create_symlink("../design/board.ocdc.json", shortcut);
    fs::create_symlink("../shortcuts/board.ocdc.json", alias);

    const auto loaded = loadProjectFile(alias);
    REQUIRE(loaded);
    CHECK(loaded.value().projectFile == alias);
    REQUIRE(loaded.value().manifestRevision);
    CHECK(loaded.value().manifestRevision->target == fs::canonical(target));
    CHECK(fs::equivalent(loaded.value().projectDirectory(), target.parent_path()));
    CHECK(fs::weakly_canonical(loaded.value().sources.at(0)) == fs::canonical(hdl));
    CHECK(fs::weakly_canonical(loaded.value().constraints.at(0)) == fs::canonical(sdc));
    CHECK(fs::weakly_canonical(loaded.value().waivers.at(0)) == fs::canonical(waivers));

    const auto other = dir.write("other/board.ocdc.json",
                                 R"({"format":"opencdc-project","version":1,"sources":["other.v"]})");
    auto detached = loaded.value();
    detached.projectFile = other;
    CHECK(detached.projectDirectory() == other.parent_path());
    const auto before = readSourceText(target);
    const auto otherBefore = readSourceText(other);
    const auto waiverBefore = readSourceText(waivers);
    REQUIRE(before);
    REQUIRE(otherBefore);
    REQUIRE(waiverBefore);
    fs::remove(alias);
    fs::create_symlink("../other/board.ocdc.json", alias);
    auto edit = loaded.value();
    const auto error = saveEditedProject(edit, alias);
    REQUIRE(error);
    CHECK(error->code == "PRJ-STALE");
    cdc::WaiverRecord waiver;
    waiver.id = "W-1";
    waiver.rule = "CDC-001";
    waiver.reason = "link was retargeted";
    const auto addition = addAndSaveProjectWaiver(edit, waiver, {});
    REQUIRE(addition.projectError);
    CHECK(addition.projectError->code == "PRJ-STALE");
    for (const auto& [path, original] : {std::pair{target, &*before}, std::pair{other, &*otherBefore},
                                         std::pair{waivers, &*waiverBefore}}) {
        const auto after = readSourceText(path);
        REQUIRE(after);
        CHECK(after->utf8 == original->utf8);
    }
}

TEST_CASE("macOS desktop save serializes paths for a linked destination", "[engine][project]") {
    test::TempDir dir;
    const auto hdl = dir.write("design/rtl/top.v", "module top; endmodule\n");
    const auto sdc = dir.write("design/clocks.sdc", "# design constraints\n");
    const auto target = dir.path() / "design" / "board.ocdc.json";
    const auto alias = dir.path() / "workspace" / "shortcuts" / "board.ocdc.json";
    fs::create_directories(alias.parent_path());
    fs::create_symlink("../../design/board.ocdc.json", alias);
    ProjectConfig draft;
    draft.name = "saved through a link";
    draft.sources = {hdl};
    draft.constraints = {sdc};
    SECTION("existing manifest") {
        REQUIRE_FALSE(saveProjectFile(draft, target));
    }
    SECTION("dangling link") {
        REQUIRE_FALSE(fs::exists(target));
    }

    REQUIRE_FALSE(saveEditedProject(draft, alias));
    CHECK(fs::is_symlink(alias));
    REQUIRE(draft.manifestRevision);
    CHECK(draft.manifestRevision->target == fs::canonical(target));
    const auto reopened = loadProjectFile(target);
    REQUIRE(reopened);
    CHECK(fs::weakly_canonical(reopened.value().sources.at(0)) == fs::canonical(hdl));
    CHECK(fs::weakly_canonical(reopened.value().constraints.at(0)) == fs::canonical(sdc));
    const auto linked = loadProjectFile(alias);
    REQUIRE(linked);
    CHECK(fs::weakly_canonical(linked.value().sources.at(0)) == fs::canonical(hdl));
    CHECK(fs::weakly_canonical(linked.value().constraints.at(0)) == fs::canonical(sdc));

    const auto relocated = dir.path() / "relocated";
    fs::rename(target.parent_path(), relocated);
    const auto moved = loadProjectFile(relocated / target.filename());
    REQUIRE(moved);
    CHECK(fs::weakly_canonical(moved.value().sources.at(0)) == fs::canonical(relocated / "rtl/top.v"));
    CHECK(fs::weakly_canonical(moved.value().constraints.at(0)) == fs::canonical(relocated / "clocks.sdc"));
}

TEST_CASE("macOS desktop save protects intermediate project links during waiver publication", "[engine][project]") {
    test::TempDir dir;
    const auto target = dir.write("design/board.ocdc.json",
                                  R"({"format":"opencdc-project","version":1,"name":"original","sources":["top.v"]})");
    const auto intermediate = dir.path() / "shortcuts" / "board.ocdc.json";
    const auto local = intermediate.parent_path() / "local.ocdc.json";
    const auto outer = dir.path() / "entry" / "board.ocdc.json";
    fs::create_directories(intermediate.parent_path());
    fs::create_directories(outer.parent_path());
    fs::create_symlink("../design/board.ocdc.json", intermediate);
    fs::create_symlink(intermediate.filename(), local);
    fs::create_symlink("../shortcuts/local.ocdc.json", outer);
    auto loaded = loadProjectFile(outer);
    REQUIRE(loaded);
    auto& edit = loaded.value();
    const auto revision = edit.manifestRevision;
    REQUIRE(revision);
    edit.name = "new name";

    SECTION("an unfinished attachment on an intermediate link blocks saving") {
        const auto journal =
            opencdc::detail::journalPath(fs::canonical(intermediate.parent_path()) / intermediate.filename());
        const auto record = dir.write(fs::relative(journal, dir.path()).string(), "invalid recovery journal\n");
        const auto error = saveEditedProject(edit, outer);
        REQUIRE(error);
        CHECK(error->code == "PRJ-RECOVER");
        CHECK(fs::equivalent(fs::path(error->location.file).parent_path(), intermediate.parent_path()));
        const auto retained = readSourceText(record);
        REQUIRE(retained);
        CHECK(retained->utf8 == "invalid recovery journal\n");
        fs::remove(record);
    }
    SECTION("a writer in an intermediate directory blocks saving") {
        const DirectoryLock writer(intermediate.parent_path());
        REQUIRE_FALSE(writer.error());
        const auto error = saveEditedProject(edit, outer);
        REQUIRE(error);
        CHECK(error->code == "PRJ-WRITE");
    }

    CHECK(edit.manifestRevision == revision);
    const auto unchanged = readSourceText(target);
    REQUIRE(unchanged);
    CHECK(unchanged->utf8 == revision->contents);
    REQUIRE_FALSE(saveEditedProject(edit, outer));
    CHECK(fs::is_symlink(outer));
    CHECK(fs::is_symlink(local));
    CHECK(fs::is_symlink(intermediate));
    const auto reopened = loadProjectFile(outer);
    REQUIRE(reopened);
    CHECK(reopened.value().name == edit.name);
}

TEST_CASE("Desktop project save protects an HDL source and its aliases", "[engine][project]") {
    test::TempDir dir;
    constexpr std::string_view verilog = "module top; endmodule\n";
    const auto source = dir.write("top.v", std::string(verilog));
    fs::path destination;
    SECTION("direct path") {
        destination = source;
    }
    SECTION("symbolic link") {
        destination = dir.path() / "project.ocdc.json";
        fs::create_symlink(source.filename(), destination);
    }
    SECTION("hard link") {
        destination = dir.path() / "project.ocdc.json";
        fs::create_hard_link(source, destination);
    }
    ProjectConfig cfg;
    cfg.name = "check save protection";
    cfg.sources = {source};

    const auto error = saveEditedProject(cfg, destination);
    CHECK(error.has_value());
    if (error) {
        CHECK(error->code == "PRJ-WRITE");
        CHECK(error->message.find("would overwrite project input") != std::string::npos);
    }
    const auto after = readSourceText(source);
    REQUIRE(after);
    CHECK(after->utf8 == verilog);
    CHECK(fs::equivalent(source, destination));
    CHECK_FALSE(cfg.manifestRevision);
}

TEST_CASE("Desktop project save protects removed and implicitly read inputs", "[engine][project]") {
    test::TempDir dir;
    const auto source = dir.write("top.v", "`include \"local.vh\"\nmodule top; endmodule\n");
    const auto header = dir.write("local.vh", "// included source\n");
    const auto sdc = dir.write("timing.sdc", "# project constraints\n");
    ProjectConfig active;
    active.top = "top";
    active.sources = {source};
    active.constraints = {sdc};
    NullProgressSink progress;
    const auto analysis = AnalysisSession{}.run(active, progress, CancellationToken{});
    REQUIRE(analysis->frontendInputs.contains(fs::canonical(header)));

    ProjectConfig draft;
    draft.sources = {dir.write("replacement.v", "module alternate; endmodule\n")};
    const auto headerAlias = dir.path() / "included-input.ocdc.json";
    fs::create_symlink(header.filename(), headerAlias);
    for (const auto& [target, input] : {std::pair{source, source}, std::pair{sdc, sdc}, std::pair{headerAlias, header}}) {
        const auto before = readSourceText(input);
        REQUIRE(before);
        const auto* snapshot = input == header ? analysis.get() : nullptr;
        const auto error = saveEditedProject(draft, target, &active, snapshot);
        REQUIRE(error);
        CHECK(error->message.find("would overwrite project input") != std::string::npos);
        CHECK_FALSE(draft.manifestRevision);
        const auto after = readSourceText(input);
        REQUIRE(after);
        CHECK(after->utf8 == before->utf8);
    }

    const auto saved = dir.path() / "copy.ocdc.json";
    REQUIRE_FALSE(saveEditedProject(draft, saved, &active, analysis.get()));
    const auto reopened = loadProjectFile(saved);
    REQUIRE(reopened);
    CHECK(reopened.value().sources == draft.sources);
    CHECK(fs::is_symlink(headerAlias));
}
#endif

TEST_CASE("Project option waiverExpiryWarningDays: default, round trip, range", "[project]") {
    auto d = engine::parseProjectJson(R"({"format": "opencdc-project", "version": 1, "name": "x", "sources": ["a.v"]})", "/p");
    REQUIRE(d);
    CHECK(d.value().options.waiverExpiryWarningDays == 30);
    auto r = engine::parseProjectJson(R"({"format": "opencdc-project", "version": 1, "name": "x", "sources": ["a.v"],
        "options": {"waiverExpiryWarningDays": 0}})", "/p");
    REQUIRE(r);
    CHECK(r.value().options.waiverExpiryWarningDays == 0);
    auto back = engine::parseProjectJson(engine::projectToJson(r.value(), "/p"), "/p");
    REQUIRE(back);
    CHECK(back.value().options.waiverExpiryWarningDays == 0);
    // the default is not written
    CHECK(engine::projectToJson(d.value(), "/p").find("waiverExpiryWarningDays") == std::string::npos);
    // negative: out of range, not an integer
    CHECK(!engine::parseProjectJson(R"({"format": "opencdc-project", "version": 1, "name": "x", "sources": ["a.v"],
        "options": {"waiverExpiryWarningDays": 5000}})", "/p"));
    CHECK(!engine::parseProjectJson(R"({"format": "opencdc-project", "version": 1, "name": "x", "sources": ["a.v"],
        "options": {"waiverExpiryWarningDays": "soon"}})", "/p"));
}

TEST_CASE("Project JSON rejects unknown fields before expanding file lists", "[engine][project][schema]") {
    const std::pair<const char*, const char*> cases[] = {
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"paramters":{"UNSAFE":1}})", "paramters"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"Parameters":{}})", "Parameters"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"":null})", ""},
        {R"({"format":"opencdc-project","version":1,"sources":[{"file":"a.v","libary":"design"}]})", "sources[0].libary"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v",{"file":"b.v","extra":1}]})", "sources[1].extra"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"constraints":[{"file":"x.sdc","reff":"sub"}]})", "constraints[0].reff"},
        {R"({"format":"opencdc-project","version":1,"sources":["a.v"],"constraints":["x.sdc",{"file":"y.sdc","extra":false}]})", "constraints[1].extra"}
    };
    for (const auto& [text, field] : cases) {
        INFO(field);
        const auto result = parseProjectJson(text, kBase);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == "PRJ-SCHEMA");
        CHECK(result.error().message == "unknown project field '" + std::string(field) + "'");
        CHECK(result.error().location.line == 1);
        CHECK(result.error().location.column > 0);
    }
    int reads = 0;
    const ProjectInputReader reader{[&](const fs::path&) -> Result<std::string> {
        ++reads;
        return Diagnostic{"TEST-READ", Severity::Error, "must not read an invalid configuration", {}, {}};
    }};
    const auto invalid = parseProjectJson(R"({"format":"opencdc-project","version":1,
        "sources":["waiting.f"],"paramters":{"UNSAFE":1}})", kBase, &reader);
    REQUIRE_FALSE(invalid.ok());
    CHECK(invalid.error().code == "PRJ-SCHEMA");
    CHECK(reads == 0);
    for (const char* text : {
        R"({"format":"opencdc-project","version":1,"sources":["waiting.f",{"file":"a.v","libary":"x"}]})",
        R"({"format":"opencdc-project","version":1,"sources":["waiting.f",{}]})",
        R"({"format":"opencdc-project","version":1,"sources":["waiting.f"],"constraints":[{"file":"x.sdc","reff":"sub"}]})",
        R"({"format":"opencdc-project","version":1,"sources":["waiting.f"],"options":{"minSyncStages":99}})",
        R"({"format":"opencdc-project","version":1,"sources":["waiting.f"],"parameters":{"UNSAFE":[]}})",
        R"({"format":"opencdc-project","version":1,"sources":["waiting.f"],"includeDirs":false})"}) {
        INFO(text);
        const auto result = parseProjectJson(text, kBase, &reader);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == "PRJ-SCHEMA");
        CHECK(reads == 0);
    }
}

TEST_CASE("Project JSON unknown field diagnostics retain the manifest and line", "[engine][project][schema]") {
    test::TempDir directory;
    const auto file = directory.write("unknown.ocdc", R"({
  "format":"opencdc-project",
  "version":1,
  "sources":["a.v"],
  "paramters":{"UNSAFE":1}
})");
    const auto result = loadProjectFile(file);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == "PRJ-SCHEMA");
    CHECK(fs::path(result.error().location.file) == fs::absolute(file));
    CHECK(result.error().location.line == 5);
    CHECK(result.error().location.column > 0);
    const auto valid = parseProjectJson(R"({"format":"opencdc-project","version":1,"name":"all-fields",
      "top":"top","language":"systemverilog-2017","verilogFilesSystemVerilog":true,
      "constraintDialect":"auto","sources":[{"file":"a.vhd","library":"design"}],
      "includeDirs":["inc"],"constraints":[{"file":"clocks.sdc","ref":"sub"}],
      "defines":{"A":1},"parameters":{"UNSAFE":1},"options":{"minSyncStages":2},
      "waivers":["waiver.json"],"tclSourceDirs":["syn"],"vivadoIpClockConfigs":["ip.tcl"],
      "vivadoClockReports":["clocks.rpt"],"ipRepositories":["ip"]})", kBase);
    REQUIRE(valid.ok());
    CHECK(valid.value().sourceLibraries == std::vector<std::string>{"design"});
    CHECK(valid.value().constraintScopes == std::vector<std::string>{"sub"});
    const auto roundTrip = parseProjectJson(projectToJson(valid.value(), kBase), kBase);
    REQUIRE(roundTrip.ok());
    CHECK(roundTrip.value().parameters == valid.value().parameters);
}

TEST_CASE("Project paths reject embedded NUL before dependency expansion", "[engine][project][paths]") {
    for (const std::string field : {"sources", "constraints", "includeDirs", "waivers", "tclSourceDirs",
                                    "vivadoIpClockConfigs", "vivadoClockReports", "ipRepositories"}) {
        INFO(field);
        const auto text = std::string(R"({"format":"opencdc-project","version":1,)") +
            (field == "sources" ? "" : R"("sources":["waiting.f"],)") +
            "\"" + field + R"(":["prefix\u0000ignored"]})";
        int reads = 0;
        const ProjectInputReader reader{[&](const fs::path&) -> Result<std::string> {
            ++reads;
            return std::string{};
        }};
        const auto result = parseProjectJson(text, kBase, &reader);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == "PRJ-SCHEMA");
        CHECK(result.error().message.find(field + "[0]") != std::string::npos);
        CHECK(result.error().message.find("NUL") != std::string::npos);
        CHECK(result.error().location.line == 1);
        CHECK(reads == 0);
    }
    for (const auto text : {
        R"({"format":"opencdc-project","version":1,"sources":[{"file":"a\u0000.v","library":"work"}]})",
        R"({"format":"opencdc-project","version":1,"sources":["a.v"],"constraints":[{"file":"c\u0000.sdc","ref":"sub"}]})"}) {
        const auto result = parseProjectJson(text, kBase);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == "PRJ-SCHEMA");
        CHECK(result.error().message.find("[0].file") != std::string::npos);
    }
    const auto valid = parseProjectJson(R"({"format":"opencdc-project","version":1,
      "sources":["literal\\u0000.v","中文 路径/a.v"],"defines":{"TEXT":"A\u0000B"},
      "parameters":{"TEXT":"A\u0000B"}})", kBase);
    REQUIRE(valid.ok());
    CHECK(valid.value().sources[0] == kBase / fromUtf8("literal\\u0000.v"));
    CHECK(valid.value().defines[0].value->size() == 3);
    CHECK(valid.value().parameters[0].second.size() == 3);
}
