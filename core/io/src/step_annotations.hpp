#pragma once

#include "step_tolerance_details.hpp"

#include "spark3d/io/step_annotation.hpp"

#include <Interface_InterfaceModel.hxx>
#include <StepData_StepModel.hxx>
#include <TDF_Label.hxx>
#include <TDocStd_Document.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Shape.hxx>

#include <string>
#include <vector>

namespace spark3d::io {

/// A part of an XCAF document, and the same part outside of it. Both have their faces in the same order.
struct PartInFile {
    kernel::Shape shape;
    TopoDS_Shape inFile;
    TDF_Label label;
    TopLoc_Location place; // Of `shape`, compared with `inFile`
};

/// Leaves out what is on faces that no part has. Such an annotation stays as a text when it has lines.
/// Returns the grades of the fits, such as "7" of H7, in their order.
std::vector<std::string> AddAnnotations(const std::vector<StepAnnotation>& annotations, const std::vector<PartInFile>& parts,
                    const opencascade::handle<TDocStd_Document>& document);
/// Open CASCADE 8.0 writes the grades of fits too high, and tolerances without the name of their unit.
void CorrectWrittenAnnotations(const opencascade::handle<StepData_StepModel>& file, const std::vector<std::string>& grades);
/// The pictures in the file have marks, see `PrepareStepFile`, which also gives the details. Each annotation gets the number of
/// its picture.
/// A part that is in the file once and stands in several places has its annotations only in the first.
[[nodiscard]] std::vector<StepAnnotation> ReadAnnotations(const std::vector<PartInFile>& parts,
                                                          const opencascade::handle<TDocStd_Document>& document,
                                                          const opencascade::handle<Interface_InterfaceModel>& file,
                                                          const std::map<int, ToleranceInFile>& details);

} // namespace spark3d::io
