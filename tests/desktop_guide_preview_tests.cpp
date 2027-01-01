// Pictures of guides in Spark Vault: PDF files, web pages, texts, and instructions from Instructor.
#include "file_preview.hpp"
#include "pdf_pages.hpp"

#include "spark3d/package/instruction_steps.hpp"

#include <gtest/gtest.h>

#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QUrl>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using ui::desktop::HasPreview;
using ui::desktop::PreviewOf;
using ui::desktop::PreviewPages;

const std::filesystem::path kInstruction = std::filesystem::path(SPARK3D_INSTRUCTION_DATA) / "Work instructions" / "cover.winst";

class GuidePreviewTest : public ::testing::Test {
protected:
    std::filesystem::path Write(const char* name, const QByteArray& content) {
        QFile out(folder.filePath(QLatin1String(name)));
        EXPECT_TRUE(out.open(QIODevice::WriteOnly));
        out.write(content);
        return out.fileName().toStdU16String();
    }
    QImage Shown(const std::filesystem::path& file, int page = ui::desktop::kBestPage, int size = 400) {
        problem.clear();
        const QImage picture = PreviewOf(file, size, problem, page);
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty() && !picture.isNull()) {
            PreviewOf(file, 900, problem, page).save(pictures + QStringLiteral("/%1-%2.png").arg(QString::fromStdU16String(file.filename().u16string())).arg(page));
        }
        return picture;
    }
    /// How many dots are of about this color
    static int Count(const QImage& picture, const QColor& color) {
        int count = 0;
        for (int y = 0; y < picture.height(); ++y) {
            for (int x = 0; x < picture.width(); ++x) {
                const QColor at = picture.pixelColor(x, y);
                count += std::abs(at.red() - color.red()) + std::abs(at.green() - color.green()) + std::abs(at.blue() - color.blue()) < 60 ? 1 : 0;
            }
        }
        return count;
    }
    QTemporaryDir folder;
    QString problem;
};

TEST_F(GuidePreviewTest, KnowsGuidesByTheirEnding) {
    for (const char* name : {"Guide.HTML", "a.htm", "README.md", "notes.txt", "bom.csv", "cover.winst"}) {
        EXPECT_TRUE(HasPreview(QLatin1String(name))) << name;
    }
    EXPECT_EQ(HasPreview(QStringLiteral("guide.pdf")), ui::desktop::CanShowPdf());
    for (const char* name : {"letter.docx", "pdf", "txt", "film.mp4"}) {
        EXPECT_FALSE(HasPreview(QLatin1String(name))) << name;
    }
}

TEST_F(GuidePreviewTest, ShowsTextsAndMarkdownPageByPage) {
    const auto text = Write("notes.txt", QByteArray("One line of a long text\n").repeated(300));
    const auto pages = PreviewPages(text);
    EXPECT_GE(pages.size(), 4);
    const QImage first = Shown(text);
    ASSERT_FALSE(first.isNull()) << problem.toStdString();
    EXPECT_EQ(first.height(), 400);
    EXPECT_GT(Count(Shown(text, ui::desktop::kBestPage, 1200), Qt::black), 100);
    EXPECT_FALSE(Shown(text, static_cast<int>(pages.size()) - 1).isNull());
    EXPECT_TRUE(Shown(text, 500).isNull());
    EXPECT_FALSE(problem.isEmpty());

    EXPECT_GT(Count(Shown(Write("a.md", "# Build\n\n1. Glue the **fins**\n2. Sand them\n"), ui::desktop::kBestPage, 1200), Qt::black), 50);
    EXPECT_TRUE(Shown(Write("empty.txt", "")).isNull());
    EXPECT_FALSE(problem.isEmpty());
}

TEST_F(GuidePreviewTest, WebPagesShowOnlyTheirOwnPictures) {
    QImage red(40, 40, QImage::Format_RGB32);
    red.fill(Qt::red);
    ASSERT_TRUE(red.save(folder.filePath(QStringLiteral("red.png"))));
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    ASSERT_TRUE(red.save(&buffer, "PNG"));
    const QByteArray inside = "<h1>Guide</h1><img src=\"data:image/png;base64," + bytes.toBase64() + "\">";
    EXPECT_GT(Count(Shown(Write("inside.html", inside)), Qt::red), 100) << "a picture in the page itself";
    for (const QString& address : {folder.filePath(QStringLiteral("red.png")), QUrl::fromLocalFile(folder.filePath(QStringLiteral("red.png"))).toString(), QStringLiteral("red.png")}) {
        const auto page = Write("outside.html", "<p>Text</p><img width=\"200\" height=\"200\" src=\"" + address.toUtf8() + "\">");
        EXPECT_EQ(Count(Shown(page), Qt::red), 0) << "a page takes no other files: " << address.toStdString();
        EXPECT_TRUE(problem.isEmpty());
    }
}

TEST_F(GuidePreviewTest, ReadsTheStepsOfAnInstruction) {
    const auto reader = package::Reader::OpenFile(kInstruction);
    ASSERT_TRUE(reader);
    std::string why;
    const auto read = package::ReadInstructionSteps(*reader, why);
    ASSERT_TRUE(read) << why;
    EXPECT_EQ(read->title, "cover_instructions");
    EXPECT_EQ(read->shapes.size(), 7U);
    ASSERT_EQ(read->steps.size(), 3U);
    EXPECT_EQ(read->steps[0].title, "Prepare the housing");
    EXPECT_EQ(read->steps[0].drawing, "media/cover_drawing.pdf");
    EXPECT_EQ(read->steps[0].drawingPage, 2);
    EXPECT_EQ(read->steps[1].shapes, (std::vector<std::string>{"model/2.brep", "model/3.brep"}));
    EXPECT_EQ(read->steps[1].picture, "media/holes.png");
    EXPECT_EQ(read->steps[2].needs, (std::vector<std::string>{"4 x Hex head screw ISO 4017 M6 x 16, 9 Nm", "Torque wrench, 9 Nm", "Socket, 10 mm"}));
    EXPECT_EQ(read->steps[0].notes.front().kind, "warning");
}

TEST_F(GuidePreviewTest, ShowsAnInstructionWithItsModel) {
    EXPECT_EQ(PreviewPages(kInstruction), (QStringList{QStringLiteral("Overview"), QStringLiteral("Step 1: Prepare the housing"),
                                                       QStringLiteral("Step 2: Place gasket and cover"), QStringLiteral("Step 3: Tighten the screws")}));
    const QImage overview = Shown(kInstruction);
    ASSERT_FALSE(overview.isNull()) << problem.toStdString();
    const auto colored = [](const QImage& picture) {
        int count = 0;
        for (int y = 0; y < picture.height(); ++y) {
            for (int x = 0; x < picture.width(); ++x) {
                const QColor at = picture.pixelColor(x, y);
                count += at.red() > at.blue() + 60 ? 1 : 0;
            }
        }
        return count;
    };
    EXPECT_EQ(colored(overview), 0);
    const QImage step = Shown(kInstruction, 2);
    ASSERT_FALSE(step.isNull()) << problem.toStdString();
    EXPECT_GT(colored(step), 500) << "the new parts stand out";
    EXPECT_FALSE(Shown(kInstruction, 1).isNull());
    EXPECT_FALSE(Shown(kInstruction, 3).isNull());
    EXPECT_TRUE(Shown(kInstruction, 4).isNull());
    EXPECT_TRUE(Shown(Write("broken.winst", "nothing")).isNull());
    EXPECT_FALSE(problem.isEmpty());
}

TEST_F(GuidePreviewTest, ShowsThePagesOfAPdfFile) {
    if (!ui::desktop::CanShowPdf()) {
        GTEST_SKIP() << "This build has no Poppler.";
    }
    const auto reader = package::Reader::OpenFile(kInstruction);
    const auto bytes = reader ? reader->Read("media/cover_drawing.pdf") : std::nullopt;
    ASSERT_TRUE(bytes);
    const auto file = Write("cover_drawing.pdf", QByteArray::fromStdString(*bytes));
    const auto pages = PreviewPages(file);
    ASSERT_GE(pages.size(), 2);
    EXPECT_EQ(pages.front(), QStringLiteral("Page 1"));
    const QImage first = Shown(file, 0);
    const QImage second = Shown(file, 1);
    ASSERT_FALSE(first.isNull()) << problem.toStdString();
    EXPECT_LE(std::max(first.width(), first.height()), 400);
    EXPECT_GE(std::max(first.width(), first.height()), 398);
    EXPECT_NE(first, second);
    EXPECT_EQ(first, Shown(file)) << "the first page without a choice";
    EXPECT_TRUE(Shown(file, 99).isNull());

    // Cut off anywhere, it must only say so.
    for (std::size_t length = 0; length < bytes->size(); length += 97) {
        static_cast<void>(Shown(Write("cut.pdf", QByteArray::fromStdString(bytes->substr(0, length)))));
    }
    EXPECT_TRUE(Shown(Write("no.pdf", "nothing")).isNull());
    EXPECT_FALSE(problem.isEmpty());
}

} // namespace
