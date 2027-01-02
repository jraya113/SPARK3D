#pragma once

#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/product_data.hpp"

#include <optional>
#include <string>
#include <vector>

// What an inspector has to check on a part, each with a number, as first article reports such as AS9102 list it.
namespace spark3d::mbd {

struct Characteristic {
    std::string number; // Such as "4", or "4.2" for the second row of a frame or line of a hole
    int annotation = 0;
    std::string kind;        // Such as "Diameter" or "Position"
    std::string requirement; // As it is written on the model
    int places = 1;          // How many holes or faces it is for
    /// What may be measured, in mm or degrees. A geometric tolerance has a highest value alone, and a note nothing.
    std::optional<double> nominal{};
    std::optional<double> lowest{};
    std::optional<double> highest{};
    bool isAngle = false;
    bool growsWithSize = false; // (M) or (L): the real size of the hole may add to the highest value.
    std::string datums{};       // Such as "A | B(M)"
    std::optional<drawing::GeometricTolerance> tolerance{}; // Of a tolerance: this row alone
    std::optional<SizeKind> size{};                         // Of a size
    /// The face to measure in each place, when that is not the one of the annotation, such as the wall of a counterbore
    std::vector<Reference> on{};
};

/// Such as "Circular runout"
[[nodiscard]] const char* ToleranceName(drawing::Characteristic what);

/// Gives a number to every annotation that says something to check and has none. Numbers stay with their annotations, so a
/// report of an earlier revision still fits. Datums, exact sizes, and reference sizes get none.
/// Returns how many are new.
int NumberCharacteristics(AnnotationSet& set);

/// The characteristics in the order of their numbers, without hidden ones. Those without a number come last, with an empty one.
[[nodiscard]] std::vector<Characteristic> CharacteristicsOf(const AnnotationSet& set, const PartFeatures& part);

/// The rows of a table for document::WriteTable: what the part is, then one line for each characteristic with empty columns
/// for the results. Lengths are in the unit of the document.
[[nodiscard]] std::vector<std::vector<std::string>> InspectionTable(const std::vector<Characteristic>& characteristics, const ProductData& product, double unit);

} // namespace spark3d::mbd
