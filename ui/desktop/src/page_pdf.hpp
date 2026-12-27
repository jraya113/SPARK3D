#pragma once

#include <QByteArray>
#include <QString>

namespace spark3d::ui::desktop {

/// An HTML page as the content of a PDF file with A4 pages. Empty when it could not be made.
[[nodiscard]] QByteArray PdfOfPage(const QString& html, const QString& title);

} // namespace spark3d::ui::desktop
