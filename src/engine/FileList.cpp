#include "engine/FileList.h"

#include "core/PathUtil.h"

#include <algorithm>
#include <cctype>
#include <deque>
#include <fstream>
#include <string_view>
#include <utility>

namespace opencdc::engine {

namespace {

std::filesystem::path canonicalOf(const std::filesystem::path& p) {
    std::error_code ec;
    auto c = std::filesystem::weakly_canonical(p, ec);
    return ec ? p.lexically_normal() : c;
}

bool isSpace(char c) {
    return std::string_view(" \t\r\f\v").find(c) != std::string_view::npos;
}

bool escapedCharacter(std::string_view text, std::size_t pos, bool quoted) {
    if (text[pos] != '\\' || pos + 1 == text.size())
        return false;
    const auto next = text[pos + 1];
    return next == '"' || (!quoted && isSpace(next));
}

enum class Separator { Whitespace, Plus };

struct Tokens {
    std::vector<std::string_view> values;
    bool unterminatedQuote = false;
};

// Keep the original spelling of each token. Paths remove the quoting, while Verilog macro values retain it.
Tokens splitTokens(std::string_view text, Separator separator, const ProjectInputReader* reader) {
    Tokens tokens;
    std::size_t start = 0;
    bool quoted = false;
    const auto append = [&](std::size_t end) {
        if (end != start)
            tokens.values.push_back(text.substr(start, end - start));
    };
    std::size_t nextCheckpoint = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (reader && i >= nextCheckpoint) {
            reader->checkpoint();
            nextCheckpoint = i + 4096;
        }
        const auto c = text[i];
        if (escapedCharacter(text, i, quoted)) {
            ++i;
            continue;
        }
        if (c == '"') {
            quoted = !quoted;
            continue;
        }
        if (quoted)
            continue;
        if (separator == Separator::Whitespace && ((c == '#' && i == start) || text.substr(i, 2) == "//")) {
            append(i);
            return tokens;
        }
        if (separator == Separator::Whitespace ? isSpace(c) : c == '+') {
            append(i);
            start = i + 1;
        }
    }
    append(text.size());
    tokens.unterminatedQuote = quoted;
    return tokens;
}

std::string pathText(std::string_view word, const ProjectInputReader* reader) {
    std::string path;
    path.reserve(word.size());
    bool quoted = false;
    std::size_t nextCheckpoint = 0;
    for (std::size_t i = 0; i < word.size(); ++i) {
        if (reader && i >= nextCheckpoint) {
            reader->checkpoint();
            nextCheckpoint = i + 4096;
        }
        if (escapedCharacter(word, i, quoted))
            path += word[++i];
        else if (word[i] == '"')
            quoted = !quoted;
        else
            path += word[i];
    }
    return path;
}

struct FileListFrame {
    FileListFrame(const std::filesystem::path& path, std::string text)
        : file(path), directory(path.parent_path()), contents(std::move(text)) {}

    bool nextLine(const ProjectInputReader* reader) {
        if (offset >= contents.size())
            return false;
        const auto remaining = std::string_view(contents).substr(offset);
        line = remaining.substr(0, remaining.find('\n'));
        offset += line.size() + 1;
        ++lineNumber;
        tokens = splitTokens(line, Separator::Whitespace, reader);
        nextToken = 0;
        return true;
    }

    std::filesystem::path file;
    std::filesystem::path directory;
    std::string contents;
    std::string_view line;
    std::size_t offset = 0;
    std::uint32_t lineNumber = 0;
    Tokens tokens;
    std::size_t nextToken = 0;
};

} // namespace

bool isFileList(const std::filesystem::path& file) {
    auto ext = file.extension().string();
    std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".f";
}

FileListResult readFileList(const std::filesystem::path& list, std::set<std::filesystem::path>& seen,
                            const ProjectInputReader* reader) {
    FileListResult r;
    std::set<std::filesystem::path> lists; // read each list once, including in cycles
    std::set<std::filesystem::path> addedSources;
    // A frame resumes where its nested list was referenced. Buffered contents let us close
    // each stream before opening the next list and keep token views valid on the stack.
    std::deque<FileListFrame> stack;
#if defined(__APPLE__)
    std::set<std::filesystem::path> listEntries;
#endif
    const auto openList = [&](const std::filesystem::path& f) {
        if (toUtf8(f).find(char{}) != std::string::npos) {
            r.error = "file list path contains an embedded NUL (U+0000)";
            return false;
        }
        if (reader)
            reader->checkpoint();
        const auto canon = canonicalOf(f);
#if defined(__APPLE__)
        // Even a second entry to a list read already may point elsewhere before the next Run.
        if (f != canon && listEntries.insert(f).second)
            r.lists.push_back(f);
#endif
        if (!lists.insert(canon).second)
            return true;
        std::string contents;
        if (reader) {
            auto bytes = reader->read(f);
            if (!bytes) {
                r.error = bytes.error().message;
                r.errorLocation = {toUtf8(f), 0, 0};
                return false;
            }
            contents = std::move(bytes).value();
        }
        else {
            std::ifstream in(f);
            for (std::string line; std::getline(in, line);) {
                contents += line;
                contents += '\n';
            }
            if (!in.eof() || in.bad()) {
                r.error = "cannot read file list '" + toUtf8(f) + "'";
                r.errorLocation = {toUtf8(f), 0, 0};
                return false;
            }
        }
        if (const auto nul = contents.find(char{}); nul != std::string::npos) {
            const std::string_view prefix(contents.data(), nul);
            const auto newline = prefix.rfind('\n');
            r.error = "file list contains an embedded NUL (U+0000)";
            r.errorLocation = {toUtf8(f), static_cast<std::uint32_t>(std::ranges::count(prefix, '\n') + 1),
                static_cast<std::uint32_t>(newline == std::string_view::npos ? nul + 1 : nul - newline)};
            return false;
        }
        r.lists.push_back(canon);
        stack.emplace_back(f, std::move(contents));
        return true;
    };
    if (!openList(list))
        return r;
    while (!stack.empty()) {
        if (reader)
            reader->checkpoint();
        auto& frame = stack.back();
        const auto syntaxError = [&](std::string_view message) {
            r.error = message;
            r.errorLocation = {toUtf8(frame.file), frame.lineNumber, 1};
        };
        const auto& words = frame.tokens.values;
        auto& next = frame.nextToken;
        if (next == words.size()) {
            if (!frame.nextLine(reader))
                stack.pop_back();
            else if (frame.tokens.unterminatedQuote) {
                syntaxError("unterminated double quote in file list");
                return r;
            }
            continue;
        }
        const auto w = words[next++];
        if (w == "-f" || w == "-F") {
            if (next == words.size()) {
                syntaxError("missing path after " + std::string(w));
                return r;
            }
            const auto path = pathText(words[next++], reader);
            if (path.empty()) {
                syntaxError("empty path after " + std::string(w));
                return r;
            }
            if (!openList(frame.directory / fromUtf8(path)))
                return r;
            continue;
        }
        if (w == "-v" || w == "-y") {
            const std::string argument = w == "-v" ? "library file after -v" : "library directory after -y";
            if (next == words.size() || words[next].starts_with('-') || words[next].starts_with('+')) {
                syntaxError("missing " + argument);
                return r;
            }
            const auto path = pathText(words[next++], reader);
            if (path.empty()) {
                syntaxError("empty " + argument);
                return r;
            }
            auto& entries = w == "-v" ? r.verilogLibraryFiles : r.verilogLibrarySearch.directories;
            entries.push_back((frame.directory / fromUtf8(path)).lexically_normal());
            continue;
        }
        if (w.starts_with("-I") || w.starts_with("-D")) {
            const bool include = w[1] == 'I';
            const auto option = w.substr(0, 2);
            auto argument = w.substr(2);
            if (argument.empty()) {
                if (next == words.size() || words[next].starts_with('-') || words[next].starts_with('+')) {
                    syntaxError("missing argument after " + std::string(option));
                    return r;
                }
                argument = words[next++];
            }
            if (include) {
                const auto path = pathText(argument, reader);
                if (path.empty()) {
                    syntaxError("empty include path after -I");
                    return r;
                }
                const auto directory = (frame.directory / fromUtf8(path)).lexically_normal();
                if (std::ranges::find(r.includeDirs, directory) == r.includeDirs.end())
                    r.includeDirs.push_back(directory);
            }
            else {
                // Outer quotes group a command-line argument. Quotes after
                // NAME= belong to a Verilog string macro and must remain.
                const auto definition = argument.starts_with('"') ? pathText(argument, reader) : std::string(argument);
                const auto eq = definition.find('=');
                const auto name = definition.substr(0, eq);
                if (name.empty()) {
                    syntaxError("missing macro name after -D");
                    return r;
                }
                r.defines.push_back({name, eq == std::string::npos ? std::nullopt
                    : std::optional(definition.substr(eq + 1))});
            }
            continue;
        }
        if (w.starts_with("+libext+")) {
            const auto suffixes = splitTokens(w.substr(8), Separator::Plus, reader);
            if (suffixes.values.empty()) {
                syntaxError("missing extension after +libext+");
                return r;
            }
            for (const auto suffix : suffixes.values) {
                const auto extension = pathText(suffix, reader);
                if (!extension.starts_with('.') || extension.size() == 1 ||
                    extension.find_first_of("/\\:") != std::string::npos ||
                    std::ranges::any_of(extension, isSpace)) {
                    syntaxError("expected a filename suffix such as .v after +libext+");
                    return r;
                }
                r.verilogLibrarySearch.extensions.push_back(extension);
            }
            continue;
        }
        if (w.starts_with("+incdir+")) {
            const auto directories = splitTokens(w.substr(8), Separator::Plus, reader);
            if (directories.values.empty()) {
                syntaxError("missing path after +incdir+");
                return r;
            }
            for (const auto d : directories.values) {
                const auto path = pathText(d, reader);
                if (path.empty()) {
                    syntaxError("empty +incdir path");
                    return r;
                }
                if (const auto p = (frame.directory / fromUtf8(path)).lexically_normal();
                    std::ranges::find(r.includeDirs, p) == r.includeDirs.end())
                    r.includeDirs.push_back(p);
            }
            continue;
        }
        if (w.starts_with("+define+")) {
            const auto definitions = splitTokens(w.substr(8), Separator::Plus, reader);
            if (definitions.values.empty()) {
                syntaxError("missing macro name after +define+");
                return r;
            }
            for (const auto d : definitions.values) {
                const auto eq = d.find('=');
                const auto name = d.substr(0, eq);
                if (pathText(name, reader).empty()) {
                    syntaxError("missing macro name after +define+");
                    return r;
                }
                r.defines.push_back({std::string(name), eq == std::string::npos
                    ? std::nullopt : std::optional(std::string(d.substr(eq + 1)))});
            }
            continue;
        }
        if (w.front() == '-' || w.front() == '+') {
            const auto column = static_cast<std::uint32_t>(w.data() - frame.line.data() + 1);
            r.ignored.push_back({std::string(w), {toUtf8(frame.file), frame.lineNumber, column}});
            continue;
        }
        const auto path = pathText(w, reader);
        if (path.empty()) {
            syntaxError("empty source path in file list");
            return r;
        }
        const auto p = (frame.directory / fromUtf8(path)).lexically_normal();
        if (isFileList(p)) {
            if (!openList(p))
                return r;
            continue;
        }
        if (auto canonical = canonicalOf(p); !seen.contains(canonical) && addedSources.insert(std::move(canonical)).second)
            r.sources.push_back(p);
    }
    seen.merge(addedSources);
    return r;
}

} // namespace opencdc::engine
