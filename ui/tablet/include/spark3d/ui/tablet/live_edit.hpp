#pragma once

#include "spark3d/document/command_session.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace spark3d::ui::tablet {

enum class EditKind {
    None,
    Extrude,
    OffsetFace,
    MoveFace,
    Shell,
    Fillet,
    Chamfer,
    ExtrudeSketch,
    MoveBody,
    ScaleBody,
};

/// What an edit works on: faces or edges of a body, a sketch, or whole bodies.
struct EditTarget {
    std::string bodyId;
    std::vector<std::string> subIds;
    std::string sketchId;
    std::vector<std::string> bodyIds;
};

/// One of the values of an edit, and where the person can drag it.
struct EditHandle {
    enum class Unit { Length, Angle, Factor };

    kernel::Vec3 base{};
    kernel::Vec3 direction{0.0, 0.0, 1.0}; // Which way a larger value goes, or the axis of an angle
    Unit unit = Unit::Length;
    double perUnit = 1.0; // How far the arrow moves along `direction` for each unit of the value
};

/// A modeling command whose values the person is still changing. The document always holds the
/// result for the current values, as one undo step. At rest it is as it was before.
class LiveEdit {
public:
    explicit LiveEdit(document::ICommandSession& session);

    /// Prepares an edit with all values at rest, which does not change the document yet.
    /// Finishes the one before. Returns the reason when it cannot start.
    std::string Start(EditKind kind, const EditTarget& target);

    /// Shows the result for another value. When the document refuses it, the last value that
    /// worked stays, and the reason is returned.
    std::string SetValue(double value, std::size_t handle = 0);

    /// Keeps the result. True when the document changed.
    bool Finish();
    /// Takes the result back.
    void Cancel();

    [[nodiscard]] EditKind Kind() const noexcept { return kind_; }
    [[nodiscard]] bool Active() const noexcept { return kind_ != EditKind::None; }
    /// False while the document is as it was before the edit.
    [[nodiscard]] bool HasResult() const noexcept { return applied_; }
    [[nodiscard]] double Value(std::size_t handle = 0) const noexcept;
    [[nodiscard]] const EditTarget& Target() const noexcept { return target_; }
    /// Where the handles are while the values are at rest. Empty when no edit is active.
    [[nodiscard]] const std::vector<EditHandle>& Handles() const noexcept { return handles_; }
    /// False for sizes, such as a radius, that cannot be negative.
    [[nodiscard]] bool AllowsNegative() const noexcept;

private:
    [[nodiscard]] std::string PlaceHandles();
    /// Three arrows and three turns about `center`.
    void PlaceMoveHandles(const kernel::Vec3& center);
    document::CommandResult Apply();
    /// The steps that move and turn something as the values say. `move` and `turn` set the type
    /// and the target of each step.
    [[nodiscard]] std::vector<document::FeatureNode> MoveSteps(
        const document::FeatureNode& move, const document::FeatureNode& turn) const;
    /// Undoes the result, unless something else has changed the document since.
    void TakeBack();

    document::ICommandSession& session_;
    EditKind kind_ = EditKind::None;
    EditTarget target_;
    std::vector<EditHandle> handles_;
    std::vector<double> values_;
    std::vector<std::size_t> turns_; // The turned handles, in the order in which they were first turned
    bool applied_ = false;
    std::uint64_t appliedContent_ = 0;
};

/// The value that changes nothing: 1 for a factor, else 0.
[[nodiscard]] constexpr double RestValue(EditHandle::Unit unit) noexcept {
    return unit == EditHandle::Unit::Factor ? 1.0 : 0.0;
}

} // namespace spark3d::ui::tablet
