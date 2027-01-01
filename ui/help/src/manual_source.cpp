#include "manual_source.hpp"

#include "spark3d/package/instruction_program.hpp"

#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace spark3d::ui::help {

namespace {

QString ReadPage(const char* name) {
    QFile file(QStringLiteral(":/spark3d/ui/help/") + QLatin1String(name));
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll()).remove(QLatin1Char('\r')) : QString();
}

/// "{instructor}" is the name of the program for work instructions, "{app}" is the name of the program, and "{either:A|B}" is A in SPARK3D and B in Spark Vault.
QString ForProgram(QString text, Program program) {
    text.replace(QLatin1String("{instructor}"), QLatin1String(package::kInstructionProgram));
    static const QRegularExpression kEither(QStringLiteral("\\{either:([^|{}]*)\\|([^{}]*)\\}"));
    text.replace(kEither, program == Program::SparkVault ? QStringLiteral("\\2") : QStringLiteral("\\1"));
    return text.replace(QLatin1String("{app}"), program == Program::SparkVault ? QLatin1String("Spark Vault") : QLatin1String("Spark Designer"));
}

/// The heading with this id and what follows it, up to the next heading
QString Section(const QString& manual, const QString& id) {
    const QRegularExpression heading(QStringLiteral("^#{2,4} [^\\n]*\\{#(?:[^}\\n]* )?%1[ }][^\\n]*$").arg(QRegularExpression::escape(id)),
                                     QRegularExpression::MultilineOption);
    static const QRegularExpression kNext(QStringLiteral("^#{1,4} "), QRegularExpression::MultilineOption);
    const auto found = heading.match(manual);
    if (!found.hasMatch()) {
        qWarning("The manual has no section %s", qPrintable(id));
        return {};
    }
    const auto next = kNext.match(manual, found.capturedEnd());
    return manual.sliced(found.capturedStart(), (next.hasMatch() ? next.capturedStart() : manual.size()) - found.capturedStart()).trimmed();
}

/// Links to chapters that only the other manual has become plain words.
QString WithoutLostLinks(const QString& text) {
    static const QRegularExpression kIds(QStringLiteral("^#{1,4} [^\\n]*\\{#([^}\\n]+)\\}$"), QRegularExpression::MultilineOption);
    static const QRegularExpression kLink(QStringLiteral("\\[([^\\]\\n]+)\\]\\(#([^)\\n]+)\\)"));
    QSet<QString> ids;
    for (auto it = kIds.globalMatch(text); it.hasNext();) {
        for (const auto& id : it.next().captured(1).split(QLatin1Char(' '))) {
            ids.insert(id);
        }
    }
    QString out;
    qsizetype done = 0;
    for (auto it = kLink.globalMatch(text); it.hasNext();) {
        const auto link = it.next();
        if (!ids.contains(link.captured(2))) {
            out += QStringView(text).sliced(done, link.capturedStart() - done);
            out += link.captured(1);
            done = link.capturedEnd();
        }
    }
    return out + QStringView(text).sliced(done);
}

} // namespace

QString ManualSource(Program program) {
    const QString manual = ReadPage("manual.md");
    if (program == Program::Spark3d) {
        return ForProgram(manual, program);
    }
    static const QRegularExpression kInclude(QStringLiteral("^\\{include ([^}]+)\\}$"));
    QStringList lines;
    for (const auto& line : ReadPage("vault_manual.md").split(QLatin1Char('\n'))) {
        const auto include = kInclude.match(line);
        if (!include.hasMatch()) {
            lines << line;
            continue;
        }
        for (const auto& id : include.captured(1).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            lines << Section(manual, id) << QString();
        }
    }
    return WithoutLostLinks(ForProgram(lines.join(QLatin1Char('\n')), program));
}

} // namespace spark3d::ui::help
