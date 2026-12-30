#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// Where the keys of a command work. The same letters can mean something else in a sketch.
enum class CommandPlace {
    Everywhere,
    Model,
    Assembly, // Only while the document has parts
    Sketch,
    Drawing,
};

struct CatalogCommand {
    QString id; // Of the command registry, or the object name of its button
    QString label;
    QString group; // The ribbon tab
    QString icon;
    CommandPlace place = CommandPlace::Model;
    QString standardKeys; // Letters such as CH, or a combination such as Ctrl+S
};

/// What the user has changed. Everything else stays as SPARK3D comes.
struct Customization {
    std::map<QString, QString> keys; // By command. Empty text for a command without keys
    QStringList ribbon;              // Commands of the own panel
    QString ribbonTab;               // The tab that has it. The first one when empty
    std::map<QString, std::array<QString, 8>> menus; // Commands of the right-click menus, by situation, clockwise from the top

    bool operator==(const Customization&) const = default;
};

[[nodiscard]] QByteArray ToJson(const Customization& changes);
/// Nothing when this is not such a file. Leaves out what it does not know.
[[nodiscard]] std::optional<Customization> CustomizationFrom(const QByteArray& json);

/// True for one or more letters and digits, which are typed one after the other.
[[nodiscard]] bool IsAlias(const QString& keys);
/// The keys as they are written: capital letters, or the usual names of a combination. Empty when they are not valid.
[[nodiscard]] QString NormalKeys(const QString& typed);

/// Every command that the desktop has, with the keys that start it.
class CommandCatalog {
public:
    /// The first one with an ID counts.
    void Add(const CatalogCommand& command);
    /// For a command that is gone, such as that of a plugin. The keys that the user gave it stay for when it returns.
    void Remove(const QString& id);
    [[nodiscard]] const std::vector<CatalogCommand>& All() const noexcept { return commands_; }
    [[nodiscard]] const CatalogCommand* Find(const QString& id) const;

    [[nodiscard]] const Customization& Changes() const noexcept { return changes_; }
    void SetChanges(const Customization& changes) { changes_ = changes; }

    [[nodiscard]] QString KeysOf(const QString& id) const;
    /// Gives a command other keys. Those that come with SPARK3D are not kept as a change.
    void SetKeys(const QString& id, const QString& keys);
    /// The commands that already have these keys in a place where this command works too.
    [[nodiscard]] std::vector<const CatalogCommand*> Clashes(const QString& id, const QString& keys) const;
    /// Why these keys cannot be used, or nothing.
    [[nodiscard]] static QString ProblemOf(const QString& keys);

    /// The commands whose letters begin with `typed`, the exact ones first. `works` says which places count now.
    [[nodiscard]] std::vector<const CatalogCommand*> Matching(const QString& typed, const std::function<bool(CommandPlace)>& works) const;
    /// The letters that some command begins with.
    [[nodiscard]] QStringList FirstLetters() const;

private:
    std::vector<CatalogCommand> commands_;
    std::map<QString, std::size_t> byId_;
    Customization changes_;
};

/// Keys of commands that only have a button, and so are not in the command registry.
[[nodiscard]] QString StandardKeysOfButton(const QString& name);

} // namespace spark3d::ui::desktop
