// What the 3D view shows of a result, as the legend wants it, and how the view gets to a face.
#include "result_legend.hpp"
#include "result_probes.hpp"
#include "simulation.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/simulation/body_cut.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QComboBox>
#include <QToolButton>

#include <algorithm>

namespace spark3d::ui::desktop {

using kernel::Vec3;
using simulation::Quantity;
using simulation::StudyKind;

ResultLegend& Simulation::Legend() {
    if (!legend_) {
        legend_ = new ResultLegend(workspace_.viewportHost_, [this]() { UpdateView(); }, [this](int index) {
            quantity_->setCurrentIndex(index);
            emit quantity_->activated(index);
        });
    }
    return *legend_;
}

viewport::ResultSurface Simulation::ShownSurface(const Solved& solved, std::size_t step, Quantity quantity, double scale) {
    const auto& result = solved.result;
    auto surface = Surface(solved, step, quantity, scale);
    auto& legend = Legend();
    const bool plain = result.flow || result.cooling; // They have views and a cut of their own.
    legend.setVisible(!plain && showLegend_->isChecked());
    if (plain) {
        return surface;
    }
    const bool modes = result.study.kind == StudyKind::Vibration || result.study.kind == StudyKind::Buckling;
    const auto values = simulation::ValuesOf(result, step, quantity);
    legend.SetQuantities(*quantity_);
    legend.SetCanCut(!result.mesh.elements.empty());
    kernel::BoundingBox box{{1.0e300, 1.0e300, 1.0e300}, {-1.0e300, -1.0e300, -1.0e300}};
    for (const auto& p : result.mesh.nodes) {
        box.min = {std::min(box.min.x, p.x), std::min(box.min.y, p.y), std::min(box.min.z, p.z)};
        box.max = {std::max(box.max.x, p.x), std::max(box.max.y, p.y), std::max(box.max.z, p.z)};
    }
    if (const auto plane = legend.Cut(box)) {
        const std::string part = part_->currentIndex() > 0 ? part_->currentData().toString().toStdString() : std::string();
        const auto cut = simulation::CutBodies(result, part, *plane);
        auto places = cut.Places(result.mesh.nodes);
        if (const auto& moved = result.steps[step].displacement; !moved.empty()) {
            const auto way = cut.Places(moved);
            for (std::size_t i = 0; i < places.size(); ++i) {
                places[i] = {places[i].x + scale * way[i].x, places[i].y + scale * way[i].y, places[i].z + scale * way[i].z};
            }
        }
        auto inside = cut.Values(values);
        if (const double most = modes ? simulation::RangeOf(values).high.value : 1.0; modes && most > 0.0) {
            std::ranges::for_each(inside, [most](double& v) { v /= most; }); // As on the whole body
        }
        surface.points = std::move(places);
        surface.values = std::move(inside);
        surface.triangles = cut.outside;
        surface.flatTriangles = cut.inside;
        surface.markers.clear(); // The marked places may be on the side that is gone.
    }
    legend.Apply(surface, quantity);
    if (!modes) {
        probes_->AddTo(surface, values, step, scale, QString::fromUtf8(simulation::UnitOf(quantity)));
    }
    return surface;
}

std::optional<std::array<QString, 8>> Simulation::FaceMenu() const {
    if (!open_) {
        return std::nullopt;
    }
    const auto* study = editor_.Get().Active();
    const auto kind = study ? study->kind : StudyKind::Stress;
    // Clockwise from the top. A place stays empty when the study has no use for its command.
    std::array<QString, 8> menu;
    const auto put = [&menu](std::size_t place, bool works, const char* command) {
        if (works) {
            menu[place] = QString::fromLatin1(command);
        }
    };
    using simulation::Accepts;
    using simulation::LoadKind;
    using simulation::SupportKind;
    put(0, Accepts(kind, LoadKind::Force), "forceLoadButton");
    put(1, Accepts(kind, LoadKind::Pressure), "pressureLoadButton");
    put(2, Accepts(kind, SupportKind::Fixed), "fixedSupportButton");
    put(3, Accepts(kind, SupportKind::Frictionless), "frictionlessSupportButton");
    put(4, kind != StudyKind::Flow && kind != StudyKind::Cooling, "localSizeButton");
    put(5, Accepts(kind, LoadKind::Temperature), "temperatureLoadButton");
    put(6, Accepts(kind, LoadKind::Moment), "momentLoadButton");
    put(7, Accepts(kind, LoadKind::Convection), "convectionLoadButton");
    return menu;
}

void Simulation::ZoomToItem(int studyId, int itemId) {
    const auto* study = Find(studyId);
    if (!study || !workspace_.viewport_) {
        return;
    }
    std::vector<std::string> faces;
    const auto look = [&](const auto& items) {
        const auto it = std::ranges::find_if(items, [itemId](const auto& item) { return item.id == itemId; });
        if (it != items.end()) {
            faces = it->faceIds;
        }
    };
    look(study->supports);
    look(study->loads);
    look(study->localSizes);
    std::vector<Vec3> corners;
    for (const auto& key : faces) {
        const auto shape = ShapeOfPart(*study, simulation::BodyAndFace(*study, key).bodyId);
        const auto index = FaceIndex(*study, key);
        if (!shape || !index) {
            continue;
        }
        for (const auto& face : kernel::KernelAdapter::EnumerateFaces(shape.value)) {
            if (face.index != *index) {
                continue;
            }
            for (int i = 0; i < 8; ++i) {
                corners.push_back({(i & 1) != 0 ? face.bounds.max.x : face.bounds.min.x, (i & 2) != 0 ? face.bounds.max.y : face.bounds.min.y,
                                   (i & 4) != 0 ? face.bounds.max.z : face.bounds.min.z});
            }
        }
    }
    if (corners.empty()) {
        workspace_.Refuse(tr("The face no longer exists."));
        return;
    }
    auto* view = workspace_.viewport_;
    const double aspect = static_cast<double>(std::max(1, view->width())) / std::max(1, view->height());
    view->TurnTo(viewport::FittingCamera(view->CaptureCameraState(), corners, aspect, 0.5), true);
}

} // namespace spark3d::ui::desktop
