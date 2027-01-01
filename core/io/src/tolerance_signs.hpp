#pragma once

#include "spark3d/io/step_annotation.hpp"

#include <Interface_InterfaceModel.hxx>

#include <optional>
#include <string>
#include <vector>

class XCAFDimTolObjects_DatumObject;
class XCAFDimTolObjects_DimensionObject;
class XCAFDimTolObjects_GeomToleranceObject;

// What sizes, tolerances and datums say beside their number or letter, between Open CASCADE and SPARK3D.
namespace spark3d::io {

void ReadSigns(const XCAFDimTolObjects_GeomToleranceObject& from, StepTolerance& to);
void ReadSigns(const XCAFDimTolObjects_DatumObject& from, StepDatum& to);
/// Its middle is in the coordinates of the part.
[[nodiscard]] StepTarget ReadTarget(XCAFDimTolObjects_DatumObject& from);
void WriteTarget(const StepTarget& from, XCAFDimTolObjects_DatumObject& to);
/// Such as "MAX". They become notes of the size.
[[nodiscard]] std::vector<std::string> SizeSigns(const XCAFDimTolObjects_DimensionObject& from);

/// Without the numbers and all around, which Open CASCADE writes wrong or not at all.
void WriteSigns(const StepTolerance& from, XCAFDimTolObjects_GeomToleranceObject& to);
void WriteSigns(const StepDatum& from, XCAFDimTolObjects_DatumObject& to);

/// How many tolerances and datum targets the file has.
struct InFile {
    int tolerances = 0;
    int targets = 0;
    int partly = 0; // Where Open CASCADE reads an uneven zone as an even one, or gives a datum the signs of another
};
[[nodiscard]] InFile CountInFile(const opencascade::handle<Interface_InterfaceModel>& file);

} // namespace spark3d::io
