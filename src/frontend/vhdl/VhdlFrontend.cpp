// IFrontend implementation for VHDL: parse every file into its logical
// library, elaborate the top entity, build the Design IR.

#include "core/PathUtil.h"
#include "core/TextEncoding.h"
#include "frontend/Frontend.h"
#include "frontend/SourceFileDiagnostic.h"
#include "frontend/vhdl/VhdlElab.h"
#include "frontend/vhdl/VhdlParser.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace opencdc {

namespace vhdl {

namespace {

std::string lowerCase(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

} // namespace

Result<bool> loadSources(const std::vector<std::filesystem::path>& paths, const std::vector<std::string>& libraries,
                         DiagnosticSink& sink, std::vector<SourceFileEntry>& files,
                         const CancellationToken* cancellation, SourceFileReads* reads) {
    files.clear();
    files.reserve(paths.size());
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (cancellation)
            cancellation->checkpoint();
        const auto& p = paths[i];
        if (auto error = frontend::detail::checkSourceFile(p))
            return std::move(*error);
        auto decoded = readSourceText(p, reads);
        if (!decoded)
            return frontend::detail::sourceFileReadError(p);
        SourceFileEntry e;
        std::error_code ec;
        auto abs = std::filesystem::absolute(p, ec);
        e.path = toUtf8(ec ? p : abs.lexically_normal());
        e.library = i < libraries.size() && !libraries[i].empty() ? lowerCase(libraries[i]) : std::string("work");
        if (decoded->transcoded())
            sink.report({"FE-ENCODING", Severity::Info,
                         "file is not UTF-8: read as " + decoded->encoding + " (and converted to UTF-8)",
                         {e.path, 0, 0}, {}});
        e.text = std::move(decoded->utf8);
        files.push_back(std::move(e));
    }
    bool syntaxErrors = false;
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (cancellation)
            cancellation->checkpoint();
        auto r = parseVhdl(files[i].text, static_cast<std::uint32_t>(i));
        if (cancellation)
            cancellation->checkpoint();
        for (const auto& m : r.messages) {
            SourceLocation loc;
            loc.file = files[i].path;
            loc.line = m.loc.line;
            loc.column = m.loc.col;
            sink.report({"VHDL-SYNTAX", m.error ? Severity::Error : Severity::Warning, m.message, loc, {}});
            syntaxErrors = syntaxErrors || m.error;
        }
        files[i].ast = std::move(r.file);
        for (auto& u : files[i].ast.units)
            u.library = files[i].library;
    }
    return !syntaxErrors;
}

} // namespace vhdl

namespace frontend {

namespace {

class VhdlFrontend final : public IFrontend {
public:
    Result<FrontendOutput> elaborate(const FrontendInput& input, DiagnosticSink& sink) override {
        input.checkpoint();
        if (input.sourceFiles.empty())
            return Diagnostic{"FE-NO-SOURCES", Severity::Error, "no HDL source files were given", {}, {}};
        std::vector<vhdl::SourceFileEntry> files;
        auto ok = vhdl::loadSources(input.sourceFiles, input.sourceLibraries, sink, files, input.cancellation,
                                    input.frontendInputs);
        if (!ok.ok())
            return ok.error();
        FrontendOutput output;
        output.summary.parsedFiles = input.sourceFiles;
        if (!ok.value())
            return output;

        vhdl::ElabOptions opts;
        opts.top = input.top;
        opts.generics = input.topParameters;
        opts.blackBoxUnknownModules = input.blackBoxUnknownModules;
        opts.cancellation = input.cancellation;
        vhdl::Elaborator elab(files, sink, opts);
        auto design = elab.run(output.summary);
        input.checkpoint();
        if (!elab.hadErrors())
            output.design = std::move(design);
        return output;
    }
};

} // namespace

std::unique_ptr<IFrontend> makeVhdlFrontend() {
    return std::make_unique<VhdlFrontend>();
}

} // namespace frontend

} // namespace opencdc
