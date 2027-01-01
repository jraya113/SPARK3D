#include "section_planes.hpp"

#include <vtkPlane.h>

#include <algorithm>
#include <cstddef>

namespace spark3d::viewport {

void SectionPlanes::Set(const std::optional<SectionView>& view) {
    view_ = view;
    first_ = view ? std::optional(view->first) : std::nullopt;
    const auto place = [](vtkPlane* to, const kernel::Plane3& from) {
        to->SetOrigin(from.origin.x, from.origin.y, from.origin.z);
        to->SetNormal(-from.normal.x, -from.normal.y, -from.normal.z);
    };
    if (view) {
        place(planes_[0], view->first);
    }
    if (view && view->HasTwoPlanes()) {
        place(planes_[1], *view->second);
    }
}

Cut SectionPlanes::AsCut() const {
    Cut cut;
    if (view_) {
        cut.planes.push_back(planes_[0]);
        if (view_->HasTwoPlanes()) {
            cut.planes.push_back(planes_[1]);
        }
        cut.either = view_->kind == SectionView::Kind::ThreeQuarter;
    }
    return cut;
}

double SectionPlanes::SideOf(double x, double y, double z) const {
    if (!view_) {
        return 1.0;
    }
    const double first = planes_[0]->EvaluateFunction(x, y, z);
    if (!view_->HasTwoPlanes()) {
        return first;
    }
    const double second = planes_[1]->EvaluateFunction(x, y, z);
    return view_->kind == SectionView::Kind::ThreeQuarter ? std::max(first, second) : std::min(first, second);
}

bool SectionPlanes::IsCutAway(const std::array<double, 3>& point) const {
    return SideOf(point[0], point[1], point[2]) < -1.0e-9;
}

std::vector<std::pair<double, double>> SectionPlanes::KeptParts(const gp_Pnt& start, const gp_Pnt& end) const {
    const double length = start.Distance(end);
    std::vector<double> ends{0.0};
    for (std::size_t i = 0; view_ && i < (view_->HasTwoPlanes() ? 2U : 1U); ++i) {
        const double a = planes_[i]->EvaluateFunction(start.X(), start.Y(), start.Z());
        const double b = planes_[i]->EvaluateFunction(end.X(), end.Y(), end.Z());
        if ((a < 0.0) != (b < 0.0)) {
            ends.push_back(length * a / (a - b));
        }
    }
    ends.push_back(length);
    std::sort(ends.begin(), ends.end());
    std::vector<std::pair<double, double>> parts;
    for (std::size_t i = 0; i + 1 < ends.size(); ++i) {
        const double t = 0.5 * (ends[i] + ends[i + 1]) / length;
        if (SideOf(start.X() + t * (end.X() - start.X()), start.Y() + t * (end.Y() - start.Y()),
                   start.Z() + t * (end.Z() - start.Z())) < 0.0) {
            continue;
        }
        if (!parts.empty() && parts.back().second == ends[i]) {
            parts.back().second = ends[i + 1];
        } else {
            parts.emplace_back(ends[i], ends[i + 1]);
        }
    }
    return parts;
}

void SectionPlanes::CutOut(select::View& view) const {
    if (view_) {
        view.cutCount = view_->HasTwoPlanes() ? 2 : 1;
        view.either = view_->HasTwoPlanes() && view_->kind == SectionView::Kind::ThreeQuarter;
        for (std::size_t i = 0; i < planes_.size(); ++i) {
            planes_[i]->GetOrigin(view.cuts[i].origin.data());
            planes_[i]->GetNormal(view.cuts[i].normal.data());
        }
    }
}

} // namespace spark3d::viewport
