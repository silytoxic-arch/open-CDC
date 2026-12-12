#include "core/PathUtil.h"
#include "core/Progress.h"
#include "engine/FileList.h"
#include "engine/ProjectConfig.h"

#include "../TestUtil.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace opencdc;
using namespace opencdc::engine;
namespace fs = std::filesystem;

namespace {

bool hasSource(const std::vector<fs::path>& sources, const fs::path& p) {
    return std::ranges::find(sources, p.lexically_normal()) != sources.end();
}

const Diagnostic* findNote(const ProjectConfig& cfg, std::string_view code) {
    for (const auto& d : cfg.importNotes)
        if (d.code == code)
            return &d;
    return nullptr;
}

} // namespace

TEST_CASE("isFileList recognizes .f lists only", "[engine][filelist]") {
    CHECK(isFileList("rtl/lib.f"));
    CHECK(isFileList("rtl/LIB.F"));
    CHECK_FALSE(isFileList("rtl/lib.v"));
    CHECK_FALSE(isFileList("rtl/lib.fl"));
    CHECK_FALSE(isFileList("rtl/f"));
}

TEST_CASE("readFileList reads sources, nested lists, include dirs and defines", "[engine][filelist]") {
    test::TempDir dir;
    dir.write("lib/sync/sync.f", "sync_reset.sv\nsync_signal.sv\n");
    dir.write("lib/mac/mac.f", "// MAC with its libraries\n"
                               "mac.sv  mac_rx.sv   # two on one line\n"
                               "../sync/sync.f\n"
                               "-f ../sync/sync.f\n"
                               "+incdir+inc+../common\n"
                               "+define+WIDTH=8+FAST\n"
                               "-v cells.v\n"
                               "-y \"vendor cells\" +libext+.sv+.v\n"
                               "+vendor-option\n");
    std::set<fs::path> seen;
    const auto r = readFileList(dir.path() / "lib/mac/mac.f", seen);
    CHECK(r.error.empty());
    // relative to the directory of the list that names them; the nested list read once
    REQUIRE(r.sources.size() == 4);
    CHECK(r.sources[0] == (dir.path() / "lib/mac/mac.sv").lexically_normal());
    CHECK(r.sources[1] == (dir.path() / "lib/mac/mac_rx.sv").lexically_normal());
    CHECK(r.sources[2] == (dir.path() / "lib/sync/sync_reset.sv").lexically_normal());
    CHECK(r.sources[3] == (dir.path() / "lib/sync/sync_signal.sv").lexically_normal());
    REQUIRE(r.includeDirs.size() == 2);
    CHECK(r.includeDirs[0] == (dir.path() / "lib/mac/inc").lexically_normal());
    CHECK(r.includeDirs[1] == (dir.path() / "lib/common").lexically_normal());
    REQUIRE(r.defines.size() == 2);
    CHECK(r.defines[0].name == "WIDTH");
    CHECK(r.defines[0].value == std::optional<std::string>("8"));
    CHECK(r.defines[1].name == "FAST");
    CHECK_FALSE(r.defines[1].value.has_value());
    CHECK(r.verilogLibraryFiles == std::vector{dir.path() / "lib/mac/cells.v"});
    REQUIRE(r.ignored.size() == 1);
    CHECK(r.verilogLibrarySearch.directories == std::vector{dir.path() / "lib/mac/vendor cells"});
    CHECK(r.verilogLibrarySearch.extensions == std::vector<std::string>{".sv", ".v"});
    CHECK(r.ignored[0].text == "+vendor-option");
    CHECK(r.ignored[0].location == SourceLocation{toUtf8(dir.path() / "lib/mac/mac.f"), 9, 1});
}

TEST_CASE("readFileList skips files already seen and survives a cycle", "[engine][filelist]") {
    test::TempDir dir;
    dir.write("a.f", "x.sv\nb.f\n");
    dir.write("b.f", "y.sv\na.f\nx.sv\n");
    std::set<fs::path> seen;
    const auto r = readFileList(dir.path() / "a.f", seen);
    CHECK(r.error.empty());
    REQUIRE(r.sources.size() == 2);
    CHECK(r.sources[0].filename() == "x.sv");
    CHECK(r.sources[1].filename() == "y.sv");
    // a second list naming the same files adds nothing
    const auto again = readFileList(dir.path() / "b.f", seen);
    CHECK(again.sources.empty());
}

TEST_CASE("Deep file lists keep compilation order and report missing leaves", "[engine][filelist][project]") {
    test::TempDir dir;
    const auto root = dir.write("root.f", "first.v +define+ORDER=1 -f list-1.f last.v +define+ORDER=3\n");
    for (int level = 1; level < 96; ++level)
        dir.write("list-" + std::to_string(level) + ".f", "-f list-" + std::to_string(level + 1) + ".f\n");
    const auto manifest = dir.write("deep.ocdc", R"({"format":"opencdc-project","version":1,"sources":["root.f"]})");
    std::set<fs::path> seen;
    const auto failed = readFileList(root, seen);
    CHECK(failed.error.find("list-96.f") != std::string::npos);
    CHECK(seen.empty());
    const auto failedProject = loadProjectFile(manifest);
    REQUIRE_FALSE(failedProject);
    CHECK(failedProject.error().code == "PRJ-FILELIST");
    const auto leaf = dir.write("list-96.f", "+define+ORDER=2 middle.sv -f root.f\n");
    CHECK(fromUtf8(failed.errorLocation.file) == leaf);

    const auto complete = readFileList(root, seen);
    REQUIRE(complete.error.empty());
    const std::vector<fs::path> expected{dir.path() / "first.v", dir.path() / "middle.sv", dir.path() / "last.v"};
    CHECK(complete.sources == expected);
    std::set<fs::path> distinctLists;
    for (const auto& list : complete.lists)
        distinctLists.insert(fs::canonical(list));
    CHECK(distinctLists.size() == 97);
    CHECK(distinctLists.contains(fs::canonical(leaf)));
    REQUIRE(complete.defines.size() == 3);
    CHECK(complete.defines[0].value == "1");
    CHECK(complete.defines[1].value == "2");
    CHECK(complete.defines[2].value == "3");
    const auto project = loadProjectFile(manifest);
    REQUIRE(project);
    CHECK(project.value().sources == expected);
    CHECK(project.value().language == frontend::LanguageStd::SystemVerilog2017);
    CHECK(project.value().configurationInputs == complete.lists);
}

TEST_CASE("File list tokenization handles quoted paths, escapes and macro values", "[engine][filelist]") {
    test::TempDir dir;
    const auto root = dir.write("root.f", R"LIST(// wrapper list
-f "board rev B/rtl list.f"
unquoted\ path.v "quoted \"board\"/extra.sv" # both on one line
)LIST");
    dir.write("board rev B/rtl list.f", R"LIST("origins #1/first file.v" plain.sv // "ignored comment
+incdir+"include #a+b"+other\ directory
+define+LABEL="left+right // # still the macro"+MASK=8'hff+EMPTY=
+vendor+"unmodeled library"
)LIST");
    std::set<fs::path> seen;
    const auto result = readFileList(root, seen);
    REQUIRE(result.error.empty());
    CHECK(result.sources == std::vector{dir.path() / "board rev B/origins #1/first file.v",
                                         dir.path() / "board rev B/plain.sv", dir.path() / "unquoted path.v",
                                         dir.path() / "quoted \"board\"/extra.sv"});
    CHECK(result.includeDirs == std::vector{dir.path() / "board rev B/include #a+b",
                                             dir.path() / "board rev B/other directory"});
    REQUIRE(result.defines.size() == 3);
    CHECK(result.defines[0].name == "LABEL");
    CHECK(result.defines[0].value == R"("left+right // # still the macro")");
    CHECK(result.defines[1].value == "8'hff");
    CHECK(result.defines[2].value == "");
    REQUIRE(result.ignored.size() == 1);
    CHECK(result.ignored[0].text == "+vendor+\"unmodeled library\"");
    CHECK(result.ignored[0].location == SourceLocation{toUtf8(dir.path() / "board rev B/rtl list.f"), 4, 1});
}

TEST_CASE("Malformed nested file list entries identify the original file and line", "[engine][filelist][project]") {
    test::TempDir dir;
    dir.write("root.f", "prior.sv\n-F \"nested lists/inner.f\"\n");
    const auto manifest = dir.write("test.ocdc", R"({"format":"opencdc-project","version":1,"sources":["root.f"]})");
    for (const auto bad : {"\"unterminated.v", "-f", "-F \"\"", "-v", "-v \"\"", "\"\"",
                           "+incdir+", "+incdir+++", "+incdir+\"\"", "+define+", "+define+++", "+define+=1",
                           "+define+\"\"", "+define+\"\"=1", "-I", "-I \"\"", "-D", "-D \"\"", "-D=1"}) {
        CAPTURE(bad);
        const auto nested = dir.write("nested lists/inner.f", std::string("// comment\n") + bad + '\n');
        const auto project = loadProjectFile(manifest);
        REQUIRE_FALSE(project);
        CHECK(project.error().code == "PRJ-FILELIST");
        CHECK(fromUtf8(project.error().location.file) == nested);
        CHECK(project.error().location.line == 2);
        std::set<fs::path> seen;
        const auto result = readFileList(dir.path() / "root.f", seen);
        CHECK_FALSE(result.error.empty());
        CHECK(seen.empty());
    }
}

TEST_CASE("A direct source takes precedence over duplicate Verilog library entries", "[engine][filelist][project]") {
    test::TempDir dir;
    dir.write("root.f", "-v \"cell source.sv\" -v auxiliary.v -f nested.f\n");
    dir.write("nested.f", "-v auxiliary.v \"cell source.sv\"\n");
    const auto manifest = dir.write("library.ocdc", R"({"format":"opencdc-project","version":1,"sources":["root.f"]})");
    const auto result = loadProjectFile(manifest);
    REQUIRE(result);
    CHECK(result.value().sources == std::vector{dir.path() / "cell source.sv"});
    CHECK(result.value().verilogLibraryFiles == std::vector{dir.path() / "auxiliary.v"});
    const auto copy = dir.path() / "saved.ocdc";
    REQUIRE_FALSE(saveProjectFile(result.value(), copy));
    const auto reloaded = loadProjectFile(copy);
    REQUIRE(reloaded);
    CHECK(reloaded.value().verilogLibraryFiles == result.value().verilogLibraryFiles);
}

TEST_CASE("readFileList reports a list that cannot be read", "[engine][filelist]") {
    test::TempDir dir;
    std::set<fs::path> seen;
    CHECK_FALSE(readFileList(dir.path() / "missing.f", seen).error.empty());
    // a nested list that is missing is an error too, not an empty list
    dir.write("top.f", "a.sv\n-f gone.f\n");
    const auto r = readFileList(dir.path() / "top.f", seen);
    CHECK(r.error.find("gone.f") != std::string::npos);
    CHECK(seen.empty());
    dir.write("gone.f", "b.sv\n");
    const auto retried = readFileList(dir.path() / "top.f", seen);
    CHECK(retried.error.empty());
    CHECK(retried.sources == std::vector{dir.path() / "a.sv", dir.path() / "b.sv"});
}

TEST_CASE("A project source ending in .f is expanded", "[engine][filelist][project]") {
    test::TempDir dir;
    dir.write("lib/lib.f", "common.sv\nfifo.sv\n+incdir+include\n+define+SYNTH\n+vendor\n");
    const auto file = dir.write("p.ocdc.json", R"({"format":"opencdc-project","version":1,"top":"top",
        "sources":["rtl/top.sv","lib/lib.f","lib/common.sv"]})");
    auto r = loadProjectFile(file);
    REQUIRE(r.ok());
    const auto& cfg = r.value();
    // a file named directly and by a list is read once, where it is first named
    REQUIRE(cfg.sources.size() == 3);
    CHECK(cfg.sources[0] == (dir.path() / "rtl/top.sv").lexically_normal());
    CHECK(cfg.sources[1] == (dir.path() / "lib/common.sv").lexically_normal());
    CHECK(cfg.sources[2] == (dir.path() / "lib/fifo.sv").lexically_normal());
    CHECK(cfg.sourceLibraries.size() == cfg.sources.size());
    CHECK(std::ranges::find(cfg.includeDirs, (dir.path() / "lib/include").lexically_normal()) != cfg.includeDirs.end());
    CHECK(std::ranges::find(cfg.defines, "SYNTH", &frontend::MacroDefine::name) != cfg.defines.end());
    const auto* note = findNote(cfg, "PRJ-FILELIST");
    REQUIRE(note != nullptr);
    CHECK(note->severity == Severity::Info);
    CHECK(note->message.find("2 source(s) read from 1 file list(s)") != std::string::npos);
    CHECK(note->message.find("1 option(s) not read") != std::string::npos);
    REQUIRE(note->notes.size() == 1);
    CHECK(note->notes[0] == "lib.f:5: +vendor");
    const auto* ignoredOption = findNote(cfg, kIgnoredFileListOptionCode);
    REQUIRE(ignoredOption);
    CHECK(ignoredOption->location == SourceLocation{toUtf8(dir.path() / "lib/lib.f"), 5, 1});
    CHECK(ignoredOption->message.ends_with("+vendor"));
}

TEST_CASE("Library search settings survive nested lists and a project round trip", "[engine][filelist][project]") {
    test::TempDir dir;
    dir.write("vendor/library.f", "-y \"cells a\" +libext+.sv+.v\n");
    dir.write("rtl.f", "top.v -f vendor/library.f -y cells +libext+.cell+.v\n");
    const auto project = dir.write("project.ocdc.json", R"({"format":"opencdc-project","version":1,
        "sources":["rtl.f"]})");
    auto parsed = loadProjectFile(project);
    REQUIRE(parsed.ok());
    const auto& config = parsed.value();
    using frontend::LanguageStd;
    CHECK(config.effectiveLanguage() == LanguageStd::SystemVerilog2017);
    CHECK(config.verilogLibrarySearch.directories ==
          std::vector{dir.path() / "vendor/cells a", dir.path() / "cells"});
    CHECK(config.verilogLibrarySearch.extensions == std::vector<std::string>{".sv", ".v", ".cell"});
    const auto reloaded = parseProjectJson(projectToJson(config, dir.path()), dir.path());
    REQUIRE(reloaded.ok());
    CHECK(reloaded.value().verilogLibrarySearch == config.verilogLibrarySearch);
    CHECK(reloaded.value().toFrontendInput().verilogLibrarySearch == config.verilogLibrarySearch);
}

TEST_CASE("Malformed library search entries report their file list location", "[engine][filelist]") {
    test::TempDir dir;
    for (const auto text : {"-y", "-y +other", "-y \"\"", "+libext+", "+libext+.bad/path"}) {
        const auto file = dir.write("bad.f", "top.v\n" + std::string(text) + "\n");
        std::set<fs::path> seen;
        const auto result = readFileList(file, seen);
        CAPTURE(text);
        CHECK_FALSE(result.error.empty());
        CHECK(result.errorLocation == SourceLocation{toUtf8(file), 2, 1});
        CHECK(seen.empty());
    }
}

TEST_CASE("A project without file lists is unchanged; a missing list is PRJ-FILELIST", "[engine][filelist][project]") {
    test::TempDir dir;
    // without a list, a file named twice stays (and no note is added)
    const auto plain = dir.write("plain.ocdc.json", R"({"format":"opencdc-project","version":1,
        "sources":["a.sv","a.sv"]})");
    auto p = loadProjectFile(plain);
    REQUIRE(p.ok());
    CHECK(p.value().sources.size() == 2);
    CHECK(findNote(p.value(), "PRJ-FILELIST") == nullptr);
    CHECK(hasSource(p.value().sources, dir.path() / "a.sv"));

    const auto bad = dir.write("bad.ocdc.json", R"({"format":"opencdc-project","version":1,
        "sources":["a.sv","lists/none.f"]})");
    auto b = loadProjectFile(bad);
    REQUIRE_FALSE(b.ok());
    CHECK(b.error().code == "PRJ-FILELIST");
    CHECK(b.error().message.find("none.f") != std::string::npos);
}

TEST_CASE("File list deduplication keeps source paths and libraries when compacting", "[engine][filelist][project]") {
    test::TempDir dir;
    dir.write("rtl.f", "shared.sv\n");
    const auto file = dir.write("p.ocdc.json", R"({"format":"opencdc-project","version":1,
        "sources":[{"file":"first.vhd","library":"first_lib"},"rtl.f","shared.sv",
                   {"file":"last.vhd","library":"last_lib"}]})");
    const auto result = loadProjectFile(file);
    REQUIRE(result.ok());
    const auto& cfg = result.value();
    REQUIRE(cfg.sources.size() == 3);
    REQUIRE(cfg.sourceLibraries.size() == 3);
    // The first entries stay in place; the last moves over the duplicate.
    CHECK(cfg.sources[0] == dir.path() / "first.vhd");
    CHECK(cfg.sourceLibraries[0] == "first_lib");
    CHECK(cfg.sources[1] == dir.path() / "shared.sv");
    CHECK(cfg.sourceLibraries[1].empty());
    CHECK(cfg.sources[2] == dir.path() / "last.vhd");
    CHECK(cfg.sourceLibraries[2] == "last_lib");
}

TEST_CASE("Saving a project retains file-list declarations and only explicit compile options", "[engine][filelist][project]") {
    test::TempDir dir;
    dir.write("lists/top.f", "-f nested.f\n");
    dir.write("lists/nested.f", "old.sv\n+incdir+old_inc\n+define+WIDTH=8+OLD\n");
    const auto manifest = dir.write("original.ocdc", R"({"format":"opencdc-project","version":1,
        "sources":[{"file":"base.vhd","library":"board"},"lists/top.f"],
        "includeDirs":["project_inc"],"defines":{"WIDTH":"4"}})");
    const auto original = loadProjectFile(manifest);
    REQUIRE(original);
    REQUIRE(original.value().fileListInputs);
    REQUIRE(original.value().defines.size() == 3);
    const auto otherDir = dir.path() / "exports";
    fs::create_directory(otherDir);
    const auto copy = otherDir / "saved.ocdc";
    REQUIRE_FALSE(saveProjectFile(original.value(), copy));

    dir.write("lists/nested.f", "new.sv\n+incdir+new_inc\n+define+WIDTH=12\n");
    const auto reopened = loadProjectFile(copy);
    REQUIRE(reopened);
    const auto& cfg = reopened.value();
    CHECK(cfg.sources == std::vector{dir.path() / "base.vhd", dir.path() / "lists/new.sv"});
    CHECK(cfg.sourceLibraries == std::vector<std::string>{"board", ""});
    CHECK(cfg.includeDirs == std::vector{dir.path() / "project_inc", dir.path() / "lists/new_inc"});
    REQUIRE(cfg.defines.size() == 2);
    CHECK(cfg.defines[0].name == "WIDTH");
    CHECK(cfg.defines[0].value == "4");
    CHECK(cfg.defines[1].name == "WIDTH");
    CHECK(cfg.defines[1].value == "12");
    REQUIRE(cfg.fileListInputs);
    CHECK(cfg.fileListInputs->sources[1].file == dir.path() / "lists/top.f");
}

#if defined(__APPLE__)
TEST_CASE("Desktop saves validate new nested file lists before writing the project", "[engine][filelist][project]") {
    test::TempDir dir;
    const auto list = dir.write("root.f", "-f child.f\n");
    ProjectConfig draft;
    draft.sources = {list};
    const auto save = dir.path() / "created.ocdc";
    const auto missing = saveEditedProject(draft, save);
    REQUIRE(missing);
    CHECK(missing->code == "PRJ-FILELIST");
    CHECK_FALSE(fs::exists(save));
    CHECK_FALSE(draft.manifestRevision);

    const auto child = dir.write("child.f", "top.v\n");
    const auto rtl = dir.write("top.v", "module top; endmodule\n");
    for (const auto& input : {child, rtl}) {
        const auto blocked = saveEditedProject(draft, input);
        REQUIRE(blocked);
        CHECK(blocked->message.find("would overwrite project input") != std::string::npos);
    }
    REQUIRE_FALSE(saveEditedProject(draft, save));
    CHECK(draft.sources == std::vector{rtl});
    CHECK(findNote(draft, "PRJ-FILELIST") != nullptr);
    REQUIRE(draft.fileListInputs);
    CHECK(draft.fileListInputs->sources.front().file == list);
    CHECK(draft.fileListInputs->sources.front().fileList);
}
#endif

TEST_CASE("Saving keeps automatic and explicit language selection for changing file lists", "[engine][filelist][project]") {
    test::TempDir dir;
    dir.write("root.f", "-f inner.f\n");
    dir.write("inner.f", "first.v\n");
    const auto automatic = dir.write("automatic.ocdc", R"({"format":"opencdc-project","version":1,
        "sources":["root.f"]})");
    const auto explicitStandard = dir.write("explicit.ocdc", R"({"format":"opencdc-project","version":1,
        "language":"verilog-2005","sources":["root.f"]})");
    const auto inferred = loadProjectFile(automatic);
    const auto specified = loadProjectFile(explicitStandard);
    REQUIRE(inferred);
    REQUIRE(specified);
    CHECK(inferred.value().language == frontend::LanguageStd::Verilog2001);
    CHECK(inferred.value().automaticLanguage);
    CHECK_FALSE(specified.value().automaticLanguage);
    const auto savedAutomatic = dir.path() / "saved-automatic.ocdc";
    const auto savedExplicit = dir.path() / "saved-explicit.ocdc";
    REQUIRE_FALSE(saveProjectFile(inferred.value(), savedAutomatic));
    REQUIRE_FALSE(saveProjectFile(specified.value(), savedExplicit));

    dir.write("inner.f", "next.SV\n");
    const auto switched = loadProjectFile(savedAutomatic);
    const auto fixed = loadProjectFile(savedExplicit);
    REQUIRE(switched);
    REQUIRE(fixed);
    CHECK(switched.value().language == frontend::LanguageStd::SystemVerilog2017);
    CHECK(switched.value().toFrontendInput().language == frontend::LanguageStd::SystemVerilog2017);
    CHECK(fixed.value().language == frontend::LanguageStd::Verilog2005);
    CHECK(fixed.value().toFrontendInput().language == frontend::LanguageStd::Verilog2005);
    REQUIRE_FALSE(saveProjectFile(switched.value(), savedAutomatic));
    dir.write("inner.f", "first.v\n");
    const auto backToVerilog = loadProjectFile(savedAutomatic);
    REQUIRE(backToVerilog);
    CHECK(backToVerilog.value().language == frontend::LanguageStd::Verilog2001);
}

TEST_CASE("Project input reader follows nested lists and preserves the last unterminated line", "[engine][filelist]") {
    test::TempDir dir;
    const auto project = dir.write("demo.ocdc", "{}");
    std::vector<std::string> opened;
    bool denied = false;
    const ProjectInputReader reader{[&](const fs::path& file) -> Result<std::string> {
        const auto name = file.filename().string();
        opened.push_back(name);
        if (name == "demo.ocdc")
            return std::string(R"({"format":"opencdc-project","version":1,"sources":["outer.f"]})");
        if (name == "outer.f")
            return std::string("-f inner.f");
        if (name == "inner.f" && !denied)
            return std::string("first.sv\r\nlast.sv");
        return Diagnostic{"PRJ-OPEN", Severity::Error, "access denied by test reader", {}, {}};
    }};
    const auto loaded = loadProjectFile(project, {}, {}, nullptr, &reader);
    REQUIRE(loaded);
    CHECK(opened == std::vector<std::string>{"demo.ocdc", "outer.f", "inner.f"});
    REQUIRE(loaded.value().sources.size() == 2);
    CHECK(loaded.value().sources[0].filename() == "first.sv");
    CHECK(loaded.value().sources[1].filename() == "last.sv");
    denied = true;
    const auto failed = loadProjectFile(project, {}, {}, nullptr, &reader);
    REQUIRE_FALSE(failed);
    CHECK(failed.error().code == "PRJ-FILELIST");
    CHECK(failed.error().location.file.ends_with("inner.f"));
    CHECK(failed.error().message == "access denied by test reader");
}

TEST_CASE("Project parsing cancels inside buffered JSON and file list tokens", "[engine][filelist]") {
    test::TempDir dir;
    std::string contents;
    SECTION("many source lines") {
        for (int i = 0; i < 200; ++i)
            contents += "source" + std::to_string(i) + ".sv\n";
    }
    SECTION("one long define line") {
        contents = "+define+PAYLOAD=\"" + std::string(1024 * 1024, 'x') + "\"";
    }
    SECTION("escaped quotes in one long define") {
        contents = "+define+PAYLOAD=\"";
        for (int i = 0; i < 100000; ++i)
            contents += "\\\"";
        contents += "\"";
    }
    SECTION("many tokens on one line") {
        for (int i = 0; i < 200; ++i)
            contents += "+define+MODE" + std::to_string(i) + "=1 ";
    }
    int checks = 0;
    const ProjectInputReader reader{
        [&](const fs::path&) -> Result<std::string> { return contents; },
        [&] { if (++checks == 24) throw OperationCancelled{}; }
    };
    const auto prior = dir.path() / "prior.sv";
    std::set<fs::path> seen{prior};
    CHECK_THROWS_AS(readFileList(dir.path() / "large.f", seen, &reader), OperationCancelled);
    CHECK(seen == std::set<fs::path>{prior});
    CHECK(checks == 24);
    auto retry = reader;
    retry.checkCancellation = {};
    const auto loaded = readFileList(dir.path() / "large.f", seen, &retry);
    CHECK(loaded.error.empty());
    CHECK(loaded.sources.size() + loaded.defines.size() == (contents.starts_with("+define+PAYLOAD") ? 1 : 200));

    checks = 0;
    std::string json = R"({"format":"opencdc-project","version":1,"sources":[)";
    for (int i = 0; i < 100; ++i)
        json += (i ? ",\"source" : "\"source") + std::to_string(i) + ".sv\"";
    json += "]}";
    CHECK_THROWS_AS(parseProjectJson(json, dir.path(), &reader), OperationCancelled);
    CHECK(checks == 24);
    const auto resumed = parseProjectJson(json, dir.path());
    REQUIRE(resumed);
    CHECK(resumed.value().sources.size() == 100);
}

TEST_CASE("File list short options retain paths, macro strings and nested scope", "[engine][filelist]") {
    test::TempDir dir;
    dir.write("root.f", "-f nested/options.f\n");
    dir.write("nested/options.f", R"(-I"include dir" -I "other dir" +incdir+"include dir"
-DTAP=1 -D ENABLED -DEMPTY= -DLABEL="left+right // # text"
-D "COUNT=12"
source.sv
)");
    std::set<fs::path> seen;
    const auto result = readFileList(dir.path() / "root.f", seen);
    REQUIRE(result.error.empty());
    REQUIRE(result.sources.size() == 1);
    CHECK(result.sources.front() == dir.path() / "nested/source.sv");
    CHECK(result.includeDirs == std::vector{dir.path() / "nested/include dir", dir.path() / "nested/other dir"});
    REQUIRE(result.defines.size() == 5);
    CHECK(result.defines[0].name == "TAP");
    CHECK(result.defines[0].value == "1");
    CHECK_FALSE(result.defines[1].value);
    CHECK(result.defines[2].value == "");
    CHECK(result.defines[3].value == R"("left+right // # text")");
    CHECK(result.defines[4].name == "COUNT");
    CHECK(result.defines[4].value == "12");
    CHECK(result.ignored.empty());
}

TEST_CASE("File lists reject embedded NUL without opening truncated entries", "[engine][filelist][paths]") {
    test::TempDir dir;
    for (const std::string prefix : {"rtl.v", "-f nested.f", "-F nested.f", "-v cells.v", "-y library", "-I include",
                                     "+incdir+include", "+libext+.v", "+define+VALUE=1", "# comment"}) {
        INFO(prefix);
        auto contents = std::string("# heading\r\n") + prefix;
        contents.push_back(char{});
        contents += "ignored\n";
        const auto file = dir.write("invalid.f", contents);
        std::set<fs::path> seen;
        const auto result = readFileList(file, seen);
        CHECK(result.error.find("NUL") != std::string::npos);
        CHECK(result.errorLocation.file == toUtf8(file));
        CHECK(result.errorLocation.line == 2);
        CHECK(result.errorLocation.column == prefix.size() + 1);
        CHECK(result.sources.empty());
        CHECK(result.verilogLibraryFiles.empty());
    }
    int reads = 0;
    std::string bytes = "-f never-read.f\nrtl.v";
    bytes.push_back(char{});
    const ProjectInputReader reader{[&](const fs::path&) -> Result<std::string> {
        ++reads;
        return bytes;
    }};
    std::set<fs::path> seen;
    const auto list = dir.path() / "parent.f";
    CHECK_FALSE(readFileList(list, seen, &reader).error.empty());
    CHECK(reads == 1);
    auto invalidName = toUtf8(list);
    invalidName.push_back(char{});
    invalidName += "ignored";
    CHECK_FALSE(readFileList(fromUtf8(invalidName), seen, &reader).error.empty());
    CHECK(reads == 1);
    const auto valid = dir.write("literal.f", "+define+TEXT=\\000\nrtl.v\n");
    const auto parsed = readFileList(valid, seen);
    REQUIRE(parsed.error.empty());
    REQUIRE(parsed.defines.size() == 1);
    CHECK(parsed.defines[0].value == "\\000");
}
