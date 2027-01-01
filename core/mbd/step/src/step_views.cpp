#include "spark3d/mbd/step_views.hpp"

#include <array>
#include <cmath>

namespace spark3d::mbd {

namespace {

constexpr double kPi = 3.14159265358979323846;

double Apart(const kernel::Vec3& a, const kernel::Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

kernel::Vec3 From(const std::array<double, 3>& v) { return {v[0], v[1], v[2]}; }
std::array<double, 3> To(const kernel::Vec3& v) { return {v.x, v.y, v.z}; }

kernel::Plane3 PlaneAt(const kernel::Vec3& at, const kernel::Vec3& normal) {
    const auto& n = normal;
    // Square to the normal and level, or along X when the plane itself is level
    const double level = std::hypot(n.x, n.y);
    return {at, normal, level > 1.0e-6 ? kernel::Vec3{-n.y / level, n.x / level, 0.0} : kernel::Vec3{1.0, 0.0, 0.0}};
}

} // namespace

void AddViewsToFile(const document::Representations& representations, const std::map<int, std::size_t>& places, const std::vector<std::size_t>& always,
                    io::AssemblyDocument& file) {
    for (const auto& view : representations.views) {
        if (!view.camera) {
            continue; // Nothing says from where it is seen.
        }
        io::StepView out;
        out.name = view.name;
        out.eye = From(view.camera->position);
        out.target = From(view.camera->focalPoint);
        out.up = From(view.camera->viewUp);
        out.perspective = !view.camera->parallelProjection;
        out.height = out.perspective ? 2.0 * Apart(out.eye, out.target) * std::tan(0.5 * view.camera->viewAngle * kPi / 180.0) : 2.0 * view.camera->parallelScale;
        for (const auto& [id, place] : places) {
            if (!view.annotations || view.annotations->contains(id)) {
                out.annotations.push_back(place);
            }
        }
        out.annotations.insert(out.annotations.end(), always.begin(), always.end());
        if (view.section && view.section->kind == document::ViewSection::Kind::Half) {
            out.cut = io::StepView::Cut{view.section->first.origin, view.section->first.normal};
        }
        file.views.push_back(std::move(out));
    }
}

int TakeViewsFromFile(const io::AssemblyDocument& file, const std::vector<int>& ids, document::Representations& representations) {
    const int active = representations.activeView;
    int count = 0;
    for (const auto& from : file.views) {
        representations.activeView = 0; // A new view would begin with what the one before shows.
        const int id = document::AddView(representations, from.name.empty() ? "View " + std::to_string(count + 1) : from.name);
        auto& view = *representations.FindView(id);
        document::PresentationCamera camera;
        camera.position = To(from.eye);
        camera.focalPoint = To(from.target);
        camera.viewUp = To(from.up);
        camera.parallelProjection = !from.perspective;
        camera.parallelScale = 0.5 * from.height;
        if (from.perspective) {
            camera.viewAngle = 2.0 * std::atan2(0.5 * from.height, Apart(from.eye, from.target)) * 180.0 / kPi;
        }
        view.camera = camera;
        view.annotations.emplace();
        for (const auto place : from.annotations) {
            if (place < ids.size() && ids[place] > 0) {
                view.annotations->insert(ids[place]);
            }
        }
        if (from.cut) {
            document::ViewSection section;
            section.first = PlaneAt(from.cut->at, from.cut->away);
            view.section = section;
        }
        ++count;
    }
    representations.activeView = active;
    return count;
}

} // namespace spark3d::mbd
