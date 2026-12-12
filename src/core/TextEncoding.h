#pragma once

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace opencdc {

using SourceFileReads = std::set<std::filesystem::path>;
void recordSourceFileRead(const std::filesystem::path& file, SourceFileReads* reads);

/// Source text converted to UTF-8.
struct DecodedText {
    std::string utf8;
    /// "UTF-8" (unchanged), "UTF-8 with BOM", "UTF-16LE", "UTF-16BE",
    /// "GB18030" (covers GBK/GB2312, the default of Chinese Windows editors)
    /// or "Windows-1252" (last resort, every byte decodes)
    std::string encoding;
    [[nodiscard]] bool transcoded() const { return encoding != "UTF-8"; }
};

[[nodiscard]] bool isValidUtf8(std::string_view bytes) noexcept;

/// Decodes HDL / constraint source bytes: UTF-8 as is; otherwise UTF-16 with
/// a byte order mark, GB18030, and finally Windows-1252.
[[nodiscard]] DecodedText decodeSourceText(std::string_view bytes);

/// Reads the original bytes of a regular source file.
[[nodiscard]] std::optional<std::string> readSourceBytes(const std::filesystem::path& file,
                                                         SourceFileReads* reads = nullptr);

/// Reads and decodes a regular file. Returns nullopt if it cannot be read.
[[nodiscard]] std::optional<DecodedText> readSourceText(const std::filesystem::path& file,
                                                        SourceFileReads* reads = nullptr);

} // namespace opencdc
