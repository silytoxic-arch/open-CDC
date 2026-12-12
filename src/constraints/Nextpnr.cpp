#include "constraints/Nextpnr.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <locale>
#include <optional>
#include <regex>
#include <sstream>
#include <vector>

namespace opencdc::constraints {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool endsWith(std::string_view name, std::string_view ext) {
    return name.size() > ext.size() && lower(name.substr(name.size() - ext.size())) == ext;
}

std::optional<double> number(std::string_view s) {
    // Floating-point from_chars is unavailable in some supported Apple libc++
    // versions. Keep parsing locale-independent and consume the whole token.
    if (s.empty() || s.front() == '+')
        return std::nullopt;
    std::istringstream input{std::string(s)};
    input.imbue(std::locale::classic());
    double v = 0;
    input >> std::noskipws >> v;
    if (input.fail() || !input.eof() || !std::isfinite(v))
        return std::nullopt;
    return v;
}

std::optional<double> periodNs(std::string_view frequency) {
    const auto mhz = number(frequency);
    if (!mhz || *mhz <= 0)
        return std::nullopt;
    const double period = 1000.0 / *mhz;
    return std::isfinite(period) && period > 0 ? std::optional(period) : std::nullopt;
}

std::vector<std::string> lines(std::string_view t) {
    std::vector<std::string> out;
    std::string cur;
    for (const char c : t) {
        if (c == '\n') {
            out.push_back(std::move(cur));
            cur.clear();
        }
        else if (c != '\r')
            cur += c;
    }
    out.push_back(std::move(cur));
    return out;
}

/// One logical Python statement. Strip comments and mask string literals in
/// the code used to detect calls, without evaluating the script.
struct PythonStatement {
    std::uint32_t line = 0;
    bool indented = false;
    bool malformed = false;
    std::string source;
    std::string code;

    bool append(std::string_view text) {
        std::size_t end = text.size();
        for (std::size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            if (quote) {
                if (escaped) {
                    escaped = false;
                }
                else if (c == '\\') {
                    escaped = true;
                }
                else if (c == quote && (!triple || isTriple(text, i, quote))) {
                    if (triple)
                        i += 2;
                    quote = 0;
                }
                continue;
            }
            if (c == '#') {
                end = i;
                break;
            }
            if (c == '"' || c == '\'') {
                code += ' ';
                quote = c;
                triple = isTriple(text, i, c);
                if (triple)
                    i += 2;
                continue;
            }
            if (c == '(' || c == '[' || c == '{')
                closings.push_back(c == '(' ? ')' : c == '[' ? ']' : '}');
            else if (c == ')' || c == ']' || c == '}') {
                if (closings.empty() || closings.back() != c)
                    malformed = true;
                else
                    closings.pop_back();
            }
            code += c;
        }

        const bool joinsNextLine = !quote && end == text.size() && text.ends_with('\\');
        if (joinsNextLine) {
            --end;
            code.pop_back();
        }
        source.append(text.substr(0, end));
        source += '\n';
        code += '\n';
        if (quote && !triple && !escaped)
            malformed = true;
        escaped = false;
        return malformed || (!quote && closings.empty() && !joinsNextLine);
    }

private:
    static bool isTriple(std::string_view text, std::size_t i, char c) {
        return i + 2 < text.size() && text[i + 1] == c && text[i + 2] == c;
    }

    std::vector<char> closings;
    char quote = 0;
    bool triple = false;
    bool escaped = false;
};

} // namespace

bool isPcfFile(std::string_view fileName) {
    return endsWith(fileName, ".pcf");
}

bool isNextpnrScript(std::string_view fileName) {
    return endsWith(fileName, ".py");
}

std::vector<NextpnrClock> pcfClocks(std::string_view input, const std::string& fileName, DiagnosticSink& sink) {
    std::vector<NextpnrClock> clocks;
    std::uint32_t n = 0;
    for (const auto& l : lines(input)) {
        ++n;
        std::istringstream ws(l.substr(0, l.find('#')));
        std::vector<std::string> words;
        for (std::string w; ws >> w;)
            words.push_back(w);
        if (!words.empty() && words[0] == "set_frequency") {
            const auto period = words.size() == 3 ? periodNs(words[2]) : std::nullopt;
            if (!period)
                sink.report({"CON-NEXTPNR-PARSE", Severity::Warning,
                             "set_frequency: expected set_frequency <net> <MHz>", {fileName, n, 0}, {}});
            else
                clocks.push_back({std::move(words[1]), *period, n});
        }
    }
    return clocks;
}

std::vector<NextpnrClock> nextpnrScriptClocks(std::string_view input, const std::string& fileName, DiagnosticSink& sink) {
    static const std::regex call(
        R"clock(^ctx\s*\.\s*addClock\s*\(\s*(?:"((?:[^"\\\r\n]|\\[\\"'])+)"|'((?:[^'\\\r\n]|\\[\\"'])+)')\s*,\s*([0-9.eE+-]+)\s*,?\s*\)\s*;?\s*$)clock");
    static const std::regex clockIdentifier(R"(\baddClock\b)");
    const auto source = lines(input);
    std::vector<NextpnrClock> clocks;
    PythonStatement statement;
    std::uint32_t other = 0;
    const auto emit = [&](bool complete) {
        std::smatch m;
        if (!std::regex_search(statement.code, clockIdentifier)) {
            ++other;
        }
        else if (complete && !statement.malformed && !statement.indented &&
                 std::regex_match(statement.source, m, call)) {
            const auto period = periodNs(m[3].str());
            if (!period)
                sink.report({"CON-NEXTPNR-PARSE", Severity::Warning, "ctx.addClock: the frequency cannot define a finite positive period",
                             {fileName, statement.line, 0}, {}});
            else {
                auto net = m[1].matched ? m[1].str() : m[2].str();
                // The literal matcher accepts escaped quotes and backslashes.
                for (auto escape = net.find('\\'); escape != std::string::npos; escape = net.find('\\', escape + 1))
                    net.erase(escape, 1);
                clocks.push_back({std::move(net), *period, statement.line});
            }
        }
        else if (statement.indented)
            sink.report({"CON-NEXTPNR-PARSE", Severity::Warning,
                         "ctx.addClock is inside a Python block; its execution is unverified",
                         {fileName, statement.line, 0}, {}});
        else
            sink.report({"CON-NEXTPNR-PARSE", Severity::Warning,
                         "expected a standalone top-level ctx.addClock call with a literal net and frequency",
                         {fileName, statement.line, 0}, {}});
    };
    for (std::uint32_t i = 0; i < source.size(); ++i) {
        const auto& line = source[i];
        if (!statement.line) {
            const auto start = line.find_first_not_of(" \t\f");
            if (start == std::string::npos || line[start] == '#')
                continue;
            statement.line = i + 1;
            statement.indented = start != 0;
        }
        if (statement.append(line)) {
            emit(true);
            statement = {};
        }
    }
    if (statement.line)
        emit(false);
    if (other > 0)
        sink.report({"CON-NEXTPNR-IGNORED", Severity::Info,
                     std::to_string(other) + " statement(s) of the nextpnr script other than ctx.addClock are not read",
                     {fileName, 0, 0}, {}});
    return clocks;
}

} // namespace opencdc::constraints
