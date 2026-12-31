#pragma once

#include "spark3d/bim/plan_snap.hpp"
#include "spark3d/document/length_unit.hpp"

#include <QObject>
#include <QPointer>
#include <QPointF>
#include <QString>

#include <functional>
#include <optional>
#include <string>
#include <vector>

class QKeyEvent;

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::ui::desktop {

/// A place in the plan under a point of the view, with what a snap needs to know
struct PlanPointer {
    double reach = 0.0; // Of a snap, in meters
    double step = 0.0;  // That places are rounded to
};
/// By how far the view is zoomed in at this place
[[nodiscard]] PlanPointer PointerAt(const viewport::ViewportWidget& view, const bim::Vec3& place, document::LengthUnit unit);
/// Where the line of sight through a point of the view meets the plan at this height, all in meters. Empty when the view shows the plan from its edge.
[[nodiscard]] std::optional<bim::Vec3> OnPlan(const viewport::ViewportWidget& view, const QPointF& at, double height);

/// Lines and places that the user clicks in the plan of a level while a panel is open. Lengths in meters.
class BuildingClicks final : public QObject {
    Q_OBJECT

public:
    enum class Kind {
        Chains,   // Lines that go on from point to point, until a click on the last point, or on the first one
        Pairs,    // Lines between two points
        Points,   // Single places
        Outlines, // Closed lines. Two points alone make a rectangle.
        Walls,    // Places in walls
    };
    struct WallPlace {
        std::string wall;
        double along = 0.0; // From the start of the wall
    };

    /// Does nothing without a view.
    BuildingClicks(viewport::ViewportWidget* view, Kind kind, document::LengthUnit unit);
    ~BuildingClicks() override;

    [[nodiscard]] bool HasView() const { return view_ != nullptr; }
    void SetOn(bool on);
    /// Tells what to do in the words of a tablet, which has no keys.
    void UseByTouch(bool on) { byTouch_ = on; }
    /// Starts again with another kind of click.
    void SetKind(Kind kind);
    [[nodiscard]] bool IsOn() const { return isOn_; }
    /// What the clicks can meet. The lines so far go to the height of the level.
    void SetBuilding(const bim::IfcDocument& building, const std::string& level);
    /// How long the next line gets. 0 leaves it to the click.
    void SetLength(std::function<double()> length) { length_ = std::move(length); }

    [[nodiscard]] std::vector<std::vector<bim::Vec3>> Lines() const;
    [[nodiscard]] std::vector<bim::Vec3> Points() const;
    [[nodiscard]] const std::vector<WallPlace>& Walls() const { return walls_; }
    [[nodiscard]] bool IsEmpty() const { return lines_.empty() && walls_.empty(); }

signals:
    void Changed();
    /// What a click will do now, and how long the line is
    void Told(const QString& text);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    [[nodiscard]] std::optional<bim::SnapPoint> PlaceAt(const QPointF& at) const;
    [[nodiscard]] std::optional<WallPlace> WallAt(const QPointF& at) const;
    [[nodiscard]] std::optional<bim::IfcElement> WallUnder(const QPointF& at) const;
    [[nodiscard]] bool Draws() const { return kind_ == Kind::Chains || kind_ == Kind::Pairs || kind_ == Kind::Outlines; }
    void Click(const QPointF& at);
    void AddPoint(const bim::Vec3& at);
    void EndLine();
    void TakeBack();
    [[nodiscard]] bool OnKey(const QKeyEvent& key, bool acts);
    void Show(const std::optional<bim::SnapPoint>& pointed);
    [[nodiscard]] QString Hint(const std::optional<bim::SnapPoint>& pointed) const;

    QPointer<viewport::ViewportWidget> view_;
    Kind kind_;
    document::LengthUnit unit_;
    bool isOn_ = false;
    bool byTouch_ = false;
    bool isOpen_ = false; // The last line goes on.
    std::vector<std::vector<bim::Vec3>> lines_;
    std::vector<WallPlace> walls_;
    bim::IfcDocument building_;
    std::string level_;
    std::optional<bim::PlanSnap> snap_;
    std::function<double()> length_;
};

} // namespace spark3d::ui::desktop
