#pragma once

#include "spark3d/bim/exchange_types.hpp"
#include "step_file.hpp"

#include <array>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// Values with units in IFC files, and the sets of properties and quantities that have them
namespace spark3d::bim {

using Texts = std::map<std::string, std::string>;

[[nodiscard]] std::string TextOf(const StepValue& value);

/// Reads values of a file, whose units can be of any kind, in the units that SPARK3D writes
class IfcValues {
public:
    explicit IfcValues(const StepFile& step);

    [[nodiscard]] double Meter() const { return FactorOf("LENGTHUNIT"); } // One unit of the file
    [[nodiscard]] double Radian() const { return FactorOf("PLANEANGLEUNIT"); }

    /// Fills `own` with what SPARK3D noted itself, and `other` with all other properties and quantities. `homes` gets
    /// where these come from. Both can be null.
    void ReadSets(const std::vector<int>& sets, Texts& own, Texts* other, std::map<std::string, PropertyHome>* homes) const;

private:
    struct Unit {
        double factor = 1.0;
        double added = 0.0;
    };
    [[nodiscard]] double FactorOf(const std::string& kind) const;
    [[nodiscard]] Unit UnitOf(int id, int depth) const;
    /// Changes the measure to one without a unit when SPARK3D does not write its unit
    [[nodiscard]] std::string Converted(const StepValue& value, int unit, std::string& measure) const;
    void ReadProperty(int id, const std::string& set, Texts& other, std::map<std::string, PropertyHome>* homes) const;
    void ReadQuantity(int id, const std::string& set, Texts& other, std::map<std::string, PropertyHome>* homes) const;

    const StepFile& step_;
    std::map<std::string, Unit> units_;
};

/// The value as a STEP file has it with this type. A value that does not fit to it becomes a text.
[[nodiscard]] std::string TypedText(std::string_view measure, const std::string& value);
/// One property in the way of its home, ready for the file: the kind of entity and its values. Quantities without a
/// number give nothing.
struct WrittenProperty {
    std::string entity;
    std::string values;
};
[[nodiscard]] WrittenProperty WriteProperty(const PropertyHome& home, const std::string& value);
[[nodiscard]] bool IsQuantity(const PropertyHome& home);

/// A unit that SPARK3D writes. Some are made of others, such as W/(m2 K).
struct WrittenUnit {
    std::string_view kind;
    std::string_view prefix; // Without one: $
    std::string_view name;   // Empty when it is made of others
    struct Part {
        std::string_view name; // Of a unit that is not made of others
        int exponent = 0;
    };
    std::array<Part, 3> parts{};
};
[[nodiscard]] std::span<const WrittenUnit> WrittenUnits();

} // namespace spark3d::bim
