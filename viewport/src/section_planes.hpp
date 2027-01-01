#pragma once

#include "actor_cut.hpp"
#include "screen_select.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <gp_Pnt.hxx>
#include <vtkPlane.h>
#include <vtkSmartPointer.h>

#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::viewport {

/// Where the view is cut open, and what stays there.
class SectionPlanes {
public:
    void Set(const std::optional<SectionView>& view);

    [[nodiscard]] bool IsOn() const noexcept { return view_.has_value(); }
    [[nodiscard]] const std::optional<SectionView>& View() const noexcept { return view_; }
    [[nodiscard]] const std::optional<kernel::Plane3>& First() const noexcept { return first_; }

    [[nodiscard]] Cut AsCut() const;
    /// Above zero for what stays, below zero for what is cut away.
    [[nodiscard]] double SideOf(double x, double y, double z) const;
    [[nodiscard]] bool IsCutAway(const std::array<double, 3>& point) const;
    /// The parts of a line that are not cut away, as distances from its start, from near to far.
    [[nodiscard]] std::vector<std::pair<double, double>> KeptParts(const gp_Pnt& start, const gp_Pnt& end) const;
    /// Lets `view` leave out what is cut away.
    void CutOut(select::View& view) const;

private:
    std::optional<SectionView> view_;
    std::optional<kernel::Plane3> first_;
    // Their normals point to what stays.
    std::array<vtkSmartPointer<vtkPlane>, 2> planes_{vtkSmartPointer<vtkPlane>::New(), vtkSmartPointer<vtkPlane>::New()};
};

} // namespace spark3d::viewport
