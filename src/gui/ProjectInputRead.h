#pragma once

// macOS GUI input isolation. Standard C++ only: no Qt objects or event loop.
#include "core/Progress.h"
#include "core/Result.h"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace opencdc::gui::detail {

[[nodiscard]] Result<std::string> readProjectInput(const std::filesystem::path& file,
    const std::shared_ptr<CancellationToken>& token, const std::function<void()>& waiting);

/// A new read intent after explicit folder selection; does not grant OS access.
void allowFreshProjectInputRead(const std::filesystem::path& file);

struct ProjectInputReadState {
    std::size_t active = 0;     ///< all OS calls, including retired ones
    std::size_t serialized = 0; ///< paths whose ordinary retries wait for completion
};
/// Read-only diagnostics for the isolated service, independent of a GUI window.
[[nodiscard]] ProjectInputReadState projectInputReadState();

} // namespace opencdc::gui::detail
