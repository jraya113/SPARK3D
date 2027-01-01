#include "spark3d/services/automation/live_drawing.hpp"

#include "feature_schema.hpp"
#include "request_checks.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace spark3d::services::automation {

using document::SketchConstraint;
using document::SketchConstraintKind;
using kernel::Vec2;

namespace {

constexpr double kSamePlace = 1e-6;

void Check(const sketch::EditError& error) {
    if (!error.empty()) {
        throw ApiError(error);
    }
}

/// Draws one shape after another. Every size becomes a dimension, so that it can be changed later,
/// and one point of each shape is fixed, so that the shape grows from there.
class Pen {
public:
    Pen(sketch::SketchEditor& editor, const kernel::Plane3& plane, const document::ICommandSession& session)
        : editor_(editor), plane_(plane), session_(session) {
        for (const auto& curve : editor.Data().curves) {
            if (curve.kind == kernel::SketchCurveKind::Line) {
                ends_.insert(curve.points.begin(), curve.points.end());
            }
        }
    }

    void Draw(const json& shape) {
        if (!shape.is_object() || !shape.contains("kind") || !shape["kind"].is_string()) {
            throw ApiError("Every shape needs a kind, such as rectangle or circle");
        }
        CheckShapeFields(shape);
        shape_ = &shape;
        kind_ = shape["kind"].get<std::string>();
        construction_ = shape.value("construction", json(false)) == json(true);
        if (kind_ == "line") {
            Lines({Point("from"), Point("to")}, false);
        } else if (kind_ == "polyline") {
            Lines(Points(2), shape.value("closed", json(false)) == json(true));
        } else if (kind_ == "rectangle") {
            Rectangle();
        } else if (kind_ == "circle") {
            Circle();
        } else if (kind_ == "arc") {
            const Vec2 center = Point("center");
            const bool clockwise = shape.value("clockwise", json(false)) == json(true);
            const Vec2 from = Point(clockwise ? "to" : "from");
            const Vec2 to = Point(clockwise ? "from" : "to");
            if (std::abs(Distance(center, from) - Distance(center, to)) > 1e-3) {
                throw ApiError("The arc must start and end at the same distance from its center");
            }
            Edit([&]() { editor_.AddArc(editor_.AddPoint(center), Joined(from), Joined(to), construction_); });
        } else if (kind_ == "spline") {
            const auto through = Points(3);
            Edit([&]() {
                std::vector<int> ids;
                for (const auto& p : through) {
                    ids.push_back(Joined(p));
                }
                editor_.AddSpline(ids, construction_);
            });
        } else if (kind_ == "ellipse") {
            const Vec2 center = Point("center");
            const Vec2 to = Point("to");
            const double other = Size("other").value;
            Edit([&]() { editor_.AddEllipse(editor_.AddPoint(center), editor_.AddPoint(to), other, construction_); });
        } else if (kind_ == "polygon") {
            Check(editor_.AddPolygon(Point("center"), Point("corner"), static_cast<int>(Size("sides").value)));
        } else if (kind_ == "slot") {
            Check(editor_.AddSlot(Point("from"), Point("to"), 0.5 * Size("width").value));
        } else if (kind_ == "point") {
            const Vec2 at = Point("at");
            Edit([&]() { editor_.AddPoint(at); }); // A fixed point would not count as a place for a hole
        } else {
            throw ApiError("There is no shape called '" + kind_ +
                           "'. Choose line, polyline, rectangle, circle, arc, ellipse, spline, polygon, slot or point");
        }
    }

    [[nodiscard]] document::SketchData Finish() const {
        auto data = editor_.Data();
        for (auto& p : data.points) {
            p.fixed = p.fixed || fixed_.contains(p.id);
        }
        return data;
    }

private:
    static double Distance(const Vec2& a, const Vec2& b) { return std::hypot(a.u - b.u, a.v - b.v); }

    template <typename Action>
    void Edit(const Action& action) {
        Check(editor_.Edit([&]() -> sketch::EditError {
            action();
            return {};
        }));
    }

    const json& Field(const char* name) const {
        const auto it = shape_->find(name);
        if (it == shape_->end()) {
            throw ApiError("A " + kind_ + " needs '" + name + "'");
        }
        return *it;
    }
    Vec2 AsPoint(const json& value, const char* name) const {
        if (!value.is_array() || (value.size() != 2 && value.size() != 3)) {
            throw ApiError(std::string(name) + " of a " + kind_ + " must be two numbers, or three for a point in space");
        }
        if (value.size() == 3) {
            return OnPlane({ReadNumber(value[0], name, session_).value, ReadNumber(value[1], name, session_).value,
                            ReadNumber(value[2], name, session_).value},
                           plane_);
        }
        return {ReadNumber(value[0], name, session_).value, ReadNumber(value[1], name, session_).value};
    }
    Vec2 Point(const char* name) const { return AsPoint(Field(name), name); }
    std::vector<Vec2> Points(std::size_t atLeast) const {
        const json& list = Field("points");
        if (!list.is_array() || list.size() < atLeast) {
            throw ApiError("A " + kind_ + " needs at least " + std::to_string(atLeast) + " points");
        }
        std::vector<Vec2> points;
        for (const auto& p : list) {
            points.push_back(AsPoint(p, "points"));
        }
        return points;
    }
    NumberOrFormula Size(const char* name) const {
        auto size = ReadNumber(Field(name), name, session_);
        if (!(size.value > 0.0)) {
            throw ApiError(std::string(name) + " of a " + kind_ + " must be larger than 0");
        }
        return size;
    }

    /// The point at this place where another curve already ends, or a new one.
    int Joined(const Vec2& at) {
        for (const auto& p : editor_.Data().points) {
            if (ends_.contains(p.id) && Distance(p.at, at) < kSamePlace) {
                return p.id;
            }
        }
        const int id = editor_.AddPoint(at);
        ends_.insert(id);
        return id;
    }

    void Dimension(SketchConstraint constraint, const NumberOrFormula& size) {
        constraint.value = size.value;
        constraint.formula = size.formula;
        Check(editor_.Constrain(std::move(constraint)));
    }

    void Lines(const std::vector<Vec2>& corners, bool closed) {
        Edit([&]() {
            std::vector<int> ids;
            for (const auto& c : corners) {
                ids.push_back(Joined(c));
            }
            if (closed && ids.front() != ids.back()) {
                ids.push_back(ids.front());
            }
            for (std::size_t i = 1; i < ids.size(); ++i) {
                if (ids[i] == ids[i - 1]) {
                    throw ApiError("Two points of a " + kind_ + " lie at the same place");
                }
                const int line = editor_.AddLine(ids[i - 1], ids[i], construction_);
                const Vec2 a = document::FindPoint(editor_.Data(), ids[i - 1])->at;
                const Vec2 b = document::FindPoint(editor_.Data(), ids[i])->at;
                if (std::abs(a.v - b.v) < kSamePlace) {
                    editor_.TryConstrain({0, SketchConstraintKind::Horizontal, {}, {line}, 0.0, false});
                } else if (std::abs(a.u - b.u) < kSamePlace) {
                    editor_.TryConstrain({0, SketchConstraintKind::Vertical, {}, {line}, 0.0, false});
                }
            }
        });
    }

    void Rectangle() {
        const auto width = Size("width");
        const auto height = Size("height");
        const bool centered = shape_->contains("center");
        Vec2 low = Point(centered ? "center" : "corner");
        const Vec2 center = low;
        if (centered) {
            low = {center.u - 0.5 * width.value, center.v - 0.5 * height.value};
        }
        Edit([&]() {
            const Vec2 high{low.u + width.value, low.v + height.value};
            const int corners[4] = {editor_.AddPoint(low), editor_.AddPoint({high.u, low.v}), editor_.AddPoint(high),
                                    editor_.AddPoint({low.u, high.v})};
            int lines[4] = {};
            for (int i = 0; i < 4; ++i) {
                lines[i] = editor_.AddLine(corners[i], corners[(i + 1) % 4], construction_);
                ends_.insert(corners[i]);
                Check(editor_.Constrain({0, i % 2 == 0 ? SketchConstraintKind::Horizontal : SketchConstraintKind::Vertical, {},
                                         {lines[i]}, 0.0, false}));
            }
            Dimension({0, SketchConstraintKind::Distance, {corners[0], corners[1]}, {}, 0.0, false}, width);
            Dimension({0, SketchConstraintKind::Distance, {corners[1], corners[2]}, {}, 0.0, false}, height);
            if (!centered) {
                fixed_.insert(corners[0]);
                return;
            }
            const int middle = editor_.AddPoint(center);
            fixed_.insert(middle);
            // A diagonal through the center keeps the rectangle around it.
            const int half = editor_.AddLine(middle, corners[0], true);
            const int rest = editor_.AddLine(middle, corners[2], true);
            Check(editor_.Constrain({0, SketchConstraintKind::Equal, {}, {half, rest}, 0.0, false}));
            Check(editor_.Constrain({0, SketchConstraintKind::Parallel, {}, {half, rest}, 0.0, false}));
        });
    }

    void Circle() {
        NumberOrFormula diameter;
        if (shape_->contains("radius")) {
            diameter = Size("radius");
            diameter.value *= 2.0;
            if (!diameter.formula.empty()) {
                diameter.formula = "2 * (" + diameter.formula + ")";
            }
        } else {
            diameter = Size("diameter");
        }
        const Vec2 center = Point("center");
        Edit([&]() {
            const int middle = editor_.AddPoint(center);
            fixed_.insert(middle);
            const int circle = editor_.AddCircle(middle, 0.5 * diameter.value, construction_);
            Dimension({0, SketchConstraintKind::Diameter, {}, {circle}, 0.0, false}, diameter);
        });
    }

    sketch::SketchEditor& editor_;
    const kernel::Plane3& plane_;
    const document::ICommandSession& session_;
    const json* shape_ = nullptr;
    std::string kind_;
    bool construction_ = false;
    std::set<int> ends_;
    std::set<int> fixed_;
};

} // namespace

document::SketchData DrawShapes(const json& shapes, const kernel::Plane3& plane, const document::ICommandSession& session) {
    sketch::SketchEditor editor;
    Pen pen(editor, plane, session);
    if (!shapes.is_array()) {
        throw ApiError("shapes must be a list");
    }
    for (const auto& shape : shapes) {
        pen.Draw(shape);
    }
    return pen.Finish();
}

std::string DrawInSketch(sketch::SketchEditor& editor, const kernel::Plane3& plane, const document::ICommandSession& session, const std::string& shape) {
    return editor.Edit([&]() -> sketch::EditError {
        try {
            Pen(editor, plane, session).Draw(json::parse(shape));
            return {};
        } catch (const std::exception& ex) {
            return ex.what();
        }
    });
}

kernel::Result<std::string> FaceOnSide(const document::ICommandSession& session, const std::string& body, const std::string& side) {
    using Out = kernel::Result<std::string>;
    try {
        return Out::Success(FindFace(body, side, session));
    } catch (const ApiError& ex) {
        return Out::Failure(ex.what());
    }
}

} // namespace spark3d::services::automation
