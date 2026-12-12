#pragma once

#include <string>
#include <string_view>

namespace opencdc::constraints {

struct TclSourceText {
    std::string utf8;
    std::string error;
};

/// Decode an explicitly named Tcl encoding using the native encoding tables.
/// Stops at the Tcl source end-of-file character.
[[nodiscard]] TclSourceText decodeTclSource(std::string_view bytes, const std::string& encoding);

} // namespace opencdc::constraints
