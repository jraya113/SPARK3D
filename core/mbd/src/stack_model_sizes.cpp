#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/mbd/checks.hpp"
#include "stack_model.hpp"

#include <BRepExtrema_DistShapeShape.hxx>
#include <TopoDS_Shape.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// The sizes and tolerances that connect the faces of a stack-up.
namespace spark3d::mbd {

bool Locates(const drawing::GeometricTolerance& tolerance) {
    using drawing::Characteristic;
    switch (tolerance.characteristic) {
    case Characteristic::Position:
    case Characteristic::Symmetry:
    case Characteristic::Concentricity:
    case Characteristic::Runout:
    case Characteristic::TotalRunout:
    case Characteristic::LineProfile:
    case Characteristic::SurfaceProfile:
        return !tolerance.datums.empty(); // Without a datum it limits only the form.
    default:
        return false;
    }
}

std::vector<Reference> PlacesOfOne(const Annotation& item) {
    auto out = item.on;
    out.insert(out.end(), item.also.begin(), item.also.end());
    return out;
}

bool Meet(const PartFeatures& part, const Reference& a, const Reference& b, double within) {
    const TopoDS_Shape first = kernel::OcctShape(part.ShapeOf(a));
    const TopoDS_Shape second = kernel::OcctShape(part.ShapeOf(b));
    if (first.IsNull() || second.IsNull()) {
        return false;
    }
    const BRepExtrema_DistShapeShape distance(first, second);
    return distance.IsDone() && distance.Value() <= within;
}

int StackModel::Impl::ExactOf(Graph& g, int index) {
    if (At(g, index).exact < 0) {
        Node twin = At(g, index);
        twin.exact = -1;
        twin.isExact = true;
        const int made = AddNode(g, std::move(twin));
        At(g, index).exact = made;
    }
    return At(g, index).exact;
}

void StackModel::Impl::AddSizes(Graph& g, const Layer& layer) const {
    for (const auto& item : layer.set.items) {
        const auto* size = std::get_if<Size>(&item.content);
        const auto nominal = size && size->kind == SizeKind::Distance && size->tolerance != SizeTolerance::Reference ? Nominal(item, part) : std::nullopt;
        if (!nominal) {
            continue;
        }
        std::optional<int> a;
        std::optional<int> b;
        if (item.on.size() == 2) {
            a = NodeOf(g, item.on[0]);
            b = NodeOf(g, item.on[1]);
        } else if (const Feature* edge = part.Find(item.on[0]); edge && Parallel(edge->direction, g.way) && edge->outline.size() > 1) {
            a = NodeFor(g, item.on[0], false, edge->outline.front(), {});
            b = NodeFor(g, item.on[0], false, edge->outline.back(), {});
        }
        // A slanted distance does not lie along the way.
        if (!a || !b || *a == *b || std::abs(std::abs(At(g, *b).at - At(g, *a).at) - *nominal) > kSamePlace) {
            continue;
        }
        if (At(g, *b).at < At(g, *a).at) {
            std::swap(a, b);
        }
        Contributor step;
        step.kind = Kind::Size;
        step.key = KeyOf(layer, item);
        step.name = TextOf(layer, item);
        step.nominal = *nominal;
        step.annotation = layer.own ? item.id : 0;
        step.on = item.on;
        if (size->tolerance == SizeTolerance::Exact) {
            const int from = ExactOf(g, *a);
            const int to = ExactOf(g, *b);
            Join(g, from, to, 1.0, AddStep(g, std::move(step)));
            continue;
        }
        const auto limits = LimitsOf(*size, *nominal, layer.set, part.Unit());
        step.open = !limits;
        step.limits = limits.value_or(Limits{});
        Join(g, *a, *b, 1.0, AddStep(g, std::move(step)));
    }
}

std::optional<Limits> StackModel::Impl::DiameterLimits(const Reference& reference, const Feature& feature) const {
    for (const std::size_t index : {layerOf.at(reference.body), std::size_t{0}}) {
        const auto& set = layers[index].set;
        for (const auto& item : set.items) {
            const auto* size = std::get_if<Size>(&item.content);
            if (!size || item.on.empty() || (size->kind != SizeKind::Diameter && size->kind != SizeKind::Radius)) {
                continue;
            }
            const auto on = PlacesOfOne(item);
            const bool isSized = std::any_of(on.begin(), on.end(), [&](const auto& each) {
                const Feature* sized = each.body == reference.body ? part.Find(each) : nullptr;
                return sized && SameRoundFeature(*sized, feature);
            });
            const auto nominal = isSized ? Nominal(item, part) : std::nullopt;
            if (const auto limits = nominal ? LimitsOf(*size, *nominal, set, part.Unit()) : std::nullopt) {
                const double twice = size->kind == SizeKind::Radius ? 2.0 : 1.0;
                return Limits{limits->upper * twice, limits->lower * twice};
            }
        }
    }
    if (const auto general = GeneralLength(GeneralOf(reference.body), 2.0 * feature.radius)) {
        return Limits{*general, -*general};
    }
    return std::nullopt;
}

std::optional<Zone> StackModel::Impl::ZoneOf(const drawing::GeometricTolerance& tolerance, const Reference& face) const {
    const auto value = ToleranceValue(tolerance.value, part.Unit());
    if (!value) {
        return std::nullopt;
    }
    const Feature* feature = part.Find(face);
    if (tolerance.value.find("(M)") != std::string::npos && feature && feature->shape == Shape::Cylinder) {
        if (const auto limits = DiameterLimits(face, *feature)) {
            return Zone{*value + limits->Width(), true}; // What a hole gains when it is larger than its smallest size
        }
    }
    return Zone{*value, false};
}

void StackModel::Impl::AddGeometricOn(Graph& g, const Layer& layer, const Annotation& item, const drawing::GeometricTolerance& tolerance,
                                      const Reference& face, const DatumFaces& datums) const {
    const auto zone = ZoneOf(tolerance, face);
    const auto node = NodeOf(g, face);
    if (!zone || !node) {
        return;
    }
    Contributor step;
    step.kind = Kind::Geometric;
    step.key = KeyOf(layer, item);
    step.name = TextOf(layer, item);
    step.annotation = layer.own ? item.id : 0;
    step.on = {face};
    step.name += zone->isLarger ? " and what the size of the hole adds to it" : "";
    step.limits = {0.5 * zone->width, -0.5 * zone->width};
    auto& known = At(g, *node).geometric;
    if (!known || known->limits.Width() < step.limits.Width()) {
        known = std::move(step);
    }
    // The model itself says where the face is from its datums, whether or not exact sizes are written.
    const auto join = [&](int from, const std::string& letters, std::vector<Reference> on) {
        Contributor exact;
        exact.kind = Kind::Size;
        exact.key = KeyOf(layer, item) + ":" + letters;
        exact.nominal = At(g, *node).at - At(g, from).at;
        exact.name = (layer.own ? std::string() : NameOf(layer.prefix) + ": ") + "exact distance " + Number(std::abs(exact.nominal)) + " from " + letters;
        exact.on = std::move(on);
        exact.on.push_back(face);
        const int to = ExactOf(g, *node);
        // From the datum as it is, because it may be off from datums of its own.
        Join(g, from, to, 1.5, AddStep(g, std::move(exact)));
    };
    bool isJoined = false;
    for (const auto& name : tolerance.datums) {
        const auto letter = datums.find(DatumLetter(name));
        for (const auto& on : letter == datums.end() ? std::vector<Reference>{} : letter->second) {
            if (const auto datum = NodeOf(g, on); datum && *datum != *node) {
                join(*datum, letter->first, {on});
                isJoined = true;
            }
        }
    }
    if (const auto corner = isJoined ? std::nullopt : CornerOf(g, layer, tolerance.datums, datums)) {
        join(*corner, "the datums", At(g, *corner).on);
    }
}

DatumFaces StackModel::Impl::DatumsOf(const Layer& layer) {
    DatumFaces out;
    for (const auto& item : layer.set.items) {
        const auto* sign = std::get_if<drawing::Sign>(&item.content);
        if (const auto* datum = sign && item.on.size() == 1 ? std::get_if<drawing::Datum>(sign) : nullptr) {
            out[datum->letter].push_back(item.on[0]);
        }
    }
    return out;
}

void StackModel::Impl::AddGeometric(Graph& g, const Layer& layer) const {
    const auto datums = DatumsOf(layer);
    for (const auto& item : layer.set.items) { // In the order of the annotations, which decides between chains of one length
        const auto* sign = std::get_if<drawing::Sign>(&item.content);
        if (sign && item.on.size() == 1 && std::holds_alternative<drawing::Datum>(*sign)) {
            if (const auto node = NodeOf(g, item.on[0])) {
                At(g, *node).isDatum = true;
            }
        }
    }
    for (const auto& item : layer.set.items) {
        const auto* sign = std::get_if<drawing::Sign>(&item.content);
        const auto* tolerance = sign ? std::get_if<drawing::GeometricTolerance>(sign) : nullptr;
        if (!tolerance || item.on.size() != 1 || !Locates(*tolerance)) {
            continue;
        }
        for (const auto& on : PlacesOfOne(item)) { // Each of them may be off on its own.
            AddGeometricOn(g, layer, item, *tolerance, on, datums);
        }
    }
}

void StackModel::Impl::JoinExact(Graph& g) {
    const std::size_t count = g.nodes.size();
    for (std::size_t i = 0; i < count; ++i) {
        const int exact = g.nodes[i].exact;
        if (exact < 0) {
            continue;
        }
        const int node = static_cast<int>(i);
        if (g.nodes[i].geometric) {
            Join(g, exact, node, 1.0, AddStep(g, *g.nodes[i].geometric));
        } else if (g.nodes[i].isDatum) {
            Join(g, node, exact, 0.0, -1);
        } else {
            Contributor step;
            step.kind = Kind::Geometric;
            step.key = "missing:" + g.nodes[i].on.front().item;
            step.name = "A face with an exact size, but no tolerance of position or profile";
            step.on = g.nodes[i].on;
            step.open = true;
            Join(g, exact, node, 4.0, AddStep(g, std::move(step)));
        }
    }
}

void StackModel::Impl::AddContacts(Graph& g) const {
    struct Flat {
        double at;
        const Face* face;
        bool ahead;
    };
    std::vector<Flat> flats;
    for (const auto& face : faces) {
        if (face.feature->shape == Shape::Plane && Parallel(face.feature->direction, g.way)) {
            flats.push_back({Dot(face.feature->point, g.way), &face, Dot(face.feature->direction, g.way) > 0.0});
        }
    }
    std::stable_sort(flats.begin(), flats.end(), [](const Flat& a, const Flat& b) { return a.at < b.at; });
    std::set<std::pair<int, int>> done;
    for (std::size_t i = 0; i < flats.size(); ++i) {
        for (std::size_t j = i + 1; j < flats.size() && flats[j].at - flats[i].at < kSamePlace; ++j) {
            const auto& a = flats[i].face->reference;
            const auto& b = flats[j].face->reference;
            if (a.body == b.body || flats[i].ahead == flats[j].ahead) {
                continue;
            }
            const int first = *NodeOf(g, a);
            const int second = *NodeOf(g, b);
            if (done.contains(std::minmax(first, second)) || !Meet(part, a, b, kSamePlace)) {
                continue;
            }
            done.insert(std::minmax(first, second));
            Contributor step;
            step.kind = Kind::Contact;
            step.key = "contact:" + a.item + ":" + b.item;
            step.name = NameOf(a.body) + " touches " + NameOf(b.body);
            step.on = {a, b};
            Join(g, first, second, 1.0, AddStep(g, std::move(step)));
        }
    }
}

std::optional<Fit> StackModel::Impl::FitOf(const Face& hole, const Face& shaft) const {
    const Feature& pin = *shaft.feature;
    if (pin.shape != Shape::Cylinder || pin.inside || shaft.reference.body == hole.reference.body || !Parallel(pin.direction, hole.feature->direction)) {
        return std::nullopt;
    }
    const double play = 2.0 * (hole.feature->radius - pin.radius);
    const bool fits = play > -0.02 * pin.radius - kSamePlace && play < std::max(0.2 * pin.radius, 2.0);
    if (!fits || FromAxis(pin.point, hole.feature->point, hole.feature->direction) > kSamePlace ||
        !Meet(part, hole.reference, shaft.reference, 0.5 * std::abs(play) + kSamePlace)) {
        return std::nullopt;
    }
    const auto holeLimits = DiameterLimits(hole.reference, *hole.feature);
    const auto pinLimits = DiameterLimits(shaft.reference, pin);
    return Fit{std::max(0.0, play + (holeLimits ? holeLimits->upper : 0.0) - (pinLimits ? pinLimits->lower : 0.0)), !holeLimits || !pinLimits};
}

void StackModel::Impl::AddClearances(Graph& g) const {
    std::set<std::pair<int, int>> done;
    for (const auto& hole : faces) {
        if (hole.feature->shape != Shape::Cylinder || !hole.feature->inside || !Square(hole.feature->direction, g.way)) {
            continue;
        }
        for (const auto& shaft : faces) {
            const auto fit = FitOf(hole, shaft);
            if (!fit || !done.insert({*NodeOf(g, hole.reference), *NodeOf(g, shaft.reference)}).second) {
                continue;
            }
            Contributor step;
            step.kind = Kind::Clearance;
            step.key = "play:" + hole.reference.item + ":" + shaft.reference.item;
            step.name = "Play of " + NameOf(shaft.reference.body) + " in " + NameOf(hole.reference.body);
            step.on = {hole.reference, shaft.reference};
            step.limits = {0.5 * fit->most, -0.5 * fit->most};
            step.spread = Spread::Even;
            step.open = fit->open;
            Join(g, *NodeOf(g, hole.reference), *NodeOf(g, shaft.reference), 3.0, AddStep(g, std::move(step)));
        }
    }
}

} // namespace spark3d::mbd
