#include "core/AtomicFile.h"
#include "core/DirectoryLock.h"
#include "core/PathUtil.h"
#include "engine/ProjectConfig.h"
#include "engine/Report.h"
#include "engine/ReportPaths.h"
#include "engine/WaiverFile.h"
#include "../TestUtil.h"
#include <catch2/catch_test_macros.hpp>
#include <array>
#include <fstream>
#include <set>

using namespace opencdc;
namespace fs = std::filesystem;
namespace {
fs::path malformed(const fs::path& path) {
    auto text = toUtf8(path);
    text.push_back(char{});
    text += "ignored";
    return fromUtf8(text);
}
std::string contents(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>{input}, {}};
}
std::set<fs::path> entries(const fs::path& path) {
    std::set<fs::path> result;
    for (const auto& entry : fs::directory_iterator(path))
        result.insert(entry.path());
    return result;
}
}

TEST_CASE("Atomic outputs reject NUL before rendering or touching prefix files", "[engine][atomic][paths]") {
    test::TempDir dir;
    for (const auto mode : {FileWriteMode::StreamOutput, FileWriteMode::ReplaceEntry, FileWriteMode::ReplaceTarget,
                           FileWriteMode::ReplaceSingleTarget, FileWriteMode::CreateEntry}) {
        INFO(static_cast<int>(mode));
        const auto target = dir.write("existing.txt", "KEEP");
        const auto before = entries(dir.path());
        bool rendered = false;
        const auto render = [&](std::ostream& out) { rendered = true; out << "REPLACED"; };
        auto error = writeFileAtomically(malformed(target), render, mode);
        REQUIRE(error);
        CHECK(error->detail == std::errc::invalid_argument);
        CHECK_FALSE(rendered);
        CHECK(contents(target) == "KEEP");
        CHECK(entries(dir.path()) == before);
        const auto missing = dir.path() / "absent.txt";
        error = writeFileAtomically(malformed(missing), render, mode);
        REQUIRE(error);
        CHECK(error->detail == std::errc::invalid_argument);
        CHECK_FALSE(rendered);
        CHECK_FALSE(fs::exists(missing));
        CHECK(entries(dir.path()) == before);
        error = writeFileAtomically(malformed(dir.path()) / "child.txt", render, mode);
        REQUIRE(error);
        CHECK(error->detail == std::errc::invalid_argument);
        CHECK_FALSE(rendered);
        error = writeFileAtomically(target, render, mode, {malformed(target), {}});
        REQUIRE(error);
        CHECK(error->detail == std::errc::invalid_argument);
        CHECK_FALSE(rendered);
        CHECK(contents(target) == "KEEP");
        const auto valid = dir.path() / fromUtf8("合法\\u0000-" + std::to_string(static_cast<int>(mode)) + ".txt");
        std::string payload = "DATA"; payload.push_back(char{}); payload += "TAIL";
        REQUIRE_FALSE(writeFileAtomically(valid, [&](std::ostream& out) { out << payload; }, mode));
        CHECK(contents(valid) == payload);
    }
}

TEST_CASE("Paired and batch outputs preflight every NUL path before staging", "[engine][atomic][paths]") {
    test::TempDir dir;
    const auto first = dir.write("first.txt", "FIRST");
    const auto second = dir.write("second.txt", "SECOND");
    const auto badFirst = malformed(first), badSecond = malformed(second);
    const auto before = entries(dir.path());
    const DirectoryLock lock(dir.path());
    REQUIRE_FALSE(lock.error());
    auto paired = writeFilePair({first, "NEW1", FileWriteMode::ReplaceTarget},
                                {badSecond, "NEW2", FileWriteMode::ReplaceTarget});
    REQUIRE(paired);
    CHECK(paired->second);
    CHECK(paired->failure.detail == std::errc::invalid_argument);
    CHECK(contents(first) == "FIRST");
    CHECK(contents(second) == "SECOND");
    CHECK(entries(dir.path()) == before);
    paired = writeFilePair({badFirst, "NEW1", FileWriteMode::ReplaceTarget},
                           {second, "NEW2", FileWriteMode::ReplaceTarget});
    REQUIRE(paired);
    CHECK_FALSE(paired->second);
    CHECK(entries(dir.path()) == before);
    unsigned rendered = 0;
    std::array<ReportOutput,2> reports{{{first, [&](std::ostream& out) { ++rendered; out << "NEW1"; }},
                                        {badSecond, [&](std::ostream& out) { ++rendered; out << "NEW2"; }}}};
    auto batch = writeReportBatch(dir.path(), reports);
    REQUIRE(batch);
    CHECK(batch->failure.detail == std::errc::invalid_argument);
    CHECK(rendered == 0);
    CHECK(entries(dir.path()) == before);
    reports[1].file = second;
    batch = writeReportBatch(malformed(dir.path()), reports);
    REQUIRE(batch);
    CHECK(batch->failure.detail == std::errc::invalid_argument);
    CHECK(rendered == 0);
    CHECK(contents(first) == "FIRST");
    CHECK(contents(second) == "SECOND");
    CHECK(entries(dir.path()) == before);
    REQUIRE_FALSE(writeFilePair({first, "NEW1", FileWriteMode::ReplaceTarget},
                                {second, "NEW2", FileWriteMode::ReplaceTarget}));
    CHECK(contents(first) == "NEW1");
    CHECK(contents(second) == "NEW2");
}

TEST_CASE("Recovery and directory locks reject NUL before resolving prefix entries", "[engine][atomic][paths]") {
    test::TempDir dir;
    const auto file = dir.write("project.ocdc", "KEEP");
    const auto invalid = malformed(file);
    const auto before = entries(dir.path());
    for (const auto mode : {FileWriteMode::StreamOutput, FileWriteMode::ReplaceEntry, FileWriteMode::ReplaceTarget,
                           FileWriteMode::ReplaceSingleTarget, FileWriteMode::CreateEntry}) {
        std::error_code error;
        CHECK(resolveProjectWriteEntries(invalid, mode, error).empty());
        CHECK(error == std::errc::invalid_argument);
    }
    std::error_code error;
    CHECK_FALSE(hasPendingFilePair(invalid, error));
    CHECK(error == std::errc::invalid_argument);
    CHECK_FALSE(recoverProjectManifest(invalid, nullptr).ok());
    const std::array files{file, invalid};
    CHECK_FALSE(recoverReportBatch(dir.path(), files).ok());
    CHECK_FALSE(recoverReportBatch(malformed(dir.path()), {}).ok());
    const std::array directories{dir.path(), malformed(dir.path())};
    const DirectoryLock invalidLock(directories, DirectoryLockPolicy::Try);
    CHECK(invalidLock.error() == std::errc::invalid_argument);
    const DirectoryLock validLock(dir.path(), {}, DirectoryLockPolicy::Try);
    CHECK_FALSE(validLock.error());
    CHECK(contents(file) == "KEEP");
    CHECK(entries(dir.path()) == before);
}

TEST_CASE("Project waiver and CSV APIs preserve files on NUL output paths", "[engine][atomic][paths]") {
    test::TempDir dir;
    engine::ProjectConfig cfg;
    cfg.sources = {dir.path() / "rtl.v"};
    const auto project = dir.write("saved.ocdc", "KEEP");
    const auto before = entries(dir.path());
    REQUIRE(engine::saveProjectFile(cfg, malformed(project)));
    CHECK(contents(project) == "KEEP");
    CHECK(entries(dir.path()) == before);
    REQUIRE_FALSE(engine::saveProjectFile(cfg, project));
    cfg.projectFile = project;
    const auto projectText = contents(project);
    const auto waiver = dir.write("waivers.json", R"({"format":"opencdc-waivers","version":1,"waivers":[]})");
    const auto waiverText = contents(waiver);
    cdc::WaiverRecord record;
    record.id = "W-NEW"; record.rule = "CDC-002";
    record.source = "top.a"; record.destination = "top.b"; record.reason = "test";
    const auto error = engine::appendWaiver(malformed(waiver), record, {});
    CHECK(error.find("NUL") != std::string::npos);
    CHECK(contents(waiver) == waiverText);
    const auto added = engine::addAndSaveProjectWaiver(cfg, record, malformed(waiver));
    CHECK(added.error.find("NUL") != std::string::npos);
    CHECK(cfg.waivers.empty());
    CHECK(contents(project) == projectText);
    CHECK(contents(waiver) == waiverText);
    REQUIRE(engine::appendWaiver(waiver, record, {}).empty());
    engine::AnalysisResult result;
    CHECK(engine::reportPathError(result, {}, {malformed(project)}));
    CHECK(engine::reportPathError(result, {}, {}, {malformed(dir.path())}));
    CHECK(engine::projectSavePathError(malformed(project), cfg, nullptr, nullptr));
    CHECK_FALSE(engine::reportPathError(result, {}, {dir.path() / "new.html"}));
    const auto csv = engine::writeCsvReports(result, malformed(dir.path()));
    REQUIRE(csv);
    CHECK(csv->find("NUL") != std::string::npos);
    CHECK(contents(project) == projectText);
}

TEST_CASE("Project and waiver saves reject NUL before parent normalization", "[engine][atomic][paths]") {
    test::TempDir dir;
    engine::ProjectConfig cfg;
    cfg.sources = {dir.write("rtl.v", "module top; endmodule\n")};
    cfg.projectFile = dir.path() / "saved.ocdc";
    REQUIRE_FALSE(engine::saveProjectFile(cfg, cfg.projectFile));
    const auto original = contents(cfg.projectFile);
    const auto revision = cfg.manifestRevision;
    const auto badProject = malformed(dir.path() / "discarded") / ".." / cfg.projectFile.filename();
    REQUIRE(badProject.lexically_normal() == cfg.projectFile);
    const auto saved = engine::saveProjectFile(cfg, badProject);
    REQUIRE(saved);
    CHECK(saved->code == "PRJ-WRITE");
    CHECK(saved->message.find("NUL") != std::string::npos);
    CHECK(contents(cfg.projectFile) == original);
    const auto edited = engine::saveEditedProject(cfg, badProject, nullptr, nullptr);
    REQUIRE(edited);
    CHECK(edited->code == "PRJ-WRITE");
    CHECK(edited->message.find("NUL") != std::string::npos);
    CHECK(cfg.manifestRevision == revision);
    CHECK(contents(cfg.projectFile) == original);
    const auto missing = dir.path() / "new.ocdc";
    const auto badMissing = malformed(dir.path() / "discarded") / ".." / missing.filename();
    CHECK(engine::saveProjectFile(cfg, badMissing, engine::ProjectSaveMode::Create));
    CHECK_FALSE(fs::exists(missing));
    const auto waiver = dir.write("waivers.json", R"({"format":"opencdc-waivers","version":1,"waivers":[]})");
    const auto waiverText = contents(waiver);
    cdc::WaiverRecord record;
    record.id = "W-NORMALIZE"; record.rule = "CDC-002";
    record.source = "top.a"; record.destination = "top.b"; record.reason = "test";
    const auto badWaiver = malformed(dir.path() / "discarded") / ".." / waiver.filename();
    const auto added = engine::addAndSaveProjectWaiver(cfg, record, badWaiver);
    CHECK_FALSE(added.error.empty());
    CHECK(cfg.waivers.empty());
    CHECK(contents(waiver) == waiverText);
    CHECK(contents(cfg.projectFile) == original);
    fs::create_directory(dir.path() / "ordinary");
    REQUIRE_FALSE(engine::saveEditedProject(cfg, dir.path() / "ordinary" / ".." / cfg.projectFile.filename(), nullptr, nullptr));
    CHECK(cfg.manifestRevision);
    REQUIRE(engine::addAndSaveProjectWaiver(cfg, record, waiver).error.empty());
    CHECK(cfg.waivers == std::vector<fs::path>{waiver});
    CHECK(contents(waiver) != waiverText);
}
