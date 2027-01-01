#include "spark3d/ui/help/manual.hpp"

#include "manual_source.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#include <QRegularExpression>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void InitHelpResources() {
    Q_INIT_RESOURCE(help_resources);
}

namespace spark3d::ui::help {

namespace {

constexpr int kCommandLevel = 4;

QString ShortcutOf(const QStringList& ids) {
    for (const auto& id : ids) {
        if (const auto keys = shell::StandardKeysOf(id.toStdString()); !keys.empty()) {
            return QString::fromStdString(std::string(keys)).replace(QLatin1String("Return"), QLatin1String("Enter")).replace(QLatin1String("PgUp"), QLatin1String("Page Up"));
        }
    }
    return {};
}

/// "Extrude {key:extrudeButton}" becomes "Extrude (**E**)". A command without keys leaves nothing behind.
QString WithKeys(QString line) {
    static const QRegularExpression kKey(QStringLiteral(" ?\\{key:([^}]+)\\}"));
    for (auto found = kKey.match(line); found.hasMatch(); found = kKey.match(line)) {
        const QString keys = ShortcutOf({found.captured(1)});
        line.replace(found.capturedStart(), found.capturedLength(), keys.isEmpty() ? QString() : QStringLiteral(" (**%1**)").arg(keys));
    }
    return line;
}

} // namespace

const Manual& Manual::Instance() {
    if (CurrentProgram() == Program::SparkVault) {
        static const Manual vault(Program::SparkVault);
        return vault;
    }
    if (CurrentProgram() == Program::Other) {
        static const Manual other(Program::Other);
        return other;
    }
    static const Manual manual(Program::Spark3d);
    return manual;
}

Manual::Manual(Program program) {
    InitHelpResources();
    // "#### Extrude {#extrudeButton model.extrude icon=extrude}"
    static const QRegularExpression kHeading(QStringLiteral("^(#{1,4}) (.+?)(?: \\{#([^}]+)\\})?$"));
    bool inSummary = false;
    for (const auto& written : ManualSource(program).split(QLatin1Char('\n'))) {
        const QString line = WithKeys(written);
        const auto heading = kHeading.match(line);
        if (heading.hasMatch()) {
            Topic topic;
            topic.level = static_cast<int>(heading.capturedLength(1));
            topic.title = heading.captured(2);
            for (const auto& part : heading.captured(3).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                if (part.startsWith(QLatin1String("icon="))) {
                    topic.icon = part.sliced(5);
                } else {
                    topic.ids << part;
                }
            }
            if (topic.ids.isEmpty()) {
                topic.ids << QStringLiteral("section-%1").arg(topics_.size());
            }
            topic.shortcut = ShortcutOf(topic.ids);
            topic.text = topic.title.toLower() + QLatin1Char('\n');
            for (const auto& id : topic.ids) {
                byId_.insert(id, topics_.size());
            }
            inSummary = topic.level == kCommandLevel;
            topics_ << topic;
            markdown_ += heading.captured(1) + QLatin1Char(' ') + topic.title + QLatin1Char('\n');
            continue;
        }
        markdown_ += line + QLatin1Char('\n');
        if (topics_.isEmpty()) {
            continue;
        }
        Topic& topic = topics_.last();
        topic.text += line.toLower() + QLatin1Char('\n');
        topic.body += line + QLatin1Char('\n');
        if (inSummary && !line.isEmpty()) {
            topic.summary = line;
            inSummary = false;
            if (!topic.shortcut.isEmpty()) {
                markdown_ += QStringLiteral("\nShortcut: **%1**\n").arg(topic.shortcut);
            }
        }
    }
}

const Topic* Manual::Find(const QString& id) const {
    const auto found = byId_.constFind(id);
    return found == byId_.cend() ? nullptr : &topics_[*found];
}

QString ToHtml(const QString& markdown) {
    // Summaries only use bold, code and links. A QTextDocument would add fonts and margins.
    static const QRegularExpression kBold(QStringLiteral("\\*\\*(.+?)\\*\\*"));
    static const QRegularExpression kCode(QStringLiteral("`(.+?)`"));
    static const QRegularExpression kLink(QStringLiteral("\\[(.+?)\\]\\(.+?\\)"));
    return markdown.toHtmlEscaped()
        .replace(kBold, QStringLiteral("<b>\\1</b>"))
        .replace(kCode, QStringLiteral("<code>\\1</code>"))
        .replace(kLink, QStringLiteral("\\1"));
}

} // namespace spark3d::ui::help
