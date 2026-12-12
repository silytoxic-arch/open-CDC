#pragma once

#include "core/Diagnostic.h"
#include "core/PathUtil.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace opencdc::frontend::detail {

inline Diagnostic sourceFileReadError(const std::filesystem::path& file, std::string_view detail = {}) {
    const auto name = toUtf8(file);
    auto message = "cannot read '" + name + "'";
    if (!detail.empty()) {
        message += ": ";
        message += detail;
    }
    return {"FE-FILE-READ", Severity::Error, std::move(message), {name}, {}};
}

inline std::optional<Diagnostic> checkSourceFile(const std::filesystem::path& file) {
    std::error_code error;
    const auto status = std::filesystem::status(file, error);
    if (status.type() == std::filesystem::file_type::not_found ||
        error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory) {
        const auto name = toUtf8(file);
        return Diagnostic{"FE-FILE-NOT-FOUND", Severity::Error, "source file not found: " + name, {name}, {}};
    }
    if (error)
        return sourceFileReadError(file, error.message());
    if (!std::filesystem::is_regular_file(status))
        return sourceFileReadError(file, "expected a regular HDL file");
    return std::nullopt;
}

} // namespace opencdc::frontend::detail
