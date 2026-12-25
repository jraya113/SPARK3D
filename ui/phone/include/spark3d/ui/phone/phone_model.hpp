#pragma once

#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/phone/model_loader.hpp"
#include "spark3d/ui/phone/model_shelf.hpp"
#include "spark3d/ui/sheets/drawing_reader.hpp"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>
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
    /// The model on show has a drawing, or the open file is one
    Q_PROPERTY(bool hasDrawing READ HasDrawing NOTIFY Changed)
    /// The open file is a drawing, so there is no 3D model to go back to
    Q_PROPERTY(bool onlyDrawing READ OnlyDrawing NOTIFY Changed)
    /// A sheet of the drawing covers the model
    Q_PROPERTY(bool showsSheet READ ShowsSheet NOTIFY Changed)
    /// The names of the sheets, and the one on show
    Q_PROPERTY(QStringList sheets READ Sheets NOTIFY Changed)
    Q_PROPERTY(int sheet READ SheetIndex NOTIFY Changed)
    /// The page that opens files from somewhere else, see SetVaultPage. Empty hides its button
    Q_PROPERTY(QUrl vaultPage READ VaultPage NOTIFY Changed)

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

    [[nodiscard]] bool HasDrawing() const noexcept { return hasDrawing_; }
    [[nodiscard]] bool OnlyDrawing() const noexcept { return onlyDrawing_; }
    [[nodiscard]] bool ShowsSheet() const noexcept { return sheet_ != nullptr; }
    [[nodiscard]] const QStringList& Sheets() const noexcept { return sheets_; }
    [[nodiscard]] int SheetIndex() const noexcept { return sheetIndex_; }
    /// The sheet on show, or null.
    [[nodiscard]] const std::shared_ptr<const drawing::SheetGraphics>& Sheet() const noexcept { return sheet_; }
    [[nodiscard]] const QUrl& VaultPage() const noexcept { return vaultPage_; }
    void SetVaultPage(const QUrl& page);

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
    Q_INVOKABLE void showDrawing();
    Q_INVOKABLE void showSheet(int index);
    Q_INVOKABLE void showModel();
    Q_INVOKABLE void close();
    Q_INVOKABLE void dismissError();
    /// The rows that describe a body, each with label and value.
    Q_INVOKABLE QVariantList facts(const QString& bodyId) const;

signals:
    void Changed();
    /// Another model is in the session now. `bodies` are ready for the view.
    void loaded(const std::vector<spark3d::viewport::BodyGeometry>& bodies, const std::string& finish,
                const std::vector<spark3d::viewport::BodyLook>& looks);
    void Closed();
    void Message(const QString& text);

private:
    /// What a job on the other thread brings back.
    struct Outcome {
        std::optional<kernel::Result<LoadedModel>> model; // Empty when the one on show stays
        std::string error;                                        // Why there is no drawing
        std::shared_ptr<const sheets::ReadDrawing> drawing;
        std::shared_ptr<const drawing::SheetGraphics> sheet;
        int sheetIndex = 0;
        std::optional<ModelShelf::Entry> entry;
        QString title;
        QStringList missing;
        QString message;
    };
    void Run(const QString& text, std::function<Outcome()> job);
    void Take(Outcome& outcome);
    void ReadShelf();
    [[nodiscard]] static Outcome Load(const ModelShelf::Entry& entry);
    /// Reads the drawing of a file, with the first sheet that has something on it.
    static void LoadSheets(const std::filesystem::path& file, Outcome& out);
    static void Compose(int sheet, Outcome& out);
    void LeaveDrawing();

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
    bool hasDrawing_ = false;
    bool onlyDrawing_ = false;
    std::shared_ptr<const sheets::ReadDrawing> drawing_; // Read when it is first shown. Only jobs work with its model
    std::shared_ptr<const drawing::SheetGraphics> sheet_;
    QStringList sheets_;
    int sheetIndex_ = 0;
    QUrl vaultPage_;
    QStringList waiting_; // Came while busy, for example from another app
};

} // namespace spark3d::ui::phone
