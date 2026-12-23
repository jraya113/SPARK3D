#pragma once

#include "spark3d/sheetmetal/sheet_motion.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QObject>
#include <QPointer>
#include <QVariantAnimation>

#include <array>
#include <functional>
#include <string>
#include <vector>

class QWidget;

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::ui::desktop {

/// Unfolds a sheet in the 3D view. While this object exists, the sheet is drawn
/// in place of the model. Afterwards the model and the view are as they were
/// before.
class FlatSheetView final : public QObject {
    Q_OBJECT

public:
    using Projection = std::function<viewport::CameraState(const viewport::CameraState&)>;

    /// `cover` lies over a part of the view, which stays free. `inProjection`
    /// gives a camera the projection that the user has chosen.
    FlatSheetView(viewport::ViewportWidget& view, const QWidget& cover, std::string bodyId,
                  const sheetmetal::FlatPattern& pattern, sheetmetal::SheetMotion motion, Projection inProjection,
                  bool animate);
    ~FlatSheetView() override;
    FlatSheetView(const FlatSheetView&) = delete;
    FlatSheetView& operator=(const FlatSheetView&) = delete;

    /// Unfolds the sheet, then looks at it from above.
    void Unfold();
    /// Folds it again, then calls `done`.
    void Fold(std::function<void()> done);
    /// 0 for the folded part, 1 for the flat sheet.
    void ShowAt(double flat);
    [[nodiscard]] double Shown() const noexcept { return shown_; }
    /// Shows one bend stronger. -1 shows none.
    void Highlight(int bend);

signals:
    void Moved(double flat);

private:
    void Draw(double flat);
    void Play(double to, int milliseconds, std::function<void()> done);
    /// `camera`, moved so that the points fit into what the panel leaves free.
    [[nodiscard]] viewport::CameraState Framed(const viewport::CameraState& camera,
                                               const std::vector<std::array<float, 3>>& points) const;
    /// Sees the bends from the side, with room for the folded and for the flat
    /// sheet.
    [[nodiscard]] viewport::CameraState Beside() const;
    [[nodiscard]] viewport::CameraState Above() const;
    [[nodiscard]] viewport::StandIn Drawing(double flat) const;

    viewport::ViewportWidget& view_;
    QPointer<QObject> living_; // Null once the view is gone, for example when the window closes
    const QWidget& cover_;
    std::string bodyId_;
    kernel::Plane3 place_;
    std::vector<bool> up_; // By bend
    sheetmetal::SheetMotion motion_;
    Projection inProjection_;
    bool animate_;
    viewport::CameraState before_;
    double shown_ = 0.0;
    int highlighted_ = -1;
    QVariantAnimation play_;
    std::function<void()> played_;
    bool ending_ = false;
};

} // namespace spark3d::ui::desktop
