#pragma once

#include "engine/Acceptance.h"
#include "engine/AnalysisSession.h"

#include <cstddef>
#include <filesystem>
#include <iosfwd>
#include <string>

namespace opencdc::engine {

inline constexpr const char* kResultFormatName = "opencdc-result";
inline constexpr int kResultFormatVersion = 2; ///< 2: stage-5 CDC fields (structures, reset paths, ...)

/// Serializes a result as JSON (UTF-8). `indent` < 0 gives compact output.
[[nodiscard]] std::string toJson(const AnalysisResult& result, int indent = 2);

/// Same text as toJson(), streamed: the register and path lists are written
/// element by element, so memory does not grow with the output size.
void writeJson(const AnalysisResult& result, std::ostream& os, int indent = 2,
               const AcceptanceResult* acceptance = nullptr);

/// Writes an uncapped JSON Lines inventory of extracted registers. The published
/// file has a header and completion record, even for a design with zero registers.
/// Returns the register count, or a diagnostic. A failed or cancelled export
/// leaves an existing destination intact.
[[nodiscard]] Result<std::size_t> saveRegisterInventory(const AnalysisResult& result,
                                                        const std::filesystem::path& file,
                                                        const CancellationToken& cancel = {});

} // namespace opencdc::engine
