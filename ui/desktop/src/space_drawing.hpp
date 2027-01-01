#pragma once

#include "feature_form.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/space_editor.hpp"
#endif

#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

#ifdef SPARK3D_HAS_SKETCH
/// A 3D sketch while the user draws and changes it.
class FeatureForm::SpaceDrawing final : public QObject {
public:
    explicit SpaceDrawing(FeatureForm& form);
    ~SpaceDrawing() override;

private:
    using Error = sketch::SpaceEditor::Error;

    [[nodiscard]] QString Tr(const char* text) const { return DesktopWorkspace::tr(text); }
    [[nodiscard]] viewport::ViewportWidget* View() const { return form_.workspace_.viewport_; }
    [[nodiscard]] document::SpaceCurveKind Kind() const;
    [[nodiscard]] const document::SpacePoint* ChosenPoint() const;
    [[nodiscard]] const document::SpaceConstraint* ChosenSize() const;
    [[nodiscard]] std::vector<int> ChosenCurves() const;

    /// Shows what a change did, or why there was none.
    void After(const Error& error);
    void Refresh();
    void FillList();
    void FillBoxes();
    void ShowInputs();
    void ShowGuides();
    void AddTyped();
    void AddRule();
    void MoveTo(int axis, double value);

    void Click(double x, double y);
    void Toggle(int id);
    [[nodiscard]] int PointAt(const viewport::ScreenPoint& at) const;
    [[nodiscard]] int CurveAt(const viewport::ScreenPoint& at) const;
    [[nodiscard]] std::optional<viewport::ScreenPoint> OnScreen(const kernel::Vec3& p) const;
    /// A place on an edge or a corner of a body there.
    [[nodiscard]] std::optional<std::pair<document::EdgeAnchor, kernel::Vec3>> AnchorAt(const viewport::ScreenPoint& at);
    [[nodiscard]] std::optional<kernel::Vec3> PlaceAt(const viewport::ScreenPoint& at);

    FeatureForm& form_;
    sketch::SpaceEditor editor_;
    std::vector<int> chosen_; // In the order in which the user chose them
    bool filling_ = false;    // The inputs follow the sketch, and not the other way round
    bool dragged_ = false;    // An arrow has moved the point already

    QComboBox* tool_ = nullptr;
    QComboBox* plane_ = nullptr;
    std::array<ValueBox*, 3> next_{};
    QCheckBox* relative_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* end_ = nullptr;
    QPushButton* undo_ = nullptr;
    QListWidget* list_ = nullptr;
    std::array<ValueBox*, 3> at_{};
    ValueBox* bend_ = nullptr;
    QCheckBox* fixed_ = nullptr;
    QCheckBox* construction_ = nullptr;
    QComboBox* rule_ = nullptr;
    QPushButton* addRule_ = nullptr;
    ValueBox* length_ = nullptr;
    ValueBox* angle_ = nullptr;
    QPushButton* delete_ = nullptr;
};
#else
class FeatureForm::SpaceDrawing {};
#endif

} // namespace spark3d::ui::desktop
