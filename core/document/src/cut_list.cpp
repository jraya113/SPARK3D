#include "spark3d/document/cut_list.hpp"

#include "spark3d/document/body_materials.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/route_lines.hpp"
#include "spark3d/generators/frames.hpp"
#include "spark3d/generators/harness_plan.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iterator>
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

std::string BendsOf(const generators::TubeFacts& tube) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(1);
    for (const auto& bend : tube.bends) {
        out << Rounded(bend.feed, 0.1) << " / " << Rounded(bend.rotation, 0.1) << "° / " << Rounded(bend.angle, 0.1)
            << "°; ";
    }
    if (!tube.bends.empty()) {
        out << Rounded(tube.last, 0.1);
    }
    return out.str();
}

/// The parts of a Pipe, in the order of its bodies. Empty when its lines are gone.
generators::PipeRoute PartsOf(const FeatureNode& f, const ICommandSession& session) {
    auto route = PipeRouteOf(f, session);
    return route ? std::move(route.value) : generators::PipeRoute{};
}

std::vector<HarnessWireInfo> WiresOf(const FeatureNode& f, const ICommandSession& session) {
    std::vector<HarnessWireInfo> wires;
    const auto lines = RouteLines(f, session);
    const auto spec = HarnessOf(f);
    const auto harness = lines ? generators::DescribeHarness(lines.value, spec) : kernel::Result<generators::Harness>{};
    if (!harness) {
        return wires;
    }
    for (std::size_t i = 0; i < harness.value.wireLengths.size() && i < spec.wires.size(); ++i) {
        std::string label;
        if (f.harness && i < f.harness->wires.size()) {
            const auto& wire = f.harness->wires[i];
            const auto& ends = f.harness->connectors;
            label = wire.name + ", " + ends.at(static_cast<std::size_t>(wire.from)).name + "." + wire.fromPin + " to " +
                    ends.at(static_cast<std::size_t>(wire.to)).name + "." + wire.toPin;
        }
        wires.push_back({f.id, f.name, static_cast<int>(i), spec.wires[i].area, harness.value.wireLengths[i], std::move(label)});
    }
    return wires;
}

CutListRow RowOf(const HarnessWireInfo& wire) {
    std::ostringstream name;
    name.imbue(std::locale::classic());
    name << "Wire " << wire.area << " mm²";
    CutListRow row;
    row.name = name.str();
    row.length = Rounded(wire.length, 0.1);
    return row;
}

} // namespace

void AddToCutList(std::vector<CutListRow>& rows, CutListRow row) {
    const auto same = std::find_if(rows.begin(), rows.end(), [&](const CutListRow& other) {
        return other.name == row.name && other.material == row.material && other.bent == row.bent && other.bends == row.bends &&
               std::abs(other.length - row.length) < 0.05 && std::abs(other.startAngle - row.startAngle) < 0.05 &&
               std::abs(other.endAngle - row.endAngle) < 0.05 &&
               std::abs(other.volume - row.volume) <= 1.0e-3 * row.volume;
    });
    if (same == rows.end()) {
        rows.push_back(std::move(row));
        return;
    }
    same->quantity += row.quantity;
    for (auto& id : row.bodyIds) {
        if (std::ranges::find(same->bodyIds, id) == same->bodyIds.end()) {
            same->bodyIds.push_back(std::move(id));
        }
    }
}

std::vector<HarnessWireInfo> HarnessWires(const ICommandSession& session) {
    std::vector<HarnessWireInfo> wires;
    for (const auto& f : session.ListFeatures()) {
        if (IsActive(f) && f.type == FeatureType::Harness) {
            std::ranges::move(WiresOf(f, session), std::back_inserter(wires));
        }
    }
    return wires;
}

std::vector<CutListRow> CutListOf(const ICommandSession& session) {
    std::vector<CutListRow> rows;
    const auto bodies = session.ListBodies();
    const auto materials = BodyMaterials(session);
    const auto materialOf = [&materials](const std::string& body) {
        const auto own = materials.find(body);
        return own == materials.end() ? std::string() : own->second;
    };
    for (const auto& f : session.ListFeatures()) {
        const bool isMember = f.type == FeatureType::Frame;
        const bool isPipe = f.type == FeatureType::Pipe;
        if (IsActive(f) && f.type == FeatureType::Harness) {
            for (const auto& wire : WiresOf(f, session)) {
                AddToCutList(rows, RowOf(wire));
            }
            for (const auto& body : bodies) {
                if (body.id.starts_with(f.outputBodyId + ".c")) { // A connector
                    CutListRow row;
                    row.name = body.name;
                    if (f.harness) { // Two of a kind are one line, so without the name of the connector
                        for (const auto& connector : f.harness->connectors) {
                            if (body.id == f.outputBodyId + ".c" + std::to_string(connector.end + 1) && row.name.starts_with(connector.name + " ")) {
                                row.name.erase(0, connector.name.size() + 1);
                            }
                        }
                    }
                    row.volume = body.volume;
                    row.bodyIds = {body.id};
                    row.material = materialOf(body.id);
                    AddToCutList(rows, std::move(row));
                }
            }
        }
        if (!IsActive(f) ||
            (!isMember && !isPipe && f.type != FeatureType::EndCap && f.type != FeatureType::Gusset)) {
            continue;
        }
        const auto route = isPipe ? PartsOf(f, session) : generators::PipeRoute{};
        for (const auto& body : bodies) {
            const bool own = body.id == f.outputBodyId || body.id.rfind(f.outputBodyId + ".", 0) == 0;
            const auto shape = own ? session.GetBodyShape(body.id) : kernel::Result<kernel::Shape>{};
            if (!own || !shape) {
                continue;
            }
            // Mirror and the patterns keep their copies in the body that they repeat.
            auto pieces = kernel::SolidsIn(shape.value);
            if (pieces.size() < 2) {
                pieces = {shape.value};
            }
            for (const auto& piece : pieces) {
                const double volume = pieces.size() == 1 ? body.volume : KernelAdapter::ComputeVolume(piece).value;
                CutListRow row;
                row.name = body.name;
                row.volume = volume;
                row.bodyIds = {body.id};
                row.material = materialOf(body.id);
                const std::string prefix = f.outputBodyId + ".p";
                const std::size_t part = body.id.rfind(prefix, 0) == 0
                                             ? static_cast<std::size_t>(std::atoi(body.id.c_str() + prefix.size())) - 1
                                             : 0;
                if (part < route.parts.size()) {
                    using Kind = generators::PipePart::Kind;
                    row.fromBar = route.parts[part].kind == Kind::Tube || route.parts[part].kind == Kind::Pipe;
                    row.length = Rounded(route.parts[part].length, 0.1);
                    if (route.parts[part].kind == generators::PipePart::Kind::Elbow) {
                        row.length = 0.0;
                    } else if (route.parts[part].kind == generators::PipePart::Kind::Tube && part < route.tubes.size()) {
                        row.bends = BendsOf(route.tubes[part]);
                        row.bent = !row.bends.empty();
                    }
                }
                if (const double area = AreaOf(f); isMember && area > 0.0) {
                    row.fromBar = true;
                    const auto along = LongestEdge(piece);
                    row.bent = IsBent(piece, volume, area, along);
                    if (row.bent) {
                        row.length = Rounded(volume / area, 0.1);
                    } else {
                        const auto facts = generators::MeasureMember(piece, *along);
                        row.angles = true;
                        row.length = Rounded(facts.length, 0.1);
                        row.startAngle = Rounded(std::min(facts.startAngle, facts.endAngle), 0.1);
                        row.endAngle = Rounded(std::max(facts.startAngle, facts.endAngle), 0.1);
                    }
                }
                AddToCutList(rows, std::move(row));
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
    out << "Item,Quantity,Part,Length (mm),End 1 (deg),End 2 (deg),Mass each (kg),Mass (kg),Bends\n" << std::fixed;
    int item = 0;
    for (const auto& row : rows) {
        const double mass = row.volume * 1.0e-9 * (row.density > 0.0 ? row.density : densityKgM3);
        const int count = row.quantity;
        std::string name;
        for (const char c : row.name) {
            name += c == '"' ? "\"\"" : std::string(1, c);
        }
        out << ++item << ',' << count << ",\"" << name << (row.bent ? " (bent)" : "") << "\"," << std::setprecision(1);
        if (row.length > 0.0) {
            out << row.length;
        }
        out << ',';
        if (row.angles) {
            out << row.startAngle << ',' << row.endAngle;
        } else {
            out << ',';
        }
        out << ',' << std::setprecision(3);
        if (row.volume > 0.0) {
            out << mass << ',' << mass * count;
        } else {
            out << ',';
        }
        out << ",\"" << row.bends << "\"\n";
    }
    return out.str();
}

} // namespace spark3d::document
