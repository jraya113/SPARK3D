#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <QCheckBox>
#include <QSpinBox>
#include <QString>

#include <atomic>
#include <cstddef>
#include <functional>

class QWidget;

namespace spark3d::ui::desktop {

class ParameterDialog;

/// A sentence that goes after another one, or nothing.
[[nodiscard]] QString DescribeGaps(const kernel::ClosedGaps& gaps, document::LengthUnit unit);

/// The inputs that make a mesh simpler. Both are null when the mesh is too small for that.
struct SimplifyInputs {
    QCheckBox* on = nullptr;
    QSpinBox* triangles = nullptr;

    /// The number of triangles to simplify to, or 0 to keep them all.
    [[nodiscard]] std::size_t Target() const {
        return on && on->isChecked() ? static_cast<std::size_t>(triangles->value()) : 0;
    }
};

/// Commands on a solid stay quick up to about this many faces.
inline constexpr int kUsualTriangles = 5000;

[[nodiscard]] SimplifyInputs AddSimplify(ParameterDialog& dlg, std::size_t triangles, bool on);

/// Says that a solid with this many faces is not possible. Empty when it is.
[[nodiscard]] QString DescribeTooManyFaces(std::size_t faces);

[[nodiscard]] QString DescribeSimplified(std::size_t before, std::size_t after);

/// Runs what turns meshes into solids. With many triangles that can take a minute, so a window shows that it
/// goes on. Returns false when the user canceled.
[[nodiscard]] bool BuildSolids(QWidget* parent, const QString& title, std::size_t triangles, const std::function<void(const std::atomic<bool>&)>& build);

} // namespace spark3d::ui::desktop
