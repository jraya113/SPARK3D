#pragma once

// The kinds of relationships between parts, as the panels and the tools list them.

#include "spark3d/document/document_types.hpp"
#include "spark3d/document/feature_params.hpp"

#include <QtGlobal>

#include <array>

namespace spark3d::ui::desktop {

inline document::ConstraintKind KindOf(const document::FeatureNode& f) {
    const auto kind = f.parameters.find(document::param::kKind);
    return static_cast<document::ConstraintKind>(kind == f.parameters.end() ? 0 : static_cast<int>(kind->second));
}

struct KindName {
    document::ConstraintKind kind;
    const char* label; // In the panel
    const char* name;  // Of the new feature
};
inline constexpr std::array kConstraints{
    KindName{document::ConstraintKind::Mate, QT_TRANSLATE_NOOP("DesktopWorkspace", "Mate (against each other)"), "Mate"},
    KindName{document::ConstraintKind::Flush, QT_TRANSLATE_NOOP("DesktopWorkspace", "Flush (level)"), "Flush"},
    KindName{document::ConstraintKind::Angle, QT_TRANSLATE_NOOP("DesktopWorkspace", "Angle"), "Angle"},
    KindName{document::ConstraintKind::Tangent, QT_TRANSLATE_NOOP("DesktopWorkspace", "Tangent (a round face touches)"), "Tangent"},
    KindName{document::ConstraintKind::Insert, QT_TRANSLATE_NOOP("DesktopWorkspace", "Insert (bolt in a hole)"), "Insert"},
    KindName{document::ConstraintKind::Symmetry, QT_TRANSLATE_NOOP("DesktopWorkspace", "Symmetry (on both sides of a plane)"), "Symmetry"},
    KindName{document::ConstraintKind::Cam, QT_TRANSLATE_NOOP("DesktopWorkspace", "Transitional (follows side faces)"), "Transitional"}};
inline constexpr std::array kJoints{
    KindName{document::ConstraintKind::Rigid, QT_TRANSLATE_NOOP("DesktopWorkspace", "Rigid (no motion)"), "Rigid Joint"},
    KindName{document::ConstraintKind::Rotational, QT_TRANSLATE_NOOP("DesktopWorkspace", "Rotational (turns)"), "Rotational Joint"},
    KindName{document::ConstraintKind::Slider, QT_TRANSLATE_NOOP("DesktopWorkspace", "Slider (slides)"), "Slider Joint"},
    KindName{document::ConstraintKind::Cylindrical, QT_TRANSLATE_NOOP("DesktopWorkspace", "Cylindrical (turns and slides)"),
             "Cylindrical Joint"},
    KindName{document::ConstraintKind::Planar, QT_TRANSLATE_NOOP("DesktopWorkspace", "Planar (slides on a face)"), "Planar Joint"},
    KindName{document::ConstraintKind::Ball, QT_TRANSLATE_NOOP("DesktopWorkspace", "Ball (turns every way)"), "Ball Joint"}};
inline constexpr std::array kMotions{
    KindName{document::ConstraintKind::Gear, QT_TRANSLATE_NOOP("DesktopWorkspace", "Gears or belt"), "Gears"},
    KindName{document::ConstraintKind::Rack, QT_TRANSLATE_NOOP("DesktopWorkspace", "Rack and pinion"), "Rack"},
    KindName{document::ConstraintKind::Screw, QT_TRANSLATE_NOOP("DesktopWorkspace", "Screw"), "Screw"},
    KindName{document::ConstraintKind::Cam, QT_TRANSLATE_NOOP("DesktopWorkspace", "Cam and follower"), "Cam"},
    KindName{document::ConstraintKind::Slot, QT_TRANSLATE_NOOP("DesktopWorkspace", "Pin in a slot"), "Slot"}};

} // namespace spark3d::ui::desktop
