#pragma once

#include <QDate>
#include <QList>
#include <QString>
#include <QWidget>

class QTextBrowser;
class QUrl;

namespace spark3d::ui::help {

/// A package that was built into the program or into something that it uses.
struct Package {
    QString name;
    QString version;
    QString license; // Empty when its recipe does not name one. The license text is always there.
    QString website; // May be empty
};

/// Written by about_data.cmake when the program is built.
struct AboutData {
    QDate date;     // Of the newest commit in this version
    QString commit; // Empty when the source had no Git history
    QList<Package> packages;

    static const AboutData& Instance();
};

/// What the window shows, as Markdown: version, license, and the software in THIRD_PARTY_NOTICES.md. For Spark Vault, only
/// the software that the notices name for it.
[[nodiscard]] QString AboutMarkdown();

/// The license text with this name: "SPARK3D", or the name of a package. Empty if there is none.
[[nodiscard]] QString LicenseText(const QString& name);

/// Version and date of the program, its license, and the open source software that it uses.
class AboutWindow : public QWidget {
    Q_OBJECT
public:
    AboutWindow();

    /// `license:<name>` shows a license here, `about:` returns, and other links open in the browser.
    void Open(const QUrl& link);

private:
    void ShowAbout();

    QTextBrowser* text_ = nullptr;
    int position_ = 0; // Where the reader left the list
};

AboutWindow* OpenAbout();

} // namespace spark3d::ui::help
