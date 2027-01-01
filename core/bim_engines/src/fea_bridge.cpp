#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim_engines/bim_engines.hpp"
#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/simulation/run_study.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace spark3d::bim_engines {

namespace {

using bim::IfcElementType;
using kernel::FaceInfo;
using kernel::KernelAdapter;

constexpr double kMillimeters = 1000.0; // In a meter
using Answer = bim::Result<bim::FeaSolveSummary>;

/// Beams, columns, slabs, footings and structural walls
bool Carries(const bim::IfcElement& element) {
    return element.discipline == bim::IfcDiscipline::Structure && element.type != IfcElementType::Space && element.bounds.Volume() > 0.0;
}

simulation::Material MaterialFor(bool steel) {
    simulation::Material out;
    out.name = steel ? "Structural steel" : "Concrete C30/37";
    out.youngMPa = steel ? 210000.0 : 33000.0;
    out.poisson = steel ? 0.3 : 0.2;
    out.densityKgM3 = steel ? 7850.0 : 2500.0;
    out.yieldMPa = steel ? 235.0 : 0.0;
    return out;
}

/// The bodies as one, in mm
kernel::Result<kernel::Shape> Frame(const std::vector<bim::IfcElement>& elements) {
    kernel::Result<kernel::Shape> frame;
    for (const auto& element : elements) {
        const auto& box = element.bounds;
        const auto body = KernelAdapter::MakeBox(box.SizeX() * kMillimeters, box.SizeY() * kMillimeters, box.SizeZ() * kMillimeters,
                                                 {box.min.x * kMillimeters, box.min.y * kMillimeters, box.min.z * kMillimeters});
        frame = !frame.ok || !body.ok ? body : KernelAdapter::Boolean(frame.value, body.value, kernel::BooleanOp::Fuse);
        if (!frame.ok) {
            return frame;
        }
    }
    return frame;
}

class FeaBridge final : public bim::IFeaSolverBridge {
public:
    Answer RunStatic3DAnalysis(const bim::IfcDocument& document, double lateralLoadKn, double gravityLoadKpa) override {
        std::vector<bim::IfcElement> elements;
        for (const auto& element : document.Elements()) {
            if (Carries(element)) {
                if (!bim::IsPlainBox(element)) {
                    return Answer::Failure("\"" + element.name + "\" is no straight box. The stress analysis can't calculate such parts yet.");
                }
                elements.push_back(element);
            }
        }
        if (elements.empty()) {
            return Answer::Failure("The building has no structural parts.");
        }
        if (!simulation::SolverIsInstalled()) {
            return Answer::Failure("CalculiX, which solves the stress analysis, is not installed.");
        }
        const auto frame = Frame(elements);
        if (!frame) {
            return Answer::Failure(frame.error);
        }
        const bool steel = std::all_of(elements.begin(), elements.end(),
                                       [](const auto& e) { return e.materialName.find("Steel") != std::string::npos; });
        auto request = Request(frame.value, elements, MaterialFor(steel), lateralLoadKn, gravityLoadKpa);
        if (!request) {
            return Answer::Failure(request.error);
        }
        const auto result = simulation::RunStudy(request.value);
        if (!result) {
            return Answer::Failure(result.error);
        }
        return Summary(result.value, elements.size());
    }

private:
    static bim::Result<simulation::RunRequest> Request(const kernel::Shape& frame, const std::vector<bim::IfcElement>& elements,
                                                       const simulation::Material& material, double lateralKn, double gravityKpa) {
        using Made = bim::Result<simulation::RunRequest>;
        const auto faces = KernelAdapter::EnumerateFaces(frame);
        const auto choose = [&faces](const std::function<bool(const FaceInfo&)>& fits) {
            std::vector<std::string> out;
            for (const auto& face : faces) {
                if (fits(face)) {
                    out.push_back(std::to_string(face.index));
                }
            }
            return out;
        };
        double ground = std::numeric_limits<double>::max();
        for (const auto& face : faces) {
            ground = std::min(ground, face.bounds.min.z);
        }

        simulation::RunRequest request;
        request.shape = frame;
        for (const auto& face : faces) {
            request.faceIndices[std::to_string(face.index)] = face.index;
        }
        auto& study = request.study;
        study.id = 1;
        study.name = "Building";
        study.bodyId = "building";
        study.material = material;
        simulation::Support support;
        support.id = 1;
        support.name = "Ground";
        support.faceIds = choose([ground](const FaceInfo& f) { return f.normal.z < -0.99 && std::abs(f.centroid.z - ground) < 1.0; });
        study.supports.push_back(support);

        simulation::Load weight;
        weight.id = 2;
        weight.name = "Own weight";
        weight.kind = simulation::LoadKind::Gravity;
        weight.magnitude = constants::kRoundedGravity;
        weight.along = simulation::LoadDirection::Vector;
        study.loads.push_back(weight);
        if (gravityKpa > 0.0) {
            simulation::Load floor;
            floor.id = 3;
            floor.name = "Load on the floors";
            floor.kind = simulation::LoadKind::Pressure;
            floor.magnitude = gravityKpa / 1000.0;
            floor.faceIds = TopsOf(choose, elements);
            if (floor.faceIds.empty()) {
                return Made::Failure("There is no slab or beam to put the load on.");
            }
            study.loads.push_back(floor);
        }
        if (lateralKn > 0.0) {
            simulation::Load side;
            side.id = 4;
            side.name = "Load from the side";
            side.magnitude = lateralKn * 1000.0;
            side.along = simulation::LoadDirection::Vector;
            side.direction = {1.0, 0.0, 0.0};
            side.faceIds = choose([](const FaceInfo& f) { return f.normal.x < -0.99; });
            study.loads.push_back(side);
        }
        return Made::Success(std::move(request));
    }

    /// The tops of the slabs, or of the beams when there are no slabs
    static std::vector<std::string> TopsOf(const std::function<std::vector<std::string>(const std::function<bool(const FaceInfo&)>&)>& choose,
                                           const std::vector<bim::IfcElement>& elements) {
        for (const auto type : {IfcElementType::Slab, IfcElementType::Beam}) {
            auto faces = choose([&](const FaceInfo& f) {
                return f.normal.z > 0.99 && std::any_of(elements.begin(), elements.end(), [&](const bim::IfcElement& e) {
                           return e.type == type && std::abs(f.centroid.z - e.bounds.max.z * kMillimeters) < 1.0;
                       });
            });
            if (!faces.empty()) {
                return faces;
            }
        }
        return {};
    }

    static Answer Summary(const simulation::StudyResult& result, std::size_t parts) {
        if (result.steps.empty()) {
            return Answer::Failure("The solver gave no result.");
        }
        const auto highest = [&result](simulation::Quantity quantity) {
            return simulation::RangeOf(simulation::ValuesOf(result, 0, quantity)).high.value;
        };
        bim::FeaSolveSummary out;
        out.converged = true;
        out.nodeCount = result.mesh.nodes.size();
        out.elementCount = result.mesh.elements.size();
        out.maxDisplacementMm = highest(simulation::Quantity::Displacement);
        out.maxVonMisesMpa = highest(simulation::Quantity::VonMises);
        out.reportText = std::to_string(parts) + " structural parts, calculated as one solid piece of " + result.study.material.name +
                         ", without joints and reinforcement. Highest stress " + simulation::NumberText(out.maxVonMisesMpa) +
                         " MPa, largest movement " + simulation::NumberText(out.maxDisplacementMm) +
                         " mm. This is a first estimate and no proof for a building permit.";
        for (const auto& warning : result.warnings) {
            out.reportText += "\n" + warning;
        }
        return Answer::Success(std::move(out));
    }
};

} // namespace

std::unique_ptr<bim::IFeaSolverBridge> MakeFeaBridge() {
    return std::make_unique<FeaBridge>();
}

} // namespace spark3d::bim_engines
