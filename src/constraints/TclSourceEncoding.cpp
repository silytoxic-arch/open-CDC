#include "constraints/TclSourceEncoding.h"

#include "core/TextEncoding.h"

#include <Tcl/tcl.h>

#include <array>
#include <bit>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>

namespace opencdc::constraints {
namespace {

std::string standardUtf8(std::string utf8) {
    if (isValidUtf8(utf8))
        return utf8;

    // The system Tcl can represent supplementary characters as two UTF-16
    // surrogates in its internal UTF-8. Convert its UTF-16 units to scalar UTF-8.
    if (utf8.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return {};
    auto* object = Tcl_NewStringObj(utf8.data(), static_cast<int>(utf8.size()));
    Tcl_IncrRefCount(object);
    const auto release = [](Tcl_Obj* value) { Tcl_DecrRefCount(value); };
    const std::unique_ptr<Tcl_Obj, decltype(release)> owned(object, release);
    int count = 0;
    const auto* units = Tcl_GetUnicodeFromObj(owned.get(), &count);
    static_assert(sizeof(Tcl_UniChar) == 2);
    std::string bytes = std::endian::native == std::endian::little ? "\xFF\xFE" : "\xFE\xFF";
    bytes.append(reinterpret_cast<const char*>(units), static_cast<std::size_t>(count) * sizeof(Tcl_UniChar));
    return decodeSourceText(bytes).utf8;
}

} // namespace

TclSourceText decodeTclSource(std::string_view bytes, const std::string& encoding) {
    const std::unique_ptr<Tcl_Interp, decltype(&Tcl_DeleteInterp)> interp(Tcl_CreateInterp(), Tcl_DeleteInterp);
    using TclEncoding = std::unique_ptr<std::remove_pointer_t<Tcl_Encoding>, decltype(&Tcl_FreeEncoding)>;
    const TclEncoding codec(Tcl_GetEncoding(interp.get(), encoding.c_str()), Tcl_FreeEncoding);
    if (!codec)
        return {{}, "unknown Tcl encoding '" + encoding + "'"};
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return {{}, "file is too large to decode with Tcl"};

    std::string utf8;
    std::array<char, 8192> buffer;
    Tcl_EncodingState state{};
    int flags = TCL_ENCODING_START | TCL_ENCODING_END | TCL_ENCODING_STOPONERROR;
    const auto malformed = [&] { return TclSourceText{{}, "invalid byte sequence for '" + encoding + "'"}; };
    for (;;) {
        int read = 0;
        int written = 0;
        const int status = Tcl_ExternalToUtf(interp.get(), codec.get(), bytes.data(), static_cast<int>(bytes.size()),
                                             flags, &state, buffer.data(), static_cast<int>(buffer.size()),
                                             &read, &written, nullptr);
        const std::string_view decoded(buffer.data(), static_cast<std::size_t>(written));
        const auto end = decoded.find('\x1A');
        utf8 += decoded.substr(0, end);
        if (end != std::string_view::npos || (status == TCL_OK && static_cast<std::size_t>(read) == bytes.size()))
            break;
        if (status != TCL_CONVERT_NOSPACE || read == 0)
            return malformed();
        bytes.remove_prefix(static_cast<std::size_t>(read));
        flags &= ~TCL_ENCODING_START;
    }

    if (encoding == "unicode" && utf8.starts_with("\xEF\xBB\xBF"))
        utf8.erase(0, 3);
    const bool nonempty = !utf8.empty();
    utf8 = standardUtf8(std::move(utf8));
    if ((nonempty && utf8.empty()) || !isValidUtf8(utf8))
        return malformed();
    return {std::move(utf8), {}};
}

} // namespace opencdc::constraints
