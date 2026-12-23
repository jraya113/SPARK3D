#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/kernel/measure.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QString>

#include <array>
#include <optional>
#include <vector>

namespace spark3d::viewport {

/// What the Measure command says about one or two selected items.
struct Measurement {
    struct Row {
        QString label;
        QString value; // With its unit
    };
    std::vector<Row> rows;
    std::optional<kernel::Separation> separation; // Of two items
    QString error;
};

[[nodiscard]] Measurement Measure(const document::ICommandSession& session, const std::vector<SelectionInfo>& items);

/// The size of one item in a few words, such as "R 5 mm" or "42.5 mm". Empty when it has none.
[[nodiscard]] QString ShortSize(const document::ICommandSession& session, const SelectionInfo& item);

/// A number as the user writes it, with up to `decimals` decimals.
[[nodiscard]] QString NumberText(double value, int decimals = 3);

// Sizes with their unit. `decimals` is meant for millimeters; inches get more when they need them.
[[nodiscard]] QString LengthText(double mm, document::LengthUnit unit, int decimals = 3);
[[nodiscard]] QString AreaText(double mm2, document::LengthUnit unit, int decimals = 3);
[[nodiscard]] QString VolumeText(double mm3, document::LengthUnit unit, int decimals = 3);
/// Such as "20 × 30 × 5 mm"
[[nodiscard]] QString SizeText(const std::array<double, 3>& mm, document::LengthUnit unit, int decimals = 3);

} // namespace spark3d::viewport
