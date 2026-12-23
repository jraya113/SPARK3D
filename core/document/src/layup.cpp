#include "spark3d/document/layup.hpp"

#include "feature_support.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "surface_operations.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iterator>
#include <locale>
#include <set>
#include <sstream>

namespace spark3d::document {

namespace {

using namespace support;

constexpr double kSameAngle = 1.0e-6;

std::string LayerText(std::size_t index) {
    return "Layer " + std::to_string(index + 1);
}

std::string ProblemOf(const FeatureNode& f) {
    if (!f.layup || f.layup->plies.empty()) {
        return "Add at least one layer";
    }
    if (f.layup->plies.size() > kMostPlies) {
        return "A layup can have " + std::to_string(kMostPlies) + " layers at most";
    }
    for (std::size_t i = 0; i < f.layup->plies.size(); ++i) {
        const auto& ply = f.layup->plies[i];
        if (!(ply.thickness > 0.0) || !std::isfinite(ply.thickness) || !std::isfinite(ply.angle)) {
            return LayerText(i) + " needs a thickness";
        }
        if (ply.boundary >= static_cast<int>(f.referenceFeatureIds.size())) {
            return LayerText(i) + " has lost its boundary";
        }
    }
    return {};
}

/// The boundaries of the layers as solids that go through all of `surface`.
kernel::Result<std::vector<Shape>> Boundaries(const FeatureNode& f, const std::vector<const FeatureNode*>& sketches, const Shape& surface) {
    using Out = kernel::Result<std::vector<Shape>>;
    std::vector<Shape> tools;
    for (std::size_t i = 0; i < sketches.size(); ++i) {
        if (!sketches[i] || !sketches[i]->sketch) {
            return Out::Failure(SketchMissing(f.referenceFeatureIds[i]));
        }
        const auto tool = ThroughOutline(*sketches[i], surface);
        if (!tool) {
            return Out::Failure("The boundary of a layer must be a closed outline: " + tool.error);
        }
        tools.push_back(tool.value);
    }
    return Out::Success(std::move(tools));
}

/// A part of the surface with at least these layers everywhere.
struct Stack {
    Shape surface;
    double height = 0.0;
    double area = 0.0;
    std::set<std::size_t> outlines; // That it lies in

    [[nodiscard]] bool Hides(const Stack& other) const {
        return outlines.size() > other.outlines.size() && area > other.area * (1.0 - 1.0e-6) &&
               std::includes(outlines.begin(), outlines.end(), other.outlines.begin(), other.outlines.end());
    }
};
constexpr std::size_t kMostStacks = 200;

} // namespace

double FiberAngle(double degrees) {
    const double turned = std::remainder(degrees, 180.0);
    return turned <= -90.0 + kSameAngle ? turned + 180.0 : turned;
}

LayupBalance BalanceOf(const Layup& layup) {
    const auto& plies = layup.plies;
    const auto isSame = [](const LayupPly& a, const LayupPly& b, double sign) {
        return a.material == b.material && a.boundary == b.boundary && std::abs(a.thickness - b.thickness) < 1.0e-9 &&
               std::abs(std::remainder(a.angle - sign * b.angle, 180.0)) < kSameAngle;
    };
    LayupBalance out;
    out.isSymmetric = !plies.empty();
    out.isBalanced = !plies.empty();
    for (std::size_t i = 0; i < plies.size(); ++i) {
        out.thickness += plies[i].thickness;
        out.isSymmetric = out.isSymmetric && isSame(plies[i], plies[plies.size() - 1 - i], 1.0);
        const auto count = [&](double sign) {
            return std::count_if(plies.begin(), plies.end(), [&](const auto& other) { return isSame(plies[i], other, sign); });
        };
        out.isBalanced = out.isBalanced && count(1.0) == count(-1.0);
    }
    return out;
}

void MirrorLayup(Layup& layup, bool shareLast) {
    const auto first = layup.plies;
    layup.plies.insert(layup.plies.end(), first.rbegin() + (shareLast && !first.empty() ? 1 : 0), first.rend());
}

kernel::Result<FeatureOutcome> EvaluateLayup(const FeatureNode& f, const FeatureContext& context) {
    if (const auto problem = ProblemOf(f); !problem.empty()) {
        return Fail(problem);
    }
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    std::vector<int> faces;
    for (const auto& id : f.targetFaceIds) {
        const auto target = FindTargetFace(context, f.targetBodyId, id, false);
        if (!target.face) {
            return Fail(target.error);
        }
        faces.push_back(target.face->currentIndex);
    }
    if (faces.empty()) {
        return Fail("Select the faces that the layers lie on");
    }
    const auto surface = kernel::OffsetFaces(*body.shape, faces, 0.0);
    if (!surface) {
        return Fail(surface.error);
    }
    std::vector<const FeatureNode*> sketches;
    for (const auto& id : f.referenceFeatureIds) {
        sketches.push_back(FindActive(id, context, FeatureType::Sketch));
    }
    const auto tools = Boundaries(f, sketches, surface.value);
    if (!tools) {
        return Fail(tools.error);
    }

    // Each layer lies on the ones below it, so the height only depends on which layers are at a place.
    // The stacks go through each other instead of side by side, because solids that only touch join badly.
    std::vector<Stack> stacks{{surface.value, 0.0, kernel::KernelAdapter::ComputeSurfaceArea(surface.value).value, {}}};
    std::vector<double> added(tools.value.size(), 0.0);
    for (const auto& ply : f.layup->plies) {
        (ply.boundary < 0 ? stacks.front().height : added[static_cast<std::size_t>(ply.boundary)]) += ply.thickness;
    }
    for (std::size_t i = 0; i < tools.value.size(); ++i) {
        if (added[i] <= 0.0) {
            continue; // No layer uses it any more.
        }
        std::vector<Stack> higher;
        for (const auto& stack : stacks) {
            const auto divided = kernel::DivideSurface(stack.surface, tools.value[i]);
            if (!divided) {
                return Fail(divided.error);
            }
            if (!divided.value.inside.IsNull()) {
                Stack next{divided.value.inside, stack.height + added[i],
                           kernel::KernelAdapter::ComputeSurfaceArea(divided.value.inside).value, stack.outlines};
                next.outlines.insert(i);
                higher.push_back(std::move(next));
            }
        }
        if (higher.empty()) {
            return Fail("The boundary of a layer does not meet the faces");
        }
        stacks.insert(stacks.end(), std::make_move_iterator(higher.begin()), std::make_move_iterator(higher.end()));
        // One with more layers on the same area hides the other. Otherwise outlines in each other double the number.
        std::vector<Stack> seen;
        for (const auto& stack : stacks) {
            if (std::none_of(stacks.begin(), stacks.end(), [&](const Stack& other) { return other.Hides(stack); })) {
                seen.push_back(stack);
            }
        }
        stacks = std::move(seen);
        if (stacks.size() > kMostStacks) {
            return Fail("The outlines of the layers cross each other too often");
        }
    }
    const double side = GetInt(f, param::kFlipped, 0) != 0 ? -1.0 : 1.0;
    std::vector<Shape> pieces;
    for (const auto& stack : stacks) {
        if (stack.height <= 0.0) {
            continue;
        }
        for (const auto& group : kernel::ConnectedFaces(stack.surface)) {
            const auto piece = kernel::ThickenFaces(stack.surface, group, side * stack.height, false);
            if (!piece) {
                return Fail(piece.error);
            }
            pieces.push_back(piece.value);
        }
    }
    const auto made = kernel::UniteSolids(pieces);
    if (!made) {
        return Fail(made.error);
    }
    return SolidCount(made.value) == 1 ? Done(made) : Fail("The layers do not hang together. Add one that covers all of the faces");
}

kernel::Result<std::vector<PlyPiece>> PlyPiecesOf(const ICommandSession& session, const FeatureNode& f) {
    using Out = kernel::Result<std::vector<PlyPiece>>;
    if (const auto problem = ProblemOf(f); !problem.empty()) {
        return Out::Failure(problem);
    }
    const auto body = session.GetBodyShape(f.targetBodyId);
    if (!body) {
        return Out::Failure(body.error);
    }
    std::vector<int> faces;
    for (const auto& id : f.targetFaceIds) {
        const auto index = session.ResolveFaceIndex(f.targetBodyId, id);
        if (!index) {
            return Out::Failure("A face under the layers is not there any more");
        }
        faces.push_back(*index);
    }
    const auto surface = kernel::OffsetFaces(body.value, faces, 0.0);
    if (!surface) {
        return Out::Failure(surface.error);
    }
    std::vector<std::optional<FeatureNode>> found;
    for (const auto& id : f.referenceFeatureIds) {
        found.push_back(session.GetFeature(id));
    }
    std::vector<const FeatureNode*> sketches;
    for (const auto& sketch : found) {
        sketches.push_back(sketch && IsActive(*sketch) ? &*sketch : nullptr);
    }
    const auto tools = Boundaries(f, sketches, surface.value);
    if (!tools) {
        return Out::Failure(tools.error);
    }
    const auto axis = static_cast<StandardAxis>(GetInt(f, param::kAxis, 0));
    const Vec3 zero{axis == StandardAxis::X ? 1.0 : 0.0, axis == StandardAxis::Y ? 1.0 : 0.0, axis == StandardAxis::Z ? 1.0 : 0.0};
    std::vector<PlyPiece> pieces;
    for (const auto& ply : f.layup->plies) {
        PlyPiece piece;
        piece.number = static_cast<int>(pieces.size()) + 1;
        piece.ply = ply;
        const auto same = std::find_if(pieces.begin(), pieces.end(), [&](const auto& other) {
            return other.ply.boundary == ply.boundary && std::abs(FiberAngle(other.ply.angle) - FiberAngle(ply.angle)) < kSameAngle;
        });
        if (same != pieces.end()) { // The layers are thin, so the same outline and angle give the same pattern.
            piece.area = same->area;
            piece.patterns = same->patterns;
            piece.problem = same->problem;
            pieces.push_back(std::move(piece));
            continue;
        }
        Shape region = surface.value;
        if (ply.boundary >= 0) {
            const auto divided = kernel::DivideSurface(region, tools.value[static_cast<std::size_t>(ply.boundary)]);
            if (!divided || divided.value.inside.IsNull()) {
                return Out::Failure(LayerText(pieces.size()) + ": " + (divided ? "its boundary does not meet the faces" : divided.error));
            }
            region = divided.value.inside;
        }
        const auto area = kernel::KernelAdapter::ComputeSurfaceArea(region);
        piece.area = area ? area.value : 0.0;
        for (const auto& group : kernel::ConnectedFaces(region)) {
            auto pattern = kernel::FlattenPly(region, group, zero, ply.angle);
            if (!pattern) {
                piece.patterns.clear();
                piece.problem = pattern.error;
                break;
            }
            piece.patterns.push_back(std::move(pattern.value));
        }
        pieces.push_back(std::move(piece));
    }
    return Out::Success(std::move(pieces));
}

std::string PlyListCsv(const std::vector<PlyPiece>& pieces, const std::function<double(const std::string&)>& densityOf) {
    const auto quoted = [](const std::string& text) {
        // A spreadsheet would run a text that begins like a formula.
        std::string out = !text.empty() && std::string_view("=+-@\t\r").find(text.front()) != std::string_view::npos ? "\"'" : "\"";
        for (const char c : text) {
            out += c == '"' ? "\"\"" : std::string(1, c);
        }
        return out + '"';
    };
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << "Layer,Material,Thickness (mm),Angle (deg),Area (mm2),Mass (g),Pieces,Largest stretch (%)\n";
    for (const auto& piece : pieces) {
        double stretch = 0.0;
        for (const auto& pattern : piece.patterns) {
            stretch = std::max(stretch, pattern.flat.largestStretch);
        }
        const double grams = piece.area * piece.ply.thickness * densityOf(piece.ply.material) * 1.0e-6;
        out << piece.number << ',' << quoted(piece.ply.material) << ',' << std::setprecision(3) << piece.ply.thickness << ','
            << std::setprecision(1) << FiberAngle(piece.ply.angle) << ',' << piece.area << ',' << std::setprecision(2) << grams << ','
            << piece.patterns.size() << ',' << std::setprecision(1) << 100.0 * stretch << '\n';
    }
    return out.str();
}

} // namespace spark3d::document
