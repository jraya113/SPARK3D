#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

#include <cstdint>
#include <map>
#include <utility>
#include <vector>

class QWidget;

namespace spark3d::ui::desktop {

/// Remembers how the files of the open documents were when the documents read or wrote them, so that saving does not undo
/// what another program did meanwhile. Spark Vault as a program of its own can get a newer version or change properties.
class DiskChanges final : public QObject {
    Q_OBJECT

public:
    explicit DiskChanges(QObject* parent);
    ~DiskChanges() override;

    /// The document in this file is as it is on the disk now.
    void Note(const QString& file);
    [[nodiscard]] bool HasChanged(const QString& file) const;
    /// Asks the user when the file has changed. False when it must stay as it is.
    [[nodiscard]] bool MayReplace(const QString& file, QWidget* parent) const;
    /// The question itself. `advice` says how to keep the changes of the file.
    [[nodiscard]] static bool Ask(const QString& file, const QString& advice, QWidget* parent);

private:
    friend class OwnWrite;
    std::map<QString, std::uint64_t> seen_; // See package::StampOf
};

/// While it exists, SPARK3D itself writes to the file. That can change other documents in it too, such as their revisions,
/// and is no reason to ask later. What another program had changed before still is one.
class OwnWrite final {
public:
    explicit OwnWrite(const QString& file);
    ~OwnWrite();
    OwnWrite(const OwnWrite&) = delete;
    OwnWrite& operator=(const OwnWrite&) = delete;

private:
    std::vector<std::pair<QPointer<DiskChanges>, QString>> unchanged_;
};

} // namespace spark3d::ui::desktop
