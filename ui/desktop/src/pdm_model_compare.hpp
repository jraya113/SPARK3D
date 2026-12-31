#pragma once

#include "model_versions.hpp"
#include "pdm_copies.hpp"
#include "pdm_list_dialog.hpp"

#include <QPointF>
#include <QThreadPool>

#include <atomic>
#include <memory>
#include <vector>

class QComboBox;
class QListWidget;

namespace spark3d::ui::desktop {

/// A picture of two versions that the user turns, moves and enlarges with the mouse, a pen or the fingers.
class PdmTurnedPicture final : public QWidget {
    Q_OBJECT

public:
    explicit PdmTurnedPicture(QWidget* parent);
    ~PdmTurnedPicture() override;

    void SetModel(std::shared_ptr<const ModelVersions> model, const QString& text); // The text stands in place of a picture.
    void SetShown(ModelVersions::Show show, int body);
    void ShowAll();
    [[nodiscard]] const ModelVersions::Look& Look() const { return look_; }
    [[nodiscard]] const QImage& Picture() const { return picture_; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    bool event(QEvent* event) override;

private:
    [[nodiscard]] double Side() const; // Of the picture, which is a square
    void Zoom(double factor, const QPointF& at);
    void Paint();

    std::shared_ptr<const ModelVersions> model_;
    ModelVersions::Look look_;
    ModelVersions::Show show_ = ModelVersions::Show::Changes;
    int body_ = -1;
    QString text_;
    QImage picture_;
    QPointF last_;
    bool isMoving_ = false;   // With the mouse button down
    bool isPainting_ = false;
    bool isWaiting_ = false;  // Something changed while a picture was made.
    QThreadPool painter_;
};

/// What changed in a part or an assembly from one version to another.
class PdmModelCompareDialog final : public PdmListDialog {
public:
    /// Without a version `before`, that is the last one released before `after`, or else the one before it. `after` 0 is the
    /// latest one.
    PdmModelCompareDialog(PdmSession& session, services::pdm::FileInfo file, QWidget* parent, int before = 0, int after = 0);
    ~PdmModelCompareDialog() override;
    /// Whether there is something to compare in a file like this.
    [[nodiscard]] static bool Takes(const services::pdm::FileInfo& file);

private:
    struct Copies {
        PdmCopies before;
        PdmCopies after;
    };
    [[nodiscard]] QWidget* PictureSide();
    [[nodiscard]] QWidget* ListSide();
    void Offer(const std::vector<services::pdm::VersionInfo>& versions, int before, int after);
    void Fetch();
    void Compare(const Copies& copies);
    void Show(const std::shared_ptr<const ModelVersions>& model, const QString& problem);
    void Choose();

    PdmSession& session_;
    services::pdm::FileInfo file_;
    QComboBox* before_ = nullptr;
    QComboBox* after_ = nullptr;
    QComboBox* show_ = nullptr;
    PdmTurnedPicture* picture_ = nullptr;
    QLabel* summary_ = nullptr;
    QListWidget* bodies_ = nullptr;
    QListWidget* values_ = nullptr;
    std::shared_ptr<std::atomic<int>> asked_ = std::make_shared<std::atomic<int>>(0); // The latest comparison. Others stop.
};

} // namespace spark3d::ui::desktop
