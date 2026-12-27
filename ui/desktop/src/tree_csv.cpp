#include "tree_csv.hpp"

#include <QStringList>
#include <QTreeWidget>

#include <functional>

namespace spark3d::ui::desktop {

namespace {

/// A name in a file from somebody else can look like a formula, which a spreadsheet would run. An apostrophe
/// in front makes it text.
QString Quoted(QString text) {
    bool isNumber = false;
    text.toDouble(&isNumber);
    if (!isNumber && !text.isEmpty() && QStringLiteral("=+-@\t\r").contains(text.front())) {
        text.prepend(QLatin1Char('\''));
    }
    return QLatin1Char('"') + text.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"');
}

} // namespace

QByteArray AsCsv(const QTreeWidget& tree) {
    QStringList lines;
    const auto line = [&](const std::function<QString(int)>& text) {
        QStringList cells;
        for (int c = 0; c < tree.columnCount(); ++c) {
            cells << Quoted(text(c));
        }
        lines << cells.join(QLatin1Char(','));
    };
    line([&](int c) { return tree.headerItem()->text(c); });
    const std::function<void(const QTreeWidgetItem*)> add = [&](const QTreeWidgetItem* item) {
        line([&](int c) { return item->text(c); });
        for (int i = 0; i < item->childCount(); ++i) {
            add(item->child(i));
        }
    };
    for (int i = 0; i < tree.topLevelItemCount(); ++i) {
        add(tree.topLevelItem(i));
    }
    // Excel only reads UTF-8 when the file starts with this mark.
    return "\xEF\xBB\xBF" + lines.join(QStringLiteral("\r\n")).toUtf8() + "\r\n";
}

} // namespace spark3d::ui::desktop
