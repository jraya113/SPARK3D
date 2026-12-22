#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/kernel/measure.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QString>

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

} // namespace spark3d::viewport
