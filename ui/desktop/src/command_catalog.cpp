#include "command_catalog.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QRegularExpression>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr auto kFormat = "spark3d-customization";
constexpr int kLongestAlias = 8;

bool Overlap(CommandPlace a, CommandPlace b) {
    if (a == b || a == CommandPlace::Everywhere || b == CommandPlace::Everywhere) {
        return true;
    }
    const auto isModel = [](CommandPlace place) { return place == CommandPlace::Model || place == CommandPlace::Assembly; };
    return isModel(a) && isModel(b);
}

} // namespace

QByteArray ToJson(const Customization& changes) {
    QJsonObject keys;
    for (const auto& [id, typed] : changes.keys) {
        keys[id] = typed;
    }
    QJsonObject menus;
    for (const auto& [situation, commands] : changes.menus) {
        QJsonArray list;
        for (const auto& id : commands) {
            list.append(id);
        }
        menus[situation] = list;
    }
    const QJsonObject root{{QStringLiteral("format"), QLatin1String(kFormat)},
                           {QStringLiteral("version"), 1},
                           {QStringLiteral("keys"), keys},
                           {QStringLiteral("ribbon"), QJsonArray::fromStringList(changes.ribbon)},
                           {QStringLiteral("ribbonTab"), changes.ribbonTab},
                           {QStringLiteral("menus"), menus}};
    return QJsonDocument(root).toJson();
}

std::optional<Customization> CustomizationFrom(const QByteArray& json) {
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root[QLatin1String("format")].toString() != QLatin1String(kFormat)) {
        return std::nullopt;
    }
    Customization out;
    const QJsonObject keys = root[QLatin1String("keys")].toObject();
    for (auto it = keys.begin(); it != keys.end(); ++it) {
        const QString typed = it.value().toString();
        const QString normal = NormalKeys(typed);
        if (typed.isEmpty() || (!normal.isEmpty() && CommandCatalog::ProblemOf(normal).isEmpty())) {
            out.keys[it.key()] = normal;
        }
    }
    for (const auto& id : root[QLatin1String("ribbon")].toArray()) {
        if (const QString name = id.toString(); !name.isEmpty() && !out.ribbon.contains(name)) {
            out.ribbon << name;
        }
    }
    out.ribbonTab = root[QLatin1String("ribbonTab")].toString();
    const QJsonObject menus = root[QLatin1String("menus")].toObject();
    for (auto it = menus.begin(); it != menus.end(); ++it) {
        const QJsonArray list = it.value().toArray();
        if (list.size() == 8) {
            for (int i = 0; i < 8; ++i) {
                out.menus[it.key()][static_cast<std::size_t>(i)] = list[i].toString();
            }
        }
    }
    return out;
}

bool IsAlias(const QString& keys) {
    static const QRegularExpression functionKey(QStringLiteral("^F([1-9]|[12][0-9]|3[0-5])$"));
    if (functionKey.match(keys).hasMatch()) {
        return false; // A key of its own
    }
    return !keys.isEmpty() && std::all_of(keys.begin(), keys.end(), [](QChar c) {
        return (c >= QLatin1Char('A') && c <= QLatin1Char('Z')) || (c >= QLatin1Char('0') && c <= QLatin1Char('9'));
    });
}

QString NormalKeys(const QString& typed) {
    const QString plain = typed.trimmed();
    // Names of keys, such as Home, are written with small letters. An alias is not.
    const QKeySequence keys(plain);
    const bool isNamed = plain.size() > 1 && keys.count() == 1 && keys[0].key() != Qt::Key_unknown;
    if (!isNamed && plain.size() <= kLongestAlias && IsAlias(plain.toUpper())) {
        return plain.toUpper();
    }
    if (keys.count() != 1 || keys[0].key() == Qt::Key_unknown) {
        return {};
    }
    return keys.toString(QKeySequence::PortableText);
}

void CommandCatalog::Add(const CatalogCommand& command) {
    if (byId_.emplace(command.id, commands_.size()).second) {
        commands_.push_back(command);
    }
}

const CatalogCommand* CommandCatalog::Find(const QString& id) const {
    const auto it = byId_.find(id);
    return it == byId_.end() ? nullptr : &commands_[it->second];
}

QString CommandCatalog::KeysOf(const QString& id) const {
    if (const auto it = changes_.keys.find(id); it != changes_.keys.end()) {
        return it->second;
    }
    const auto* command = Find(id);
    return command ? command->standardKeys : QString();
}

void CommandCatalog::SetKeys(const QString& id, const QString& keys) {
    const auto* command = Find(id);
    if (command && command->standardKeys == keys) {
        changes_.keys.erase(id);
    } else {
        changes_.keys[id] = keys;
    }
}

std::vector<const CatalogCommand*> CommandCatalog::Clashes(const QString& id, const QString& keys) const {
    std::vector<const CatalogCommand*> out;
    const auto* own = Find(id);
    for (const auto& command : commands_) {
        if (own && !keys.isEmpty() && command.id != id && Overlap(command.place, own->place) && KeysOf(command.id) == keys) {
            out.push_back(&command);
        }
    }
    return out;
}

QString CommandCatalog::ProblemOf(const QString& keys) {
    const auto say = [](const char* text) { return QCoreApplication::translate("CommandCatalog", text); };
    if (keys.isEmpty() || IsAlias(keys)) {
        return {};
    }
    const auto pressed = QKeySequence(keys, QKeySequence::PortableText)[0];
    switch (pressed.key()) {
    case Qt::Key_Escape:
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
    case Qt::Key_Backspace:
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        if (pressed.keyboardModifiers() == Qt::NoModifier) {
            return say("This key has a fixed meaning.");
        }
        break;
    case Qt::Key_F2:
    case Qt::Key_F3:
    case Qt::Key_F4:
        if (pressed.keyboardModifiers() == Qt::NoModifier) {
            return say("This key turns, moves or zooms the view while it is held.");
        }
        break;
    case Qt::Key_C:
    case Qt::Key_V:
    case Qt::Key_X:
    case Qt::Key_A:
        if (pressed.keyboardModifiers() == Qt::ControlModifier) {
            return say("Text fields need this key.");
        }
        break;
    default: break;
    }
    return {};
}

std::vector<const CatalogCommand*> CommandCatalog::Matching(const QString& typed, const std::function<bool(CommandPlace)>& works) const {
    std::vector<const CatalogCommand*> out;
    const QString wanted = typed.toUpper();
    for (const auto& command : commands_) {
        const QString keys = KeysOf(command.id);
        if (!wanted.isEmpty() && IsAlias(keys) && keys.startsWith(wanted) && works(command.place)) {
            out.push_back(&command);
        }
    }
    std::stable_sort(out.begin(), out.end(), [this](const auto* a, const auto* b) {
        const QString first = KeysOf(a->id);
        const QString second = KeysOf(b->id);
        return first.size() != second.size() ? first.size() < second.size() : first < second;
    });
    return out;
}

QStringList CommandCatalog::FirstLetters() const {
    QStringList out;
    for (const auto& command : commands_) {
        const QString keys = KeysOf(command.id);
        if (IsAlias(keys) && !out.contains(keys.left(1))) {
            out << keys.left(1);
        }
    }
    return out;
}

QString StandardKeysOfButton(const QString& name) {
    static const std::map<QString, QString> kKeys{
        {QStringLiteral("sketch.fillet"), QStringLiteral("F")},
        {QStringLiteral("sketch.chamfer"), QStringLiteral("CH")},
        {QStringLiteral("sketch.extend"), QStringLiteral("EX")},
        {QStringLiteral("sketch.move"), QStringLiteral("MO")},
        {QStringLiteral("sketch.rotate"), QStringLiteral("RO")},
        {QStringLiteral("sketch.pattern_rect"), QStringLiteral("RP")},
        {QStringLiteral("sketch.pattern_circ"), QStringLiteral("CP")},
        {QStringLiteral("sketch.mirror"), QStringLiteral("MI")},
        {QStringLiteral("sketch.text"), QStringLiteral("T")},
        {QStringLiteral("sketch.point"), QStringLiteral("PO")},
        {QStringLiteral("sketch.spline"), QStringLiteral("SP")},
        {QStringLiteral("sketch.equal"), QStringLiteral("=")},
        {QStringLiteral("sketch.horiz"), QStringLiteral("-")},
        {QStringLiteral("sketch.vert"), QStringLiteral("I")},
        {QStringLiteral("directEditButton"), QStringLiteral("DE")},
        {QStringLiteral("boxButton"), QStringLiteral("BOX")},
        {QStringLiteral("cylinderButton"), QStringLiteral("CYL")},
        {QStringLiteral("interferenceButton"), QStringLiteral("IA")},
        {QStringLiteral("assemblyPatternButton"), QStringLiteral("PC")},
        {QStringLiteral("baseViewsButton"), QStringLiteral("BV")},
        {QStringLiteral("projectedViewButton"), QStringLiteral("PV")},
        {QStringLiteral("auxiliaryViewButton"), QStringLiteral("AV")},
        {QStringLiteral("drawingSectionButton"), QStringLiteral("SV")},
        {QStringLiteral("detailViewButton"), QStringLiteral("DV")},
        {QStringLiteral("breakViewButton"), QStringLiteral("BRV")},
        {QStringLiteral("drawingDimensionButton"), QStringLiteral("D")},
        {QStringLiteral("drawingTextButton"), QStringLiteral("T")},
        {QStringLiteral("leaderTextButton"), QStringLiteral("LE")},
        {QStringLiteral("balloonButton"), QStringLiteral("B")},
        {QStringLiteral("datumButton"), QStringLiteral("DI")},
        {QStringLiteral("surfaceTextureButton"), QStringLiteral("ST")},
        {QStringLiteral("geometricToleranceButton"), QStringLiteral("FC")},
        {QStringLiteral("weldSymbolButton"), QStringLiteral("WS")},
        {QStringLiteral("partsListButton"), QStringLiteral("PL")},
        {QStringLiteral("holeTableButton"), QStringLiteral("HTV")},
        {QStringLiteral("revisionTableButton"), QStringLiteral("RTB")},
        {QStringLiteral("autoBalloonButton"), QStringLiteral("BA")},
        {QStringLiteral("centerMarkButton"), QStringLiteral("CM")},
        {QStringLiteral("centerLineButton"), QStringLiteral("CL")},
        {QStringLiteral("ordinateDimensionButton"), QStringLiteral("ODS")},
        {QStringLiteral("baselineDimensionButton"), QStringLiteral("BDA")},
        {QStringLiteral("revisionMarkButton"), QStringLiteral("RT")},
        {QStringLiteral("customTableButton"), QStringLiteral("TB")},
        {QStringLiteral("newSheetButton"), QStringLiteral("Ctrl+Shift+N")},
    };
    const auto it = kKeys.find(name);
    return it == kKeys.end() ? QString() : it->second;
}

} // namespace spark3d::ui::desktop
