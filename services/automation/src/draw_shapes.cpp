#include "spark3d/services/automation/live_drawing.hpp"

#include "feature_schema.hpp"
#include "request_checks.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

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

/// A point whose place comes from formulas. Empty ones are plain numbers.
struct Place {
    Vec2 at{};
    std::string level;
    std::string upright;
};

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
        places_.clear();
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
        HoldPlaces();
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
    Vec2 AsPoint(const json& value, const char* name) {
        if (!value.is_array() || (value.size() != 2 && value.size() != 3)) {
            throw ApiError(std::string(name) + " of a " + kind_ + " must be two numbers, or three for a point in space");
        }
        std::vector<NumberOrFormula> read;
        for (const auto& part : value) {
            read.push_back(ReadNumber(part, name, session_));
            if (!UsesParameter(read.back().formula)) {
                read.back().formula.clear();
            }
        }
        Place place;
        if (read.size() == 3) {
            place.at = OnPlane({read[0].value, read[1].value, read[2].value}, plane_);
            std::tie(place.level, place.upright) = OnAxes(read, name);
        } else {
            place = {{read[0].value, read[1].value}, read[0].formula, read[1].formula};
        }
        if (!place.level.empty() || !place.upright.empty()) {
            places_.push_back(place);
        }
        return place.at;
    }

    /// Whether the value of a formula can change. "20 / 2" cannot.
    bool UsesParameter(const std::string& formula) const {
        const auto isPart = [&](std::size_t i) { return i < formula.size() && (std::isalnum(static_cast<unsigned char>(formula[i])) != 0 || formula[i] == '_'); };
        for (const auto& parameter : session_.ListGlobalParameters()) {
            for (auto at = formula.find(parameter.name); at != std::string::npos; at = formula.find(parameter.name, at + 1)) {
                if (!isPart(at + parameter.name.size()) && (at == 0 || !isPart(at - 1))) {
                    return true;
                }
            }
        }
        return false;
    }

    /// The formulas of a point in space along the two axes of the sketch.
    std::pair<std::string, std::string> OnAxes(const std::vector<NumberOrFormula>& read, const char* name) const {
        std::array<std::string, 2> out;
        const Vec2 zero = OnPlane({}, plane_);
        const std::array<Vec2, 3> axes{OnPlane({1.0, 0.0, 0.0}, plane_), OnPlane({0.0, 1.0, 0.0}, plane_), OnPlane({0.0, 0.0, 1.0}, plane_)};
        for (std::size_t i = 0; i < 3; ++i) {
            const std::array<double, 2> way{axes[i].u - zero.u, axes[i].v - zero.v};
            for (std::size_t k = 0; k < 2; ++k) {
                if (read[i].formula.empty() || std::abs(way[k]) < kSamePlace) {
                    continue;
                }
                if (std::abs(std::abs(way[k]) - 1.0) > kSamePlace || std::abs(k == 0 ? zero.u : zero.v) > kSamePlace) {
                    throw ApiError(std::string(name) + " of a " + kind_ + " cannot follow a formula in space on this plane. Give two numbers or formulas on the plane, [x, y]");
                }
                out[k] = way[k] > 0.0 ? read[i].formula : "-(" + read[i].formula + ")";
            }
        }
        return {out[0], out[1]};
    }

    /// The formula of the point at this place, along the first or the second axis.
    std::string FormulaAt(const Vec2& at, bool level) const {
        const auto place = std::find_if(places_.begin(), places_.end(), [&](const Place& each) { return Distance(each.at, at) < kSamePlace; });
        return place == places_.end() ? "" : level ? place->level
                                                   : place->upright;
    }

    /// Keeps a point at this distance from the origin of the sketch.
    void Hold(int id, bool level, const NumberOrFormula& distance) {
        const int origin = editor_.OriginPoint();
        if (std::abs(distance.value) < kSamePlace) {
            if (!distance.formula.empty()) {
                throw ApiError("'" + distance.formula + "' is 0 now, and a place of a " + kind_ + " can only follow a formula from a value other than 0");
            }
            editor_.TryConstrain({0, level ? SketchConstraintKind::Vertical : SketchConstraintKind::Horizontal, {origin, id}, {}, 0.0, false});
            return;
        }
        SketchConstraint size{0, level ? SketchConstraintKind::HorizontalDistance : SketchConstraintKind::VerticalDistance, {origin, id}, {}, std::abs(distance.value), false};
        if (!distance.formula.empty()) {
            size.formula = distance.value > 0.0 ? distance.formula : "-(" + distance.formula + ")";
        }
        if (!editor_.TryConstrain(std::move(size)) && !distance.formula.empty() && !held_.contains({level, distance.formula})) {
            throw ApiError("A place of the " + kind_ + " cannot follow '" + distance.formula + "', because other sizes hold it already");
        }
        held_.insert({level, distance.formula});
    }

    /// Dimensions for the places that come from formulas, so that they follow their parameters.
    void HoldPlaces() {
        for (const auto& place : places_) {
            const auto& points = editor_.Data().points;
            const auto found = std::find_if(points.rbegin(), points.rend(), [&](const auto& p) { return Distance(p.at, place.at) < kSamePlace; });
            if (found == points.rend()) {
                throw ApiError("A " + kind_ + " cannot follow a formula in its points. Give numbers");
            }
            const int id = found->id;
            const bool wasFixed = fixed_.erase(id) > 0;
            Edit([&]() {
                if (wasFixed || !place.level.empty()) {
                    Hold(id, true, {place.at.u, place.level});
                }
                if (wasFixed || !place.upright.empty()) {
                    Hold(id, false, {place.at.v, place.upright});
                }
            });
        }
    }
    Vec2 Point(const char* name) { return AsPoint(Field(name), name); }
    std::vector<Vec2> Points(std::size_t atLeast) {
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
                // A line stays level when both ends follow the same formula, or none.
                if (std::abs(a.v - b.v) < kSamePlace && FormulaAt(a, false) == FormulaAt(b, false)) {
                    editor_.TryConstrain({0, SketchConstraintKind::Horizontal, {}, {line}, 0.0, false});
                } else if (std::abs(a.u - b.u) < kSamePlace && FormulaAt(a, true) == FormulaAt(b, true)) {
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
    std::vector<Place> places_;                 // Of the shape that is drawn
    std::set<std::pair<bool, std::string>> held_; // The axis and the formula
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
