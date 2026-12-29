#include "spark3d/kernel/face_travel.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRep_Tool.hxx>
#include <GeomAPI_IntCS.hxx>
#include <Geom_Line.hxx>
#include <Geom_Surface.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <cmath>
#include <tuple>
#include <utility>

namespace spark3d::kernel {

std::vector<std::optional<double>> DistancesToSurface(const Shape& body, int face, std::span<const SurfacePlace> places) {
    std::vector<std::optional<double>> out(places.size());
    const auto sub = KernelAdapter::GetFaceSubShape(body, face);
    if (!sub) {
        return out;
    }
    try {
        const opencascade::handle<Geom_Surface> surface = BRep_Tool::Surface(TopoDS::Face(OcctShape(sub.value)));
        for (std::size_t i = 0; !surface.IsNull() && i < places.size(); ++i) {
            const auto& [at, way] = places[i];
            const opencascade::handle<Geom_Line> line = new Geom_Line(gp_Pnt(at.x, at.y, at.z), gp_Dir(way.x, way.y, way.z));
            const GeomAPI_IntCS meets(line, surface);
            for (int k = 1; meets.IsDone() && k <= meets.NbPoints(); ++k) {
                double u = 0.0;
                double v = 0.0;
                double along = 0.0;
                meets.Parameters(k, u, v, along);
                if (!out[i] || std::abs(along) < std::abs(*out[i])) {
                    out[i] = along;
                }
            }
        }
    } catch (const Standard_Failure&) {
        out.assign(places.size(), std::nullopt);
    }
    return out;
}

Result<ShapeChange> ChangeBetween(const Shape& before, const Shape& after) {
    using Out = Result<ShapeChange>;
    ShapeChange out;
    for (const auto& [from, without, part] : {std::tuple{&after, &before, &out.added}, std::tuple{&before, &after, &out.removed}}) {
        const auto rest = KernelAdapter::Boolean(*from, *without, BooleanOp::Cut);
        const auto volume = rest ? KernelAdapter::ComputeVolume(rest.value) : Result<double>::Success(0.0);
        if (volume && volume.value > 1.0e-6) {
            *part = rest.value;
        }
    }
    if (!out.added && !out.removed) {
        return Out::Failure("The shapes are the same");
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::kernel
