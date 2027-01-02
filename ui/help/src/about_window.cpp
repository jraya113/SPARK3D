#include "spark3d/ui/help/about_window.hpp"

#include "help_colors.hpp"
#include "spark3d/ui/help/program.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/touch/finger_lists.hpp"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLocale>
#include <QPointer>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

// A static library has to ask for its resources, from outside every namespace.
static void LoadAboutResources() { Q_INIT_RESOURCE(about); }

namespace spark3d::ui::help {

namespace {

QString Read(const QString& name) {
    LoadAboutResources();
    QFile file(QStringLiteral(":/spark3d/about/") + name);
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll()) : QString();
}

QString Tr(const char* text) { return QCoreApplication::translate("AboutWindow", text); }

QString LicenseLink(const QString& label, const QString& name) {
    return QStringLiteral("[%1](license:%2)").arg(label, name);
}

/// The packages that came along with the software in THIRD_PARTY_NOTICES.md.
QString PackageTable() {
    const auto& packages = AboutData::Instance().packages;
    if (packages.isEmpty()) {
        return {};
    }
    QString table = QStringLiteral("\n\n## ") + Tr("All packages") + QStringLiteral("\n\n") +
                    Tr("The packages that this version was built with. They include everything that the software above needs, "
                       "and some tools that only the build uses.");
    if (CurrentProgram() == Program::SparkVault) {
        table += QLatin1Char(' ') + Tr("Some of them are only in Spark Designer, which is built together with Spark Vault.");
    }
    table += QStringLiteral("\n\n| ") + Tr("Package") + QStringLiteral(" | ") + Tr("Version") + QStringLiteral(" | ") + Tr("License") +
             QStringLiteral(" | ") + Tr("Website") + QStringLiteral(" |\n| --- | --- | --- | --- |\n");
    for (const auto& package : packages) {
        table += QStringLiteral("| %1 | %2 | %3 | %4 |\n")
                     .arg(package.name, package.version,
                          LicenseLink(package.license.isEmpty() ? Tr("License text") : package.license, package.name),
                          package.website.isEmpty()
                              ? QStringLiteral("<https://github.com/microsoft/vcpkg/tree/master/ports/%1>").arg(package.name)
                              : QStringLiteral("<%1>").arg(package.website));
    }
    return table;
}

/// The rows of the tables that `names` begin, with their headings. Some chapters hold as a whole.
QString OnlyWith(const QString& notices, const QStringList& names) {
    static const QStringList kWhole{QStringLiteral("Values of the materials"), QStringLiteral("In the installer for Windows"),
                                    QStringLiteral("Credits that licenses ask for"), QStringLiteral("Corresponding source")};
    QString out;
    for (const auto& chapter : notices.split(QLatin1String("\n## "), Qt::SkipEmptyParts)) {
        const QString title = chapter.section(QLatin1Char('\n'), 0, 0);
        QStringList lines;
        int rows = 0;
        for (const auto& line : chapter.split(QLatin1Char('\n'))) {
            const bool isRow = line.startsWith(QLatin1String("| ")) && !line.startsWith(QLatin1String("| Software |")) && !line.startsWith(QLatin1String("| ---"));
            const bool isIn = isRow && std::ranges::any_of(names, [&line](const QString& name) { return line.startsWith(QLatin1String("| ") + name); });
            rows += isIn ? 1 : 0;
            if (!isRow || isIn) {
                lines << line;
            }
        }
        if (kWhole.contains(title)) {
            out += QLatin1String("\n## ") + chapter;
        } else if (rows > 0) {
            out += QLatin1String("\n## ") + lines.join(QLatin1Char('\n'));
        }
    }
    return out;
}

/// The chapters of THIRD_PARTY_NOTICES.md that hold for the running program
QString Notices() {
    // The first heading and the sentence on SPARK3D's own license are already said above.
    QString notices = Read(QStringLiteral("THIRD_PARTY_NOTICES.md"));
    notices.remove(0, notices.indexOf(QLatin1String("\n## ")));
    const qsizetype vault = notices.indexOf(QLatin1String("\n## In Spark Vault\n"));
    const QString list = notices.sliced(vault).section(QLatin1Char('\n'), -1, -1, QString::SectionSkipEmpty);
    notices.truncate(vault); // It is the last chapter.
    if (CurrentProgram() != Program::SparkVault) {
        return notices;
    }
    QStringList names = list.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (auto& name : names) {
        name = name.trimmed();
    }
    return OnlyWith(notices, names);
}

} // namespace

const AboutData& AboutData::Instance() {
    static const AboutData data = [] {
        AboutData result;
        const auto json = QJsonDocument::fromJson(Read(QStringLiteral("about.json")).toUtf8()).object();
        result.date = QDate::fromString(json[QLatin1String("date")].toString(), Qt::ISODate);
        result.commit = json[QLatin1String("commit")].toString();
        for (const auto& value : json[QLatin1String("packages")].toArray()) {
            const auto package = value.toObject();
            result.packages << Package{package[QLatin1String("name")].toString(), package[QLatin1String("version")].toString(),
                                       package[QLatin1String("license")].toString(), package[QLatin1String("website")].toString()};
        }
        return result;
    }();
    return data;
}

QString LicenseText(const QString& name) {
    return Read(name == QLatin1String("SPARK3D") ? QStringLiteral("LICENSE") : QStringLiteral("licenses/%1.txt").arg(name));
}

namespace {

/// Version, date, copyright and license of a program from another repository
QString AboutOtherProgram() {
    const auto& facts = CurrentFacts();
    return Tr("**Version:** %1\n\n**Created:** %2\n\n"
              "Copyright © %3 %4. %5 is free software. You may pass it on and change it "
              "under the terms of the GNU General Public License, version 3. It comes with **no warranty**, "
              "to the extent that the law permits.\n\n"
              "[Read the license](license:SPARK3D) · [Get the source code](%6)\n\n%7"
              "## Open source software in %5")
        .arg(facts.version, facts.created, QString::number(AboutData::Instance().date.year()), facts.authors, facts.name, facts.sourceCode,
             facts.madeFrom.isEmpty() ? QString() : facts.madeFrom + QStringLiteral("\n\n"));
}

/// The same for SPARK3D and Spark Vault
QString AboutOwnProgram() {
    const auto& data = AboutData::Instance();
    QString created = QLocale().toString(data.date, QLocale::LongFormat);
    if (!data.commit.isEmpty()) {
        created += Tr(" (commit %1)").arg(data.commit);
    }
    // The GPL asks for this notice: copyright, no warranty, the right to pass it on, and the license.
    return Tr("**Version:** %1\n\n**Created:** %2\n\n"
              "Copyright © %3 the Spark Designer authors. %4 is free software. You may pass it on and change it "
              "under the terms of the GNU General Public License, version 3. It comes with **no warranty**, "
              "to the extent that the law permits.\n\n"
              "[Read the license](license:SPARK3D) · [Get the source code](https://github.com/jraya113/SPARK3D)\n\n"
              "## Open source software in %4")
        .arg(QCoreApplication::applicationVersion(), created, QString::number(data.date.year()), ProgramName());
}

} // namespace

QString AboutMarkdown() {
    const QString text = CurrentProgram() == Program::Other ? AboutOtherProgram() : AboutOwnProgram();
    QString notices = Notices();
    notices.replace(QLatin1String("\n## "), QLatin1String("\n### "));
    return text + QLatin1Char('\n') + notices + PackageTable();
}

AboutWindow::AboutWindow() {
    setObjectName(QStringLiteral("aboutWindow"));
    setWindowTitle(tr("About %1").arg(ProgramName()));
    setWindowIcon(icons::MakeIcon(QStringLiteral("about"), icons::IconTheme::DesktopLight));
    setAttribute(Qt::WA_QuitOnClose, false); // Closing the main window ends the program.
    setAttribute(Qt::WA_DeleteOnClose);
    setPalette(WindowColors(icons::DesktopIconTheme() == icons::IconTheme::DesktopDark));

    auto* title = new QLabel(this);
    title->setObjectName(QStringLiteral("aboutLogo"));
    title->setAccessibleName(ProgramName());
    const qreal scale = devicePixelRatioF();
    const bool isVault = CurrentProgram() == Program::SparkVault;
    QPixmap logo = isVault ? icons::VaultIcon().pixmap(QSize(72, 72), scale) : QPixmap::fromImage(icons::RenderLogo(qRound(104 * scale)));
    logo.setDevicePixelRatio(scale);
    title->setPixmap(logo);
    title->setContentsMargins(24, 20, 24, 8);
    text_ = new QTextBrowser(this);
    text_->setObjectName(QStringLiteral("aboutText"));
    text_->setOpenLinks(false);
    text_->setFrameShape(QFrame::NoFrame);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(title);
    column->addWidget(text_);
    for (auto* widget : findChildren<QWidget*>()) {
        widget->setPalette(palette());
    }
    resize(900, 720);
#if defined(Q_OS_ANDROID)
    touch::ReadByFinger(*text_);
#endif

    connect(text_, &QTextBrowser::anchorClicked, this, &AboutWindow::Open);
    ShowAbout();
}

void AboutWindow::ShowAbout() {
    auto* document = text_->document();
    auto font = text_->font();
    font.setPointSizeF(10.5);
    document->setDefaultFont(font);
    document->setDocumentMargin(24);
    document->setMarkdown(AboutMarkdown());
    DrawTableLines(document, palette().color(QPalette::PlaceholderText));
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().headingLevel() > 0) {
            auto format = block.blockFormat();
            format.setTopMargin(20);
            format.setBottomMargin(8);
            QTextCursor(block).setBlockFormat(format);
        }
    }
    text_->moveCursor(QTextCursor::Start); // The tables leave it at their end.
}

void AboutWindow::Open(const QUrl& link) {
    if (link.scheme() == QLatin1String("license")) {
        const auto license = LicenseText(link.path());
        if (license.isEmpty()) {
            return;
        }
        position_ = text_->verticalScrollBar()->value();
        text_->setHtml(QStringLiteral("<p><a href=\"about:\">%1</a></p><h2>%2</h2><pre style=\"white-space: pre-wrap\">%3</pre>")
                           .arg(tr("Back"), link.path().toHtmlEscaped(), license.toHtmlEscaped()));
    } else if (link.scheme() == QLatin1String("about")) {
        ShowAbout();
        QTimer::singleShot(0, this, [this]() { text_->verticalScrollBar()->setValue(position_); });
    } else {
        QDesktopServices::openUrl(link);
    }
}

AboutWindow* OpenAbout() {
    static QPointer<AboutWindow> window;
    delete window; // Opens at the top, in the colors of the current theme
    window = new AboutWindow;
    // Without a parent, nobody else would delete it before the application goes.
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, window, [] { delete window; });
#if defined(Q_OS_ANDROID)
    window->showMaximized(); // The back button closes it.
#else
    window->show();
#endif
    window->raise();
    window->activateWindow();
    return window;
}

} // namespace spark3d::ui::help
