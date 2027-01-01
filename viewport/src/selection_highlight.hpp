#pragma once

#include "actor_cut.hpp"
#include "scene_state.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <vtkSmartPointer.h>

#include <vector>

class vtkActor;
class vtkPolyData;
class vtkPolyDataMapper;

namespace spark3d::viewport {

/// Draws what is selected, and what lies under the pointer.
class SelectionHighlight {
public:
    /// `scene` must outlive it.
    explicit SelectionHighlight(const SceneState& scene);

    void ShowSelected(const std::vector<SelectionInfo>& items) const { Show(selected_, items, 1.0); }
    void ShowHover(const std::vector<SelectionInfo>& items) const { Show(hover_, items, 0.55); }
    void SetCut(const Cut& cut) const;

private:
    struct Picture {
        vtkSmartPointer<vtkActor> actor;
        vtkSmartPointer<vtkPolyDataMapper> mapper;
    };

    void Build(Picture& to) const;
    void Show(const Picture& on, const std::vector<SelectionInfo>& shownItems, double strength) const;
    /// The picture of a selected corner or sketch, which have no shape of OCCT. Null when it is not drawn.
    [[nodiscard]] vtkSmartPointer<vtkPolyData> OwnPicture(const SelectionInfo& item) const;

    const SceneState& scene_;
    Picture selected_;
    Picture hover_;
};

} // namespace spark3d::viewport
