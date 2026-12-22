#include "spark3d/document/cut_list.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/generators/frames.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <tuple>
#include <utility>

namespace spark3d::document {

namespace {

using kernel::KernelAdapter;

double Rounded(double value, double step) {
    return std::round(value / step) * step + 0.0; // Never -0
}

std::optional<kernel::Vec3> LongestEdge(const kernel::Shape& shape) {
    double longest = 0.0;
    std::optional<kernel::Vec3> direction;
    for (const auto& edge : KernelAdapter::EnumerateEdges(shape)) {
        if (edge.curveType == kernel::EdgeCurveType::Line && edge.length > longest) {
            longest = edge.length;
            direction = {edge.end.x - edge.start.x, edge.end.y - edge.start.y, edge.end.z - edge.start.z};
        }
    }
    return direction;
}

/// The area of the section that a Frame uses, or 0.
double AreaOf(const FeatureNode& f) {
    const auto whole = [&](const char* name) {
        const auto it = f.parameters.find(name);
        return it == f.parameters.end() ? -1 : static_cast<int>(std::lround(it->second));
    };
    const int kind = whole(param::kKind);
    const auto family = kind < 0 || kind >= generators::kProfileFamilies ? generators::ProfileFamily::SquareTube
                                                                         : static_cast<generators::ProfileFamily>(kind);
    const auto& sizes = generators::ProfileSizes(family);
    const auto size = static_cast<std::size_t>(std::max(0, whole(param::kSize)));
    return size < sizes.size() ? generators::SectionArea(family, sizes[size]) : 0.0;
}

/// True for a body that turns around an arc, whose ends don't face away from each other.
bool IsBent(const kernel::Shape& shape, double volume, double area, const std::optional<kernel::Vec3>& along) {
    if (!along) {
        return true;
    }
    // A straight member is never shorter from tip to tip than along its middle.
    return volume / area > generators::MeasureMember(shape, *along).length * (1.0 + 1.0e-3) + 1.0;
}

} // namespace

std::vector<CutListRow> CutListOf(const ICommandSession& session) {
    std::vector<CutListRow> rows;
    const auto bodies = session.ListBodies();
    for (const auto& f : session.ListFeatures()) {
        const bool isMember = f.type == FeatureType::Frame;
        if (!IsActive(f) || (!isMember && f.type != FeatureType::EndCap && f.type != FeatureType::Gusset)) {
            continue;
        }
        for (const auto& body : bodies) {
            const bool own = body.id == f.outputBodyId || body.id.rfind(f.outputBodyId + ".", 0) == 0;
            const auto shape = own ? session.GetBodyShape(body.id) : kernel::Result<kernel::Shape>{};
            if (!own || !shape) {
                continue;
            }
            CutListRow row;
            row.name = body.name;
            row.volume = body.volume;
            row.bodyIds = {body.id};
            if (const double area = AreaOf(f); isMember && area > 0.0) {
                const auto along = LongestEdge(shape.value);
                row.bent = IsBent(shape.value, body.volume, area, along);
                if (row.bent) {
                    row.length = Rounded(body.volume / area, 0.1);
                } else {
                    const auto facts = generators::MeasureMember(shape.value, *along);
                    row.length = Rounded(facts.length, 0.1);
                    row.startAngle = Rounded(std::min(facts.startAngle, facts.endAngle), 0.1);
                    row.endAngle = Rounded(std::max(facts.startAngle, facts.endAngle), 0.1);
                }
            }
            const auto same = std::find_if(rows.begin(), rows.end(), [&](const CutListRow& other) {
                return other.name == row.name && other.bent == row.bent && std::abs(other.length - row.length) < 0.05 &&
                       std::abs(other.startAngle - row.startAngle) < 0.05 &&
                       std::abs(other.endAngle - row.endAngle) < 0.05 &&
                       std::abs(other.volume - row.volume) < 1.0e-3 * row.volume;
            });
            if (same == rows.end()) {
                rows.push_back(std::move(row));
            } else {
                same->bodyIds.push_back(body.id);
            }
        }
    }
    std::stable_sort(rows.begin(), rows.end(), [](const CutListRow& a, const CutListRow& b) {
        return std::make_tuple(a.length <= 0.0, a.name, -a.length) < std::make_tuple(b.length <= 0.0, b.name, -b.length);
    });
    return rows;
}

std::string CutListCsv(const std::vector<CutListRow>& rows, double densityKgM3) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "Item,Quantity,Part,Length (mm),End 1 (deg),End 2 (deg),Mass each (kg),Mass (kg)\n" << std::fixed;
    int item = 0;
    for (const auto& row : rows) {
        const double mass = row.volume * 1.0e-9 * densityKgM3;
        const auto count = row.bodyIds.size();
        std::string name;
        for (const char c : row.name) {
            name += c == '"' ? "\"\"" : std::string(1, c);
        }
        out << ++item << ',' << count << ",\"" << name << (row.bent ? " (bent)" : "") << "\"," << std::setprecision(1);
        if (row.length > 0.0) {
            out << row.length;
        }
        out << ',';
        if (row.length > 0.0 && !row.bent) {
            out << row.startAngle << ',' << row.endAngle;
        } else {
            out << ',';
        }
        out << ',' << std::setprecision(3) << mass << ',' << mass * static_cast<double>(count) << '\n';
    }
    return out.str();
}

} // namespace spark3d::document
