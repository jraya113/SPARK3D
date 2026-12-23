#include "spark3d/assembly/line_through.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepClass3d_SolidClassifier.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

namespace spark3d::assembly {

kernel::Result<std::vector<std::vector<Span>>> MaterialAlong(const kernel::Shape& shape, const std::vector<kernel::Vec3>& starts,
                                                             const kernel::Vec3& along, double length) {
    using Out = kernel::Result<std::vector<std::vector<Span>>>;
    constexpr double kTolerance = 1.0e-6;
    constexpr double kThin = 1.0e-4; // A line that grazes a face
    if (shape.IsNull() || kernel::IsMesh(shape)) {
        return Out::Failure("The body is not a solid");
    }
    try {
        const auto& whole = kernel::OcctShape(shape);
        std::vector<std::vector<Span>> out(starts.size());
        bool found = false;
        // Each solid by itself, because the classifier takes only one.
        for (TopExp_Explorer solid(whole, TopAbs_SOLID); solid.More(); solid.Next()) {
            found = true;
            IntCurvesFace_ShapeIntersector faces;
            faces.Load(solid.Current(), kTolerance);
            BRepClass3d_SolidClassifier inside(solid.Current());
            for (std::size_t i = 0; i < starts.size(); ++i) {
                const gp_Lin line(gp_Pnt(starts[i].x, starts[i].y, starts[i].z), gp_Dir(along.x, along.y, along.z));
                faces.Perform(line, 0.0, length);
                std::vector<double> cuts{0.0, length};
                for (int hit = 1; faces.IsDone() && hit <= faces.NbPnt(); ++hit) {
                    cuts.push_back(faces.WParameter(hit));
                }
                std::sort(cuts.begin(), cuts.end());
                for (std::size_t c = 1; c < cuts.size(); ++c) {
                    if (cuts[c] - cuts[c - 1] < kThin) {
                        continue;
                    }
                    const double middle = 0.5 * (cuts[c] + cuts[c - 1]);
                    inside.Perform(gp_Pnt(line.Location().XYZ() + middle * line.Direction().XYZ()), kTolerance);
                    if (inside.State() == TopAbs_IN) {
                        out[i].push_back({cuts[c - 1], cuts[c]});
                    }
                }
            }
        }
        if (!found) {
            return Out::Failure("The body is not a solid");
        }
        for (auto& spans : out) {
            std::sort(spans.begin(), spans.end(), [](const Span& a, const Span& b) { return a.from < b.from; });
            std::vector<Span> joined;
            for (const auto& span : spans) {
                if (!joined.empty() && span.from < joined.back().to + kThin) {
                    joined.back().to = std::max(joined.back().to, span.to);
                } else {
                    joined.push_back(span);
                }
            }
            spans = std::move(joined);
        }
        return Out::Success(std::move(out));
    } catch (const Standard_Failure& failure) {
        return Out::Failure(std::string("The body could not be measured: ") + (failure.what() ? failure.what() : "geometry kernel error"));
    }
}

} // namespace spark3d::assembly
