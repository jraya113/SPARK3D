#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/cut_list.hpp"
#include "spark3d/generators/frames.hpp"
#include "spark3d/kernel/compare.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iomanip>
#include <locale>
#include <map>
#include <numbers>
#include <optional>
#include <sstream>
#include <tuple>
#include <utility>

namespace spark3d::document {

namespace {

using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Vec3;

constexpr double kLeastRatio = 3.0; // Length to width
constexpr double kSameArea = 0.01;  // Relative
constexpr double kLeastFilled = 0.8; // Of the volume that the section has over the whole length. Holes and slanted ends take some.

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// Any direction at a right angle to this one
Vec3 Across(const Vec3& along) {
    const Vec3 other = std::abs(along.x) < 0.8 ? Vec3{0.0, along.z, -along.y} : Vec3{-along.z, 0.0, along.x};
    const double length = std::sqrt(Dot(other, other));
    return {other.x / length, other.y / length, other.z / length};
}

/// The direction of the longest straight edge. Round bars have one where their face is closed.
std::optional<Vec3> DirectionOf(const Shape& solid) {
    double longest = 0.0;
    std::optional<Vec3> along;
    for (const auto& edge : KernelAdapter::EnumerateEdges(solid)) {
        if (edge.curveType == kernel::EdgeCurveType::Line && edge.length > longest) {
            longest = edge.length;
            along = Vec3{(edge.end.x - edge.start.x) / longest, (edge.end.y - edge.start.y) / longest, (edge.end.z - edge.start.z) / longest};
        }
    }
    return along;
}

std::string Size(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::round(value * 100.0) / 100.0 + 0.0;
    return out.str();
}

/// "Tube Ø16 x 1", "Round bar Ø8" or "Bar 20 x 10". Empty for any other section.
std::string SectionName(const std::vector<kernel::EdgeInfo>& edges, double area) {
    std::vector<double> circles; // Diameters
    std::vector<double> sides;
    for (const auto& edge : edges) {
        if (edge.curveType == kernel::EdgeCurveType::Circle) {
            circles.push_back(edge.length / std::numbers::pi);
        } else {
            sides.push_back(edge.length);
        }
    }
    std::ranges::sort(circles, std::greater{});
    std::ranges::sort(sides, std::greater{});
    const auto isArea = [area](double other) { return std::abs(area - other) <= kSameArea * area; };
    const auto disc = [](double diameter) { return diameter * diameter * std::numbers::pi / 4.0; };
    if (sides.empty() && circles.size() == 1 && isArea(disc(circles[0]))) {
        return "Round bar Ø" + Size(circles[0]);
    }
    if (sides.empty() && circles.size() == 2 && isArea(disc(circles[0]) - disc(circles[1]))) {
        return "Tube Ø" + Size(circles[0]) + " x " + Size((circles[0] - circles[1]) / 2.0);
    }
    if (circles.empty() && sides.size() == 4 && isArea(sides[0] * sides[2])) {
        return "Bar " + Size(sides[0]) + " x " + Size(sides[2]);
    }
    return {};
}

struct Section {
    double area = 0.0;
    std::vector<kernel::EdgeInfo> edges;
};

std::optional<Section> SectionAt(const Shape& solid, const Vec3& middle, const Vec3& along, double offset) {
    kernel::Plane3 plane;
    plane.origin = {middle.x + offset * along.x, middle.y + offset * along.y, middle.z + offset * along.z};
    plane.normal = along;
    plane.xDir = Across(along);
    const auto cut = kernel::CrossSection(solid, plane);
    if (!cut) {
        return std::nullopt;
    }
    Section section;
    for (const auto& face : KernelAdapter::EnumerateFaces(cut.value)) {
        section.area += face.area;
    }
    section.edges = KernelAdapter::EnumerateEdges(cut.value);
    return section;
}

/// How far the section reaches from the line through the middle of the bar
double ReachOf(const Section& section, const Vec3& middle, const Vec3& along) {
    double reach = 0.0;
    for (const auto& edge : section.edges) {
        for (const auto& p : {edge.start, edge.end}) {
            const Vec3 to{p.x - middle.x, p.y - middle.y, p.z - middle.z};
            const double level = Dot(to, along);
            reach = std::max(reach, std::sqrt(std::max(0.0, Dot(to, to) - level * level)));
        }
    }
    return reach;
}

/// The row of a solid that is a bar, still without where it is.
std::optional<CutListRow> BarOf(const Shape& solid) {
    const auto along = DirectionOf(solid);
    const auto volume = KernelAdapter::ComputeVolume(solid);
    const auto bounds = KernelAdapter::ComputeBoundingBox(solid);
    if (!along || !volume || !bounds) {
        return std::nullopt;
    }
    const auto facts = generators::MeasureMember(solid, *along);
    if (facts.length <= 0.0 || facts.length < kLeastRatio * std::sqrt(volume.value / facts.length)) {
        return std::nullopt; // Too thick, whatever its section is. Most parts end here.
    }
    const auto& box = bounds.value;
    const Vec3 middle{(box.min.x + box.max.x) / 2.0, (box.min.y + box.max.y) / 2.0, (box.min.z + box.max.z) / 2.0};
    std::vector<Section> sections;
    for (const double share : {-0.4, -0.23, 0.02, 0.21, 0.4}) { // At uneven places, so that not all meet a row of holes
        if (auto section = SectionAt(solid, middle, *along, share * facts.length)) {
            sections.push_back(std::move(*section));
        }
    }
    const auto widest = std::ranges::max_element(sections, {}, &Section::area);
    if (widest == sections.end() || widest->area <= 0.0) {
        return std::nullopt;
    }
    const auto same = std::ranges::count_if(sections, [&](const Section& other) { return other.area >= (1.0 - kSameArea) * widest->area; });
    const double filled = volume.value / (widest->area * facts.length);
    if (same < 3 || filled < kLeastFilled || filled > 1.0 + kSameArea || facts.length < 2.0 * kLeastRatio * ReachOf(*widest, middle, *along)) {
        return std::nullopt;
    }
    CutListRow row;
    row.name = SectionName(widest->edges, widest->area);
    row.length = std::round(facts.length * 10.0) / 10.0;
    row.angles = true;
    row.startAngle = std::round(std::min(facts.startAngle, facts.endAngle) * 10.0) / 10.0 + 0.0;
    row.endAngle = std::round(std::max(facts.startAngle, facts.endAngle) * 10.0) / 10.0 + 0.0;
    row.fromBar = true;
    row.volume = volume.value;
    return row;
}

std::vector<CutListRow> BarsIn(const Shape& shape) {
    auto pieces = kernel::SolidsIn(shape);
    if (pieces.empty()) {
        pieces = {shape};
    }
    std::vector<CutListRow> bars;
    for (const auto& piece : pieces) {
        if (auto bar = BarOf(piece)) {
            bars.push_back(std::move(*bar));
        }
    }
    return bars;
}

bool IsListed(const std::vector<FeatureNode>& features, const std::string& body) {
    return std::ranges::any_of(features, [&](const FeatureNode& f) {
        const bool isOwn = body == f.outputBodyId || body.starts_with(f.outputBodyId + ".");
        return isOwn && (f.type == FeatureType::Frame || f.type == FeatureType::Pipe || f.type == FeatureType::Harness ||
                         f.type == FeatureType::EndCap || f.type == FeatureType::Gusset || f.type == FeatureType::Weld);
    });
}

} // namespace

std::vector<CutListRow> OtherBars(const ICommandSession& session) {
    const auto features = session.ListFeatures();
    const auto materials = BodyMaterials(session);
    const auto notes = ReadBrowserNotes(session);
    std::map<const ComponentPart*, std::vector<CutListRow>> known; // Copies of a part are looked at once.
    std::vector<CutListRow> rows;
    for (const auto& body : session.ListBodies()) {
        if (IsListed(features, body.id)) {
            continue;
        }
        const auto placed = ComponentOfBody(features, body.id);
        const auto* part = placed.component ? placed.component->component.get() : nullptr;
        const auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            continue;
        }
        std::vector<CutListRow> bars;
        if (const auto found = part ? known.find(part) : known.end(); found != known.end()) {
            bars = found->second;
        } else {
            bars = BarsIn(shape.value);
            if (part) {
                known.emplace(part, bars);
            }
        }
        const auto own = materials.find(body.id);
        std::string material = own == materials.end() ? std::string() : own->second;
        if (part) {
            const auto ofPart = part->properties.find("material");
            material = ofPart == part->properties.end() ? std::string() : ofPart->second;
        }
        const auto named = notes.bodyNames.find(body.id);
        for (auto& bar : bars) {
            if (bar.name.empty()) {
                bar.name = part ? part->name : named != notes.bodyNames.end() ? named->second
                                                                              : body.name;
            }
            bar.material = material;
            bar.bodyIds = {body.id};
            AddToCutList(rows, std::move(bar));
        }
    }
    std::ranges::stable_sort(rows, [](const CutListRow& a, const CutListRow& b) { return std::tie(a.name, b.length) < std::tie(b.name, a.length); });
    return rows;
}

} // namespace spark3d::document
