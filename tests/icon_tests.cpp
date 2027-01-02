#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#include <gtest/gtest.h>

#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QRegularExpression>
#include <QSet>

#include <array>

namespace {

using namespace spark3d::ui::icons;

constexpr std::array kThemes{IconTheme::DesktopLight, IconTheme::DesktopDark, IconTheme::DesktopBlueprint, IconTheme::TabletLight,
                             IconTheme::TabletDark};

int VisiblePixels(const QImage& image) {
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            count += qAlpha(image.pixel(x, y)) > 128 ? 1 : 0;
        }
    }
    return count;
}

TEST(IconTest, EveryIconIsDrawnInEveryThemeAndSize) {
    const auto names = IconNames();
    ASSERT_GT(names.size(), 150);
    for (const auto& name : names) {
        for (const auto theme : kThemes) {
            for (const int pixels : {16, 24, 32, 64}) {
                const QImage image = RenderIcon(name, theme, pixels);
                ASSERT_EQ(image.size(), QSize(pixels, pixels)) << name.toStdString();
                EXPECT_GT(VisiblePixels(image), pixels * pixels / 40) << name.toStdString() << " at " << pixels;
            }
        }
    }
}

TEST(IconTest, NoTwoIconsLookTheSame) {
    for (const int pixels : {16, 32}) {
        QHash<QByteArray, QString> seen;
        for (const auto& name : IconNames()) {
            const QImage image = RenderIcon(name, IconTheme::DesktopLight, pixels);
            const QByteArray content(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
            EXPECT_FALSE(seen.contains(content))
                << name.toStdString() << " and " << seen.value(content).toStdString() << " at " << pixels;
            seen.insert(content, name);
        }
    }
}

TEST(IconTest, EveryRegisteredCommandHasItsOwnIcon) {
    QHash<QString, std::string> users;
    for (const auto& command : spark3d::ui::shell::CommandRegistry::Instance().AllCommands()) {
        const QString icon = FindIcon(QString::fromStdString(command.iconName));
        EXPECT_FALSE(icon.isEmpty()) << command.id << " asks for " << command.iconName;
        EXPECT_FALSE(users.contains(icon)) << command.id << " and " << users.value(icon) << " share an icon";
        users.insert(icon, command.id);
    }
}

// A color that no theme knows would stay the same in the dark themes and could become invisible.
TEST(IconTest, DrawingsUseOnlyThemeColors) {
    const QSet<QString> kFixedColors{
        QStringLiteral("#2f9e44"), // The Y axis is green in every theme
        QStringLiteral("#5fbf5a"), QStringLiteral("#f0c030"), QStringLiteral("#d83a34"), // Stress scale
    };
    const QRegularExpression color(QStringLiteral("#[0-9a-fA-F]{6}"));
    for (const auto& name : IconNames()) {
        for (const auto* folder : {"", "small/"}) {
            QFile file(QStringLiteral(":/spark3d/ui/icons/svg/%1%2.svg").arg(QLatin1String(folder), name));
            if (!file.open(QIODevice::ReadOnly)) {
                EXPECT_STRNE(folder, "") << name.toStdString();
                continue;
            }
            auto match = color.globalMatch(QString::fromUtf8(file.readAll()));
            while (match.hasNext()) {
                const QString used = match.next().captured();
                EXPECT_TRUE(ThemeColors().contains(used) || kFixedColors.contains(used))
                    << name.toStdString() << " uses " << used.toStdString();
            }
        }
    }
}

/// How much of an image has a color that `wanted` accepts.
template <typename Wanted>
double Share(const QImage& image, Wanted wanted) {
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            count += wanted(image.pixelColor(x, y)) ? 1 : 0;
        }
    }
    return static_cast<double>(count) / (image.width() * image.height());
}

bool IsGold(const QColor& color) {
    return color.alpha() > 200 && color.red() > 180 && color.red() > color.blue() + 40;
}

bool IsRoyalBlue(const QColor& color) {
    return color.alpha() > 200 && color.blue() > 150 && color.blue() > color.red() + 80;
}

TEST(IconTest, LogoIsGoldOnRoyalBlue) {
    const QImage logo = RenderLogo(80);
    ASSERT_EQ(logo.height(), 80);
    EXPECT_GT(logo.width(), 2 * logo.height());
    EXPECT_GT(Share(logo, IsGold), 0.2);
    EXPECT_GT(Share(logo, IsRoyalBlue), 0.3);
    // SPARK is above, and the longer DESIGNER below it. A white spark is in the A.
    EXPECT_LT(Share(logo.copy(logo.width() * 3 / 4, 0, logo.width() / 5, 40), IsGold), 0.01);
    EXPECT_GT(Share(logo.copy(logo.width() * 3 / 4, 40, logo.width() / 5, 40), IsGold), 0.2);
    const QColor middle = logo.pixelColor(logo.width() * 187 / 713, 80 * 68 / 260);
    EXPECT_GT(middle.blue(), 200);
    EXPECT_GT(middle.red(), 200);
    EXPECT_TRUE(RenderLogo(0).isNull());
}

TEST(IconTest, AppIconIsClearAtEverySize) {
    for (const int pixels : {16, 24, 32, 48, 64, 128, 256}) {
        const QImage image = AppIcon().pixmap(QSize(pixels, pixels), 1.0).toImage();
        ASSERT_EQ(image.size(), QSize(pixels, pixels));
        EXPECT_GT(Share(image, IsGold), 0.1) << pixels;
        EXPECT_GT(Share(image, IsRoyalBlue), 0.2) << pixels;
    }
}

TEST(IconTest, OldNamesStillWork) {
    for (const auto* name : {"box", "cylinder", "extrude", "fillet", "chamfer", "hole", "shell", "sketch", "fx",
                             "undo", "redo", "plane", "axis", "folder", "fit", "viz", "delete", "revolve", "sweep",
                             "loft", "line", "circle", "arc", "spline", "rect", "dimension", "trim", "mirror", "stl"}) {
        EXPECT_FALSE(FindIcon(QString::fromLatin1(name)).isEmpty()) << name;
    }
}

TEST(IconTest, UnknownNamesGiveNoIcon) {
    EXPECT_TRUE(FindIcon(QStringLiteral("no-such-icon")).isEmpty());
    EXPECT_TRUE(MakeIcon(QStringLiteral("no-such-icon"), IconTheme::DesktopLight).isNull());
    EXPECT_TRUE(RenderIcon(QStringLiteral("no-such-icon"), IconTheme::DesktopLight, 32).isNull());
    EXPECT_TRUE(RenderIcon(QStringLiteral("small/extrude"), IconTheme::DesktopLight, 32).isNull());
}

TEST(IconTest, IconsAreDrawnForTheDisplayScale) {
    const QIcon icon = MakeIcon(QStringLiteral("fillet"), IconTheme::DesktopLight);
    const QPixmap pixmap = icon.pixmap(QSize(32, 32), 2.0);
    ASSERT_EQ(pixmap.size(), QSize(64, 64));
    EXPECT_EQ(pixmap.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied),
              RenderIcon(QStringLiteral("fillet"), IconTheme::DesktopLight, 64));

    QImage canvas(64, 64, QImage::Format_ARGB32_Premultiplied);
    canvas.setDevicePixelRatio(2.0);
    canvas.fill(Qt::transparent);
    {
        QPainter painter(&canvas);
        icon.paint(&painter, QRect(0, 0, 32, 32));
    }
    canvas.setDevicePixelRatio(1.0);
    EXPECT_EQ(canvas, RenderIcon(QStringLiteral("fillet"), IconTheme::DesktopLight, 64));
}

TEST(IconTest, DisabledIconsAreGrayAndFaint) {
    const QImage image = MakeIcon(QStringLiteral("save"), IconTheme::DesktopLight)
                             .pixmap(QSize(32, 32), 1.0, QIcon::Disabled)
                             .toImage()
                             .convertToFormat(QImage::Format_ARGB32);
    const QColor center = image.pixelColor(16, 20);
    EXPECT_GT(center.alpha(), 0);
    EXPECT_LT(center.alpha(), 128);
    EXPECT_LT(center.hsvSaturation(), 8);
}

TEST(IconTest, DesktopThemeAppliesToNewIcons) {
    EXPECT_EQ(DesktopIconTheme(), IconTheme::DesktopLight);
    SetDesktopIconTheme(IconTheme::DesktopDark);
    EXPECT_EQ(DesktopIconTheme(), IconTheme::DesktopDark);
    SetDesktopIconTheme(IconTheme::DesktopLight);
    EXPECT_NE(RenderIcon(QStringLiteral("box"), IconTheme::DesktopLight, 32),
              RenderIcon(QStringLiteral("box"), IconTheme::DesktopDark, 32));
}

} // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
