#include "spark3d/bim/building_view.hpp"

#include "polygon.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "view_parts.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <utility>

namespace spark3d::bim {

namespace {

using Kind = ViewOfBuilding::Kind;
using Style = ViewLine::Style;

constexpr double kNear = 0.05; // Meters

/// Parts that are cut without a thick line
bool IsFine(IfcElementType type, bool isPlan) {
    switch (type) {
    case IfcElementType::Stair:
    case IfcElementType::Ramp:
        return isPlan;
    case IfcElementType::Door:
    case IfcElementType::Window:
    case IfcElementType::CurtainWall:
    case IfcElementType::Railing:
    case IfcElementType::Rebar:
    case IfcElementType::Duct:
    case IfcElementType::Pipe:
        return true;
    default:
        return false;
    }
}

/// Chooses the parts that a view shows
class PartChoice {
public:
    PartChoice(const IfcDocument& building, const ViewOfBuilding& view, double elevation) : view_(view), elevation_(elevation) {
        for (const auto& level : building.Levels()) {
            if (level.elevationMeters > elevation + kNear && (!next_ || level.elevationMeters < *next_)) {
                next_ = level.elevationMeters;
            }
        }
    }

    [[nodiscard]] bool Shows(const IfcElement& part) const {
        if (part.type == IfcElementType::Space || !IsWanted(part)) {
            return false;
        }
        if (view_.kind == Kind::Plan) {
            if (part.bounds.min.z >= elevation_ + view_.cutHeight) {
                return false;
            }
            const bool isUnder = part.type == IfcElementType::Slab || part.type == IfcElementType::Stair || part.type == IfcElementType::Ramp ||
                                 part.type == IfcElementType::Roof || part.type == IfcElementType::Railing;
            return part.levelGlobalId == view_.level || part.bounds.max.z > elevation_ + kNear || (isUnder && part.bounds.max.z > elevation_ - kNear);
        }
        if (view_.kind == Kind::Ceiling) {
            return part.bounds.max.z > elevation_ + view_.cutHeight && (part.levelGlobalId == view_.level || !next_ || part.bounds.min.z < *next_ - kNear);
        }
        return true;
    }

    /// Parts over the cut of a plan that it shows with dashed lines
    [[nodiscard]] bool IsAbove(const IfcElement& part) const {
        const bool isKind = part.type == IfcElementType::Beam || part.type == IfcElementType::Roof || part.type == IfcElementType::Window ||
                            part.type == IfcElementType::Stair || part.type == IfcElementType::Ramp;
        return view_.kind == Kind::Plan && isKind && IsWanted(part) && part.bounds.max.z > elevation_ + view_.cutHeight &&
               part.bounds.min.z >= elevation_ - kNear && (!next_ || part.bounds.min.z < *next_ + kNear);
    }

private:
    [[nodiscard]] bool IsWanted(const IfcElement& part) const { return view_.demolished || part.phase != BimPhase::Demolished; }

    const ViewOfBuilding& view_;
    double elevation_ = 0.0;
    std::optional<double> next_; // The level above
};

class PictureMaker {
public:
    PictureMaker(const IfcDocument& building, const ViewOfBuilding& view) : building_(building), view_(view), turn_(view) {
        for (const auto& type : building.FamilyTypes()) {
            types_[type.typeId] = &type;
        }
        for (const auto& part : building.Elements()) {
            if (!part.hostGlobalId.empty() && (part.type == IfcElementType::Door || part.type == IfcElementType::Window)) {
                openings_[part.hostGlobalId].push_back(part.bounds);
            }
        }
    }

    BuildingPicture Make() {
        double elevation = 0.0;
        if (!turn_.IsUpright()) {
            const auto level = building_.FindLevel(view_.level);
            if (!level) {
                picture_.error = "The level of this view is gone";
                return picture_;
            }
            elevation = level->elevationMeters;
            plane_ = turn_.At({0.0, 0.0, elevation + view_.cutHeight}).z;
        } else if (view_.kind == Kind::Section) {
            plane_ = turn_.At(view_.at).z;
        }
        const PartChoice choice(building_, view_, elevation);
        for (const auto& part : building_.Elements()) {
            if (choice.Shows(part)) {
                Take(part);
            }
        }
        AddCuts();
        for (const auto& edge : SeenEdgesOf(shapes_, plane_)) {
            const Style style = plane_ && IsThin(*parts_[edge.shape]) ? Style::Fine : Style::Seen;
            picture_.lines.push_back({parts_[edge.shape]->globalId, edge.from, edge.to, style});
        }
        for (const auto& part : building_.Elements()) {
            if (choice.IsAbove(part)) {
                AddAbove(part);
            }
        }
        if (picture_.lines.empty()) {
            picture_.error = turn_.IsUpright() ? "This view shows no part of the building" : "This level has no parts yet";
            return picture_;
        }
        Measure();
        for (const auto* part : parts_) {
            auto holds = HoldsOf(*part, turn_);
            std::move(holds.begin(), holds.end(), std::back_inserter(picture_.holds));
        }
        AddSymbols({building_, view_, turn_, plane_.value_or(0.0), parts_}, picture_);
        return std::move(picture_);
    }

private:
    [[nodiscard]] bool IsThin(const IfcElement& part) const { return IsFine(part.type, view_.kind == Kind::Plan); }

    void Take(const IfcElement& part) {
        TurnedShape shape;
        const auto openings = openings_.find(part.globalId);
        const bool hasHoles = part.type == IfcElementType::Wall && openings != openings_.end() && IsPlainBox(part); // Other walls have them in their shape.
        shape.mesh = turn_.Mesh(hasHoles ? BoxWithOpenings(part.bounds, openings->second) : DrawnShape(part, view_.kind == Kind::Plan));
        if (shape.mesh.points.empty()) {
            return;
        }
        const auto [back, front] = std::minmax_element(shape.mesh.points.begin(), shape.mesh.points.end(), [](const Vec3& a, const Vec3& b) { return a.z < b.z; });
        if (plane_) {
            const bool isTooFar = view_.kind == Kind::Section && view_.depth > 0.0 && front->z < *plane_ - view_.depth;
            if (back->z >= *plane_ || isTooFar) {
                return;
            }
            if (front->z > *plane_) {
                shape.cut = SectionOf(shape.mesh, 2, *plane_);
            }
        }
        parts_.push_back(&part);
        shapes_.push_back(std::move(shape));
    }

    void AddCuts() {
        std::vector<std::string> materials;
        for (const auto* part : parts_) {
            // Doors and the like keep all their lines.
            materials.push_back(IsThin(*part) ? "\n" + part->globalId : part->materialName);
        }
        for (const auto& edge : CutEdgesOf(shapes_, materials)) {
            const auto& part = *parts_[edge.shape];
            picture_.lines.push_back({part.globalId, edge.from, edge.to, IsThin(part) ? Style::Fine : Style::Cut});
        }
        for (std::size_t i = 0; i < parts_.size(); ++i) {
            if (!shapes_[i].cut.empty() && !IsThin(*parts_[i])) {
                AddAreas(*parts_[i], shapes_[i].cut);
            }
        }
    }

    /// The cut faces, one for each layer, and the lines between the layers
    void AddAreas(const IfcElement& part, const std::vector<Loop>& cut) {
        const auto type = types_.find(part.familyTypeId);
        const std::vector<TypeLayer> layers = type == types_.end() ? std::vector<TypeLayer>{} : type->second->layers;
        const auto lines = LayerLinesOf(part, layers, turn_, plane_.value_or(0.0));
        if (lines.empty()) {
            if (view_.hatch) {
                picture_.areas.push_back({part.globalId, part.materialName, cut});
            }
            return;
        }
        for (std::size_t i = 0; i < layers.size(); ++i) {
            if (i > 0) {
                AddThrough(part.globalId, cut, lines[i]);
            }
            if (view_.hatch && layers[i].thickness > 0.0) {
                auto loops = BesideLine(BesideLine(cut, lines[i], lines[i + 1].at), lines[i + 1], lines[i].at);
                if (!loops.empty()) {
                    picture_.areas.push_back({part.globalId, layers[i].material, std::move(loops)});
                }
            }
        }
    }

    void AddThrough(const std::string& id, const std::vector<Loop>& cut, const LayerLine& line) {
        double first = 1e300;
        double last = -1e300;
        for (const auto& loop : cut) {
            for (const auto& p : loop) {
                const double along = (p.x - line.at.x) * line.way.x + (p.y - line.at.y) * line.way.y;
                first = std::min(first, along);
                last = std::max(last, along);
            }
        }
        if (last <= first) {
            return;
        }
        const auto at = [&](double t) {
            const double along = first - 1.0 + (last - first + 2.0) * t;
            return Point2{line.at.x + line.way.x * along, line.at.y + line.way.y * along};
        };
        for (const auto& [from, to] : InsideOf(cut, at(0.0), at(1.0))) {
            picture_.lines.push_back({id, at(from), at(to), Style::Fine});
        }
    }

    void AddAbove(const IfcElement& part) {
        for (const auto& loop : SeenFrom(turn_.Mesh(ShapeOf(part)), 2, true)) {
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const Point2& a = loop[i];
                const Point2& b = loop[(i + 1) % loop.size()];
                std::vector<std::pair<double, double>> taken;
                for (const auto& shape : shapes_) {
                    if (!shape.cut.empty()) {
                        const auto inside = InsideOf(shape.cut, a, b);
                        taken.insert(taken.end(), inside.begin(), inside.end());
                    }
                }
                std::sort(taken.begin(), taken.end());
                double at = 0.0;
                const auto add = [&](double to) {
                    constexpr double kShort = 1e-4;
                    if (to - at > kShort) {
                        picture_.lines.push_back({part.globalId, {a.x + (b.x - a.x) * at, a.y + (b.y - a.y) * at}, {a.x + (b.x - a.x) * to, a.y + (b.y - a.y) * to}, Style::Above});
                    }
                };
                for (const auto& [from, to] : taken) {
                    add(from);
                    at = std::max(at, to);
                }
                add(1.0);
            }
        }
    }

    void Measure() {
        picture_.low = picture_.lines.front().from;
        picture_.high = picture_.low;
        for (const auto& line : picture_.lines) {
            for (const auto& p : {line.from, line.to}) {
                picture_.low = {std::min(picture_.low.x, p.x), std::min(picture_.low.y, p.y)};
                picture_.high = {std::max(picture_.high.x, p.x), std::max(picture_.high.y, p.y)};
            }
        }
    }

    const IfcDocument& building_;
    const ViewOfBuilding& view_;
    ViewTurn turn_;
    std::optional<double> plane_;
    std::map<std::string, const IfcFamilyType*> types_;
    std::map<std::string, std::vector<Aabb3>> openings_; // By their wall
    std::vector<const IfcElement*> parts_;
    std::vector<TurnedShape> shapes_;
    BuildingPicture picture_;
};

} // namespace

BuildingPicture PictureOf(const IfcDocument& building, const ViewOfBuilding& view) {
    return PictureMaker(building, view).Make();
}

} // namespace spark3d::bim
