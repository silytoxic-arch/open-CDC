#pragma once

#include <filesystem>
#include <functional>
#include <iosfwd>

namespace opencdc::cli {

/// Write a report and diagnose any failure to complete it.
bool writeReport(const std::filesystem::path& file, const std::function<void(std::ostream&)>& render);

} // namespace opencdc::cli
