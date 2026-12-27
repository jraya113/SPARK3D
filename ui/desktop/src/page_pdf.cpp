#include "page_pdf.hpp"

#include <QBuffer>
#include <QFont>
#include <QMarginsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPdfWriter>
#include <QTextDocument>

namespace spark3d::ui::desktop {

QByteArray PdfOfPage(const QString& html, const QString& title) {
    QByteArray pdf;
    QBuffer out(&pdf);
    if (!out.open(QIODevice::WriteOnly)) {
        return {};
    }
    QPdfWriter writer(&out);
    writer.setTitle(title);
    writer.setCreator(QStringLiteral("SPARK3D"));
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageMargins(QMarginsF(15, 15, 15, 15), QPageLayout::Millimeter);
    writer.setResolution(150);
    QTextDocument document;
    document.setDefaultFont(QFont(QStringLiteral("Arial"), 10));
    document.setHtml(html);
    document.print(&writer);
    return pdf;
}

} // namespace spark3d::ui::desktop
