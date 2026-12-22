#pragma once

#include "spark3d/document/command_session.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace spark3d::ui::tablet {

enum class EditKind {
    None,
    Extrude,
    OffsetFace,
    Shell,
    Fillet,
    Chamfer,
    ExtrudeSketch,
};

/// What an edit works on: a face or edge of a body, or a sketch.
struct EditTarget {
    std::string bodyId;
    std::string subId;
    std::string sketchId;
};

/// Where the drag arrow sits and which way a larger value goes.
struct EditHandle {
    kernel::Vec3 base{};
    kernel::Vec3 direction{0.0, 0.0, 1.0};
};

/// A modeling command whose value the person is still changing. The document always holds the
/// result for the current value, as one undo step. A value of zero leaves the document as it was.
class LiveEdit {
public:
    explicit LiveEdit(document::ICommandSession& session);

    /// Prepares an edit with the value zero, which does not change the document yet.
    /// Finishes the one before. Returns the reason when it cannot start.
    std::string Start(EditKind kind, const EditTarget& target);

    /// Shows the result for another value. When the document refuses it, the last value that
    /// worked stays, and the reason is returned.
    std::string SetValue(double value);

    /// Keeps the result. True when the document changed.
    bool Finish();
    /// Takes the result back.
    void Cancel();

    [[nodiscard]] EditKind Kind() const noexcept { return kind_; }
    [[nodiscard]] bool Active() const noexcept { return kind_ != EditKind::None; }
    [[nodiscard]] double Value() const noexcept { return value_; }
    [[nodiscard]] const EditTarget& Target() const noexcept { return target_; }
    /// The arrow for the value zero.
    [[nodiscard]] const EditHandle& Handle() const noexcept { return handle_; }
    /// False for sizes, such as a radius, that cannot be negative.
    [[nodiscard]] bool AllowsNegative() const noexcept;

private:
    [[nodiscard]] std::string PlaceHandle();
    document::CommandResult Apply(double value);
    /// Undoes the result, unless something else has changed the document since.
    void TakeBack();

    document::ICommandSession& session_;
    EditKind kind_ = EditKind::None;
    EditTarget target_;
    EditHandle handle_;
    double value_ = 0.0;
    bool applied_ = false;
    std::uint64_t appliedContent_ = 0;
};

} // namespace spark3d::ui::tablet
