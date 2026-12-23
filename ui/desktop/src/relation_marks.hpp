#pragma once

#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

class QToolButton;
class QWidget;

namespace spark3d::ui::desktop {

/// Signs over the 3D view: one for each relationship of an assembly, and arrows for what a part can still do.
class RelationMarks final : public QObject {
    Q_OBJECT

public:
    struct Mark {
        QString featureId;
        QString name; // With its parts, for the tooltip
        QString icon;
        QString error; // Of a broken one
        kernel::Vec3 at{};
    };
    struct Freedom {
        kernel::Vec3 middle{};
        double size = 1.0; // Of the part, in mm
        assembly::FreeMotions motions;
    };
    /// Where a point of the model is in `host`, or nothing when it is out of sight.
    using PixelOf = std::function<std::optional<QPointF>(const kernel::Vec3&)>;

    RelationMarks(PixelOf pixelOf, QWidget* host);

    void Show(std::vector<Mark> marks);
    void ShowFreedom(std::vector<Freedom> parts);
    /// The camera or the size of the view has changed.
    void Place();

signals:
    void Clicked(const QString& featureId);
    void Activated(const QString& featureId);
    void MenuWanted(const QString& featureId, const QPoint& global);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    class Arrows;

    PixelOf pixelOf_;
    QWidget* host_;
    std::vector<Mark> marks_;
    std::vector<QToolButton*> buttons_;
    QPointer<Arrows> arrows_;
};

} // namespace spark3d::ui::desktop
