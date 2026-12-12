#include "cli/ReportFile.h"

#include "core/PathUtil.h"

#include <fstream>
#include <iostream>

#if defined(__APPLE__)
#    include "core/AtomicFile.h"
#endif

namespace opencdc::cli {

bool writeReport(const std::filesystem::path& file, const std::function<void(std::ostream&)>& render) {
#if defined(__APPLE__)
    const auto failure = writeFileAtomically(file, render, FileWriteMode::StreamOutput);
    if (!failure)
        return true;
    std::cerr << "error: cannot " << failure->action << " report '" << toUtf8(file) << "'";
    if (failure->detail)
        std::cerr << ": " << failure->detail.message();
#else
    std::ofstream out(file, std::ios::binary);
    const bool opened = static_cast<bool>(out);
    if (opened) {
        render(out);
        out.close();
        if (out)
            return true;
    }
    std::cerr << "error: cannot " << (opened ? "finish writing" : "open") << " report '" << toUtf8(file) << "'";
#endif
    std::cerr << '\n';
    return false;
}

} // namespace opencdc::cli
