#pragma once

#include "spark3d/document/document_types.hpp"

#include <QString>
#include <Qt>

// What the rows of the model browser hold beside their text.
namespace spark3d::ui::desktop {

constexpr int kRoleBodyId = Qt::UserRole;
constexpr int kRoleFeatureId = Qt::UserRole + 1;
constexpr int kRoleDatum = Qt::UserRole + 2;         // ID of a plane, axis or point of the origin, or of a work plane
constexpr int kRoleGroup = Qt::UserRole + 3;         // Name of a group that remembers being open
constexpr int kRoleEndOfPart = Qt::UserRole + 4;
constexpr int kRoleConfiguration = Qt::UserRole + 5; // Its name
constexpr int kRoleAnnotation = Qt::UserRole + 6;    // Its ID
constexpr int kRoleView = Qt::UserRole + 7;          // The ID of a view of a presentation
constexpr int kRoleFolder = Qt::UserRole + 8;        // The ID of a folder
constexpr int kRoleTraits = Qt::UserRole + 9;        // Of RowTrait, for the filter
constexpr int kRoleSuffix = Qt::UserRole + 10;       // What follows the name in the text, such as the material
constexpr int kRolePartDatum = Qt::UserRole + 12;    // Of a placed part. See document::PartDatumId
constexpr int kRoleIcon = Qt::UserRole + 11;         // Name of the icon while the body is visible
constexpr int kRoleDesignView = Qt::UserRole + 13;   // Its ID. 0 is the default one
constexpr int kRolePosition = Qt::UserRole + 14;     // The same for a position of the parts

constexpr int kRoleCloud = Qt::UserRole + 15;        // The ID of a point cloud

/// What the filter of the browser goes by.
enum RowTrait {
    kRowOrigin = 1,
    kRowSketch = 2,
    kRowWorkFeature = 4,
    kRowSuppressed = 8,
    kRowProblem = 16,
};

/// The icon of a feature in the browser.
[[nodiscard]] QString IconOf(const document::FeatureNode& feature);

} // namespace spark3d::ui::desktop
