#include "page_pdf.hpp"

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QImage>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFrame>

#include <gtest/gtest.h>

#include <cmath>

using spark3d::ui::desktop::FitToPages;
using spark3d::ui::desktop::PdfOfPage;

namespace {

constexpr double kPage = 600.0;

QString Table(int rows) {
    return QStringLiteral("<table border=\"1\" width=\"100%\">") + QStringLiteral("<tr><td>Density</td><td>7850</td></tr>").repeated(rows) + QStringLiteral("</table>");
}

QString Picture(int width, int height) {
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(Qt::red);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return QStringLiteral("<p><b>Safety factor</b></p><p><img src=\"data:image/png;base64,") + QString::fromLatin1(bytes.toBase64()) + QStringLiteral("\"></p>");
}

int PageOf(double y) {
    return static_cast<int>(std::floor(y / kPage));
}

/// The place of the first paragraph with this text.
QRectF Text(const QTextDocument& document, const QString& text) {
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        if (block.text() == text) {
            return document.documentLayout()->blockBoundingRect(block);
        }
    }
    ADD_FAILURE() << "no " << text.toStdString();
    return {};
}

} // namespace

TEST(PagePdfTest, NothingOfThePageStaysBehindThePdf) {
    // The page is far longer than its PDF, like a report with pictures.
    const QString page = QStringLiteral("<html><!--") + QString(500000, QLatin1Char('x')) + QStringLiteral("--><body><p>Highest stress</p></body></html>");
    const QByteArray pdf = PdfOfPage(page, QStringLiteral("Report"));
    ASSERT_LT(pdf.size(), page.size());
    EXPECT_TRUE(pdf.startsWith("%PDF-"));
    EXPECT_TRUE(pdf.trimmed().endsWith("%%EOF"));
    EXPECT_FALSE(pdf.contains("</html>"));
}

TEST(PagePdfTest, HeadingsStayWithWhatFollowsAndTablesInOnePiece) {
    // The heading comes to the end of the first page with one of these fillings, and the table gets split with others.
    for (int lines = 0; lines < 40; ++lines) {
        QTextDocument document;
        document.setDocumentMargin(0);
        document.setHtml(QStringLiteral("<p>Filling</p>").repeated(lines) + QStringLiteral("<h2>Material</h2>") + Table(6));
        document.setPageSize({400, kPage});
        FitToPages(document);
        const auto tables = document.rootFrame()->childFrames();
        ASSERT_EQ(tables.size(), 1);
        const QRectF table = document.documentLayout()->frameBoundingRect(tables.front());
        EXPECT_EQ(PageOf(Text(document, QStringLiteral("Material")).top()), PageOf(table.bottom() - 1)) << lines;
        EXPECT_LE(document.pageCount(), 3) << lines;
    }
}

TEST(PagePdfTest, PicturesFitOnThePageBelowTheirTitle) {
    for (const auto& size : {QSize(1400, 700), QSize(300, 2000)}) {
        for (int lines = 0; lines < 40; lines += 3) {
            QTextDocument document;
            document.setDocumentMargin(0);
            document.setHtml(QStringLiteral("<p>Filling</p>").repeated(lines) + Picture(size.width(), size.height()));
            document.setPageSize({400, kPage});
            FitToPages(document);
            const QRectF picture = document.documentLayout()->blockBoundingRect(document.lastBlock());
            EXPECT_LE(document.size().width(), 400);
            EXPECT_GT(picture.height(), 150);
            EXPECT_EQ(PageOf(Text(document, QStringLiteral("Safety factor")).top()), PageOf(picture.bottom() - 1)) << lines;
        }
    }
}

TEST(PagePdfTest, ATableThatIsLongerThanAPageIsSplit) {
    QTextDocument document;
    document.setDocumentMargin(0);
    document.setHtml(QStringLiteral("<p>Filling</p><h2>Loads</h2>") + Table(80));
    document.setPageSize({400, kPage});
    FitToPages(document);
    EXPECT_EQ(PageOf(Text(document, QStringLiteral("Loads")).top()), 0) << "its beginning stays with the heading";
    EXPECT_GT(document.pageCount(), 1);
}
