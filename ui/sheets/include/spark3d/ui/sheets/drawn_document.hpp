#pragma once

#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <QString>

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// What a drawing shows of a document.
namespace spark3d::ui::sheets {

/// The key of the drawing in the properties of a document
inline constexpr const char* kDrawingProperty = "drawing";
/// The key of the exploded view there
inline constexpr const char* kExplodedProperty = "explodedView";
/// drawing::Arrangement::id of the exploded view of a part or an assembly. A presentation uses the
/// IDs of its views.
inline constexpr int kExplodedParts = 1;

/// How far apart the exploded view of a document has its parts.
struct Spread {
    double spacing = 100.0;                    // In percent of the usual gap
    std::map<std::string, kernel::Vec3> moved; // By hand, from where the spacing puts a body
};
/// From the property of a document. The usual one for a text without any.
[[nodiscard]] Spread ReadSpread(const std::string& text);
/// Where the bodies go.
[[nodiscard]] std::vector<viewport::BodyShift> ShiftsOf(const document::ICommandSession& session, const Spread& spread);

/// What a document has besides its session.
struct Arranged {
    Spread spread;
    std::optional<document::PresentationViews> views;    // Of a presentation, in place of the spread
    std::map<std::string, std::array<double, 3>> colors; // Of bodies in shaded views that differ from the usual one
};

/// The bodies as the views show them. Their IDs have the prefix of the source, see drawing::Source.
[[nodiscard]] std::shared_ptr<drawing::Model> MakeModel(const document::ICommandSession& session, const Arranged& arranged, int source,
                                                        std::vector<drawing::ModelAnnotation> annotations);

/// The bill of materials with what the user typed in it. `material` is that of the document.
[[nodiscard]] std::vector<document::BomLine> PartLines(const document::ICommandSession& session, const std::string& material,
                                                       const document::DensityOf& density);
/// The part number that every list and drawing uses for a body.
[[nodiscard]] std::string PartNumberOfBody(const std::string& bodyId);
[[nodiscard]] QString PartNumberOf(const document::BomLine& line);
[[nodiscard]] QString PartNameOf(const document::BomLine& line);

/// For the title block and the tables. `material` and `density` are those of the document, in kg/m³, and
/// `densityOf` knows the materials of single bodies.
[[nodiscard]] drawing::DocumentInfo InfoOf(const document::ICommandSession& session, const std::string& name, const std::string& material,
                                           double density, const std::vector<document::BomLine>& lines, const document::DensityOf& densityOf);

} // namespace spark3d::ui::sheets
