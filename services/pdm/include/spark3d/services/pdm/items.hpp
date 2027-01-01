#pragma once

#include "spark3d/services/pdm/vault_types.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

/// What a company knows about each part number, and the lists that it makes and buys by.
namespace spark3d::services::pdm {

/// The values are sent to programs and stored.
enum class Source { Made = 0, Bought = 1 };

/// A part number as a thing of its own. It does not need a file: glue and paint have a number too.
struct Item {
    std::string number; // Or the key of a standard part
    std::string description{};
    Source source = Source::Made;
    std::string unit{}; // Such as "kg". Empty for pieces
    std::string supplier{};
    std::string supplierNumber{};
    std::string cost{}; // Of one, as a number with a point. Empty when nobody knows
    std::string currency{};
    std::string notes{};

    bool operator==(const Item&) const = default;
};
inline constexpr std::size_t kLongestItemText = 2000; // Bytes
inline constexpr std::size_t kLongestNumber = 300;

/// Where the list for the workshop differs from the design. It goes by part numbers, so it stays when the design gets a
/// new version.
struct ListChange {
    /// The values are sent to programs and stored.
    enum class Kind { Add = 0, Quantity = 1, LeaveOut = 2 };
    std::string parent; // The number of the assembly
    std::string part;   // The number of the part in it, or the key of a standard part
    Kind kind = Kind::Add;
    double quantity = 0.0; // In one of the assembly. 0 for LeaveOut

    bool operator==(const ListChange&) const = default;
};
inline constexpr double kLargestQuantity = 1'000'000'000.0;

struct ItemBook {
    std::vector<Item> items; // By number
    std::vector<ListChange> changes;
};

/// Whether two texts are the same part number. Upper and lower case count the same.
[[nodiscard]] bool IsSameNumber(const std::string& a, const std::string& b);
/// The value of a cost, or nothing for a text that is none.
[[nodiscard]] std::optional<double> CostOf(const std::string& text);

/// A part, assembly or anything else in the list for the workshop.
struct ManufacturingItem {
    Item item;        // Without a record, what the file says. The number is empty when the file has none
    std::string name; // The file, the key of a standard part, or the number of an added part
    Id file = 0;      // 0 for a standard or an added part
    int version = 0;
    State state = State::InWork;
    std::string revision;
    bool isStandard = false;
    bool hasRecord = false;
    double total = 0.0; // In one of the whole assembly, or kNotCounted
};
struct ManufacturingLink {
    enum class Kind { AsDesigned, Added, Changed, LeftOut };
    int parent = 0;
    int part = 0;
    double quantity = 0.0; // Or kNotCounted
    Kind kind = Kind::AsDesigned;
};
struct ManufacturingList {
    std::vector<ManufacturingItem> items; // The assembly itself comes first
    std::vector<ManufacturingLink> links; // A bought assembly has none, because its parts come with it
    std::map<std::string, double> costs;  // By currency. A made assembly costs its own cost and that of its parts
    int withoutCost = 0;                  // Bought parts that nobody knows the cost of
    bool isCounted = true;                // Everything has a quantity
};

/// The numbers to ask the vault about for this design. There is always one, so that this never means all items.
[[nodiscard]] std::vector<std::string> NumbersIn(const Structure& design);
[[nodiscard]] ManufacturingList Manufacture(const Structure& design, const ItemBook& book);
/// Each part once, with how many the whole assembly needs. Files with the same number share a line.
[[nodiscard]] std::vector<ManufacturingItem> TotalsOf(const ManufacturingList& list);

/// A part that two versions of an assembly do not have in the same way.
struct Difference {
    std::optional<StructureItem> before; // Nothing for a new part
    std::optional<StructureItem> after;  // Nothing for one that is gone
};
/// Compares how many of each part are in the whole assembly, and in which version.
[[nodiscard]] std::vector<Difference> CompareLists(const Structure& before, const Structure& after);

} // namespace spark3d::services::pdm
