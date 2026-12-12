#pragma once

#include "engine/Acceptance.h"
#include "engine/AnalysisSession.h"

#include <iosfwd>
#include <string>

namespace opencdc::engine {

inline constexpr const char* kResultFormatName = "opencdc-result";
inline constexpr int kResultFormatVersion = 2; ///< 2: stage-5 CDC fields (structures, reset paths, ...)

/// Serializes a result as JSON (UTF-8). `indent` < 0 gives compact output.
[[nodiscard]] std::string toJson(const AnalysisResult& result, int indent = 2);

/// Same text as toJson(), with clock relations, diagnostics, the hierarchy,
/// register list, CDC paths and synchronizer structures emitted incrementally.
void writeJson(const AnalysisResult& result, std::ostream& os, int indent = 2,
               const AcceptanceResult* acceptance = nullptr);

} // namespace opencdc::engine
