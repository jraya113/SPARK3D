#pragma once

#include "face_actor.hpp"

#include <vtkSmartPointer.h>

#include <cstddef>
#include <memory>
#include <vector>

class vtkRenderer;

namespace spark3d::viewport {

/// Draws the faces or the edges of many bodies in a few steps. The graphics card is quick with triangles
/// and slow with the change from one body to the next, so an assembly of 1,000 parts would turn in jerks.
///
/// Bodies that look the same go into one mesh. Their own actors stay as they are for picking, framing and
/// everything else that asks them, and only leave the drawing to the group. A body that keeps changing,
/// such as a part that is being dragged, draws itself until it rests.
class BodyGroups {
public:
    /// Below this number of actors they draw themselves.
    static constexpr std::size_t kFewest = 128;

    explicit BodyGroups(vtkRenderer* renderer);
    ~BodyGroups();
    BodyGroups(const BodyGroups&) = delete;
    BodyGroups& operator=(const BodyGroups&) = delete;

    /// All actors that may be drawn together.
    void Set(const std::vector<vtkSmartPointer<FaceActor>>& actors);
    /// Follows what changed on the actors. Called before each picture.
    void BeforeRender();

    /// How many meshes stand in for how many actors.
    [[nodiscard]] std::size_t GroupCount() const noexcept;
    [[nodiscard]] std::size_t GroupedActors() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::viewport
