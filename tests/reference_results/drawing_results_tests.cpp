#include "reference_results.hpp"

#include "spark3d/drawing/drawing.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/drawing/view_geometry.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace {

using namespace spark3d::drawing;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::tests::ReferenceResults;

double LengthOf(const Curve& curve) {
    if (curve.kind == Curve::Kind::Arc) {
        return curve.radius * curve.sweep;
    }
    double length = 0.0;
    for (std::size_t i = 1; i < curve.points.size(); ++i) {
        length += std::hypot(curve.points[i].u - curve.points[i - 1].u, curve.points[i].v - curve.points[i - 1].v);
    }
    return length;
}

/// A bracket with a wall, two drilled holes, one of them stepped, and a round edge
Shape Bracket() {
    const auto join = [](const Shape& a, const Shape& b, BooleanOp how) {
        const auto made = KernelAdapter::Boolean(a, b, how);
        EXPECT_TRUE(made) << made.error;
        return made.value;
    };
    const auto cylinder = [](double radius, double height, spark3d::kernel::Vec3 at, spark3d::kernel::Vec3 along) {
        return KernelAdapter::MakeCylinder(radius, height, {at, along}).value;
    };
    Shape shape = join(KernelAdapter::MakeBox(80.0, 50.0, 12.0).value, KernelAdapter::MakeBox(10.0, 50.0, 45.0).value, BooleanOp::Fuse);
    shape = join(shape, cylinder(5.0, 40.0, {50.0, 25.0, -10.0}, {0.0, 0.0, 1.0}), BooleanOp::Cut);
    shape = join(shape, cylinder(9.0, 20.0, {50.0, 25.0, 7.0}, {0.0, 0.0, 1.0}), BooleanOp::Cut);
    return join(shape, cylinder(6.0, 40.0, {-10.0, 25.0, 30.0}, {1.0, 0.0, 0.0}), BooleanOp::Cut);
}

int Add(Drawing& drawing, ViewKind kind, int parent, Vec2 at, Vec2 direction = {}) {
    View view;
    view.kind = kind;
    view.parent = parent;
    view.at = at;
    view.direction = direction;
    view.hiddenLines = true;
    if (kind == ViewKind::Base) {
        view.frame = FrameOf(StandardView::Top);
    }
    if (kind == ViewKind::Section) {
        view.cutFrom = {-5.0, 25.0};
        view.cutTo = {85.0, 25.0};
    }
    if (kind == ViewKind::Detail) {
        view.detailCenter = {50.0, 25.0};
        view.detailRadius = 15.0;
        view.scale = 2.0;
    }
    return AddView(drawing, drawing.sheets[0], view);
}

void CheckView(ReferenceResults& saved, const std::string& name, const ViewGeometry& view) {
    EXPECT_EQ(view.error, "") << name;
    saved.Check(name + ": width", view.high.u - view.low.u);
    saved.Check(name + ": height", view.high.v - view.low.v);
    std::map<LineClass, double> lengths; // How the lines are cut into pieces does not matter.
    for (const auto& curve : view.curves) {
        lengths[curve.line] += LengthOf(curve.curve);
    }
    for (const auto& [line, length] : lengths) {
        saved.Check(name + ": length of lines of class " + std::to_string(static_cast<int>(line)), length);
    }
    saved.Check(name + ": edges", static_cast<double>(view.edges.size()));
    saved.Check(name + ": center marks", static_cast<double>(view.marks.size()));
    saved.Check(name + ": center lines", static_cast<double>(view.centerLines.size()));
    double diameters = 0.0;
    double depths = 0.0;
    for (const auto& hole : view.holes) {
        diameters += hole.count * (hole.diameter + 100.0 * hole.boreDiameter);
        depths += hole.count * (hole.depth + 100.0 * hole.boreDepth);
    }
    saved.Check(name + ": diameters of the holes", diameters);
    saved.Check(name + ": depths of the holes", depths);
    double hatched = 0.0;
    for (const auto& face : view.cuts) {
        for (const auto& [from, to] : Hatch(view, face, 1.0)) {
            hatched += std::hypot(to.u - from.u, to.v - from.v);
        }
    }
    saved.Check(name + ": hatching", hatched);
}

TEST(ReferenceResultsTest, ViewsOfADrawing) {
    ReferenceResults saved("drawing_views", ReferenceResults::kGeometry);
    Drawing drawing = NewDrawing();
    const int top = Add(drawing, ViewKind::Base, 0, {100.0, 150.0});
    const std::map<std::string, int> views{
        {"top", top},
        {"right", Add(drawing, ViewKind::Projected, top, {220.0, 150.0}, {1.0, 0.0})},
        {"front", Add(drawing, ViewKind::Projected, top, {100.0, 70.0}, {0.0, -1.0})},
        {"section", Add(drawing, ViewKind::Section, top, {100.0, 230.0}, {0.0, 1.0})},
        {"detail", Add(drawing, ViewKind::Detail, top, {300.0, 200.0})},
    };
    const Shape shape = Bracket();
    ModelBody body{"bracket", shape, {}};
    for (std::size_t i = 0; i < KernelAdapter::EnumerateEdges(shape).size(); ++i) {
        body.edgeIds.push_back("edge" + std::to_string(i));
    }
    const Model model({body});
    Sheet& sheet = drawing.sheets[0];
    for (const auto& [name, id] : views) {
        CheckView(saved, name, *model.Geometry(sheet, *FindView(sheet, id)));
    }

    const auto paper = Compose(drawing, 0, model, {});
    EXPECT_TRUE(paper.errors.empty());
    saved.Check("sheet: width", paper.width);
    saved.Check("sheet: height", paper.height);
    std::map<Pen, double> lengths;
    for (const auto& stroke : paper.strokes) {
        lengths[stroke.pen] += LengthOf(stroke.curve);
    }
    for (const auto& [pen, length] : lengths) {
        saved.Check("sheet: length of lines with pen " + std::to_string(static_cast<int>(pen)), length);
    }
    saved.Check("sheet: texts", static_cast<double>(paper.labels.size()));
}

} // namespace
