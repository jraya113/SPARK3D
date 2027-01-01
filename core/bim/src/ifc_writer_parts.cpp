// The parts of the building with their shapes and openings.
#include "ifc_writer.hpp"

#include "ifc_classes.hpp"
#include "ifc_quantities.hpp"
#include "ifc_text.hpp"
#include "ifc_values.hpp"
#include "run_joints.hpp"
#include "wall_tops.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/steel_sections.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::bim {

namespace {

bool IsHeld(const IfcElement& element) {
    return element.type == IfcElementType::Door || element.type == IfcElementType::Window;
}

} // namespace

int IfcWriter::Pushed(int area, double height) { return Add("IFCEXTRUDEDAREASOLID", Ref(area) + ",$," + Ref(up_) + "," + StepReal(height)); }

int IfcWriter::Profile(const std::vector<std::vector<Vec3>>& loops, const Aabb3& box, const std::string& name) {
    std::vector<int> curves;
    for (const auto& loop : loops) {
        std::vector<int> points;
        for (const auto& p : loop) {
            points.push_back(Add("IFCCARTESIANPOINT", "(" + StepReal(p.x - box.min.x) + "," + StepReal(p.y - box.min.y) + ")"));
        }
        points.push_back(points.front());
        curves.push_back(Add("IFCPOLYLINE", Refs(points)));
    }
    if (curves.size() == 1) {
        return Add("IFCARBITRARYCLOSEDPROFILEDEF", ".AREA.," + OptionalText(name) + "," + Ref(curves.front()));
    }
    return Add("IFCARBITRARYPROFILEDEFWITHVOIDS", ".AREA.," + OptionalText(name) + "," + Ref(curves.front()) + "," + Refs({curves.begin() + 1, curves.end()}));
}

int IfcWriter::AlongLine(const PartForm& form, const Aabb3& box) {
    const auto at = FrameOf(form);
    const auto way = [&](const Vec3& p) { return Add("IFCDIRECTION", "(" + StepReal(p.x) + "," + StepReal(p.y) + "," + StepReal(p.z) + ")"); };
    const int start = Point({at.start.x - box.min.x, at.start.y - box.min.y, at.start.z - box.min.z});
    const int along = way(at.along);
    const int place = Add("IFCAXIS2PLACEMENT3D", Ref(start) + "," + Ref(along) + "," + Ref(way(at.side)));
    return Add("IFCEXTRUDEDAREASOLID", Ref(Profile(form.section.edges, {}, form.section.name)) + "," + Ref(place) + "," + Ref(up_) + "," + StepReal(at.length));
}

bool IfcWriter::IsPushedUp(const IfcElement& element) {
    const bool isSpecial = element.type == IfcElementType::CurtainWall || (element.type == IfcElementType::Wall && element.properties.contains(kTopRoof));
    return !isSpecial && element.form && !element.form->footprint.empty() && !element.form->footprint.front().empty();
}

std::vector<int> IfcWriter::Triangles(const ElementMesh& mesh, const Aabb3& box) {
    std::string points;
    for (const auto& p : mesh.points) {
        points += (points.empty() ? "(" : ",(") + StepReal(p.x - box.min.x) + "," + StepReal(p.y - box.min.y) + "," + StepReal(p.z - box.min.z) + ")";
    }
    std::map<PartColor, std::string> faces;
    std::size_t run = 0;
    for (std::size_t i = 0; i < mesh.triangles.size(); ++i) {
        while (run + 1 < mesh.colors.size() && mesh.colors[run + 1].first <= i) {
            ++run;
        }
        auto& text = faces[mesh.colors.empty() ? PartColor{} : mesh.colors[run].color];
        const auto& t = mesh.triangles[i];
        text += (text.empty() ? "(" : ",(") + std::to_string(t[0] + 1) + "," + std::to_string(t[1] + 1) + "," + std::to_string(t[2] + 1) + ")";
    }
    const int list = Add("IFCCARTESIANPOINTLIST3D", "(" + points + ")");
    std::vector<int> out;
    for (const auto& [color, text] : faces) {
        out.push_back(Add("IFCTRIANGULATEDFACESET", Ref(list) + ",$,$,(" + text + "),$"));
        if (faces.size() > 1) {
            Paint(out.back(), color);
        }
    }
    return out;
}

void IfcWriter::Paint(int item, const PartColor& color) { Add("IFCSTYLEDITEM", Ref(item) + "," + Refs({StyleOf(color)}) + ",$"); }

int IfcWriter::StyleOf(const PartColor& color) {
    auto& step = styleSteps_[color];
    if (step == 0) {
        std::string around = std::exchange(data_, {});
        const auto part = [](int value) { return StepReal(std::round(value / 255.0 * 1e4) / 1e4); };
        const int rgb = Add("IFCCOLOURRGB", "$," + part(color.red) + "," + part(color.green) + "," + part(color.blue));
        const int shade = Add("IFCSURFACESTYLERENDERING", Ref(rgb) + "," + part(255 - color.opacity) + ",$,$,$,$,$,$,.NOTDEFINED.");
        step = Add("IFCSURFACESTYLE", "$,.BOTH.," + Refs({shade}));
        styles_ += std::exchange(data_, std::move(around));
    }
    return step;
}

std::string IfcWriter::Shape(const IfcElement& element, const Aabb3& box, bool plain) {
    if (box.Volume() <= 0.0) {
        return "$";
    }
    const char* kind = "SweptSolid";
    std::vector<int> items;
    const bool isPipe = IsServiceRun(element) && IsRound(element.type, *element.form);
    if ((element.type == IfcElementType::Rebar && element.form) || isPipe) {
        std::vector<int> points;
        for (const auto& p : isPipe ? DrawnLine(element) : element.form->line) {
            points.push_back(Point({p.x - box.min.x, p.y - box.min.y, p.z - box.min.z}));
        }
        const int line = Add("IFCPOLYLINE", Refs(points));
        items.push_back(Add("IFCSWEPTDISKSOLID", Ref(line) + "," + StepReal(element.form->width * 0.5) + ",$,$,$"));
        kind = "AdvancedSweptSolid";
    } else if (plain) {
        const int middle = Add("IFCCARTESIANPOINT", "(" + StepReal(box.SizeX() / 2.0) + "," + StepReal(box.SizeY() / 2.0) + ")");
        const int axes = Add("IFCAXIS2PLACEMENT2D", Ref(middle) + ",$");
        const int area = Add("IFCRECTANGLEPROFILEDEF", ".AREA.,$," + Ref(axes) + "," + StepReal(box.SizeX()) + "," + StepReal(box.SizeY()));
        items.push_back(Pushed(area, box.SizeZ()));
    } else if (IsPushedUp(element)) {
        // Without the holes of a wall, which are openings
        items.push_back(Pushed(Profile(element.form->footprint, box, element.form->section.name), box.SizeZ()));
    } else if (element.type == IfcElementType::Beam && element.form && !element.form->section.IsEmpty()) {
        items.push_back(AlongLine(*element.form, box));
    } else {
        items = Triangles(ShapeOf(element), box);
        kind = "Tessellation";
    }
    if (element.color && items.size() == 1) {
        Paint(items.front(), *element.color);
    }
    const int body = Add("IFCSHAPEREPRESENTATION", Ref(body_) + ",'Body','" + kind + "'," + Refs(items));
    return Ref(Add("IFCPRODUCTDEFINITIONSHAPE", "$,$," + Refs({body})));
}

const IfcWriter::Written& IfcWriter::PlaceOf(const IfcElement& element) const {
    const auto level = levels_.find(element.levelGlobalId);
    return level == levels_.end() ? building_ : level->second;
}

Vec3 IfcWriter::Within(const Written& place, const Aabb3& box) {
    return {box.min.x, box.min.y, box.min.z - place.elevation};
}

std::string IfcWriter::BehindShape(const IfcElement& element) {
    const Aabb3& box = element.bounds;
    const auto point = element.ifcClass.find('.');
    const std::string kind = point == std::string::npos ? "$" : "." + element.ifcClass.substr(point + 1) + ".";
    if (element.type == IfcElementType::Space) {
        return "$,.ELEMENT.,$,$";
    }
    if (IsHeld(element)) {
        const double width = std::max(box.SizeX(), box.SizeY());
        return std::string("$,") + (box.SizeZ() > 0.0 ? StepReal(box.SizeZ()) : "$") + "," + (width > 0.0 ? StepReal(width) : "$") + "," + kind + ",$,$";
    }
    if (element.type == IfcElementType::Rebar) {
        const auto bar = BarOf(element);
        return bar ? "$,$," + StepReal(bar->diameter) + "," + StepReal(bar->area) + "," + StepReal(bar->length) + "," + kind + ",$" : "$,$,$,$,$," + kind + ",$";
    }
    return element.type == IfcElementType::Ceiling ? "$,.CEILING." : "$,$";
}

void IfcWriter::WriteElement(const IfcElement& element, ElementBlock& block) {
    const Aabb3& box = element.bounds;
    const Written& place = PlaceOf(element);
    const std::string shape = Shape(element, box, IsPlainBox(element));
    const int placement = Placement(place.placement, Within(place, box));
    std::string values = Root("element", element.globalId, element.name) + ",$," + Ref(placement) + "," + shape;
    const bool space = element.type == IfcElementType::Space;
    const bool hasClass = !element.ifcClass.empty() && TypeFor(EntityOf(element.ifcClass)) == element.type;
    const auto known = hasClass ? AfterTag(element.ifcClass) : std::nullopt;
    const std::string entity = known ? std::string(EntityOf(element.ifcClass)) : ToIfcEntityName(element.type);
    const int step = Add(entity.c_str(), values + (known && !IsHeld(element) && element.type != IfcElementType::Rebar ? ",$" + *known : "," + BehindShape(element)));
    block.step = step;

    std::map<std::string, std::string> own{{"Discipline", ToDisciplineLabel(element.discipline)},
                                           {"Phase", ToPhaseLabel(element.phase)}};
    if (levels_.find(element.levelGlobalId) == levels_.end()) {
        own["Level"] = element.levelGlobalId;
    }
    if (hasClass && !known) {
        own["Class"] = element.ifcClass;
    }
    if (element.form && element.type != IfcElementType::Rebar) { // The shape of a bar has its line.
        own.merge(TextOf(*element.form));
    }
    if (space) {
        own["Material"] = element.materialName; // IFC gives a space no material
    }
    if (!block.hasType) {
        own["FamilyType"] = element.familyTypeId;
    }
    if (!IsHeld(element)) {
        own["Host"] = element.hostGlobalId;
    }
    if (shape == "$") {
        own["Bounds"] = StepReal(box.min.x) + " " + StepReal(box.min.y) + " " + StepReal(box.min.z) + " " + StepReal(box.max.x) + " " +
                        StepReal(box.max.y) + " " + StepReal(box.max.z);
    }
    AddOwn(step, element.globalId, own);
    for (const int set : SortedSets(step, element.properties, ClassOf(element))) {
        Relation("IFCRELDEFINESBYPROPERTIES", set, Refs({step}) + "," + Ref(set));
    }
    AddQuantities(step, element);
}

void IfcWriter::WriteOpening(const IfcElement& element) {
    if (!IsHeld(element) || element.hostGlobalId.empty()) {
        return;
    }
    const int step = elements_.at(element.globalId).first;
    const auto host = elements_.find(element.hostGlobalId);
    if (host == elements_.end() || host->second.second || host->second.first == step) {
        AddProperties(step, "SPARK3D_Host", {{"Host", element.hostGlobalId}});
        return;
    }
    // A little deeper than the wall, so that no skin is left
    IfcElement hole = element;
    if (hole.form && !IsPlainBox(hole)) {
        hole.form->width += 0.02;
        SetForm(hole, *hole.form);
    } else {
        const bool thinX = hole.bounds.SizeX() < hole.bounds.SizeY();
        (thinX ? hole.bounds.min.x : hole.bounds.min.y) -= 0.01;
        (thinX ? hole.bounds.max.x : hole.bounds.max.y) += 0.01;
    }
    const Aabb3& box = hole.bounds;
    const Written& place = PlaceOf(element);
    const std::string shape = Shape(hole, box, !hole.form || IsPlainBox(hole));
    const int placement = Placement(place.placement, Within(place, box));
    const int opening = Add("IFCOPENINGELEMENT", Root("opening", element.globalId, "Opening") + ",$," + Ref(placement) + "," + shape +
                                                     ",$,.OPENING.");
    Relation("IFCRELVOIDSELEMENT", opening, Ref(host->second.first) + "," + Ref(opening));
    Relation("IFCRELFILLSELEMENT", opening, Ref(opening) + "," + Ref(step));
}

} // namespace spark3d::bim
