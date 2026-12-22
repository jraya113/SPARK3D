#pragma once

#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/phone/model_loader.hpp"
#include "spark3d/ui/phone/model_shelf.hpp"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <optional>
#include <string>

namespace spark3d::ui::phone {

/// Which model the phone shows, and how it gets there. QML sees it as `phone`.
class PhoneModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool opened READ Opened NOTIFY Changed)
    Q_PROPERTY(bool busy READ Busy NOTIFY Changed)
    Q_PROPERTY(QString busyText READ BusyText NOTIFY Changed)
    Q_PROPERTY(QString title READ Title NOTIFY Changed)
    Q_PROPERTY(QString error READ Error NOTIFY Changed)
    /// The models that were opened last, each with id, name, kind and opened
    Q_PROPERTY(QVariantList recents READ Recents NOTIFY Changed)
    /// The files that the assembly on show misses
    Q_PROPERTY(QStringList missing READ Missing NOTIFY Changed)

public:
    /// `folder` is where the copies of opened files go.
    PhoneModel(document::DocumentSession& session, const QString& folder, QObject* parent = nullptr);
    ~PhoneModel() override;

    [[nodiscard]] bool Opened() const noexcept { return opened_; }
    [[nodiscard]] bool Busy() const noexcept { return busy_; }
    [[nodiscard]] const QString& BusyText() const noexcept { return busyText_; }
    [[nodiscard]] const QString& Title() const noexcept { return title_; }
    [[nodiscard]] const QString& Error() const noexcept { return error_; }
    [[nodiscard]] const QVariantList& Recents() const noexcept { return recents_; }
    [[nodiscard]] const QStringList& Missing() const noexcept { return missing_; }

    /// Opens a file. With several, the first assembly that is no part of another one opens, and the
    /// other documents are its parts.
    void Open(const QStringList& files);
    /// Looks for the missing parts in a folder.
    void FindPartsIn(const QString& folder);

    Q_INVOKABLE void pickFiles();
    Q_INVOKABLE void pickPartFolder();
    Q_INVOKABLE void openRecent(const QString& id);
    Q_INVOKABLE void removeRecent(const QString& id);
    Q_INVOKABLE void openExample();
    Q_INVOKABLE void close();
    Q_INVOKABLE void dismissError();
    /// The rows that describe a body, each with label and value.
    Q_INVOKABLE QVariantList facts(const QString& bodyId) const;

signals:
    void Changed();
    /// Another model is in the session now. `bodies` are ready for the view.
    void loaded(const std::vector<spark3d::viewport::BodyGeometry>& bodies, const std::string& finish);
    void Closed();
    void Message(const QString& text);

private:
    /// What a job on the other thread brings back.
    struct Outcome {
        std::optional<kernel::Result<LoadedModel>> model; // Empty when the one on show stays
        std::optional<ModelShelf::Entry> entry;
        QString title;
        QStringList missing;
        QString message;
    };
    void Run(const QString& text, std::function<Outcome()> job);
    void Take(Outcome& outcome);
    void ReadShelf();
    [[nodiscard]] static Outcome Load(const ModelShelf::Entry& entry);

    document::DocumentSession& session_;
    ModelShelf shelf_; // While busy, only the job uses it
    QThreadPool worker_;
    std::optional<ModelShelf::Entry> entry_;
    bool opened_ = false;
    bool busy_ = false;
    QString busyText_;
    QString title_;
    QString error_;
    QString material_;
    std::string materialData_;
    QVariantList recents_;
    QStringList missing_;
    QStringList waiting_; // Came while busy, for example from another app
};

} // namespace spark3d::ui::phone
