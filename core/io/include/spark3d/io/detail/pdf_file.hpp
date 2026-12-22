#pragma once

#include <hpdf.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>

namespace spark3d::io::detail {

/// Writes a libHaru document to `path`. HPDF_SaveToFile takes an ANSI file name on Windows,
/// so the document is read from memory and written through std::ofstream instead.
[[nodiscard]] inline bool SavePdf(HPDF_Doc pdf, const std::filesystem::path& path) {
    if (HPDF_SaveToStream(pdf) != HPDF_OK || HPDF_ResetStream(pdf) != HPDF_OK) {
        return false;
    }
    // HPDF_ReadFromStream returns this with the last bytes. hpdf.h declares HPDF_STREAM_EOF on
    // some platforms only, not on Windows.
    constexpr HPDF_STATUS kStreamEnd = 0x1058;
    std::ofstream ofs(path, std::ios::binary);
    std::array<HPDF_BYTE, 65536> buffer{};
    HPDF_UINT32 remaining = HPDF_GetStreamSize(pdf);
    while (ofs && remaining > 0) {
        HPDF_UINT32 size = std::min(remaining, static_cast<HPDF_UINT32>(buffer.size()));
        const HPDF_STATUS status = HPDF_ReadFromStream(pdf, buffer.data(), &size);
        if ((status != HPDF_OK && status != kStreamEnd) || size == 0) {
            return false;
        }
        ofs.write(reinterpret_cast<const char*>(buffer.data()), static_cast<std::streamsize>(size));
        remaining -= size;
    }
    ofs.close();
    return static_cast<bool>(ofs);
}

} // namespace spark3d::io::detail
