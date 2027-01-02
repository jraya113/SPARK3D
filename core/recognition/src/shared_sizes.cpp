#include "shared_sizes.hpp"

#include "size_rule.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sketch_data.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

namespace spark3d::recognition {

namespace {

using document::FeatureNode;
using document::FeatureType;
using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchData;
using kernel::Vec3;
namespace param = document::param;

constexpr double kSame = 1.0e-4;

/// The main axis that a direction runs along, or -1.
int MainAxisOf(const Vec3& d) {
    const std::array parts{std::abs(d.x), std::abs(d.y), std::abs(d.z)};
    const auto largest = std::max_element(parts.begin(), parts.end());
    return *largest > 1.0 - 1.0e-9 ? static_cast<int>(largest - parts.begin()) : -1;
}

double PartOf(const Vec3& p, int axis) {
    return axis == 0 ? p.x : axis == 1 ? p.y
                                       : p.z;
}

/// The line through the middle of a round shape, and the main axis along which a size says where it is.
struct Place {
    int normal = -1;
    int axis = -1;
    Vec3 at{};
    int copies = 0; // Only for the steps of a pattern that is not centered: how many shapes it makes

    [[nodiscard]] bool IsSame(const Place& other) const {
        if (normal != other.normal || axis != other.axis || copies != other.copies) {
            return false;
        }
        for (int i = 0; i < 3; ++i) {
            if (i != normal && std::abs(PartOf(at, i) - PartOf(other.at, i)) > kSame) {
                return false;
            }
        }
        return true;
    }
};

/// A number of a feature that says where something is.
struct Size {
    std::size_t feature = 0;
    int constraint = 0;     // In its sketch, or else
    std::string parameter{};
    double value = 0.0;
    int rank = 0; // The one with the highest becomes the parameter
    std::vector<Place> places{};
};

/// A sketch whose axes run along the main axes.
struct Frame {
    kernel::Plane3 plane;
    Vec3 up; // Its second axis
    int normal = -1, across = -1, along = -1;

    [[nodiscard]] Vec3 At(const kernel::Vec2& p) const {
        const auto& [o, n, x] = plane;
        return {o.x + x.x * p.u + up.x * p.v, o.y + x.y * p.u + up.y * p.v, o.z + x.z * p.u + up.z * p.v};
    }
};

std::optional<Frame> FrameOf(const FeatureNode& sketch, const document::DocumentSession& session) {
    const auto plane = session.PlaneForSketch(sketch);
    if (!plane) {
        return std::nullopt;
    }
    Frame out{plane.value, {}};
    const auto& n = out.plane.normal;
    const auto& x = out.plane.xDir;
    out.up = {n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    out.normal = MainAxisOf(n);
    out.across = MainAxisOf(x);
    out.along = MainAxisOf(out.up);
    return out.normal >= 0 && out.across >= 0 && out.along >= 0 ? std::optional(out) : std::nullopt;
}

/// The middles of circles and the marks for holes.
std::vector<int> CentersOf(const SketchData& sketch) {
    std::vector<int> out;
    for (const auto& p : sketch.points) {
        const bool isMark = !p.fixed && std::none_of(sketch.curves.begin(), sketch.curves.end(), [&](const auto& c) {
            return std::find(c.points.begin(), c.points.end(), p.id) != c.points.end();
        });
        const bool isMiddle = std::any_of(sketch.curves.begin(), sketch.curves.end(), [&](const auto& c) {
            return c.kind == kernel::SketchCurveKind::Circle && c.points.front() == p.id;
        });
        if (isMark || isMiddle) {
            out.push_back(p.id);
        }
    }
    return out;
}

/// The direction that a dimension between places measures in, or -1. It may start at an axis through the origin of the sketch.
int MeasuredAxis(const SketchData& sketch, const SketchConstraint& c, const Frame& frame) {
    switch (c.kind) {
    case SketchConstraintKind::HorizontalDistance: return frame.across;
    case SketchConstraintKind::VerticalDistance: return frame.along;
    case SketchConstraintKind::PointLineDistance: {
        const auto* line = document::FindCurve(sketch, c.curves.front());
        if (line == nullptr || !line->fixed) {
            return -1;
        }
        const auto& end = document::FindPoint(sketch, line->points.back())->at;
        return std::abs(end.u) > std::abs(end.v) ? frame.along : frame.across;
    }
    default: return -1;
    }
}

void AddSketchSizes(std::vector<Size>& out, std::size_t feature, const SketchData& sketch, const Frame& frame) {
    const auto centers = CentersOf(sketch);
    for (const auto& c : sketch.constraints) {
        const int axis = MeasuredAxis(sketch, c, frame);
        const bool isPlace = axis >= 0 && !c.driven && c.formula.empty() && std::all_of(c.points.begin(), c.points.end(), [&](int p) {
                                 return std::find(centers.begin(), centers.end(), p) != centers.end();
                             });
        if (!isPlace) {
            continue;
        }
        Size size{feature, c.id, {}, c.value, c.points.size() > 1 ? 1 : 0};
        for (const int p : c.points) {
            size.places.push_back({frame.normal, axis, frame.At(document::FindPoint(sketch, p)->at)});
        }
        if (size.places.size() > 1) {
            // Only two halves around the origin have a place that follows from the size.
            const auto& o = frame.plane.origin;
            if (std::abs(PartOf(size.places[0].at, axis) + PartOf(size.places[1].at, axis) - 2.0 * PartOf(o, axis)) > kSame) {
                continue;
            }
        }
        out.push_back(std::move(size));
    }
}

void AddPatternSizes(std::vector<Size>& out, std::size_t feature, const FeatureNode& pattern, const SketchData& sketch, const Frame& frame) {
    const auto centers = CentersOf(sketch);
    if (centers.size() != 1) {
        return;
    }
    const Vec3 at = frame.At(document::FindPoint(sketch, centers.front())->at);
    const auto get = [&](const char* name) {
        const auto found = pattern.parameters.find(name);
        return found == pattern.parameters.end() ? 0.0 : found->second;
    };
    for (const auto& [count, spacing, direction] : {std::array{param::kCountX, param::kSpacingX, param::kAxis},
                                                    std::array{param::kCountY, param::kSpacingY, param::kAxis2}}) {
        const int copies = static_cast<int>(std::lround(get(count)));
        const int axis = static_cast<int>(std::lround(get(direction)));
        if (copies < 2 || axis == frame.normal) {
            continue;
        }
        const double start = PartOf(at, axis) - PartOf(frame.plane.origin, axis);
        const bool isCentered = std::abs(start + 0.5 * (copies - 1) * get(spacing)) < kSame;
        out.push_back({feature, 0, spacing, get(spacing), 2, {{frame.normal, axis, at, isCentered ? 0 : copies}}});
    }
}

std::vector<Size> SizesOf(const std::vector<FeatureNode>& features, const document::DocumentSession& session) {
    std::vector<Size> out;
    const auto find = [&](const std::string& id) {
        return std::find_if(features.begin(), features.end(), [&](const auto& f) { return f.id == id; });
    };
    for (std::size_t i = 0; i < features.size(); ++i) {
        const auto& f = features[i];
        if (f.type == FeatureType::Sketch && f.sketch) {
            if (const auto frame = FrameOf(f, session)) {
                AddSketchSizes(out, i, *f.sketch, *frame);
            }
        } else if (f.type == FeatureType::PatternRectangular && !f.referenceFeatureIds.empty()) {
            const auto original = find(f.referenceFeatureIds.front());
            const auto sketch = original == features.end() ? original : find(original->referenceFeatureId);
            if (sketch == features.end() || !sketch->sketch) {
                continue;
            }
            if (const auto frame = FrameOf(*sketch, session)) {
                AddPatternSizes(out, i, f, *sketch->sketch, *frame);
            }
        }
    }
    return out;
}

/// Puts the sizes together that belong to the same place.
std::vector<std::vector<Size>> Grouped(std::vector<Size> sizes) {
    std::vector<std::vector<Size>> groups;
    const auto touches = [](const Size& a, const Size& b) {
        return std::any_of(a.places.begin(), a.places.end(), [&](const Place& p) {
            return std::any_of(b.places.begin(), b.places.end(), [&](const Place& q) { return p.IsSame(q); });
        });
    };
    for (auto& size : sizes) {
        std::vector<Size> joined{std::move(size)};
        for (auto& group : groups) {
            if (std::any_of(group.begin(), group.end(), [&](const Size& other) { return touches(joined.front(), other); })) {
                std::move(group.begin(), group.end(), std::back_inserter(joined));
                group.clear();
            }
        }
        std::erase_if(groups, [](const auto& group) { return group.empty(); });
        groups.push_back(std::move(joined));
    }
    return groups;
}

std::string TextOf(double value) {
    std::array<char, 40> text{};
    const auto end = std::to_chars(text.data(), text.data() + text.size(), value).ptr;
    return {text.data(), end};
}

/// A name that nobody uses, with a number if it has to be.
std::string NewName(const std::string& wanted, const std::vector<std::string>& taken, const std::vector<document::ParameterInput>& made) {
    const auto isSame = [](const std::string& a, const std::string& b) {
        return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
    };
    std::string name = wanted;
    for (int number = 2; std::any_of(taken.begin(), taken.end(), [&](const auto& t) { return isSame(t, name); }) ||
                         std::any_of(made.begin(), made.end(), [&](const auto& m) { return isSame(m.name, name); });
         ++number) {
        name = wanted + "_" + std::to_string(number);
    }
    return name;
}

void SetFormula(FeatureNode& f, const Size& size, const std::string& formula) {
    if (size.constraint == 0) {
        f.formulas[size.parameter] = formula;
        return;
    }
    SketchData sketch = *f.sketch;
    for (auto& c : sketch.constraints) {
        if (c.id == size.constraint) {
            c.formula = formula;
        }
    }
    f.sketch = std::make_shared<const SketchData>(std::move(sketch));
}

} // namespace

std::vector<document::ParameterInput> ShareSizes(std::vector<FeatureNode>& features, const document::DocumentSession& session,
                                                 const std::vector<std::string>& taken) {
    std::vector<document::ParameterInput> out;
    for (const auto& group : Grouped(SizesOf(features, session))) {
        const auto& leader = *std::max_element(group.begin(), group.end(), [](const Size& a, const Size& b) { return a.rank < b.rank; });
        const auto halves = [&](const Size& size) { return 2.0 * size.value / leader.value; };
        const bool fits = leader.value > kSame && std::all_of(group.begin(), group.end(), [&](const Size& size) {
                              return std::abs(halves(size) - std::round(halves(size))) * leader.value < kSame && halves(size) > 0.5;
                          });
        if (group.size() < 2 || !fits) {
            continue;
        }
        const std::string axis(1, "xyz"[leader.places.front().axis]);
        const std::string name = NewName((leader.rank > 0 ? "spacing_" : "position_") + axis, taken, out);
        out.push_back({name, TextOf(Clean(leader.value))});
        for (const auto& size : group) {
            const int count = static_cast<int>(std::lround(halves(size)));
            SetFormula(features[size.feature], size,
                       count == 2       ? name
                       : count == 1     ? name + " / 2"
                       : count % 2 == 0 ? name + " * " + std::to_string(count / 2)
                                        : name + " * " + std::to_string(count) + " / 2");
        }
    }
    return out;
}

} // namespace spark3d::recognition
