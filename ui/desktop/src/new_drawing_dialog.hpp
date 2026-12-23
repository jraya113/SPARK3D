#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/drawing/drawing.hpp"

#include <QDialog>

#include <optional>

class QButtonGroup;
class QComboBox;
class QGridLayout;
class QLabel;
class QRadioButton;

namespace spark3d::ui::desktop {

/// Asks for the paper before a drawing starts: metric or inch, a size, upright or not, and the
/// standard that decides about the projection and the dimensions.
class NewDrawingDialog final : public QDialog {
    Q_OBJECT

public:
    /// `usual` is what a new drawing would be, and `own` the template that the user starts with, if
    /// there is one. `asksForUnit` when nothing is modeled yet, so that the choice is also the unit
    /// of the document.
    NewDrawingDialog(const drawing::Drawing& usual, std::optional<drawing::Drawing> own, document::LengthUnit unit, bool asksForUnit, bool byTouch,
                     QWidget* parent);

    [[nodiscard]] document::LengthUnit Unit() const;
    [[nodiscard]] drawing::Drawing Chosen() const;

private:
    void ShowSizes();
    void Refresh();

    drawing::Drawing usual_;
    std::optional<drawing::Drawing> own_;
    bool byTouch_ = false;
    QRadioButton* metric_ = nullptr;
    QRadioButton* inch_ = nullptr;
    QGridLayout* grid_ = nullptr;
    QButtonGroup* sizes_ = nullptr; // The IDs are places in drawing::kSheetSizes, and kOwn.
    QRadioButton* level_ = nullptr;
    QRadioButton* upright_ = nullptr;
    QComboBox* standard_ = nullptr;
};

} // namespace spark3d::ui::desktop
