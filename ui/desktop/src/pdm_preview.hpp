#pragma once

#include <QCache>
#include <QImage>
#include <QString>
#include <QThread>
#include <QWidget>

#include <atomic>
#include <filesystem>
#include <memory>

class QLabel;
class QTemporaryDir;

namespace spark3d::ui::desktop {

/// Shows what a file of the vault looks like, without opening it. The pictures are made on a thread of their own, and
/// only the newest one that was asked for. They are kept until the program ends.
class PdmPreview final : public QWidget {
    Q_OBJECT

public:
    /// A file and the ones that it is made of, copied to a folder that goes with this.
    struct Copies {
        std::shared_ptr<QTemporaryDir> folder;
        std::filesystem::path file;
    };

    explicit PdmPreview(QWidget* parent);
    ~PdmPreview() override;

    /// Text in place of a picture. Empty for a blank page.
    void Say(const QString& name, const QString& text);
    /// Shows the picture that was made for `key` earlier. False when there is none.
    [[nodiscard]] bool ShowKnown(const QString& name, const QString& key);
    void Make(const QString& name, const QString& key, const Copies& copies);

    [[nodiscard]] QString Name() const;
    [[nodiscard]] QString Text() const { return text_; }
    [[nodiscard]] const QImage& Picture() const { return picture_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void Show(const QString& name, const QImage& picture, const QString& text);

    QThread thread_;
    QObject* worker_ = nullptr;
    std::atomic<int> wanted_{0}; // Number of the newest picture
    QCache<QString, QImage> known_{60};
    QLabel* name_ = nullptr;
    QImage picture_;
    QString text_;
};

} // namespace spark3d::ui::desktop
