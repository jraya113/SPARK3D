// Open CASCADE 8 dropped this header, which Gmsh 4.15.2 still includes, and the names below,
// which Gmsh uses in the same file.
#pragma once
#include <HeaderSection_FileDescription.hxx>
#include <HeaderSection_FileName.hxx>
#include <HeaderSection_FileSchema.hxx>
#include <Interface_HArray1OfHAsciiString.hxx>
#include <StepData_StepModel.hxx>
#include <TCollection_HAsciiString.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopTools_MapOfShape.hxx>
using TopTools_ListIteratorOfListOfShape = TopTools_ListOfShape::Iterator;
using Handle_HeaderSection_FileDescription = opencascade::handle<HeaderSection_FileDescription>;
using Handle_HeaderSection_FileName = opencascade::handle<HeaderSection_FileName>;
using Handle_HeaderSection_FileSchema = opencascade::handle<HeaderSection_FileSchema>;
using Handle_Interface_HArray1OfHAsciiString = opencascade::handle<Interface_HArray1OfHAsciiString>;
using Handle_Standard_Transient = opencascade::handle<Standard_Transient>;
using Handle_StepData_StepModel = opencascade::handle<StepData_StepModel>;
using Handle_TCollection_HAsciiString = opencascade::handle<TCollection_HAsciiString>;
