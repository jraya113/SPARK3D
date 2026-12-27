#include "page_pdf.hpp"

#include <gtest/gtest.h>

using spark3d::ui::desktop::PdfOfPage;

TEST(PagePdfTest, NothingOfThePageStaysBehindThePdf) {
    // The page is far longer than its PDF, like a report with pictures.
    const QString page = QStringLiteral("<html><!--") + QString(500000, QLatin1Char('x')) + QStringLiteral("--><body><p>Highest stress</p></body></html>");
    const QByteArray pdf = PdfOfPage(page, QStringLiteral("Report"));
    ASSERT_LT(pdf.size(), page.size());
    EXPECT_TRUE(pdf.startsWith("%PDF-"));
    EXPECT_TRUE(pdf.trimmed().endsWith("%%EOF"));
    EXPECT_FALSE(pdf.contains("</html>"));
}
