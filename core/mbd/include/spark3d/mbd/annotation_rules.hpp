#pragma once

#include "spark3d/mbd/advice.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// How a company annotates its parts: a table that says what to write on which faces. Spark Designer writes the
// annotations by it.
namespace spark3d::mbd {

/// What a rule is about. Its range of sizes is the diameter of holes and shafts, and the longest side of faces.
enum class RuleTarget { Holes,         // All of them
                        ScrewHoles,    // Without a thread, and with the usual diameter for a screw to go through
                        ThreadedHoles,
                        SteppedHoles,  // With a counterbore or a countersink
                        Shafts,
                        FirstDatum,
                        OtherDatums,
                        OppositeFace,  // The face across from the first datum
                        OuterSizes,    // How long, wide and high the part is. The range is that of the size
                        FlatFaces };

enum class RuleWrites { Size,
                        HoleCallout, // The size with the depth, the counterbore, the countersink and the thread
                        Position,
                        Form,        // Flatness, or cylindricity of a round face
                        Direction,   // To the first datum: squareness, or parallelism of the opposite face
                        Runout,      // Of a shaft around the first datum
                        Texture };

/// For AnnotationRule::value of a position: what the screw leaves free in its hole. Such a rule is only for the usual holes.
inline constexpr const char* kByScrew = "by screw";

/// One line of the table.
struct AnnotationRule {
    RuleTarget target = RuleTarget::Holes;
    double from = 0.0; // Of the sizes that it is for, in the unit of the rules. More than `from`, up to `to`
    double to = 0.0;   // 0 for no end
    RuleWrites writes = RuleWrites::HoleCallout;
    /// Of sizes: empty for the general tolerance, "H7", "+0.2/0", "±0.1", or "exact". Of geometric tolerances: the value, such as
    /// "0.1", or "by screw" for a position, which takes the play of the screw. Of a texture: its text, such as "Ra 3.2"
    std::string value;
    bool operator==(const AnnotationRule&) const = default;
};

struct RuleSet {
    std::string name;
    std::string about; // For whom it is, and where its values are from
    bool isInch = false; // The unit of all values in the table
    drawing::DimensionStandard standard = drawing::DimensionStandard::Asme;
    GeneralTolerance general = GeneralTolerance::None;
    DecimalTolerances byDecimals{}; // In millimeters, as AnnotationSet has them
    std::string notes; // One on each line
    /// For each face and kind of annotation, the first rule that fits counts.
    std::vector<AnnotationRule> rules;
    bool operator==(const RuleSet&) const = default;
};

/// The sets that the program brings along, to start from. Their values are those of the standards and of usual practice.
[[nodiscard]] const std::vector<RuleSet>& BuiltInRules();

/// Whether such a target can have such an annotation.
[[nodiscard]] bool CanWrite(RuleTarget target, RuleWrites writes);
/// What is wrong with a rule, as one sentence. Empty when nothing is.
[[nodiscard]] std::string ProblemOf(const AnnotationRule& rule);
/// The tolerance of a size that a rule gives. Nothing when the text is none. In millimeters
[[nodiscard]] std::optional<Size> SizeFromRule(const std::string& value, double unit);
/// Such as "holes of more than 3 and up to 10 mm"
[[nodiscard]] std::string Describe(const AnnotationRule& rule, bool isInch);

[[nodiscard]] std::string Serialize(const RuleSet& set);
[[nodiscard]] kernel::Result<RuleSet> ParseRules(std::string_view text);

/// Another text for rules that say something else, whatever their name is
[[nodiscard]] std::string VersionOf(const RuleSet& set);
/// Whether the set was written by rules of this name that said something else then.
[[nodiscard]] bool IsOutOfDate(const AnnotationSet& set, const RuleSet& rules);
/// Writes down which rules the set is made by.
void NameRules(AnnotationSet& set, const RuleSet& rules);

/// Takes over the standard, the general tolerance and the notes. Notes that are there stay.
void ApplySettings(AnnotationSet& set, const RuleSet& rules);

/// What the rules ask for on a body and it does not have yet, each with its rule as the reason, in the order in which to
/// add them. Datums that are there are used, and others are chosen when a rule needs one. What is written stays as it is.
[[nodiscard]] std::vector<Advice> AnnotateByRules(const AnnotationSet& set, const PartFeatures& part, const std::string& body, const RuleSet& rules,
                                                  const Sight& sight);

/// What to do after the part or the rules have changed, so that the annotations that rules have written are right again: some
/// change, some go, and new ones come. A changed one keeps its ID, its number and its place. Those that a person wrote or
/// changed are only changed as advice with `byHand`, where they say something else than the rules. They come last.
[[nodiscard]] std::vector<Advice> UpdateByRules(const AnnotationSet& set, const PartFeatures& part, const std::string& body, const RuleSet& rules,
                                                const Sight& sight);

} // namespace spark3d::mbd
