#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace opencdc::constraints {

struct TclRegexpResult {
    std::string text;
    std::vector<std::pair<std::string, std::string>> captures;
    bool error = false;
};

/// Invoke the native regexp command with pre-substituted words.
[[nodiscard]] TclRegexpResult runTclRegexp(std::span<const std::string> arguments);

enum class TclPathOperation { Dirname, Join, Normalize, Tail };

struct TclTextResult {
    std::string text;
    bool error = false;
};

/// Run a read-only Tcl path operation on literal argument values.
[[nodiscard]] TclTextResult runTclPath(TclPathOperation operation, std::span<const std::string> arguments);

enum class TclTextOperation { Join, List, Concat, ListLength, ListIndex, StringMap, StringCompare, StringLength,
                              StringMatch, StringEqual };

/// Evaluate a fixed Tcl text operation after OpenCDC has substituted its operands.
[[nodiscard]] TclTextResult runTclText(TclTextOperation operation, std::span<const std::string> arguments);

struct TclSwitchResult {
    std::optional<std::string> body;
    std::size_t bodyArgument = 0;
    std::size_t bodyListLineOffset = 0;
    std::vector<std::pair<std::string, std::string>> captures;
    std::string error;
};

/// Select a switch body using Tcl matching. Only generated branch markers execute in Tcl.
[[nodiscard]] TclSwitchResult selectTclSwitchBody(std::span<const std::string> arguments);

struct TclReturnOptions {
    int code = 0;
    int level = 1;
    std::string error;
};

/// Parse return options without consuming a Tcl return level.
[[nodiscard]] TclReturnOptions parseTclReturnOptions(std::span<const std::string> options);

struct TclListResult {
    std::vector<std::string> words;
    std::string error;
};

[[nodiscard]] TclListResult parseTclList(std::string_view text);
[[nodiscard]] std::string formatTclList(std::span<const std::string> words);

/// Select keys with Tcl's array names pattern rules in a temporary interpreter.
[[nodiscard]] TclListResult matchTclArrayKeys(std::span<const std::string> keys,
                                             std::span<const std::string> selector);

/// Compiles a Tcl regular expression once for full object-name matches.
/// Invalid expressions or execution errors throw std::runtime_error.
class TclNameRegexp {
public:
    TclNameRegexp(std::string_view pattern, bool nocase);
    ~TclNameRegexp();
    [[nodiscard]] bool matches(std::string_view name) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace opencdc::constraints
