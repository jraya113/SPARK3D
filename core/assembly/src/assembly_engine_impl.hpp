#pragma once

#include "spark3d/assembly/assembly_engine.hpp"

#include <Standard_Failure.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TDataStd_Name.hxx>
#include <TDF_Label.hxx>
#include <TDocStd_Document.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Shape.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Trsf.hxx>

#include <cstddef>
#include <cstring>
#include <map>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

// Private to core/assembly: what the engine keeps, and places of parts.
namespace spark3d::assembly {

inline constexpr double kPi = std::numbers::pi;
inline constexpr double kDegToRad = kPi / 180.0;

gp_Trsf ToGpTrsf(const Transform3D& tf);

inline constexpr double kLinearTol = 1.0e-5;  // mm

struct AssemblyEngine::Impl {
    opencascade::handle<XCAFApp_Application> app;
    opencascade::handle<TDocStd_Document> xcafDoc;
    opencascade::handle<XCAFDoc_ShapeTool> shapeTool;
    TDF_Label rootAsmLabel;

    std::map<std::string, PrototypePart> prototypes;
    std::map<std::string, TDF_Label> prototypeLabels;
    std::map<std::string, TopoDS_Shape> prototypeShapes;

    std::map<std::string, ComponentInstance> instances;
    std::map<std::string, TDF_Label> instanceLabels;

    std::vector<AssemblyConstraint> constraints;

    Impl() {
        app = XCAFApp_Application::GetApplication();
        app->NewDocument("MDTV-XCAF", xcafDoc);
        shapeTool = XCAFDoc_DocumentTool::ShapeTool(xcafDoc->Main());
        rootAsmLabel = shapeTool->NewShape();
        TDataStd_Name::Set(rootAsmLabel, TCollection_ExtendedString("SPARK3D_Assembly"));
    }

    // The application keeps the document alive until it is closed.
    ~Impl() {
        shapeTool.Nullify();
        try {
            app->Close(xcafDoc);
        } catch (const Standard_Failure&) {
            // Nothing useful can be done here, and a destructor must not throw.
        }
    }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    /// Number of constraints between each part and the nearest grounded part.
    std::map<std::string, int> DistanceFromGround() const {
        std::map<std::string, int> distance;
        std::vector<std::string> queue;
        for (const auto& [id, inst] : instances) {
            if (inst.grounded) {
                distance[id] = 0;
                queue.push_back(id);
            }
        }
        for (std::size_t i = 0; i < queue.size(); ++i) {
            const std::string current = queue[i];
            for (const auto& c : constraints) {
                for (const auto& [from, to] : {std::pair{c.instanceA, c.instanceB},
                                               std::pair{c.instanceB, c.instanceA}}) {
                    if (from == current && instances.contains(to) && !distance.contains(to)) {
                        distance[to] = distance[current] + 1;
                        queue.push_back(to);
                    }
                }
            }
        }
        return distance;
    }

    TopoDS_Shape MaterializeInstance(const ComponentInstance& inst) const {
        const auto it = prototypeShapes.find(inst.partNumber);
        if (it == prototypeShapes.end() || it->second.IsNull()) {
            return TopoDS_Shape();
        }
        const gp_Trsf trsf = ToGpTrsf(inst.transform);
        return it->second.Moved(TopLoc_Location(trsf));
    }
};

} // namespace spark3d::assembly
