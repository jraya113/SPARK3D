#pragma once

#include "spark3d/document/parameter_sheet.hpp"
#include "spark3d/generators/harness_plan.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <filesystem>
#include <string>
#include <vector>

// The wires of a cable as a table: one row each, with the connector and the pin at both of its ends.
// Zero Qt dependencies.
namespace spark3d::document {

struct WireList {
    generators::HarnessPlan plan;
    std::vector<std::string> notes; // What the list left open and how that was filled in
};

/// The first row has to name the columns, such as "Wire, From, From pin, To, To pin, Size, Color,
/// Signal". Without columns for the pins, the ends are written "J1.3". Connectors that `current` has
/// by the same name stay where they are, with all of their pins. New ones take the ends of the route
/// that are free, in order. `ends` is how many ends the route has.
[[nodiscard]] kernel::Result<WireList> WiresFromSheet(const SheetCells& cells, const generators::HarnessPlan& current, int ends);

/// Reads an Excel (.xlsx) or CSV file. Of an Excel file it takes the sheet "Wires", or the first one.
[[nodiscard]] kernel::Result<WireList> ReadWireList(const std::filesystem::path& file, const generators::HarnessPlan& current, int ends);

/// Writes an Excel (.xlsx) or CSV file that ReadWireList reads back. `lengths` has one number for each
/// wire, in mm, or none at all.
[[nodiscard]] kernel::Result<bool> WriteWireList(
    const generators::HarnessPlan& plan, const std::vector<double>& lengths, const std::filesystem::path& file);

} // namespace spark3d::document
