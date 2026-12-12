// slang adapter: the ONLY translation unit family allowed to include slang headers.
// Everything that crosses this boundary is converted to OpenCDC types.

#include "frontend/Frontend.h"
#include "frontend/MixedSupport.h"
#include "frontend/SourceFileDiagnostic.h"

#include "core/PathUtil.h"
#include "frontend/slang_adapter/IrBuilder.h"

#include <slang/ast/ASTVisitor.h>
#include <slang/ast/Compilation.h>
#include <slang/ast/EvalContext.h>
#include <slang/ast/Symbol.h>
#include <slang/ast/symbols/BlockSymbols.h>
#include <slang/ast/symbols/CompilationUnitSymbols.h>
#include <slang/ast/symbols/InstanceSymbols.h>
#include <slang/diagnostics/DiagnosticEngine.h>
#include <slang/diagnostics/ConstEvalDiags.h>
#include <slang/diagnostics/DeclarationsDiags.h>
#include <slang/diagnostics/Diagnostics.h>
#include <slang/diagnostics/ExpressionsDiags.h>
#include <slang/diagnostics/LexerDiags.h>
#include <slang/diagnostics/LookupDiags.h>
#include <slang/diagnostics/ParserDiags.h>
#include <slang/diagnostics/PreprocessorDiags.h>
#include <slang/driver/SourceLoader.h>
#include <slang/parsing/Lexer.h>
#include <slang/parsing/LexerFacts.h>
#include <slang/parsing/Preprocessor.h>
#include <slang/syntax/AllSyntax.h>
#include <slang/syntax/SyntaxTree.h>
#include <slang/text/SourceManager.h>
#include <slang/util/String.h>
#include <regex>
#include "core/TextEncoding.h"
#include <slang/util/Bag.h>
#include <slang/util/LanguageVersion.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <cctype>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <system_error>
#include <utility>

namespace opencdc::frontend {

std::string_view toString(LanguageStd lang) noexcept {
    switch (lang) {
        case LanguageStd::Verilog2001: return "verilog-2001";
        case LanguageStd::Verilog2005: return "verilog-2005";
        case LanguageStd::SystemVerilog2017: return "systemverilog-2017";
    }
    return "unknown";
}

std::optional<LanguageStd> parseLanguageStd(std::string_view text) noexcept {
    if (text == "verilog-2001")
        return LanguageStd::Verilog2001;
    if (text == "verilog-2005")
        return LanguageStd::Verilog2005;
    if (text == "systemverilog-2017")
        return LanguageStd::SystemVerilog2017;
    return std::nullopt;
}

namespace {

namespace sast = slang::ast;

class SlangFrontend final : public IFrontend {
public:
    Result<FrontendOutput> elaborate(const FrontendInput& input, DiagnosticSink& sink) override;
};

using detail::convertLocation;

Severity convertSeverity(slang::DiagnosticSeverity sev) {
    switch (sev) {
        case slang::DiagnosticSeverity::Ignored:
        case slang::DiagnosticSeverity::Note: return Severity::Info;
        case slang::DiagnosticSeverity::Warning: return Severity::Warning;
        case slang::DiagnosticSeverity::Error: return Severity::Error;
        case slang::DiagnosticSeverity::Fatal: return Severity::Fatal;
    }
    return Severity::Error;
}

/// Reports the diagnostics; returns whether any of them is an error.
/// A source range of a module the design never instantiates.
struct UnusedRange {
    slang::BufferID buffer;
    std::size_t begin = 0, end = 0;
    std::string module;
};

/// Branches of procedural 'if' statements whose condition is constant in every
/// instance: never taken (dead) and taken (live) source ranges.
struct ConstantBranches {
    std::vector<UnusedRange> dead, live;
    [[nodiscard]] bool onlyDead(slang::SourceLocation loc) const {
        auto in = [&](const std::vector<UnusedRange>& v) {
            return std::ranges::any_of(v, [&](const UnusedRange& r) {
                return loc.buffer() == r.buffer && loc.offset() >= r.begin && loc.offset() < r.end;
            });
        };
        if (!in(dead))
            return false;
        // the innermost range decides: a live branch nested in a dead one stays dead
        const UnusedRange* best = nullptr;
        bool bestDead = false;
        for (const auto* v : {&dead, &live})
            for (const auto& r : *v)
                if (loc.buffer() == r.buffer && loc.offset() >= r.begin && loc.offset() < r.end &&
                    (!best || r.end - r.begin < best->end - best->begin ||
                     (r.end - r.begin == best->end - best->begin && v == &live))) {
                    best = &r;
                    bestDead = v == &dead;
                }
        return bestDead;
    }
};

/// Collects the branches of procedural 'if (constant)' statements in the elaborated
/// design (corundum pcie_tlp_fifo_raw.v: `if (OUT_TLP_SEG_COUNT > 1) ... x[i +: SEG_SEL_WIDTH]`
/// with SEG_SEL_WIDTH = 0 when the count is 1). The same statement in another
/// instance, with other parameters, may take the other branch: it is then live.
struct ConstantBranchCollector
    : sast::ASTVisitor<ConstantBranchCollector, sast::VisitFlags::Statements | sast::VisitFlags::Expressions |
                                                    sast::VisitFlags::Bad> { // the erroneous code is in "bad" nodes
    const slang::SourceManager& sm;
    ConstantBranches& out;
    const sast::InstanceBodySymbol* body = nullptr;
    ConstantBranchCollector(const slang::SourceManager& m, ConstantBranches& o) : sm(m), out(o) {}
    /// The range of a statement as offsets in its file (none when slang kept no range:
    /// a statement containing an error, and the block around it).
    std::optional<UnusedRange> rangeOf(slang::SourceRange r) const {
        if (!r.start().valid() || !r.end().valid())
            return std::nullopt;
        const auto b = sm.getFullyOriginalLoc(r.start());
        const auto e = sm.getFullyOriginalLoc(r.end());
        if (b.buffer() != e.buffer())
            return std::nullopt;
        return UnusedRange{b.buffer(), b.offset(), e.offset(), {}};
    }
    void handle(const sast::InstanceBodySymbol& b) {
        const auto* saved = std::exchange(body, &b);
        visitDefault(b);
        body = saved;
    }
    // slang wraps a statement containing an error in an InvalidStatement
    void handle(const sast::InvalidStatement& s) {
        if (s.child)
            s.child->visit(*this);
    }
    void handle(const sast::ConditionalStatement& c) {
        if (body && c.conditions.size() == 1 && !c.conditions[0].pattern) {
            sast::EvalContext ctx(*body);
            const auto v = c.conditions[0].expr->eval(ctx);
            const auto whole = rangeOf(c.sourceRange);
            const auto cond = rangeOf(c.conditions[0].expr->sourceRange);
            if (v.isInteger() && !v.integer().hasUnknown() && whole && cond && cond->buffer == whole->buffer) {
                // a branch without a range of its own spans the gap up to its neighbour
                auto then = rangeOf(c.ifTrue.sourceRange);
                auto other = c.ifFalse ? rangeOf(c.ifFalse->sourceRange) : std::nullopt;
                if (!then)
                    then = UnusedRange{whole->buffer, cond->end, other ? other->begin : whole->end, {}};
                if (c.ifFalse && !other && then->end <= whole->end)
                    other = UnusedRange{whole->buffer, then->end, whole->end, {}};
                const bool taken = static_cast<bool>(v.integer() != 0);
                (taken ? out.live : out.dead).push_back(*then);
                if (other)
                    (taken ? out.dead : out.live).push_back(*other);
            }
        }
        visitDefault(c);
    }
};

/// For a name in a defparam (`defparam inst.param = ...`): the parameter and the module that
/// `inst` instantiates in the same file (found in the text: `<module> [#(...)] inst (`).
std::optional<std::pair<std::string, std::string>> defparamPrimitive(const slang::SourceManager& sm,
                                                                     slang::SourceLocation loc) {
    const std::string_view text = sm.getSourceText(loc.buffer());
    std::size_t i = loc.offset();
    if (i < text.size() && text[i] == '.') // slang points at the dot before the name
        ++i;
    if (i >= text.size())
        return std::nullopt;
    auto isId = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$'; };
    std::size_t e = i;
    while (e < text.size() && isId(text[e]))
        ++e;
    const std::string param(text.substr(i, e - i));
    if (param.empty() || i == 0 || text[i - 1] != '.')
        return std::nullopt;
    std::size_t ie = i - 1;
    std::size_t ib = ie;
    while (ib > 0 && isId(text[ib - 1]))
        --ib;
    if (ib == ie)
        return std::nullopt;
    const std::string inst(text.substr(ib, ie - ib));
    // inside a defparam statement: the keyword before, with no ';' between
    const std::size_t semi = text.rfind(';', ib);
    const std::size_t kw = text.rfind("defparam", ib);
    if (kw == std::string_view::npos || (semi != std::string_view::npos && semi > kw))
        return std::nullopt;
    // the instantiation of `inst`
    const std::regex re("\\b([A-Za-z_][A-Za-z0-9_$]*)\\s*(#\\s*\\([^;]*?\\))?\\s+" + inst + "\\s*\\(");
    std::match_results<std::string_view::const_iterator> m;
    if (!std::regex_search(text.begin(), text.end(), m, re))
        return std::nullopt;
    return std::make_pair(param, m[1].str());
}

bool reportSlangDiagnostics(const slang::Diagnostics& diags, const slang::SourceManager& sm, DiagnosticSink& sink,
                            const std::set<std::string>* lenientModules = nullptr,
                            const std::vector<UnusedRange>* unused = nullptr,
                            const slang::Diagnostics* parseDiags = nullptr,
                            const ConstantBranches* branches = nullptr) {
    slang::DiagnosticEngine engine(sm);
    (void)engine.setWarningOptions({}); // slang's default warning set
    bool errors = false;

    for (const auto& diag : diags) {
        auto sev = engine.getSeverity(diag.code, diag.location);
        if (sev == slang::DiagnosticSeverity::Ignored)
            continue;

        Diagnostic out;
        out.code = "FE-SLANG-" + std::string(slang::toString(diag.code));
        out.severity = convertSeverity(sev);
        out.message = engine.formatMessage(diag);
        out.location = convertLocation(sm, diag.location);
        // Vivado's simulation netlists write cell paths with '\' into attribute strings
        // ("\AXI_LITE_REG_INTERFACE_I/..."): not a problem of the design
        if (diag.code == slang::diag::UnknownEscapeCode && out.location.file.ends_with("_sim_netlist.v"))
            continue;
        // a Verilog file (.v) compiled as SystemVerilog: its procedural declarations with
        // initializers are static, as Verilog-2001 defines them (Quartus and Vivado read them so)
        if (diag.code == slang::diag::StaticInitializerMustBeExplicit) {
            if (out.location.file.ends_with(".v") || out.location.file.ends_with(".vh") ||
                out.location.file.ends_with(".V"))
                continue;
            // in SystemVerilog the 'static' keyword is required; Quartus and Vivado
            // accept the declaration without it and read it as OpenCDC does: the
            // initializer is the power-up value, applied once
            out.code = "FE-IMPLICIT-STATIC";
            out.severity = Severity::Info;
            out.message = "static variable with an initializer declared in a procedural block without 'static': "
                          "the initializer is its power-up value, applied once (as synthesis tools read it)";
        }
        if (lenientModules && diag.code == slang::diag::PortDoesNotExist) {
            // port 'X' does not exist in 'FDRE'
            const auto q = out.message.rfind(" in '");
            if (q != std::string::npos && out.message.size() > q + 6) {
                const std::string module = out.message.substr(q + 5, out.message.size() - q - 6);
                if (lenientModules->contains(module)) {
                    const auto p0 = out.message.find('\'');
                    const auto p1 = out.message.find('\'', p0 + 1);
                    out.code = "FE-PRIMITIVE-PORT";
                    out.severity = Severity::Info;
                    out.message = "port " + out.message.substr(p0, p1 - p0 + 1) + " of vendor primitive '" + module +
                                  "' is not modelled; its connection is ignored";
                }
            }
        }
        // defparam altpll_component.lpm_hint = "...": a parameter the vendor model does not declare
        // (as for a parameter override in #(...), which slang already accepts): not used
        if (lenientModules && diag.code == slang::diag::CouldNotResolveHierarchicalPath && diag.location.valid()) {
            if (auto prim = defparamPrimitive(sm, sm.getFullyOriginalLoc(diag.location));
                prim && lenientModules->contains(prim->second)) {
                out.code = "FE-PRIMITIVE-PARAM";
                out.severity = Severity::Info;
                out.message = "parameter '" + prim->first + "' of vendor primitive '" + prim->second +
                              "' is not modelled; its defparam is ignored";
            }
        }
        if (diag.code == slang::diag::UnknownModule)
            out.notes.emplace_back(detail::kUnknownModuleHint);
        // an output port connected to a constant (.M00_AXI_ARQOS(4'b0), Loongson chiplab):
        // an error in SystemVerilog, Vivado ignores the connection
        if (diag.code == slang::diag::ExpressionNotAssignable && out.isError() && diag.location.valid()) {
            const auto loc = sm.getFullyOriginalLoc(diag.location);
            const std::string_view text = sm.getSourceText(loc.buffer());
            if (loc.offset() <= text.size()) {
                std::size_t i = loc.offset();
                auto skipSpace = [&] {
                    while (i > 0 && std::isspace(static_cast<unsigned char>(text[i - 1])))
                        --i;
                };
                skipSpace();
                bool port = i > 0 && text[i - 1] == '(';
                if (port) {
                    --i;
                    skipSpace();
                    const std::size_t end = i;
                    while (i > 0 && (std::isalnum(static_cast<unsigned char>(text[i - 1])) || text[i - 1] == '_' ||
                                     text[i - 1] == '$'))
                        --i;
                    port = i < end;
                    skipSpace();
                    port = port && i > 0 && text[i - 1] == '.';
                }
                if (port) {
                    out.code = "FE-OUTPUT-PORT-CONSTANT";
                    out.severity = Severity::Warning;
                    out.message = "output port connected to an expression that cannot be assigned (a constant); the "
                                  "connection is ignored, as Vivado does";
                }
            }
        }
        // a semantic error inside a module the design never instantiates: Vivado and
        // Quartus elaborate from the top and do not look at it; syntax errors stay errors
        if (unused && out.isError() && diag.location.valid()) {
            const auto sub = diag.code.getSubsystem();
            bool syntax = sub == slang::DiagSubsystem::Lexer || sub == slang::DiagSubsystem::Preprocessor ||
                          sub == slang::DiagSubsystem::Parser;
            if (parseDiags)
                for (const auto& pd : *parseDiags)
                    if (pd.code == diag.code && pd.location == diag.location) {
                        syntax = true;
                        break;
                    }
            const auto loc = sm.getFullyOriginalLoc(diag.location);
            for (const auto& u : *unused)
                if (!syntax && loc.buffer() == u.buffer && loc.offset() >= u.begin && loc.offset() < u.end) {
                    out.severity = Severity::Warning;
                    out.notes.push_back("in module '" + u.module + "', which the design does not instantiate (FPGA "
                                        "tools elaborate from the top and do not check it)");
                    break;
                }
            // a semantic error in a branch of 'if (constant)' that no instance takes:
            // synthesis does not elaborate it (and OpenCDC does not lower it)
            if (!syntax && out.isError() && branches && branches->onlyDead(loc)) {
                out.severity = Severity::Warning;
                out.notes.push_back("in a branch of an 'if' whose condition is constant and false in every instance "
                                    "(FPGA tools do not elaborate that branch)");
            }
        }
        errors = errors || out.isError();
        for (const auto& note : diag.notes) {
            std::string text = engine.formatMessage(note);
            if (auto loc = toString(convertLocation(sm, note.location)); !loc.empty())
                text = loc + ": " + text;
            out.notes.push_back(std::move(text));
        }
        sink.report(std::move(out));
    }
    return errors;
}

/// Source files and the files they `include that are not UTF-8 (GBK comments
/// from Chinese Windows editors, Latin-1, UTF-16) are decoded and handed to
/// slang as UTF-8 under the path slang caches files by, so slang reads the
/// decoded text instead of warning about every comment.
void preloadNonUtf8(const FrontendInput& input, const std::vector<std::string>& paths,
                    slang::SourceManager& sm, DiagnosticSink& sink,
                    std::map<std::string, std::string>* includedBy = nullptr,
                    const std::map<std::string, std::string>* overrides = nullptr) {
    static const std::regex includeRe(R"re(`include\s*"([^"]+)")re");
    std::set<std::string> visited;
    std::vector<std::filesystem::path> work;
    for (const auto& p : paths)
        work.push_back(fromUtf8(p));
    while (!work.empty()) {
        const std::filesystem::path file = work.back();
        work.pop_back();
        std::error_code ec;
        const auto canonical = std::filesystem::weakly_canonical(file, ec);
        const std::string key = slang::getU8Str(ec ? file : canonical);
        if (!visited.insert(key).second)
            continue;
        auto text = readSourceText(file, input.frontendInputs);
        if (!text)
            continue;
        if (overrides) {
            if (const auto it = overrides->find(key); it != overrides->end()) {
                // the text with its corrections (below: nets assigned procedurally)
                text->utf8 = it->second;
                sm.assignText(key, text->utf8);
            }
            else if (text->transcoded())
                sm.assignText(key, text->utf8);
        }
        else if (text->transcoded())
            sm.assignText(key, text->utf8);
        if (text->transcoded() && !(overrides && overrides->contains(key))) {
            sink.report({"FE-ENCODING", Severity::Info,
                         "file is not UTF-8: read as " + text->encoding + " (and converted to UTF-8)",
                         {key, 0, 0}, {}});
        }
        for (std::sregex_iterator it(text->utf8.begin(), text->utf8.end(), includeRe), end; it != end; ++it) {
            const std::filesystem::path inc = fromUtf8((*it)[1].str());
            std::vector<std::filesystem::path> candidates{file.parent_path() / inc};
            for (const auto& d : input.includeDirs)
                candidates.push_back(d / inc);
            for (const auto& c : candidates)
                if (std::filesystem::is_regular_file(c, ec)) {
                    if (includedBy) {
                        const auto cc = std::filesystem::weakly_canonical(c, ec);
                        includedBy->emplace(slang::getU8Str(ec ? c : cc), key);
                    }
                    work.push_back(c);
                    break;
                }
        }
    }
}

void mapSystemVerilogKeywords(slang::parsing::PreprocessorOptions& options, const FrontendInput& input,
                              const std::vector<std::string>& patterns,
                              const std::map<std::string, std::string>& includedBy) {
    using KeywordVersion = slang::parsing::KeywordVersion;
    std::map<std::string, KeywordVersion> versions;
    for (const auto& pattern : patterns)
        versions[pattern] = (pattern.ends_with(".v") || pattern.ends_with(".V")) && !input.verilogFilesSystemVerilog
                                ? KeywordVersion::v1364_2005
                                : KeywordVersion::v1800_2017;
    // Includes take the keywords of the file that first includes them.
    const auto versionOf = [&](const auto& self, const std::string& file, int depth) -> KeywordVersion {
        if (const auto it = versions.find(file); it != versions.end())
            return it->second;
        const auto parent = includedBy.find(file);
        if (parent == includedBy.end() || depth > 64)
            return KeywordVersion::v1800_2017;
        return versions[file] = self(self, parent->second, depth + 1);
    };
    for (const auto& [file, parent] : includedBy)
        (void)versionOf(versionOf, file, 0);
    for (const auto& [file, version] : versions)
        options.keywordMapping.emplace_back(file, version);
}

std::optional<std::string> keywordPattern(const std::filesystem::path& canonical, DiagnosticSink& sink) {
    // Slang uses native-format canonical paths for keyword mappings. On Windows
    // a path outside the ANSI code page may not be convertible to this format.
    try {
        return canonical.string();
    }
    catch (const std::exception&) {
        sink.report({"FE-KEYWORD-MAPPING", Severity::Warning,
                     "cannot apply Verilog keyword restrictions to '" + toUtf8(canonical) +
                         "' (path not representable in the system code page)",
                     {}, {}});
        return std::nullopt;
    }
}

/// Corrections of constructs that are errors in (System)Verilog but that Quartus
/// accepts, so that designs built with Quartus can be analyzed (MiSTer's
/// framework relies on both):
/// - a net assigned in a procedural block is read as a variable: its `wire`
///   keyword becomes `reg ` (same length), a port without a type gets `reg`;
/// - a name declared in a generate block and used outside it in the enclosing
///   module (an undeclared identifier): its declaration is moved before the
///   generate construct (on the same line);
/// - a function port declared `wire`: the keyword is removed (an input).
/// The edits are applied to the source text and the design compiled again.
struct SourceEdit {
    std::string file; ///< the buffer's canonical path (as preloadNonUtf8 keys it)
    std::size_t offset = 0;
    std::size_t remove = 0;
    std::string insert;
    std::string code, message, note;
    SourceLocation where;
};

std::string bufferKey(const slang::SourceManager& sm, slang::BufferID b) {
    std::error_code ec;
    const std::filesystem::path full = sm.getFullPath(b);
    const auto canonical = std::filesystem::weakly_canonical(full, ec);
    return slang::getU8Str(ec ? full : canonical);
}

/// The identifier at a location.
std::string identifierAt(const slang::SourceManager& sm, slang::SourceLocation loc) {
    const auto text = sm.getSourceText(loc.buffer());
    std::size_t e = loc.offset();
    while (e < text.size() && (std::isalnum(static_cast<unsigned char>(text[e])) || text[e] == '_' || text[e] == '$'))
        ++e;
    return std::string(text.substr(loc.offset(), e - loc.offset()));
}

/// Whether the text before a location (skipping whitespace) ends in '(' or ',': the start of an item in a port list.
bool afterListSeparator(const slang::SourceManager& sm, slang::SourceLocation loc) {
    const auto text = sm.getSourceText(loc.buffer());
    std::size_t i = loc.offset();
    while (i > 0 && std::isspace(static_cast<unsigned char>(text[i - 1])))
        --i;
    return i > 0 && (text[i - 1] == '(' || text[i - 1] == ',');
}

/// `!&(cnt)`, `~|x` after another unary operator (the CSI-2 receiver's iCEBreaker top): a unary
/// operator takes a primary, so (System)Verilog needs parentheses around the inner operation;
/// Yosys and Icarus accept it. The inner operation is parenthesized: `!(&(cnt))`.
std::vector<SourceEdit> unaryOperandEdits(const slang::SourceManager& sm, slang::SourceLocation loc) {
    const auto text = sm.getSourceText(loc.buffer());
    std::size_t i = loc.offset();
    if (i >= text.size())
        return {};
    std::size_t p = i;
    while (p > 0 && (text[p - 1] == ' ' || text[p - 1] == '\t'))
        --p;
    if (p == 0 || std::string_view("!~&|^-+").find(text[p - 1]) == std::string_view::npos)
        return {};
    // the inner unary operator: & | ^ ~& ~| ~^ ^~ ! ~
    std::size_t j = i;
    if (text[j] == '~' && j + 1 < text.size() && std::string_view("&|^").find(text[j + 1]) != std::string_view::npos)
        j += 2;
    else if (text[j] == '^' && j + 1 < text.size() && text[j + 1] == '~')
        j += 2;
    else if (std::string_view("&|^!~").find(text[j]) != std::string_view::npos)
        ++j;
    else
        return {};
    while (j < text.size() && (text[j] == ' ' || text[j] == '\t'))
        ++j;
    // its operand: a parenthesized expression, or a name with selects
    std::size_t end = j;
    auto skipGroup = [&](char open, char close) {
        int depth = 0;
        for (; end < text.size(); ++end) {
            if (text[end] == open)
                ++depth;
            else if (text[end] == close && --depth == 0) {
                ++end;
                return true;
            }
        }
        return false;
    };
    if (end < text.size() && text[end] == '(') {
        if (!skipGroup('(', ')'))
            return {};
    }
    else {
        const auto isName = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$' || c == '.' || c == '\''; };
        if (end >= text.size() || !isName(text[end]))
            return {};
        while (end < text.size() && isName(text[end]))
            ++end;
        while (end < text.size() && text[end] == '[')
            if (!skipGroup('[', ']'))
                return {};
    }
    const auto key = bufferKey(sm, loc.buffer());
    std::vector<SourceEdit> out;
    out.push_back({key, i, 0, "(", "FE-UNARY-OPERAND",
                   "a unary operator applied to another unary operation ('" + std::string(text.substr(p - 1, 1)) +
                       std::string(text.substr(i, end - i)) +
                       "'), which (System)Verilog does not allow: read with parentheses, as Yosys reads it",
                   "write the inner operation in parentheses to make the design portable", convertLocation(sm, loc)});
    out.push_back({key, end, 0, ")", "", "", "", {}});
    return out;
}

/// `default_nettype none` (or `timescale, `resetall) inside a module (MiSTVGA's dvi_tx_top.v, after
/// the port list): (System)Verilog allows compiler directives only outside design elements; Quartus
/// applies them from there on. The directive moves behind the module's `endmodule`, where it still
/// applies to the files after it.
std::vector<SourceEdit> directiveInModuleEdits(const slang::SourceManager& sm, slang::SourceLocation loc) {
    const auto text = sm.getSourceText(loc.buffer());
    std::size_t b = loc.offset();
    if (b >= text.size() || text[b] != '`')
        return {};
    std::size_t e = b;
    while (e < text.size() && text[e] != '\n' && text[e] != '\r' && !(text[e] == '/' && e + 1 < text.size() &&
                                                                         (text[e + 1] == '/' || text[e + 1] == '*')))
        ++e;
    std::string directive(text.substr(b, e - b));
    while (!directive.empty() && std::isspace(static_cast<unsigned char>(directive.back())) != 0)
        directive.pop_back();
    const std::string name = directive.substr(1, directive.find_first_of(" \t") == std::string::npos
                                                     ? std::string::npos
                                                     : directive.find_first_of(" \t") - 1);
    if (name != "default_nettype" && name != "timescale" && name != "resetall")
        return {};
    // the end of the enclosing design element: the next endmodule/endinterface/endpackage/endprogram
    std::size_t end = std::string_view::npos;
    for (const char* kw : {"endmodule", "endinterface", "endpackage", "endprogram"}) {
        for (std::size_t k = text.find(kw, e); k != std::string_view::npos; k = text.find(kw, k + 1)) {
            const std::size_t after = k + std::strlen(kw);
            const bool wordStart = k == 0 || (std::isalnum(static_cast<unsigned char>(text[k - 1])) == 0 && text[k - 1] != '_');
            const bool wordEnd = after >= text.size() || (std::isalnum(static_cast<unsigned char>(text[after])) == 0 && text[after] != '_');
            if (wordStart && wordEnd) {
                end = std::min(end, after);
                break;
            }
        }
    }
    if (end == std::string_view::npos)
        return {};
    const auto key = bufferKey(sm, loc.buffer());
    std::vector<SourceEdit> out;
    out.push_back({key, b, directive.size(), std::string(directive.size(), ' '), "FE-DIRECTIVE-IN-MODULE",
                   "compiler directive '" + directive + "' inside a design element, which (System)Verilog does not "
                       "allow: applied after the element ends (Quartus applies it from here on)",
                   "move the directive before the module to make the design portable", convertLocation(sm, loc)});
    out.push_back({key, end, 0, "\n" + directive + "\n", "", "", "", {}});
    return out;
}

/// `last_byte[i:0] == 0` in a for loop (the CSI-2 receiver's byte aligner): a part select
/// whose bounds are loop variables, which (System)Verilog does not allow (the width of a
/// part select is constant); Yosys accepts it, as every iteration has constant bounds.
/// Only as an operand of == or != (where a wider zero-extended value compares the same):
/// `name[a:b]` becomes `((name >> (b)) & ~({$bits(name){1'b1}} << ((a) - (b) + 1)))`.
std::optional<SourceEdit> variableRangeEdit(const slang::SourceManager& sm, slang::SourceLocation loc) {
    const auto text = sm.getSourceText(loc.buffer());
    std::size_t open = loc.offset();
    int depth = 0;
    for (; open > 0; --open) {
        const char c = text[open - 1];
        if (c == ']' || c == ')')
            ++depth;
        else if ((c == '[' || c == '(') && depth > 0)
            --depth;
        else if (c == '[')
            break;
        else if (c == ';' || c == '\n')
            return std::nullopt;
    }
    if (open == 0)
        return std::nullopt;
    --open; // the '['
    std::size_t close = open;
    depth = 0;
    std::size_t colon = std::string::npos;
    for (; close < text.size(); ++close) {
        const char c = text[close];
        if (c == '[' || c == '(' || c == '{')
            ++depth;
        else if (c == ']' || c == ')' || c == '}') {
            if (--depth == 0)
                break;
        }
        else if (c == ':' && depth == 1 && colon == std::string::npos)
            colon = close;
        else if (c == '+' || c == '-') {
            if (depth == 1 && close + 1 < text.size() && text[close + 1] == ':')
                return std::nullopt; // an indexed part select is fine
        }
    }
    if (close >= text.size() || colon == std::string::npos)
        return std::nullopt;
    std::size_t nameBegin = open;
    while (nameBegin > 0 && (std::isalnum(static_cast<unsigned char>(text[nameBegin - 1])) != 0 || text[nameBegin - 1] == '_'))
        --nameBegin;
    if (nameBegin == open || std::isdigit(static_cast<unsigned char>(text[nameBegin])) != 0)
        return std::nullopt;
    // an operand of == or !=
    std::size_t a = close + 1;
    while (a < text.size() && (text[a] == ' ' || text[a] == '\t'))
        ++a;
    std::size_t bf = nameBegin;
    while (bf > 0 && (text[bf - 1] == ' ' || text[bf - 1] == '\t'))
        --bf;
    const bool after = a + 1 < text.size() && (text.substr(a, 2) == "==" || text.substr(a, 2) == "!=") &&
                       (a + 2 >= text.size() || text[a + 2] != '=');
    const bool before = bf >= 2 && (text.substr(bf - 2, 2) == "==" || text.substr(bf - 2, 2) == "!=") &&
                        (bf < 3 || text[bf - 3] != '=');
    if (!after && !before)
        return std::nullopt;
    const std::string name(text.substr(nameBegin, open - nameBegin));
    const std::string hi(text.substr(open + 1, colon - open - 1));
    const std::string lo(text.substr(colon + 1, close - colon - 1));
    const std::string repl = "((" + name + " >> (" + lo + ")) & ~({$bits(" + name + "){1'b1}} << ((" + hi + ") - (" + lo +
                             ") + 1)))";
    return SourceEdit{bufferKey(sm, loc.buffer()), nameBegin, close + 1 - nameBegin, repl, "FE-VARIABLE-RANGE",
                      "part select '" + std::string(text.substr(nameBegin, close + 1 - nameBegin)) +
                          "' with bounds that are not constant, which (System)Verilog does not allow: compared as "
                          "the bits it selects, as Yosys reads it in an unrolled loop",
                      "use an indexed part select or a mask to make the design portable",
                      convertLocation(sm, slang::SourceLocation(loc.buffer(), nameBegin))};
}

std::vector<SourceEdit> quartusCompatEdits(const slang::Diagnostics& diags,
                                           std::span<const std::shared_ptr<slang::syntax::SyntaxTree>> trees,
                                           const slang::SourceManager& sm, const sast::RootSymbol& root) {
    using namespace slang::syntax;
    std::vector<SourceEdit> edits;
    // ---- nets assigned in procedural blocks ----
    std::map<std::uint32_t, std::vector<std::pair<std::size_t, std::string>>> netUses;
    std::vector<std::pair<slang::SourceLocation, std::string>> undeclared;
    std::vector<slang::SourceLocation> forwardDefparams;
    std::vector<slang::SourceLocation> portDefaults;
    std::vector<std::pair<slang::SourceLocation, slang::SourceLocation>> notAValue; // use, declaration
    for (const auto& d : diags) {
        const auto loc = sm.getFullyOriginalLoc(d.location);
        if (d.code == slang::diag::UsedBeforeDeclared)
            forwardDefparams.push_back(loc);
        if (d.code == slang::diag::DisallowedPortDefault)
            portDefaults.push_back(loc);
        if (d.code == slang::diag::NotAValue && !d.notes.empty())
            notAValue.emplace_back(loc, sm.getFullyOriginalLoc(d.notes.front().location));
        if (d.code == slang::diag::DirectiveInsideDesignElement)
            for (auto& x : directiveInModuleEdits(sm, loc))
                if (std::ranges::none_of(edits, [&](const SourceEdit& y) { return y.file == x.file && y.offset == x.offset; }))
                    edits.push_back(std::move(x));
        if (d.code == slang::diag::ConstEvalNonConstVariable)
            if (auto e = variableRangeEdit(sm, loc))
                if (std::ranges::none_of(edits, [&](const SourceEdit& y) { return y.file == e->file && y.offset == e->offset; }))
                    edits.push_back(std::move(*e));
        if (d.code == slang::diag::ExpectedExpression)
            if (auto e = unaryOperandEdits(sm, loc); !e.empty())
                for (auto& x : e)
                    if (std::ranges::none_of(edits, [&](const SourceEdit& y) { return y.file == x.file && y.offset == x.offset; }))
                        edits.push_back(std::move(x));
        if (d.code == slang::diag::AssignToNet) {
            if (auto id = identifierAt(sm, loc); !id.empty())
                netUses[loc.buffer().getId()].emplace_back(loc.offset(), std::move(id));
        }
        else if (d.code == slang::diag::UndeclaredIdentifier || d.code == slang::diag::TypoIdentifier) {
            if (auto id = identifierAt(sm, loc); !id.empty())
                undeclared.emplace_back(loc, std::move(id));
        }
        else if ((d.code == slang::diag::ExpectedFunctionPort || d.code == slang::diag::WireDataType) &&
                 identifierAt(sm, loc) == "wire" && afterListSeparator(sm, loc)) {
            // `function [9:0] f(wire signed [10:0] x)` (C64_MiSTer sid_tables.sv): a function
            // port is a variable; Quartus reads `wire` as an input of that type. The keyword
            // becomes spaces (an implicitly typed input)
            const auto key = bufferKey(sm, loc.buffer());
            if (std::ranges::none_of(edits, [&](const SourceEdit& e) { return e.file == key && e.offset == loc.offset(); }))
                edits.push_back({key, loc.offset(), 4, "    ", "FE-WIRE-FUNCTION-PORT",
                                 "function port declared as 'wire', which (System)Verilog does not allow: read as "
                                 "an input of that type, as Quartus does",
                                 "remove 'wire' (or write 'input') to make the design portable",
                                 convertLocation(sm, loc)});
        }
    }
    if (!netUses.empty()) {
        struct Decl {
            std::uint32_t buffer;
            std::size_t declOffset;
            std::string name;
            slang::SourceLocation loc;
            std::size_t editOffset, remove;
            std::string insert;
            bool inout = false;
            bool input = false;
        };
        std::vector<Decl> decls;
        const auto text = [&](slang::BufferID b) { return sm.getSourceText(b); };
        // `wire` -> `reg `
        const auto addWire = [&](slang::parsing::Token netType, const DeclaratorSyntax& d) {
            if (netType.kind != slang::parsing::TokenKind::WireKeyword || d.initializer)
                return;
            const auto k = sm.getFullyOriginalLoc(netType.location());
            const auto n = sm.getFullyOriginalLoc(d.name.location());
            if (k.buffer() == n.buffer())
                decls.push_back({n.buffer().getId(), n.offset(), std::string(d.name.valueText()), n, k.offset(), 4,
                                 "reg "});
        };
        // `output [7:0] x` (a net) -> `output reg [7:0] x`; `inout reg x` -> `output reg x`
        const auto addImplicit = [&](const VariablePortHeaderSyntax& h, const DeclaratorSyntax& d) {
            if (h.direction.kind == slang::parsing::TokenKind::InOutKeyword) {
                const auto k = sm.getFullyOriginalLoc(h.direction.location());
                const auto n = sm.getFullyOriginalLoc(d.name.location());
                if (k.buffer() != n.buffer())
                    return;
                const auto t = text(k.buffer());
                const std::size_t after = k.offset() + 5;
                const bool twoSpaces = after + 1 < t.size() && (t[after] == ' ' || t[after] == '\t') &&
                                       (t[after + 1] == ' ' || t[after + 1] == '\t');
                decls.push_back({n.buffer().getId(), n.offset(), std::string(d.name.valueText()), n, k.offset(),
                                 twoSpaces ? 6u : 5u, "output", true});
                return;
            }
            // `input reg x` driven in the module (nestang autofire.v): the module drives it, so it is
            // read as `output reg x`
            if (h.direction.kind == slang::parsing::TokenKind::InputKeyword && !h.varKeyword &&
                h.dataType->kind == SyntaxKind::RegType) {
                const auto k = sm.getFullyOriginalLoc(h.direction.location());
                const auto n = sm.getFullyOriginalLoc(d.name.location());
                if (k.buffer() != n.buffer())
                    return;
                const auto t = text(k.buffer());
                const std::size_t after = k.offset() + 5;
                const bool twoSpaces = after + 1 < t.size() && (t[after] == ' ' || t[after] == '\t') &&
                                       (t[after + 1] == ' ' || t[after + 1] == '\t');
                Decl decl{n.buffer().getId(), n.offset(), std::string(d.name.valueText()), n, k.offset(),
                          twoSpaces ? 6u : 5u, "output", false};
                decl.input = true;
                decls.push_back(std::move(decl));
                return;
            }
            if (h.varKeyword || h.dataType->kind != SyntaxKind::ImplicitType || !h.direction ||
                h.direction.kind == slang::parsing::TokenKind::InputKeyword) // an input stays an error
                return;
            const auto k = sm.getFullyOriginalLoc(h.direction.location());
            const auto n = sm.getFullyOriginalLoc(d.name.location());
            if (k.buffer() != n.buffer())
                return;
            const auto t = text(k.buffer());
            const std::size_t after = k.offset() + h.direction.rawText().size();
            std::size_t ws = 0;
            while (after + ws < t.size() && (t[after + ws] == ' ' || t[after + ws] == '\t'))
                ++ws;
            if (ws >= 5) // "output     x" -> "output reg  x": the same length
                decls.push_back({n.buffer().getId(), n.offset(), std::string(d.name.valueText()), n, after + 1, 4,
                                 "reg "});
            else
                decls.push_back({n.buffer().getId(), n.offset(), std::string(d.name.valueText()), n, after, 0,
                                 " reg"});
        };
        std::function<void(const SyntaxNode&)> walk = [&](const SyntaxNode& node) {
            if (node.kind == SyntaxKind::NetDeclaration) {
                const auto& nd = node.as<NetDeclarationSyntax>();
                if (!nd.strength && !nd.delay)
                    for (const auto* d : nd.declarators)
                        addWire(nd.netType, *d);
            }
            else if (node.kind == SyntaxKind::ImplicitAnsiPort) {
                const auto& ip = node.as<ImplicitAnsiPortSyntax>();
                if (ip.header->kind == SyntaxKind::NetPortHeader)
                    addWire(ip.header->as<NetPortHeaderSyntax>().netType, *ip.declarator);
                else if (ip.header->kind == SyntaxKind::VariablePortHeader)
                    addImplicit(ip.header->as<VariablePortHeaderSyntax>(), *ip.declarator);
            }
            else if (node.kind == SyntaxKind::PortDeclaration) {
                const auto& pd = node.as<PortDeclarationSyntax>();
                if (pd.header->kind == SyntaxKind::NetPortHeader)
                    for (const auto* d : pd.declarators)
                        addWire(pd.header->as<NetPortHeaderSyntax>().netType, *d);
            }
            for (std::size_t i = 0; i < node.getChildCount(); ++i)
                if (const auto* c = node.childNode(i))
                    walk(*c);
        };
        for (const auto& tree : trees)
            walk(tree->root());
        std::set<std::pair<std::uint32_t, std::size_t>> done;
        for (const auto& [buffer, list] : netUses)
            for (const auto& [offset, name] : list) {
                // the nearest declaration of the name before the use, else after it (a use before
                // the declaration is accepted, as by Quartus and Vivado)
                const Decl* best = nullptr;
                for (const auto& d : decls)
                    if (d.buffer == buffer && d.name == name && d.declOffset < offset &&
                        (!best || d.declOffset > best->declOffset))
                        best = &d;
                if (!best)
                    for (const auto& d : decls)
                        if (d.buffer == buffer && d.name == name && d.declOffset > offset &&
                            (!best || d.declOffset < best->declOffset))
                            best = &d;
                if (!best) {
                    // declared in a file included by the use's file (ports in an included header)
                    for (const auto& d : decls)
                        if (d.name == name && sm.getIncludedFrom(d.loc.buffer()).buffer().getId() == buffer) {
                            best = &d;
                            break;
                        }
                }
                if (!best || !done.emplace(buffer, best->editOffset).second)
                    continue;
                if (best->input)
                    edits.push_back({bufferKey(sm, best->loc.buffer()), best->editOffset, best->remove,
                                     best->insert, "FE-NET-PROCEDURAL-ASSIGN",
                                     "input port '" + name + "' is assigned in a procedural block, which "
                                     "(System)Verilog does not allow: read as an output driven by the module",
                                     "declare the port as 'output reg' to make the design portable",
                                     convertLocation(sm, best->loc)});
                else if (best->inout)
                    edits.push_back({bufferKey(sm, best->loc.buffer()), best->editOffset, best->remove,
                                     best->insert, "FE-NET-PROCEDURAL-ASSIGN",
                                     "inout port '" + name + "' is assigned in a procedural block, which "
                                     "(System)Verilog does not allow: read as an output driven by the module, as "
                                     "Quartus drives it (its value from outside is not analyzed)",
                                     "drive the port with a continuous assignment from a variable to make the "
                                     "design portable",
                                     convertLocation(sm, best->loc)});
                else
                    edits.push_back({bufferKey(sm, best->loc.buffer()), best->editOffset, best->remove,
                                     best->insert, "FE-NET-PROCEDURAL-ASSIGN",
                                     "net '" + name + "' is assigned in a procedural block, which (System)Verilog "
                                                      "does not allow: read as a variable, as Quartus does",
                                     "declare it as a variable (logic or reg) to make the design portable",
                                     convertLocation(sm, best->loc)});
            }
    }
    // ---- defparams naming an instance declared after them that slang cannot see yet (an
    // instance of an unknown module analyzed as a black box; Lattice SCUBA netlists put
    // defparam codeROM_0_0_0_3.INITVAL_00 = "..." before the DP8KC instance): every
    // defparam of the module moves to its end, as Verilog tools resolve them ----
    if (!forwardDefparams.empty()) {
        std::function<void(const SyntaxNode&)> walkModules = [&](const SyntaxNode& node) {
            if (node.kind == SyntaxKind::ModuleDeclaration) {
                const auto& md = node.as<ModuleDeclarationSyntax>();
                std::vector<const DefParamSyntax*> dps;
                bool forward = false;
                for (const auto* m : md.members) {
                    if (m->kind != SyntaxKind::DefParam)
                        continue;
                    const auto& dp = m->as<DefParamSyntax>();
                    const auto b = sm.getFullyOriginalLoc(dp.sourceRange().start());
                    const auto e = sm.getFullyOriginalLoc(dp.sourceRange().end());
                    if (b.buffer() != e.buffer())
                        return; // from a macro: left as it is
                    dps.push_back(&dp);
                    for (const auto& f : forwardDefparams)
                        if (f.buffer() == b.buffer() && f.offset() >= b.offset() && f.offset() < e.offset())
                            forward = true;
                }
                const auto end = sm.getFullyOriginalLoc(md.endmodule.location());
                if (!forward || dps.empty() || md.endmodule.isMissing())
                    return;
                const auto key = bufferKey(sm, end.buffer());
                const auto text = sm.getSourceText(end.buffer());
                std::string moved;
                for (const auto* dp : dps) {
                    const auto b = sm.getFullyOriginalLoc(dp->sourceRange().start());
                    const auto e = sm.getFullyOriginalLoc(dp->sourceRange().end());
                    if (b.buffer() != end.buffer())
                        return;
                    std::string stmt(text.substr(b.offset(), e.offset() - b.offset()));
                    // the statement becomes spaces (lines keep their numbers); its text, on one
                    // line, goes before endmodule
                    std::string blank = stmt;
                    for (char& c : blank)
                        if (c != '\n')
                            c = ' ';
                    for (char& c : stmt)
                        if (c == '\n' || c == '\r')
                            c = ' ';
                    edits.push_back({key, b.offset(), stmt.size(), blank, "", "", "", {}});
                    moved += stmt + " ";
                }
                edits.push_back({key, end.offset(), 0, moved, "FE-DEFPARAM-FORWARD",
                                 "defparam names an instance declared after it that is not elaborated yet (a "
                                 "black box): the module's defparams are read after its instances, as Verilog "
                                 "tools read them",
                                 "declare the instance before its defparams to make the design portable",
                                 convertLocation(sm, sm.getFullyOriginalLoc(dps.front()->sourceRange().start()))});
                return;
            }
            for (std::size_t i = 0; i < node.getChildCount(); ++i)
                if (const auto* c = node.childNode(i))
                    walkModules(*c);
        };
        for (const auto& tree : trees)
            walkModules(tree->root());
    }
    // ---- $size of an instance array (taxi: .PORTS($size(xfcp_sw_us)) with taxi_axis_if xfcp_sw_us[2]()):
    // Vivado evaluates it, slang does not take an instance array as a value. The call is replaced by the
    // size written in the declaration ([N] -> (N), [a:b] -> the number of elements) ----
    for (const auto& [use, decl] : notAValue) {
        if (use.buffer() != decl.buffer())
            continue;
        const auto text = sm.getSourceText(use.buffer());
        // the use: `$size ( name )`
        std::size_t b = use.offset();
        while (b > 0 && std::isspace(static_cast<unsigned char>(text[b - 1])))
            --b;
        if (b == 0 || text[b - 1] != '(')
            continue;
        --b;
        while (b > 0 && std::isspace(static_cast<unsigned char>(text[b - 1])))
            --b;
        if (b < 5 || text.substr(b - 5, 5) != "$size")
            continue;
        b -= 5;
        std::size_t e = use.offset();
        while (e < text.size() && (std::isalnum(static_cast<unsigned char>(text[e])) || text[e] == '_'))
            ++e;
        const std::string name(text.substr(use.offset(), e - use.offset()));
        while (e < text.size() && std::isspace(static_cast<unsigned char>(text[e])))
            ++e;
        if (e >= text.size() || text[e] != ')')
            continue;
        ++e;
        // the declaration: `name [ dims ]`
        std::size_t q = decl.offset();
        if (text.substr(q, name.size()) != name)
            continue;
        q += name.size();
        while (q < text.size() && std::isspace(static_cast<unsigned char>(text[q])))
            ++q;
        if (q >= text.size() || text[q] != '[')
            continue;
        int depth = 0;
        std::size_t close = q;
        for (; close < text.size(); ++close) {
            if (text[close] == '[')
                ++depth;
            else if (text[close] == ']' && --depth == 0)
                break;
        }
        if (close >= text.size())
            continue;
        std::string dim(text.substr(q + 1, close - q - 1));
        std::ranges::replace(dim, '\n', ' ');
        std::ranges::replace(dim, '\r', ' ');
        // a range a:b (a colon outside parentheses and not of a ?: )
        std::size_t colon = std::string::npos;
        int par = 0;
        int questions = 0;
        for (std::size_t i = 0; i < dim.size(); ++i) {
            if (dim[i] == '(' || dim[i] == '[' || dim[i] == '{')
                ++par;
            else if (dim[i] == ')' || dim[i] == ']' || dim[i] == '}')
                --par;
            else if (par == 0 && dim[i] == '?')
                ++questions;
            else if (par == 0 && dim[i] == ':') {
                if (questions > 0)
                    --questions;
                else
                    colon = i;
            }
        }
        std::string size;
        if (colon == std::string::npos)
            size = "(" + dim + ")";
        else {
            const std::string l = "(" + dim.substr(0, colon) + ")";
            const std::string r = "(" + dim.substr(colon + 1) + ")";
            size = "((" + l + " > " + r + ") ? (" + l + " - " + r + " + 1) : (" + r + " - " + l + " + 1))";
        }
        const slang::SourceLocation where(use.buffer(), b);
        edits.push_back({bufferKey(sm, use.buffer()), b, e - b, size, "FE-SIZE-INSTANCE-ARRAY",
                         "$size of the instance array '" + name + "', which (System)Verilog does not take as a value: "
                         "replaced by its size " + size + ", as Vivado evaluates it",
                         "", convertLocation(sm, where)});
    }
    // ---- a value on an output net port (`output wire led = 1'b0`, SERV's board tops): Yosys and
    // Vivado read it as a continuous assignment; the value moves to an assign after the header ----
    if (!portDefaults.empty()) {
        std::function<void(const SyntaxNode&)> walkPorts = [&](const SyntaxNode& node) {
            if (node.kind == SyntaxKind::ModuleDeclaration) {
                const auto& header = *node.as<ModuleDeclarationSyntax>().header;
                if (!header.ports || header.ports->kind != SyntaxKind::AnsiPortList || header.semi.isMissing())
                    return;
                const auto semi = sm.getFullyOriginalLoc(header.semi.location());
                std::string assigns;
                for (const auto* m : header.ports->as<AnsiPortListSyntax>().ports) {
                    if (m->kind != SyntaxKind::ImplicitAnsiPort)
                        continue;
                    const auto& port = m->as<ImplicitAnsiPortSyntax>();
                    const auto* init = port.declarator->initializer;
                    const auto& h = *port.header;
                    const auto dir = h.kind == SyntaxKind::NetPortHeader ? h.as<NetPortHeaderSyntax>().direction
                                     : h.kind == SyntaxKind::VariablePortHeader
                                         ? h.as<VariablePortHeaderSyntax>().direction
                                         : slang::parsing::Token();
                    if (!init || dir.kind != slang::parsing::TokenKind::OutputKeyword)
                        continue;
                    const auto b = sm.getFullyOriginalLoc(init->sourceRange().start());
                    const auto e = sm.getFullyOriginalLoc(init->sourceRange().end());
                    if (b.buffer() != semi.buffer() || e.buffer() != semi.buffer() ||
                        std::ranges::none_of(portDefaults, [&](const auto& l) { return l == b; }))
                        continue;
                    const auto text = sm.getSourceText(b.buffer());
                    std::string expr(text.substr(b.offset() + 1, e.offset() - b.offset() - 1)); // after '='
                    std::string blank(e.offset() - b.offset(), ' ');
                    for (std::size_t i = 0; i < blank.size(); ++i)
                        if (text[b.offset() + i] == '\n')
                            blank[i] = '\n';
                    std::ranges::replace(expr, '\n', ' ');
                    std::ranges::replace(expr, '\r', ' ');
                    const std::string name(port.declarator->name.valueText());
                    edits.push_back({bufferKey(sm, b.buffer()), b.offset(), blank.size(), blank,
                                     "FE-PORT-NET-DEFAULT",
                                     "output net port '" + name +
                                         "' with a value, which (System)Verilog does not allow: read as a "
                                         "continuous assignment, as synthesis tools do",
                                     "write 'assign " + name + " = ...;' in the module body to make the design "
                                     "portable",
                                     convertLocation(sm, b)});
                    assigns += " assign " + name + " =" + expr + ";";
                }
                if (!assigns.empty())
                    edits.push_back({bufferKey(sm, semi.buffer()), semi.offset() + 1, 0, assigns, "", "", "", {}});
                return;
            }
            for (std::size_t i = 0; i < node.getChildCount(); ++i)
                if (const auto* c = node.childNode(i))
                    walkPorts(*c);
        };
        for (const auto& tree : trees)
            walkPorts(tree->root());
    }
    // ---- names of generate blocks used in the enclosing module: their declarations are moved out ----
    if (!undeclared.empty()) {
        // the module bodies (one per definition and parameterization is enough: syntax is shared)
        std::vector<const sast::InstanceBodySymbol*> bodies;
        std::set<const sast::InstanceBodySymbol*> seenBodies;
        std::function<void(const sast::Symbol&, int)> visit = [&](const sast::Symbol& sym, int depth) {
            if (depth > 256)
                return;
            if (sym.kind == sast::SymbolKind::Instance) {
                const auto& body = sym.as<sast::InstanceSymbol>().body;
                if (seenBodies.insert(&body).second)
                    bodies.push_back(&body);
                for (const auto& m : body.members())
                    visit(m, depth + 1);
            }
            else if (sym.kind == sast::SymbolKind::GenerateBlock) {
                const auto& g = sym.as<sast::GenerateBlockSymbol>();
                if (!g.isUninstantiated)
                    for (const auto& m : g.members())
                        visit(m, depth + 1);
            }
            else if (sym.kind == sast::SymbolKind::GenerateBlockArray) {
                for (const auto* e : sym.as<sast::GenerateBlockArraySymbol>().entries)
                    visit(*e, depth + 1);
            }
        };
        for (const auto* top : root.topInstances)
            visit(*top, 0);
        std::set<const SyntaxNode*> hoisted;
        for (const auto& [loc, name] : undeclared) {
            for (const auto* body : bodies) {
                const auto* syn = body->getDefinition().getSyntax();
                if (!syn)
                    continue;
                const auto r = syn->sourceRange();
                const auto b = sm.getFullyOriginalLoc(r.start());
                const auto e = sm.getFullyOriginalLoc(r.end());
                if (b.buffer() != loc.buffer() || loc.offset() < b.offset() || loc.offset() > e.offset())
                    continue;
                // the declarations of the name in generate blocks directly in the module (either branch)
                std::vector<const sast::Symbol*> found;
                for (const auto& m : body->members())
                    if (m.kind == sast::SymbolKind::GenerateBlock)
                        if (const auto* d = m.as<sast::GenerateBlockSymbol>().find(name))
                            found.push_back(d);
                if (found.size() != 1 || !found.front()->getSyntax())
                    break;
                // the whole declaration (`reg [7:0] a, b;`) and the module item that holds the generate block
                const SyntaxNode* decl = found.front()->getSyntax()->parent;
                if (!decl || (decl->kind != SyntaxKind::DataDeclaration && decl->kind != SyntaxKind::NetDeclaration))
                    break;
                const SyntaxNode* item = decl;
                while (item->parent && item->parent->kind != SyntaxKind::ModuleDeclaration)
                    item = item->parent;
                if (!item->parent || !hoisted.insert(decl).second)
                    break;
                const auto dr = decl->sourceRange();
                const auto db = sm.getFullyOriginalLoc(dr.start());
                const auto de = sm.getFullyOriginalLoc(dr.end());
                const auto ib = sm.getFullyOriginalLoc(item->sourceRange().start());
                if (db.buffer() != loc.buffer() || de.buffer() != loc.buffer() || ib.buffer() != loc.buffer())
                    break;
                const auto t = sm.getSourceText(loc.buffer());
                std::string declText(t.substr(db.offset(), de.offset() - db.offset()));
                std::string blank = declText;
                for (auto& c : blank)
                    if (c != '\n' && c != '\r')
                        c = ' ';
                for (auto& c : declText)
                    if (c == '\n' || c == '\r')
                        c = ' ';
                const auto key = bufferKey(sm, loc.buffer());
                std::string names;
                const auto addNames = [&](const auto& declarators) {
                    for (const auto* d : declarators)
                        names += (names.empty() ? "" : ", ") + std::string(d->name.valueText());
                };
                if (decl->kind == SyntaxKind::DataDeclaration)
                    addNames(decl->as<DataDeclarationSyntax>().declarators);
                else
                    addNames(decl->as<NetDeclarationSyntax>().declarators);
                edits.push_back({key, db.offset(), blank.size(), blank, "", "", "", {}});
                edits.push_back({key, ib.offset(), 0, declText + " ", "FE-GENERATE-SCOPE",
                                 "'" + name + "' is used in the module but declared in a generate block: its "
                                              "declaration (" + names + ") is read in the module, as Quartus does",
                                 "declare it outside the generate block to make the design portable",
                                 convertLocation(sm, db)});
                break;
            }
        }
    }
    return edits;
}

class InstanceCollector {
public:
    InstanceCollector(const slang::SourceManager& sm, const FrontendInput& input) : sm_(sm), input_(input) {}

    std::size_t count() const noexcept { return count_; }

    InstanceInfo makeInstance(const sast::InstanceSymbol& inst, std::string_view parentPath) {
        input_.checkpoint();
        InstanceInfo info;
        info.hierPath = inst.getHierarchicalPath();
        // Display name relative to the parent instance, so generate scopes
        // stay visible: "g_bit[0].u_sync".
        if (!parentPath.empty() && info.hierPath.size() > parentPath.size() + 1 &&
            info.hierPath.starts_with(parentPath)) {
            info.name = info.hierPath.substr(parentPath.size() + 1);
        }
        else {
            info.name = info.hierPath;
        }
        info.definition = std::string(inst.getDefinition().name);
        info.location = convertLocation(sm_, inst.location);
        ++count_;
        collectScope(inst.body, info.hierPath, info.children);
        return info;
    }

private:
    void collectScope(const sast::Scope& scope, std::string_view parentPath,
                      std::vector<InstanceInfo>& out) {
        for (const auto& member : scope.members())
            collectSymbol(member, parentPath, out);
    }

    void collectSymbol(const sast::Symbol& sym, std::string_view parentPath,
                       std::vector<InstanceInfo>& out) {
        input_.checkpoint();
        switch (sym.kind) {
            case sast::SymbolKind::Instance:
                out.push_back(makeInstance(sym.as<sast::InstanceSymbol>(), parentPath));
                break;
            case sast::SymbolKind::InstanceArray:
                for (const auto* elem : sym.as<sast::InstanceArraySymbol>().elements)
                    collectSymbol(*elem, parentPath, out);
                break;
            case sast::SymbolKind::GenerateBlock: {
                const auto& block = sym.as<sast::GenerateBlockSymbol>();
                if (!block.isUninstantiated)
                    collectScope(block, parentPath, out);
                break;
            }
            case sast::SymbolKind::GenerateBlockArray:
                for (const auto* entry : sym.as<sast::GenerateBlockArraySymbol>().entries)
                    collectSymbol(*entry, parentPath, out);
                break;
            default:
                break;
        }
    }

    const slang::SourceManager& sm_;
    const FrontendInput& input_;
    std::size_t count_ = 0;
};

Result<FrontendOutput> SlangFrontend::elaborate(const FrontendInput& input, DiagnosticSink& sink) {
    return detail::elaborateVerilog(input, sink, nullptr);
}

} // namespace

Result<FrontendOutput> detail::elaborateVerilog(const FrontendInput& input, DiagnosticSink& sink,
                                                const VerilogMixedOptions* mixed) {
    input.checkpoint();
    const auto& search = input.verilogLibrarySearch;
    if (input.sourceFiles.empty() && input.verilogLibraryFiles.empty() &&
        (search.directories.empty() || input.top.empty())) {
        return Diagnostic{"FE-NO-SOURCES", Severity::Error, "no HDL source files were given", {}, {}};
    }

    // Check files up front so a missing file gets a precise diagnostic.
    std::vector<std::string> paths;
    std::vector<std::string> keywordPatterns;
    auto sourcePaths = input.sourceFiles;
    sourcePaths.insert(sourcePaths.end(), input.verilogLibraryFiles.begin(), input.verilogLibraryFiles.end());
    for (const auto& file : sourcePaths) {
        input.checkpoint();
        if (auto error = checkSourceFile(file))
            return std::move(*error);
        std::error_code ec;
        const auto absolute = std::filesystem::absolute(file, ec);
        if (ec)
            return sourceFileReadError(file, ec.message());
        const auto canonical = std::filesystem::weakly_canonical(absolute, ec);
        if (ec)
            return sourceFileReadError(file, ec.message());
        paths.push_back(toUtf8(canonical));
        if (auto pattern = keywordPattern(canonical, sink))
            keywordPatterns.push_back(std::move(*pattern));
    }
    for (const auto& dir : input.includeDirs) {
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) {
            sink.report({"FE-INCDIR-NOT-FOUND", Severity::Warning,
                         "include directory not found: " + toUtf8(dir), {}, {}});
        }
    }

    std::vector<std::filesystem::path> searchDirectories;
    for (const auto& dir : search.directories) {
        input.checkpoint();
        std::error_code ec;
        if (std::filesystem::is_directory(dir, ec))
            searchDirectories.push_back(dir);
        else
            sink.report({"FE-LIBDIR-NOT-FOUND", Severity::Warning,
                         "cannot search Verilog library directory: " + toUtf8(dir), {toUtf8(dir)}, {}});
    }
    const std::array<std::string, 2> defaultExtensions{".v", ".sv"};
    const std::span<const std::string> extensions = search.extensions.empty()
        ? std::span<const std::string>(defaultExtensions) : std::span<const std::string>(search.extensions);

    slang::parsing::PreprocessorOptions ppOptions;
    slang::ast::CompilationOptions compOptions;
    // slang's default (131072) guards against runaway generate loops; large
    // flat designs (a 300k-iteration generate) legitimately need more.
    compOptions.maxGenerateSteps = 1U << 24;
    // Design elements without `timescale next to ones with it are accepted
    // (as by FPGA tools): they get 1ns/1ps. The generated mixed-language
    // wrapper relies on this as well.
    compOptions.defaultTimeScale = slang::TimeScale(
        slang::TimeScaleValue(slang::TimeUnit::Nanoseconds, slang::TimeScaleMagnitude::One),
        slang::TimeScaleValue(slang::TimeUnit::Picoseconds, slang::TimeScaleMagnitude::One));
    // Vivado and Quartus accept a net used before its declaration (implicit
    // forward reference, common in vendor IP such as ADI's axi_ad9361)
    compOptions.flags |= sast::CompilationFlags::AllowUseBeforeDeclare;
    // Vivado accepts hierarchical names in constant expressions: a parameter of
    // an interface instance (taxi: .DATA_W(axis_qsfp_tx[0].DATA_W))
    compOptions.flags |= sast::CompilationFlags::AllowHierarchicalConst;
    // every error is reported (and corrected by quartusCompatEdits), not only the first 64
    compOptions.errorLimit = 100000;
    for (const auto& def : input.defines)
        ppOptions.predefines.push_back(def.value ? def.name + "=" + *def.value : def.name);
    for (const auto& dir : input.includeDirs)
        ppOptions.additionalIncludePaths.push_back(dir);

    bool svKeywordMapping = false;
    switch (input.language) {
        case LanguageStd::Verilog2001:
        case LanguageStd::Verilog2005: {
            ppOptions.languageVersion = slang::LanguageVersion::v1364_2005;
            compOptions.languageVersion = slang::LanguageVersion::v1364_2005;
            // Restrict keywords per file so that e.g. a Verilog net named
            // `logic` or `bit` is not mistaken for a SystemVerilog keyword.
            auto kw = input.language == LanguageStd::Verilog2001
                          ? slang::parsing::KeywordVersion::v1364_2001
                          : slang::parsing::KeywordVersion::v1364_2005;
            for (const auto& p : keywordPatterns)
                ppOptions.keywordMapping.emplace_back(p, kw);
            break;
        }
        case LanguageStd::SystemVerilog2017:
            ppOptions.languageVersion = slang::LanguageVersion::v1800_2017;
            compOptions.languageVersion = slang::LanguageVersion::v1800_2017;
            // as in Vivado (file type Verilog for .v): a .v file of a SystemVerilog
            // project keeps the Verilog-2005 keywords, so a port named `int` or
            // `logic` there is an identifier (the Loongson NSCSCC mycpu_top.v)
            // (every source and every file it includes is mapped below, after the
            // includes are known: slang's keyword stack stays balanced only for
            // mapped buffers, an unmapped include inside an unmapped include pops
            // the includer's entry)
            svKeywordMapping = true;
            break;
    }
    if (mixed) {
        compOptions.flags |= sast::CompilationFlags::IgnoreUnknownModules;
        for (const auto& t : mixed->tops)
            compOptions.topModules.emplace(t);
    }
    else if (!input.top.empty()) {
        compOptions.topModules.emplace(input.top);
    }
    for (const auto& [name, value] : input.topParameters)
        compOptions.paramOverrides.push_back(name + "=" + value);

    // compiled once, or again with the corrections of quartusCompatEdits
    std::map<std::string, std::string> overrides;
    std::vector<SourceEdit> appliedEdits;
    const auto basePpOptions = ppOptions;
    std::unique_ptr<slang::SourceManager> sourceManagerOwner;
    std::unique_ptr<sast::Compilation> compilationOwner;
    std::vector<std::filesystem::path> searchedFiles;
    for (int pass = 0;; ++pass) {
        input.checkpoint();
    ppOptions = basePpOptions;
    sourceManagerOwner = std::make_unique<slang::SourceManager>();
    auto& sourceManager = *sourceManagerOwner;
    CollectingDiagnosticSink silent;
    std::map<std::string, std::string> includedBy;
    preloadNonUtf8(input, paths, sourceManager, pass ? silent : sink,
                   svKeywordMapping ? &includedBy : nullptr, &overrides);
    if (svKeywordMapping)
        mapSystemVerilogKeywords(ppOptions, input, keywordPatterns, includedBy);

    slang::Bag options;
    options.set(ppOptions);
    // "// synthesis translate_off" ... "translate_on" and the vendor variants (as
    // the VHDL lexer): synthesis tools skip that code (ao486_MiSTer: a simulation-only
    // cpu_export instance in pipeline.v)
    slang::parsing::LexerOptions lexOptions;
    for (const char* prefix : {"synthesis", "synopsys", "pragma", "xilinx", "altera", "intel", "exemplar", "cadence"}) {
        lexOptions.commentHandlers[prefix]["translate_off"] = {slang::parsing::CommentHandler::TranslateOff,
                                                               "translate_on"};
        lexOptions.commentHandlers[prefix]["synthesis_off"] = {slang::parsing::CommentHandler::TranslateOff,
                                                               "synthesis_on"};
    }
    lexOptions.commentHandlers["rtl_synthesis"]["off"] = {slang::parsing::CommentHandler::TranslateOff, "on"};
    options.set(lexOptions);
    options.set(compOptions);
    const std::vector<std::string_view> pathViews(paths.begin(), paths.end());
    const std::span<const std::string_view> allPaths(pathViews);
    const auto directPaths = allPaths.first(input.sourceFiles.size());
    const auto libraryPaths = allPaths.subspan(input.sourceFiles.size());
    // Slang also resolves includes that the encoding pre-scan cannot see,
    // such as names supplied by macros. Keep their paths across retries.
    const auto recordInputs = [&] {
        if (input.frontendInputs) {
            for (const auto buffer : sourceManager.getAllBuffers()) {
                const auto& path = sourceManager.getFullPath(buffer);
                if (path.is_absolute())
                    input.frontendInputs->insert(path);
            }
        }
    };
    slang::driver::SourceLoader::SyntaxTreeList trees;
    const auto addTree = [&](slang::syntax::SyntaxTree::TreeOrError tree, bool library) -> std::optional<Diagnostic> {
        if (!tree) {
            recordInputs();
            const auto& [error, path] = tree.error();
            return sourceFileReadError(fromUtf8(path), error.message());
        }
        (*tree)->isLibraryUnit = library;
        trees.push_back(std::move(*tree));
        return std::nullopt;
    };
    // Direct sources share preprocessor state. Each -v input has its own compilation unit.
    if (!directPaths.empty())
        if (auto error = addTree(slang::syntax::SyntaxTree::fromFiles(directPaths, sourceManager, options), false))
            return std::move(*error);
    if (!libraryPaths.empty()) {
        std::set<std::string_view> loaded(directPaths.begin(), directPaths.end());
        for (const auto path : libraryPaths) {
            input.checkpoint();
            if (loaded.insert(path).second)
                if (auto error = addTree(slang::syntax::SyntaxTree::fromFile(path, sourceManager, options), true))
                    return std::move(*error);
        }
    }
    searchedFiles.clear();
    if (!searchDirectories.empty()) {
        std::set<std::filesystem::path> units(sourcePaths.begin(), sourcePaths.end());
        for (const auto& path : paths)
            units.insert(fromUtf8(path));
        auto searchOptions = options;
        auto& searchPp = searchOptions.insertOrGet<slang::parsing::PreprocessorOptions>();
        std::optional<Diagnostic> searchError;
        // Basic VHDL identifiers are case insensitive, even on a case-sensitive
        // volume. Index names lazily and only open files selected for elaboration.
        const auto folded = [](std::string value) {
            for (auto& c : value)
                if (c >= 'A' && c <= 'Z')
                    c = static_cast<char>(c - 'A' + 'a');
            return value;
        };
        using DirectoryIndex = std::multimap<std::string, std::filesystem::path>;
        std::map<std::filesystem::path, DirectoryIndex> indexes;
        const auto lookupVhdl = [&](const std::filesystem::path& dir, const std::string& filename)
            -> std::filesystem::path {
            auto [index, inserted] = indexes.try_emplace(dir);
            if (inserted) {
                std::error_code ec;
                for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                    input.checkpoint();
                    index->second.emplace(folded(toUtf8(it->path().filename())), it->path());
                }
                if (ec) {
                    searchError = detail::sourceFileReadError(dir, ec.message());
                    return {};
                }
            }
            const auto [first, last] = index->second.equal_range(folded(filename));
            if (first == last)
                return {};
            if (std::next(first) != last) {
                searchError = Diagnostic{"FE-LIBRARY-AMBIGUOUS", Severity::Error,
                    "multiple files match VHDL library lookup '" + filename + "' ignoring case in " + toUtf8(dir),
                    {toUtf8(dir)}, {}};
                return {};
            }
            return first->second;
        };
        // Slang invokes this callback serially. Each buffer is parsed with the
        // mapping for its own compilation unit immediately after the callback.
        const auto findLibrary = [&](std::string_view name, bool vhdl) -> slang::SourceBuffer {
            input.checkpoint();
            if (searchError || name.empty() || name == "." || name == ".." ||
                name.find_first_of("/\\:") != std::string_view::npos)
                return {};
            for (const auto& dir : searchDirectories) {
                for (const auto& ext : extensions) {
                    const auto filename = std::string(name) + ext;
                    const auto candidate = vhdl ? lookupVhdl(dir, filename) : dir / fromUtf8(filename);
                    if (searchError)
                        return {};
                    if (candidate.empty())
                        continue;
                    std::error_code ec;
                    const auto status = std::filesystem::status(candidate, ec);
                    if (status.type() == std::filesystem::file_type::not_found ||
                        ec == std::errc::no_such_file_or_directory || ec == std::errc::not_a_directory)
                        continue;
                    if (ec || !std::filesystem::is_regular_file(status)) {
                        searchError = detail::sourceFileReadError(candidate, ec ? ec.message() : "expected a regular HDL file");
                        return {};
                    }
                    const auto canonical = std::filesystem::canonical(candidate, ec);
                    if (ec) {
                        searchError = detail::sourceFileReadError(candidate, ec.message());
                        return {};
                    }
                    if (!units.insert(canonical).second)
                        return {};
                    if (input.frontendInputs)
                        input.frontendInputs->insert(candidate);
                    std::map<std::string, std::string> libraryIncludes;
                    preloadNonUtf8(input, {toUtf8(canonical)}, sourceManager, pass ? silent : sink,
                                   svKeywordMapping ? &libraryIncludes : nullptr, &overrides);
                    std::vector<std::string> patterns;
                    if (auto pattern = keywordPattern(canonical, pass ? silent : sink))
                        patterns.push_back(std::move(*pattern));
                    searchPp.keywordMapping.clear();
                    if (svKeywordMapping)
                        mapSystemVerilogKeywords(searchPp, input, patterns, libraryIncludes);
                    else if (!patterns.empty())
                        searchPp.keywordMapping.emplace_back(patterns.front(),
                            input.language == LanguageStd::Verilog2001
                                ? slang::parsing::KeywordVersion::v1364_2001
                                : slang::parsing::KeywordVersion::v1364_2005);
                    if (auto buffer = sourceManager.readSource(canonical)) {
                        searchedFiles.push_back(canonical);
                        return *buffer;
                    }
                    else {
                        searchError = detail::sourceFileReadError(candidate, buffer.error().message());
                        return {};
                    }
                }
            }
            return {};
        };
        const bool searchTop = !input.top.empty() &&
            (!mixed || std::ranges::find(mixed->tops, input.top) != mixed->tops.end());
        const bool searchVhdl = mixed && !mixed->libraryLookups.empty();
        if (searchTop || searchVhdl) {
            std::set<std::string> declared;
            bool topDeclared = false;
            const auto recordDeclaration = [&](std::string_view name) {
                topDeclared |= name == input.top;
                if (searchVhdl)
                    declared.insert(folded(std::string(name)));
            };
            for (const auto& tree : trees)
                tree->getMetadata().visitDeclaredSymbols(recordDeclaration);
            const auto seed = [&](const std::string& name, bool vhdl) {
                if (auto buffer = findLibrary(name, vhdl)) {
                    auto tree = slang::syntax::SyntaxTree::fromBuffer(buffer, sourceManager, searchOptions);
                    tree->isLibraryUnit = true;
                    tree->getMetadata().visitDeclaredSymbols(recordDeclaration);
                    trees.push_back(std::move(tree));
                }
            };
            if (searchTop && !topDeclared)
                seed(input.top, false);
            if (searchVhdl)
                for (const auto& name : mixed->libraryLookups)
                    if (!declared.contains(folded(name)))
                        seed(name, true);
        }
        slang::driver::SourceLoader::loadTrees(trees, [&](std::string_view name) {
            return findLibrary(name, false);
        }, sourceManager, searchOptions);
        if (searchError) {
            recordInputs();
            return std::move(*searchError);
        }
    }
    compilationOwner = std::make_unique<sast::Compilation>(options);
    for (const auto& tree : trees)
        compilationOwner->addSyntaxTree(tree);
    recordInputs();
    input.checkpoint();
    (void)compilationOwner->getRoot();
    input.checkpoint();
    if (pass < 3) {
        const auto& diagnostics = compilationOwner->getAllDiagnostics();
        input.checkpoint();
        auto edits = quartusCompatEdits(diagnostics, compilationOwner->getSyntaxTrees(), sourceManager,
                                        compilationOwner->getRoot());
        // per file, from the end: earlier offsets stay valid
        std::ranges::sort(edits, [](const SourceEdit& x, const SourceEdit& y) {
            return x.file != y.file ? x.file < y.file : x.offset > y.offset;
        });
        bool changed = false;
        for (const auto& e : edits) {
            auto it = overrides.find(e.file);
            if (it == overrides.end())
                for (auto buf : sourceManager.getAllBuffers())
                    if (bufferKey(sourceManager, buf) == e.file) {
                        auto t = std::string(sourceManager.getSourceText(buf));
                        while (!t.empty() && t.back() == '\0')
                            t.pop_back();
                        it = overrides.emplace(e.file, std::move(t)).first;
                        break;
                    }
            if (it == overrides.end() || e.offset + e.remove > it->second.size())
                continue;
            it->second.replace(e.offset, e.remove, e.insert);
            appliedEdits.push_back(e);
            changed = true;
        }
        if (changed)
            continue;
    }
    break;
    }
    auto& sourceManager = *sourceManagerOwner;
    auto& compilation = *compilationOwner;
    const auto& root = compilation.getRoot();
    for (const auto& e : appliedEdits)
        if (!e.code.empty())
            sink.report({e.code, Severity::Warning, e.message, e.where,
                         e.note.empty() ? std::vector<std::string>{} : std::vector<std::string>{e.note}});

    const auto& slangDiags = compilation.getAllDiagnostics();
    input.checkpoint();
    std::vector<UnusedRange> unused;
    for (const auto* def : compilation.getUnreferencedDefinitions()) {
        const auto* syn = def->getSyntax();
        if (!syn)
            continue;
        const auto r = syn->sourceRange();
        const auto b = sourceManager.getFullyOriginalLoc(r.start());
        const auto e = sourceManager.getFullyOriginalLoc(r.end());
        if (b.buffer() == e.buffer())
            unused.push_back({b.buffer(), b.offset(), e.offset(), std::string(def->name)});
    }
    ConstantBranches branches;
    if (std::ranges::any_of(slangDiags, [](const slang::Diagnostic& d) { return d.isError(); })) {
        ConstantBranchCollector collector(sourceManager, branches);
        root.visit(collector);
    }
    const bool hdlErrors = reportSlangDiagnostics(slangDiags, sourceManager, sink,
                                                  mixed ? &mixed->lenientModules : nullptr,
                                                  input.top.empty() && !mixed ? nullptr : &unused,
                                                  &compilation.getParseDiagnostics(), &branches);

    FrontendOutput output;
    ElaborationSummary& summary = output.summary;

    std::set<std::string> files;
    for (auto buffer : sourceManager.getAllBuffers()) {
        const auto& full = sourceManager.getFullPath(buffer);
        // Match recordInputs: disk files and decoded file overrides have
        // absolute paths. Command-line macro buffers have synthetic names.
        if (full.is_absolute())
            files.insert(toUtf8(full));
    }
    summary.parsedFiles.assign(files.begin(), files.end());
    summary.searchedVerilogLibraryFiles = std::move(searchedFiles);

    for (const auto* sym : compilation.getDefinitions()) {
        if (sym->kind != sast::SymbolKind::Definition)
            continue; // primitives etc. are not reported in stage 1
        const auto& def = sym->as<sast::DefinitionSymbol>();
        summary.definitions.push_back(
            {std::string(def.name), std::string(def.getKindString()), convertLocation(sourceManager, def.location)});
        if (mixed && mixed->moduleParams) {
            auto& names = (*mixed->moduleParams)[std::string(def.name)];
            for (const auto& p : def.parameters)
                if (!p.isLocalParam)
                    names.emplace_back(p.name);
        }
    }
    std::ranges::sort(summary.definitions, {}, &DefinitionInfo::name);

    InstanceCollector collector(sourceManager, input);
    for (const auto* top : root.topInstances)
        summary.topInstances.push_back(collector.makeInstance(*top, {}));
    summary.instanceCount = collector.count();

    if (hdlErrors) {
        sink.report({"IR-SKIPPED", Severity::Info,
                     "RTL extraction skipped because the HDL sources contain errors", {}, {}});
    }
    else {
        detail::IrBuilder builder(sourceManager, sink, input);
        if (mixed)
            builder.setVendorModels(mixed->lenientModules);
        if (mixed) {
            builder.setForeignDefinitions(mixed->foreignModules, mixed->vhdlPorts, mixed->vhdlInputWidths);
            builder.setBlackBoxUnknown(mixed->blackBoxUnknown);
        }
        output.design = builder.build(root);
    }
    input.checkpoint();
    return output;
}

std::unique_ptr<IFrontend> makeSlangFrontend() {
    return std::make_unique<SlangFrontend>();
}

} // namespace opencdc::frontend
