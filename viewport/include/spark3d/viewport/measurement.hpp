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
    enum class Quantity { None,
                          Length,
                          Area,
                          Volume,
                          Angle };
    struct Row {
        QString label;
        QString value; // With its unit
        Quantity quantity = Quantity::None;
        double number = 0.0; // In mm or degrees
    };
    std::vector<Row> rows;
    std::optional<kernel::Separation> separation; // Of two items
    QString error;
};

[[nodiscard]] Measurement Measure(const document::ICommandSession& session, const std::vector<SelectionInfo>& items);

/// What the kernel measures for a selected item. Empty when the model no longer has it.
[[nodiscard]] std::optional<kernel::MeasuredItem> ItemOf(const document::ICommandSession& session, const SelectionInfo& item);

/// The sizes of the items on one line: those of one item, the distance and angle between two, or the total of
/// more faces or of more edges. Empty when they have nothing in common to say. Needs no document, so it can
/// run on another thread with items from kernel::CopyForMeasuring.
[[nodiscard]] QString SummaryText(const std::vector<kernel::MeasuredItem>& items, document::LengthUnit unit);

/// A sum of measured values in the unit of the document.
[[nodiscard]] QString QuantityText(Measurement::Quantity quantity, double number, document::LengthUnit unit);

/// What a number of a command can take over from the model.
enum class ValueKind { Length,
                       Radius,
                       Angle };
/// The value that one or two items have for such a number: the length of an edge, the diameter or
/// radius of a round one, or the distance or angle between two items. Empty when they have none.
[[nodiscard]] std::optional<double> ValueOf(const document::ICommandSession& session, const std::vector<SelectionInfo>& items, ValueKind kind);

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
