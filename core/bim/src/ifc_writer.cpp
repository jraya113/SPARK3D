#include "ifc_file.hpp"
#include "spark3d/bim/element_shape.hpp"

#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace spark3d::bim {

namespace {

/// A number with a point, as STEP wants it
std::string Real(double value) {
    if (!std::isfinite(value)) {
        value = 0.0;
    }
    if (std::abs(value) < 1e6) {
        value = std::round(value * 1e9) / 1e9 + 0.0; // Without the noise of a subtraction, and without -0
    }
    std::array<char, 40> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    std::string out(buffer.data(), error == std::errc{} ? end : buffer.data());
    const auto exponent = out.find('e');
    if (out.find('.') == std::string::npos) {
        out.insert(exponent == std::string::npos ? out.size() : exponent, ".");
    }
    if (const auto at = out.find('e'); at != std::string::npos) {
        out[at] = 'E';
    }
    return out;
}

std::string Ref(int id) {
    return "#" + std::to_string(id);
}

std::string Refs(const std::vector<int>& ids) {
    std::string out = "(";
    for (const int id : ids) {
        out += (out.size() > 1 ? "," : "") + Ref(id);
    }
    return out + ")";
}

std::string Optional(const std::string& text) {
    return text.empty() ? "$" : StepText(text);
}

/// Today's date and time in UTC, as in 2026-01-31T12:00:00
std::string Now() {
    using namespace std::chrono;
    const auto now = floor<seconds>(system_clock::now());
    const auto day = floor<days>(now);
    const year_month_day date{day};
    const hh_mm_ss time{now - day};
    const auto two = [](long long value) { return (value < 10 ? "0" : "") + std::to_string(value); };
    return std::to_string(static_cast<int>(date.year())) + "-" + two(static_cast<unsigned>(date.month())) + "-" +
           two(static_cast<unsigned>(date.day())) + "T" + two(time.hours().count()) + ":" + two(time.minutes().count()) + ":" +
           two(time.seconds().count());
}

bool IsHeld(const IfcElement& element) {
    return element.type == IfcElementType::Door || element.type == IfcElementType::Window;
}

class Writer {
public:
    explicit Writer(const IfcDocument& document) : document_(document) {}

    std::string Run() {
        WriteProject();
        for (const auto& type : document_.FamilyTypes()) {
            WriteType(type);
        }
        for (const auto& element : document_.Elements()) {
            WriteElement(element);
        }
        for (const auto& element : document_.Elements()) {
            WriteOpening(element);
        }
        WriteGrid();
        WriteRelations();
        return "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION(('ViewDefinition [notYetAssigned]'),'2;1');\nFILE_NAME('','" + Now() +
               "',(''),(''),'SPARK3D','SPARK3D','');\nFILE_SCHEMA(('IFC4'));\nENDSEC;\nDATA;\n" + data_ +
               "ENDSEC;\nEND-ISO-10303-21;\n";
    }

private:
    struct Written {
        int step = 0;
        int placement = 0; // Of the storey that it is in
        double elevation = 0.0;
    };

    int Add(const char* type, const std::string& values) {
        data_ += Ref(++last_) + "=" + type + "(" + values + ");\n";
        return last_;
    }

    /// The first values that every object has. An ID that IFC does not know becomes one that it knows.
    std::string Root(const std::string& kind, const std::string& id, const std::string& name) {
        std::string ifc = IsIfcId(id) ? id : IfcIdFor(kind + ":" + id);
        for (int i = 2; !ids_.insert(ifc).second; ++i) {
            ifc = IfcIdFor(kind + ":" + id + ":" + std::to_string(i));
        }
        return "'" + ifc + "',$," + Optional(name) + ",$";
    }

    int Relation(const char* type, int from, const std::string& values) {
        return Add(type, Root(type, std::to_string(from), "") + "," + values);
    }

    int Point(const Vec3& p) {
        return Add("IFCCARTESIANPOINT", "(" + Real(p.x) + "," + Real(p.y) + "," + Real(p.z) + ")");
    }

    int Placement(int within, const Vec3& at) {
        const int axes = Add("IFCAXIS2PLACEMENT3D", Ref(Point(at)) + ",$,$");
        return Add("IFCLOCALPLACEMENT", (within != 0 ? Ref(within) : "$") + "," + Ref(axes));
    }

    void WriteProject() {
        const std::string units = Refs({Add("IFCSIUNIT", "*,.LENGTHUNIT.,$,.METRE."), Add("IFCSIUNIT", "*,.AREAUNIT.,$,.SQUARE_METRE."),
                                        Add("IFCSIUNIT", "*,.VOLUMEUNIT.,$,.CUBIC_METRE."),
                                        Add("IFCSIUNIT", "*,.PLANEANGLEUNIT.,$,.RADIAN.")});
        const int assigned = Add("IFCUNITASSIGNMENT", units);
        const int axes = Add("IFCAXIS2PLACEMENT3D", Ref(Point({})) + ",$,$");
        context_ = Add("IFCGEOMETRICREPRESENTATIONCONTEXT", "$,'Model',3,1.E-05," + Ref(axes) + ",$");
        body_ = Add("IFCGEOMETRICREPRESENTATIONSUBCONTEXT", "'Body','Model',*,*,*,*," + Ref(context_) + ",$,.MODEL_VIEW.,$");
        up_ = Add("IFCDIRECTION", "(0.,0.,1.)");

        const std::string& name = document_.ProjectName();
        const int project = Add("IFCPROJECT", Root("project", name, name) + ",$,$,$," + Refs({context_}) + "," + Ref(assigned));
        const int sitePlacement = Placement(0, {});
        const int site = Add("IFCSITE", Root("site", name, "Site") + ",$," + Ref(sitePlacement) + ",$,$,.ELEMENT.,$,$,$,$,$");
        building_.placement = Placement(sitePlacement, {});
        building_.step = Add("IFCBUILDING", Root("building", name, name) + ",$," + Ref(building_.placement) + ",$,$,.ELEMENT.,$,$,$");
        Relation("IFCRELAGGREGATES", project, Ref(project) + "," + Refs({site}));
        Relation("IFCRELAGGREGATES", site, Ref(site) + "," + Refs({building_.step}));

        std::vector<int> storeys;
        for (const auto& level : document_.Levels()) {
            Written written;
            written.elevation = level.elevationMeters;
            written.placement = Placement(building_.placement, {0.0, 0.0, level.elevationMeters});
            written.step = Add("IFCBUILDINGSTOREY", Root("level", level.globalId, level.name) + ",$," + Ref(written.placement) +
                                                        ",$,$,.ELEMENT.," + Real(level.elevationMeters));
            storeys.push_back(written.step);
            AddOwn(written.step, level.globalId, {});
            levels_.emplace(level.globalId, written);
        }
        if (!storeys.empty()) {
            Relation("IFCRELAGGREGATES", building_.step, Ref(building_.step) + "," + Refs(storeys));
        }
    }

    /// Without the empty ones. 0 when none is left.
    int PropertySet(const std::string& name, int owner, const std::map<std::string, std::string>& properties) {
        std::vector<int> ids;
        for (const auto& [key, value] : properties) {
            if (!key.empty() && !value.empty()) {
                ids.push_back(Add("IFCPROPERTYSINGLEVALUE", StepText(key) + ",$,IFCTEXT(" + StepText(value) + "),$"));
            }
        }
        return ids.empty() ? 0 : Add("IFCPROPERTYSET", Root(name, std::to_string(owner), name) + "," + Refs(ids));
    }

    void AddProperties(int owner, const std::string& name, const std::map<std::string, std::string>& properties) {
        if (const int set = PropertySet(name, owner, properties); set != 0) {
            Relation("IFCRELDEFINESBYPROPERTIES", set, Refs({owner}) + "," + Ref(set));
        }
    }

    void AddOwn(int owner, const std::string& id, std::map<std::string, std::string> properties) {
        if (!IsIfcId(id)) {
            properties["Id"] = id;
        }
        AddProperties(owner, kOwnSet, properties);
    }

    void WriteType(const IfcFamilyType& type) {
        std::map<std::string, std::string> own{{"Family", type.familyName},
                                               {"Type", type.typeName},
                                               {"Material", type.materialName},
                                               {"FireRating", type.fireRating},
                                               {"Width", Real(type.defaultWidthOrThicknessM)},
                                               {"Height", Real(type.defaultHeightOrDepthM)},
                                               {"CostPerM3", Real(type.unitCostPerM3)},
                                               {"ThermalRValue", Real(type.thermalRValue)}};
        if (!IsIfcId(type.typeId)) {
            own["Id"] = type.typeId;
        }
        const int set = PropertySet(kOwnSet, last_ + 1, own);
        std::string name = type.familyName + (type.typeName.empty() ? "" : ":" + type.typeName);
        name = name.empty() ? type.typeId : name;
        std::string values = Root("type", type.typeId, name.empty() ? "Type" : name) + ",$," + Refs({set}) + ",$,$,$,.NOTDEFINED.";
        if (type.category == IfcElementType::Door || type.category == IfcElementType::Window) {
            values += ",.NOTDEFINED.,$,$";
        } else if (type.category == IfcElementType::Space) {
            values = Root("type", type.typeId, name.empty() ? "Type" : name) + ",$," + Refs({set}) + ",$,$,$,.NOTDEFINED.,$";
        }
        const std::string entity = std::string(ToIfcEntityName(type.category)) + "TYPE";
        types_[type.typeId] = {Add(entity.c_str(), values), type.category};
    }

    /// The body as a box that is pushed up, or as triangles. "$" when there is none.
    std::string Shape(const IfcElement& element, const Aabb3& box, bool plain) {
        if (box.Volume() <= 0.0) {
            return "$";
        }
        int item = 0;
        if (plain) {
            const int middle = Add("IFCCARTESIANPOINT", "(" + Real(box.SizeX() / 2.0) + "," + Real(box.SizeY() / 2.0) + ")");
            const int axes = Add("IFCAXIS2PLACEMENT2D", Ref(middle) + ",$");
            const int area = Add("IFCRECTANGLEPROFILEDEF", ".AREA.,$," + Ref(axes) + "," + Real(box.SizeX()) + "," + Real(box.SizeY()));
            item = Add("IFCEXTRUDEDAREASOLID", Ref(area) + ",$," + Ref(up_) + "," + Real(box.SizeZ()));
        } else {
            const ElementMesh mesh = ShapeOf(element);
            std::string points;
            for (const auto& p : mesh.points) {
                points += (points.empty() ? "(" : ",(") + Real(p.x - box.min.x) + "," + Real(p.y - box.min.y) + "," +
                          Real(p.z - box.min.z) + ")";
            }
            std::string triangles;
            for (const auto& t : mesh.triangles) {
                triangles += (triangles.empty() ? "(" : ",(") + std::to_string(t[0] + 1) + "," + std::to_string(t[1] + 1) + "," +
                             std::to_string(t[2] + 1) + ")";
            }
            const int list = Add("IFCCARTESIANPOINTLIST3D", "(" + points + ")");
            item = Add("IFCTRIANGULATEDFACESET", Ref(list) + ",$,$,(" + triangles + "),$");
        }
        const int body =
            Add("IFCSHAPEREPRESENTATION", Ref(body_) + (plain ? ",'Body','SweptSolid'," : ",'Body','Tessellation',") + Refs({item}));
        return Ref(Add("IFCPRODUCTDEFINITIONSHAPE", "$,$," + Refs({body})));
    }

    const Written& PlaceOf(const IfcElement& element) const {
        const auto level = levels_.find(element.levelGlobalId);
        return level == levels_.end() ? building_ : level->second;
    }

    static Vec3 Within(const Written& place, const Aabb3& box) {
        return {box.min.x, box.min.y, box.min.z - place.elevation};
    }

    void WriteElement(const IfcElement& element) {
        const Aabb3& box = element.bounds;
        const Written& place = PlaceOf(element);
        const std::string shape = Shape(element, box, IsPlainBox(element));
        const int placement = Placement(place.placement, Within(place, box));
        std::string values = Root("element", element.globalId, element.name) + ",$," + Ref(placement) + "," + shape + ",$";
        const bool space = element.type == IfcElementType::Space;
        if (space) {
            values += ",.ELEMENT.,$,$";
        } else if (IsHeld(element)) {
            const double width = std::max(box.SizeX(), box.SizeY());
            values += "," + (box.SizeZ() > 0.0 ? Real(box.SizeZ()) : "$") + "," + (width > 0.0 ? Real(width) : "$") + ",$,$,$";
        } else {
            values += ",$";
        }
        const int step = Add(ToIfcEntityName(element.type), values);
        elements_.emplace(element.globalId, std::pair{step, space});
        (space ? spaces_ : inside_)[place.step].push_back(step);

        std::map<std::string, std::string> own{{"Discipline", ToDisciplineLabel(element.discipline)},
                                               {"Phase", ToPhaseLabel(element.phase)}};
        if (levels_.find(element.levelGlobalId) == levels_.end()) {
            own["Level"] = element.levelGlobalId;
        }
        if (space) {
            own["Material"] = element.materialName; // IFC gives a space no material
        } else if (!element.materialName.empty()) {
            materials_[element.materialName].push_back(step);
        }
        if (const auto type = types_.find(element.familyTypeId); type != types_.end() && type->second.second == element.type) {
            ofType_[type->second.first].push_back(step);
        } else {
            own["FamilyType"] = element.familyTypeId;
        }
        if (!IsHeld(element)) {
            own["Host"] = element.hostGlobalId;
        }
        if (shape == "$") {
            own["Bounds"] = Real(box.min.x) + " " + Real(box.min.y) + " " + Real(box.min.z) + " " + Real(box.max.x) + " " +
                            Real(box.max.y) + " " + Real(box.max.z);
        }
        AddOwn(step, element.globalId, own);
        AddProperties(step, kPropertiesSet, element.properties);
    }

    /// The hole in the wall that a door or a window is in
    void WriteOpening(const IfcElement& element) {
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
        Aabb3 box = element.bounds;
        const bool thinX = box.SizeX() < box.SizeY();
        (thinX ? box.min.x : box.min.y) -= 0.01;
        (thinX ? box.max.x : box.max.y) += 0.01;
        const Written& place = PlaceOf(element);
        const std::string shape = Shape(element, box, true);
        const int placement = Placement(place.placement, Within(place, box));
        const int opening = Add("IFCOPENINGELEMENT", Root("opening", element.globalId, "Opening") + ",$," + Ref(placement) + "," + shape +
                                                         ",$,.OPENING.");
        Relation("IFCRELVOIDSELEMENT", opening, Ref(host->second.first) + "," + Ref(opening));
        Relation("IFCRELFILLSELEMENT", opening, Ref(opening) + "," + Ref(step));
    }

    void WriteGrid() {
        if (document_.GridLines().empty()) {
            return;
        }
        std::vector<int> curves;
        std::array<std::vector<int>, 2> axes; // Along y, and along x
        const auto add = [&](const std::string& label, const Vec3& from, const Vec3& to) {
            const auto point = [&](const Vec3& p) { return Add("IFCCARTESIANPOINT", "(" + Real(p.x) + "," + Real(p.y) + ")"); };
            const int start = point(from);
            curves.push_back(Add("IFCPOLYLINE", Refs({start, point(to)})));
            const bool alongX = std::abs(to.x - from.x) > std::abs(to.y - from.y);
            axes[alongX ? 1 : 0].push_back(Add("IFCGRIDAXIS", Optional(label) + "," + Ref(curves.back()) + ",.T."));
        };
        for (const auto& line : document_.GridLines()) {
            add(line.label, line.start, line.end);
        }
        // IFC wants both directions. The line that is added for it has no name, and is not read again.
        const Vec3 at = document_.GridLines().front().start;
        if (axes[0].empty()) {
            add("", at, {at.x, at.y + 1.0, at.z});
        } else if (axes[1].empty()) {
            add("", at, {at.x + 1.0, at.y, at.z});
        }
        const int set = Add("IFCGEOMETRICCURVESET", Refs(curves));
        const int lines = Add("IFCSHAPEREPRESENTATION", Ref(context_) + ",'FootPrint','GeometricCurveSet'," + Refs({set}));
        const int shape = Add("IFCPRODUCTDEFINITIONSHAPE", "$,$," + Refs({lines}));
        const int placement = Placement(building_.placement, {0.0, 0.0, at.z});
        inside_[building_.step].push_back(Add("IFCGRID", Root("grid", "", "Grid") + ",$," + Ref(placement) + "," + Ref(shape) + "," +
                                                             Refs(axes[0]) + "," + Refs(axes[1]) + ",$,$"));
    }

    void WriteRelations() {
        for (const auto& [place, steps] : inside_) {
            Relation("IFCRELCONTAINEDINSPATIALSTRUCTURE", place, Refs(steps) + "," + Ref(place));
        }
        for (const auto& [place, steps] : spaces_) {
            Relation("IFCRELAGGREGATES", place, Ref(place) + "," + Refs(steps));
        }
        for (const auto& [type, steps] : ofType_) {
            Relation("IFCRELDEFINESBYTYPE", type, Refs(steps) + "," + Ref(type));
        }
        for (const auto& [name, steps] : materials_) {
            const int material = Add("IFCMATERIAL", StepText(name) + ",$,$");
            Relation("IFCRELASSOCIATESMATERIAL", material, Refs(steps) + "," + Ref(material));
        }
    }

    const IfcDocument& document_;
    std::string data_;
    int last_ = 0;
    int context_ = 0;
    int body_ = 0;
    int up_ = 0;
    Written building_;
    std::set<std::string> ids_;
    std::map<std::string, Written> levels_;
    std::map<std::string, std::pair<int, IfcElementType>> types_;
    std::map<std::string, std::pair<int, bool>> elements_; // And whether it is a space
    std::map<int, std::vector<int>> inside_;
    std::map<int, std::vector<int>> spaces_;
    std::map<int, std::vector<int>> ofType_;
    std::map<std::string, std::vector<int>> materials_;
};

} // namespace

std::string WriteIfc(const IfcDocument& document) {
    return Writer(document).Run();
}

} // namespace spark3d::bim
