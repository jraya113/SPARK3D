#include "file_readers.hpp"
#include "sample_files.hpp"

#include "spark3d/bim/building_issues.hpp"
#include "spark3d/bim_engines/issue_files.hpp"

#include <stdexcept>

namespace spark3d::tests::samples {

/// An IDS file with a rule of each kind
Files Requirements(const Folder&) {
    const auto value = [](const std::string& tag, const std::string& text) { return "<" + tag + "><simpleValue>" + text + "</simpleValue></" + tag + ">"; };
    return {"<?xml version=\"1.0\"?><ids xmlns=\"http://standards.buildingsmart.org/IDS\" xmlns:xs=\"http://www.w3.org/2001/XMLSchema\"><info><title>A &amp; B</title></info>"
            "<specifications><specification name=\"Walls\" ifcVersion=\"IFC4\"><applicability minOccurs=\"1\"><entity>" + value("name", "IFCWALL") + "</entity></applicability><requirements>"
            "<property dataType=\"IFCLABEL\" cardinality=\"optional\">" + value("propertySet", "Pset_WallCommon") + value("baseName", "FireRating") +
            "<value><xs:restriction base=\"xs:string\"><xs:pattern value=\"REI [0-9]+\"/><xs:enumeration value=\"REI 60\"/></xs:restriction></value></property>"
            "<property dataType=\"IFCLENGTHMEASURE\">" + value("propertySet", "Qto_WallBaseQuantities") + value("baseName", "Width") +
            "<value><xs:restriction base=\"xs:double\"><xs:minInclusive value=\"0.1\"/><xs:maxExclusive value=\"0.5\"/></xs:restriction></value></property>"
            "<attribute>" + value("name", "Name") + "</attribute><material>" + value("value", "Concrete C30") + "</material>"
            "<partOf relation=\"IFCRELCONTAINEDINSPATIALSTRUCTURE\"><entity>" + value("name", "IFCBUILDINGSTOREY") + "</entity></partOf>"
            "</requirements></specification></specifications></ids>"};
}

/// A BCF file with one issue
Files Issues(const Folder& folder) {
    bim::BuildingIssue issue;
    issue.id = bim::NewIssueId();
    issue.title = "Move the pipe";
    issue.kind = "Clash";
    issue.date = "2026-01-31T12:00:00Z";
    issue.parts = {"WALL_1", "PIPE_1"};
    issue.comments = {{bim::NewIssueId(), issue.date, "", "Below the beam"}};
    issue.view = bim::IssueView{};
    const auto file = folder / "sample.bcf";
    if (const auto saved = bim_engines::SaveIssues({issue}, file); !saved) {
        throw std::logic_error(saved.error);
    }
    return {ReadBytes(file)};
}

} // namespace spark3d::tests::samples
