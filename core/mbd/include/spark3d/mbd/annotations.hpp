#pragma once

#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/mbd/part_features.hpp"
#include "spark3d/mbd/tolerances.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace spark3d::mbd {

enum class SizeKind { Distance, // Between two faces or edges, or the length of one edge
                      Diameter,
                      Radius,
                      Angle };

/// How a size says what it may be off.
enum class SizeTolerance { General,   // By the general tolerance of the part
                           Symmetric, // 20 ±0.1
                           Deviation, // 20 with +0.2 above -0.1
                           Limits,    // 20.2 above 19.9
                           Fit,       // 20 H7
                           Exact,     // In a box. Geometric tolerances say how far it may be off
                           Reference };

struct Size {
    SizeKind kind = SizeKind::Distance;
    SizeTolerance tolerance = SizeTolerance::General;
    double upper = 0.1; // Added to the size. A symmetric tolerance uses only this one
    double lower = -0.1;
    std::string fit = "H7";
    int decimals = 2;
    std::string prefix; // Before the sign of a diameter or radius, such as "4X "
    std::string suffix;
    /// Of a diameter: also writes the depth, the counterbore, the countersink and the thread of the hole. See hole_callout.hpp
    bool wholeHole = false;
    bool operator==(const Size&) const = default;
};

struct Note {
    std::string text;
    bool operator==(const Note&) const = default;
};

/// Something that is written on the model.
struct Annotation {
    int id = 0;
    std::vector<Reference> on; // The faces or edges that it is about. A distance or an angle can have two
    std::vector<Reference> also{}; // One face or edge of each of the other equal ones, such as the other holes of 4X
    drawing::Frame frame{};    // Of the plane that it lies in
    Vec3 tip{};                // Where the arrow was put. It follows the face when that moves
    Vec3 offset{};             // From the tip to the text or sign
    bool hidden = false;
    std::variant<Size, drawing::Sign, Note> content;
    int number = 0;     // In the inspection list. 0 until it gets one. See characteristics.hpp
    std::string weld{}; // The ID of the Weld feature that this is the symbol of. See weld_symbols.hpp
    std::optional<drawing::ModelWeld> solid{}; // What that weld comes to. Not saved
    /// The rule that wrote it, in words. Empty when a person wrote or changed it. See annotation_rules.hpp
    std::string byRule{};
};

/// All annotations of a document. The document keeps them as the record kAnnotationsRecord.
struct AnnotationSet {
    int nextId = 1;
    double textHeight = 3.5; // In mm of the model
    GeneralTolerance general = GeneralTolerance::None;
    DecimalTolerances byDecimals{};
    drawing::DimensionStandard standard = drawing::DimensionStandard::Asme;
    std::string notes; // About the whole part, one on each line, such as how to handle edges without a size
    int nextNumber = 1; // For the inspection list. A number that is gone does not come back
    bool partsShown = false; // In an assembly, the 3D view shows what is written on its parts in their files
    std::string rules; // The name of the rules that wrote them. Empty for none
    std::string rulesVersion; // VersionOf the rules at that time. Empty in files from before there was one
    bool shown = true; // In the 3D view. Drawings show them anyway
    std::vector<Annotation> items;

    [[nodiscard]] const Annotation* Find(int id) const;
    [[nodiscard]] Annotation* Find(int id);
};
inline constexpr const char* kAnnotationsRecord = "annotations";

[[nodiscard]] std::string Serialize(const AnnotationSet& set);
/// An empty text gives an empty set.
[[nodiscard]] kernel::Result<AnnotationSet> Parse(std::string_view text);

/// The first letter that no datum has. Leaves out I, O and Q, which look like digits. AA comes after Z.
[[nodiscard]] std::string NextDatumLetter(const AnnotationSet& set);
/// Whether both are about the same faces and say the same. Where they are drawn does not count.
[[nodiscard]] bool SayTheSame(const Annotation& a, const Annotation& b);
/// A text height that suits a model of this size.
[[nodiscard]] double SuggestTextHeight(const kernel::BoundingBox& box);

/// Which way someone looks at the model.
struct Sight {
    Vec3 toward{0.0, -1.0, 0.0}; // From the model to the viewer
    Vec3 up{0.0, 0.0, 1.0};
};

/// What it says about the whole hole. Null when it does not, or when its face is no longer the narrowest wall of a hole.
[[nodiscard]] const drawing::Hole* WholeHoleOf(const Annotation& annotation, const PartFeatures& part);
/// Which sizes these faces or edges have, the most likely one first.
[[nodiscard]] std::vector<SizeKind> PossibleSizes(const std::vector<Reference>& on, const PartFeatures& part);
/// The plane that suits an annotation best: one that can show it, and that faces the viewer most.
[[nodiscard]] drawing::Frame ChooseFrame(const Annotation& annotation, const PartFeatures& part, const Sight& sight);
/// Puts the arrow on the first face or edge, where the viewer can see it, and the text beside the part,
/// in the plane that ChooseFrame gives. Keeps clear of `others`.
void Place(Annotation& annotation, const PartFeatures& part, const Sight& sight, double textHeight,
           const std::vector<drawing::ModelAnnotation>& others = {});

/// Where the arrow points now.
[[nodiscard]] Vec3 TipOf(const Annotation& annotation, const PartFeatures& part);
/// The size in millimetres or degrees. Nothing when a face is gone or the faces no longer have it.
[[nodiscard]] std::optional<double> Nominal(const Annotation& annotation, const PartFeatures& part);
/// What the size may be off, also by the general tolerance. Nothing for exact and reference sizes, for
/// a fit that does not exist, and without a tolerance. `unit` is that of the part, in mm.
[[nodiscard]] std::optional<Limits> LimitsOf(const Size& size, double nominal, const AnnotationSet& set, double unit);
/// The general tolerance as a title block has it, such as "ISO 2768-m" or "X.X ±0.2; X.XX ±0.1".
[[nodiscard]] std::string GeneralNote(const AnnotationSet& set, double unit);

/// What to draw. A size that is lost becomes a note with a question mark. Leaves out hidden ones
/// unless `withHidden`, but a hidden weld stays as one that is only listed.
[[nodiscard]] std::vector<drawing::ModelAnnotation> Shown(const AnnotationSet& set, const PartFeatures& part, bool withHidden = false);
/// Such as "4X " for a size of four holes. Empty for one alone, and when the text before the size has a number already.
[[nodiscard]] std::string CountText(const Annotation& annotation);
/// What an annotation says, on one line for a list.
[[nodiscard]] std::string Describe(const Annotation& annotation, const PartFeatures& part,
                                   drawing::DimensionStandard standard = drawing::DimensionStandard::Asme);

} // namespace spark3d::mbd
