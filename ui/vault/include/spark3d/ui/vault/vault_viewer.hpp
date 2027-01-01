#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include <filesystem>
#include <memory>

namespace spark3d::ui::vault {

/// A look into a vault, on a Spark Vault server or in Google Drive: its folders and files, and the newest version of one of them.
/// It never changes anything there. The work runs on a thread of its own.
class VaultViewer final : public QObject {
    Q_OBJECT
    /// "signin", "fingerprint", "code", "vaults" or "files": what the page shows.
    Q_PROPERTY(QString step READ Step NOTIFY Changed)
    Q_PROPERTY(bool busy READ Busy NOTIFY Changed)
    Q_PROPERTY(QString error READ Error NOTIFY Changed)
    Q_PROPERTY(QString server READ Server NOTIFY Changed)
    Q_PROPERTY(QString user READ User NOTIFY Changed)
    /// The fingerprint that the user has to compare, and whether the server showed another one before.
    Q_PROPERTY(QString fingerprint READ Fingerprint NOTIFY Changed)
    Q_PROPERTY(bool changedServer READ ChangedServer NOTIFY Changed)
    /// Whether this device can use a vault in Google Drive, whether the user chose that, and whether the client file of
    /// Google is known already.
    Q_PROPERTY(bool hasDrive READ HasDrive CONSTANT)
    Q_PROPERTY(bool drive READ Drive WRITE SetDrive NOTIFY Changed)
    Q_PROPERTY(bool hasClient READ HasClient NOTIFY Changed)
    /// What the user has to type on this page of Google, in the step "code".
    Q_PROPERTY(QString code READ Code NOTIFY Changed)
    Q_PROPERTY(QString codePage READ CodePage NOTIFY Changed)
    /// The vaults in the Google Drive to choose from, in the step "vaults".
    Q_PROPERTY(QStringList vaults READ Vaults NOTIFY Changed)
    /// The name of the vault, and where in it the page is.
    Q_PROPERTY(QString title READ Title NOTIFY Changed)
    Q_PROPERTY(QString place READ Place NOTIFY Changed)
    Q_PROPERTY(bool top READ AtTop NOTIFY Changed)
    /// Folders first, then files: id, name, folder (bool), detail, canOpen and content.
    Q_PROPERTY(QVariantList entries READ Entries NOTIFY Changed)
    /// Addresses of the small pictures of the files, by their content. They arrive after the entries.
    Q_PROPERTY(QVariantMap pictures READ Pictures NOTIFY PicturesChanged)

public:
    /// `copies` is the folder for the files that it gets.
    explicit VaultViewer(const QString& copies, QObject* parent = nullptr);
    ~VaultViewer() override;

    /// Whether a file belongs to a vault, which looks after its versions. For document::SetFilesQuestion.
    [[nodiscard]] static bool IsFromVault(const std::filesystem::path& file);

    [[nodiscard]] QString Step() const;
    [[nodiscard]] bool Busy() const;
    [[nodiscard]] QString Error() const;
    [[nodiscard]] QString Server() const;
    [[nodiscard]] QString User() const;
    [[nodiscard]] QString Fingerprint() const;
    [[nodiscard]] bool ChangedServer() const;
    [[nodiscard]] bool HasDrive() const;
    [[nodiscard]] bool Drive() const;
    void SetDrive(bool drive);
    [[nodiscard]] bool HasClient() const;
    [[nodiscard]] QString Code() const;
    [[nodiscard]] QString CodePage() const;
    [[nodiscard]] QStringList Vaults() const;
    /// The client file of Google that the user picked after ClientFileWanted.
    void UseClientFile(const QString& file);
    [[nodiscard]] QString Title() const;
    [[nodiscard]] QString Place() const;
    [[nodiscard]] bool AtTop() const;
    [[nodiscard]] QVariantList Entries() const;
    [[nodiscard]] QVariantMap Pictures() const;

    Q_INVOKABLE void connectTo(const QString& server, const QString& user, const QString& password);
    /// The user compared the fingerprint: it is the right server.
    Q_INVOKABLE void trust();
    /// Lets the user pick the client file of Google.
    Q_INVOKABLE void pickClientFile();
    /// Opens the vault in Google Drive, after a sign-in at Google if one is needed.
    Q_INVOKABLE void connectToDrive();
    Q_INVOKABLE void openCodePage();
    Q_INVOKABLE void chooseVault(int number);
    /// Leaves the vault, and signs out of Google on this device.
    Q_INVOKABLE void signOutOfGoogle();
    Q_INVOKABLE void openFolder(qint64 folder);
    Q_INVOKABLE void goUp();
    /// Lists the files with this text in their names, comments or properties. Empty goes back to the folder.
    Q_INVOKABLE void search(const QString& text);
    Q_INVOKABLE void refresh();
    /// Gets the newest version of the file, with all parts that it uses, and tells FilesReady.
    Q_INVOKABLE void openFile(qint64 file);
    /// Signs out, or goes back to the first step.
    Q_INVOKABLE void leave();

signals:
    void Changed();
    void PicturesChanged();
    /// The window should ask for a file and call UseClientFile.
    void ClientFileWanted();
    /// The file to show, followed by the parts that it uses, on this device.
    void FilesReady(const QStringList& files);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace spark3d::ui::vault
