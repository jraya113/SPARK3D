#include "ifc_classes.hpp"
#include "ifc_file.hpp"
#include "ifc_quantities.hpp"
#include "ifc_text.hpp"
#include "ifc_values.hpp"
#include "run_joints.hpp"
#include "spark3d/bim/building_text.hpp"
#include "spark3d/bim/design_options.hpp"
#include "spark3d/bim/shared_building.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/steel_sections.hpp"
#include "wall_tops.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace spark3d::bim {

namespace {

bool IsHeld(const IfcElement& element) {
    return element.type == IfcElementType::Door || element.type == IfcElementType::Window;
}

/// Everything that is written once stays, with its step numbers, until it changes. What refers to many parts comes at the
/// end of the file and is written each time.
class Writer {
public:
    /// With quantities, which other programs count with. SPARK3D itself has no need of them.
    explicit Writer(bool hasQuantities = false) : hasQuantities_(hasQuantities) {}

    std::string Run(const IfcDocument& document) {
        document_ = &document;
        ++run_;
        if (document.ProjectName() != name_ || document.Levels() != storeys_ || document.Homes() != homes_ || project_.empty() || !AreIdsUnique()) {
            *this = Writer(hasQuantities_);
            run_ = 1; // 0 stands for never
            document_ = &document;
            name_ = document.ProjectName();
            storeys_ = document.Levels();
            homes_ = document.Homes();
            WriteProject();
            project_ = std::exchange(data_, {});
        }
        std::size_t size = project_.size();
        const auto amounts = hasQuantities_ ? std::make_unique<PartAmounts>(document) : nullptr;
        amounts_ = amounts.get();
        for (const auto& system : document.Systems()) {
            if (system.kind.starts_with("IFCELEMENTASSEMBLY")) {
                assemblies_.insert(system.id);
            }
        }
        for (const auto& type : document.FamilyTypes()) {
            size += Keep(typeBlocks_[type.typeId], type, false, [&](TypeBlock& block) { WriteType(type, block); });
            if (!type.layers.empty()) {
                layered_[typeBlocks_[type.typeId].step].first = type.layers;
            }
        }
        for (const auto& element : document.Elements()) {
            const auto type = typeBlocks_.find(element.familyTypeId);
            const bool hasType = type != typeBlocks_.end() && type->second.run == run_ && type->second.value.category == element.type;
            auto& block = blocks_[element.globalId];
            size += Keep(block, element, hasType, [&](ElementBlock& made) { WriteElement(element, made); });
            Note(element, block, hasType ? &type->second : nullptr);
        }
        Forget(typeBlocks_);
        Forget(blocks_);

        const int last = last_;
        inTail_ = true;
        for (const auto& element : document.Elements()) {
            WriteOpening(element);
        }
        WriteGrid();
        WriteSystems();
        WriteRelations();
        std::string out = "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION(('ViewDefinition [notYetAssigned]'),'2;1');\nFILE_NAME('','" + Now() +
                          "',(''),(''),'SPARK3D','SPARK3D','');\nFILE_SCHEMA(('IFC4'));\nENDSEC;\nDATA;\n";
        out.reserve(size + data_.size() + 1000);
        out += project_;
        out += styles_;
        for (const auto& type : document.FamilyTypes()) {
            Append(out, typeBlocks_[type.typeId]);
        }
        for (const auto& element : document.Elements()) {
            Append(out, blocks_[element.globalId]);
        }
        out += data_;
        out += "ENDSEC;\nEND-ISO-10303-21;\n";
        EndTail(last);
        return out;
    }

private:
    struct Written {
        int step = 0;
        int placement = 0; // Of the storey that it is in
        double elevation = 0.0;
    };

    /// The text of one part or type, and what it was written from
    template <typename Value>
    struct Block {
        Value value{};
        bool hasType = false;
        std::string text;
        std::vector<std::string> ids;
        int step = 0;
        unsigned run = 0;   // That needed it last
        unsigned added = 0; // Whose file has it already
    };
    using TypeBlock = Block<IfcFamilyType>;
    using ElementBlock = Block<IfcElement>;

    [[nodiscard]] bool AreIdsUnique() const {
        std::unordered_set<std::string_view> parts;
        for (const auto& each : document_->Elements()) {
            if (!parts.insert(each.globalId).second) {
                return false;
            }
        }
        return true;
    }

    /// Writes the block again when it is not from this value. Gives back its size.
    template <typename Value, typename Write>
    std::size_t Keep(Block<Value>& block, const Value& value, bool hasType, const Write& write) {
        // Two parts with one ID can't share a block. Both are written then, one after the other.
        const bool isTwice = block.run == run_;
        if (isTwice || block.text.empty() || block.hasType != hasType || !(block.value == value)) {
            const std::string before = isTwice ? block.text : std::string();
            if (!isTwice) {
                for (const auto& id : block.ids) {
                    ids_.erase(id);
                }
                block.ids.clear();
            }
            block.value = value;
            block.hasType = hasType;
            const std::size_t first = ownIds_.size();
            write(block);
            block.ids.insert(block.ids.end(), ownIds_.begin() + static_cast<std::ptrdiff_t>(first), ownIds_.end());
            ownIds_.clear();
            block.text = before + std::exchange(data_, {});
        }
        block.run = run_;
        return block.text.size();
    }

    template <typename Blocks>
    void Forget(Blocks& blocks) {
        for (auto at = blocks.begin(); at != blocks.end();) {
            if (at->second.run == run_) {
                ++at;
                continue;
            }
            for (const auto& id : at->second.ids) {
                ids_.erase(id);
            }
            at = blocks.erase(at);
        }
    }

    template <typename Value>
    void Append(std::string& out, Block<Value>& block) const {
        if (block.added != run_) {
            out += block.text;
            block.added = run_;
        }
    }

    /// Forgets what is written each time, and gives its step numbers free
    void EndTail(int last) {
        last_ = last;
        inTail_ = false;
        data_.clear();
        tailIds_.clear();
        for (auto* each : {&inside_, &spaces_, &ofType_}) {
            each->clear();
        }
        materials_.clear();
        layered_.clear();
        materialSteps_.clear();
        elements_.clear();
        systems_.clear();
        assemblies_.clear();
        document_ = nullptr;
        amounts_ = nullptr;
    }

    /// What the relations at the end need to know about a part
    void Note(const IfcElement& element, const ElementBlock& block, const TypeBlock* type) {
        const bool space = element.type == IfcElementType::Space;
        const int place = PlaceOf(element).step;
        elements_.emplace(element.globalId, std::pair{block.step, space});
        bool isInside = true;
        for (const auto& id : element.systems) {
            const bool isAssembly = assemblies_.contains(id);
            if (isAssembly && !isInside) {
                continue; // A part is in one assembly only.
            }
            auto& system = systems_[id];
            system.place = system.members.empty() ? place : system.place;
            system.members.push_back(block.step);
            isInside = isInside && !isAssembly;
        }
        if (isInside) {
            (space ? spaces_ : inside_)[place].push_back(block.step);
        }
        if (type && !type->value.layers.empty() && type->value.materialName == element.materialName) {
            layered_[type->step].second.push_back(block.step);
        } else if (!space && !element.materialName.empty()) {
            materials_[element.materialName].push_back(block.step);
        }
        if (type) {
            ofType_[type->step].push_back(block.step);
        }
    }

    int Add(const char* type, const std::string& values) {
        data_ += Ref(++last_) + "=" + type + "(" + values + ");\n";
        return last_;
    }

    /// The first values that every object has. An ID that IFC does not know becomes one that it knows.
    std::string Root(const std::string& kind, const std::string& id, const std::string& name) {
        std::string ifc = IsIfcId(id) ? id : IfcIdFor(kind + ":" + id);
        for (int i = 2; ids_.contains(ifc) || tailIds_.contains(ifc); ++i) {
            ifc = IfcIdFor(kind + ":" + id + ":" + std::to_string(i));
        }
        (inTail_ ? tailIds_ : ids_).insert(ifc);
        if (!inTail_) {
            ownIds_.push_back(ifc);
        }
        return "'" + ifc + "',$," + OptionalText(name) + ",$";
    }

    int Relation(const char* type, int from, const std::string& values) {
        return Add(type, Root(type, std::to_string(from), "") + "," + values);
    }

    int Point(const Vec3& p) {
        return Add("IFCCARTESIANPOINT", "(" + StepReal(p.x) + "," + StepReal(p.y) + "," + StepReal(p.z) + ")");
    }

    int Placement(int within, const Vec3& at) {
        const int axes = Add("IFCAXIS2PLACEMENT3D", Ref(Point(at)) + ",$,$");
        return Add("IFCLOCALPLACEMENT", (within != 0 ? Ref(within) : "$") + "," + Ref(axes));
    }

    std::vector<int> WriteUnits() {
        std::vector<int> units;
        std::map<std::string_view, int> simple;
        for (const auto& unit : WrittenUnits()) {
            if (!unit.name.empty()) {
                const std::string prefix = unit.prefix.empty() ? "$" : "." + std::string(unit.prefix) + ".";
                units.push_back(Add("IFCSIUNIT", "*,." + std::string(unit.kind) + ".," + prefix + ",." + std::string(unit.name) + "."));
                simple[unit.name] = units.back();
            }
        }
        simple["KELVIN"] = Add("IFCSIUNIT", "*,.THERMODYNAMICTEMPERATUREUNIT.,$,.KELVIN.");
        for (const auto& unit : WrittenUnits()) {
            std::vector<int> parts;
            for (const auto& part : unit.parts) {
                if (part.exponent != 0) {
                    parts.push_back(Add("IFCDERIVEDUNITELEMENT", Ref(simple.at(part.name)) + "," + std::to_string(part.exponent)));
                }
            }
            if (!parts.empty()) {
                units.push_back(Add("IFCDERIVEDUNIT", Refs(parts) + ",." + std::string(unit.kind) + ".,$"));
            }
        }
        return units;
    }

    /// Degrees, minutes, seconds and millionths of a second, all with the same sign
    static std::string Angle(double degrees) {
        long long rest = std::llround(degrees * 3600.0 * 1e6);
        std::string out;
        for (const long long unit : {3600000000LL, 60000000LL, 1000000LL, 1LL}) {
            out += (out.empty() ? "(" : ",") + std::to_string(rest / unit);
            rest %= unit;
        }
        return out + ")";
    }

    void WriteProject() {
        const int assigned = Add("IFCUNITASSIGNMENT", Refs(WriteUnits()));
        const int axes = Add("IFCAXIS2PLACEMENT3D", Ref(Point({})) + ",$,$");
        const auto& place = document_->Site();
        std::string north = "$";
        if (place && place->north != 0.0) {
            const double turn = place->north * std::numbers::pi / 180.0;
            north = Ref(Add("IFCDIRECTION", "(" + StepReal(std::sin(turn)) + "," + StepReal(std::cos(turn)) + ")"));
        }
        context_ = Add("IFCGEOMETRICREPRESENTATIONCONTEXT", "$,'Model',3,1.E-05," + Ref(axes) + "," + north);
        body_ = Add("IFCGEOMETRICREPRESENTATIONSUBCONTEXT", "'Body','Model',*,*,*,*," + Ref(context_) + ",$,.MODEL_VIEW.,$");
        up_ = Add("IFCDIRECTION", "(0.,0.,1.)");

        const std::string& name = document_->ProjectName();
        const int project = Add("IFCPROJECT", Root("project", name, name) + ",$,$,$," + Refs({context_}) + "," + Ref(assigned));
        const int sitePlacement = Placement(0, {});
        const int site = Add("IFCSITE", Root("site", name, "Site") + ",$," + Ref(sitePlacement) + ",$,$,.ELEMENT.," + (place ? Angle(place->latitude) + "," + Angle(place->longitude) : "$,$") + ",$,$,$");
        building_.placement = Placement(sitePlacement, {});
        building_.step = Add("IFCBUILDING", Root("building", name, name) + ",$," + Ref(building_.placement) + ",$,$,.ELEMENT.,$,$,$");
        Relation("IFCRELAGGREGATES", project, Ref(project) + "," + Refs({site}));
        Relation("IFCRELAGGREGATES", site, Ref(site) + "," + Refs({building_.step}));

        std::vector<int> storeys;
        for (const auto& level : document_->Levels()) {
            Written written;
            written.elevation = level.elevationMeters;
            written.placement = Placement(building_.placement, {0.0, 0.0, level.elevationMeters});
            written.step = Add("IFCBUILDINGSTOREY", Root("level", level.globalId, level.name) + ",$," + Ref(written.placement) +
                                                        ",$,$,.ELEMENT.," + StepReal(level.elevationMeters));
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

    /// The properties of a part or a type, each in the set that it came from
    std::vector<int> SortedSets(int owner, const std::map<std::string, std::string>& properties, const std::string& entity) {
        const auto homes = homes_.find(entity);
        std::map<std::string, std::string> others;
        std::map<std::pair<std::string, bool>, std::vector<int>> sets; // By their name, and whether they hold quantities
        for (const auto& [key, value] : properties) {
            const auto* home = homes == homes_.end() ? nullptr : FindHome(homes->second, key);
            if (!home || home->set.empty()) {
                others.emplace(key, value);
            } else if (const auto written = WriteProperty(*home, value); !written.entity.empty() && !value.empty()) {
                sets[{home->set, IsQuantity(*home)}].push_back(Add(written.entity.c_str(), written.values));
            }
        }
        std::vector<int> out;
        for (const auto& [set, ids] : sets) {
            const std::string root = Root(set.first + (set.second ? "#" : ""), std::to_string(owner), set.first);
            out.push_back(set.second ? Add("IFCELEMENTQUANTITY", root + ",$," + Refs(ids)) : Add("IFCPROPERTYSET", root + "," + Refs(ids)));
        }
        if (const int set = PropertySet(kPropertiesSet, owner, others); set != 0) {
            out.push_back(set);
        }
        return out;
    }

    static const PropertyHome* FindHome(const std::map<std::string, PropertyHome>& homes, const std::string& key) {
        const auto found = homes.find(key);
        return found == homes.end() ? nullptr : &found->second;
    }

    void AddQuantities(int owner, const IfcElement& element) {
        const auto homes = homes_.find(ClassOf(element));
        const bool hasForeign = homes != homes_.end() && std::any_of(element.properties.begin(), element.properties.end(), [&](const auto& each) {
            const auto* home = FindHome(homes->second, each.first);
            return home && IsQuantity(*home);
        });
        if (hasForeign || !amounts_) {
            return;
        }
        const auto quantities = QuantitiesOf(element, *amounts_);
        std::vector<int> ids;
        for (const auto& each : quantities.values) {
            const auto written = WriteProperty({quantities.set, each.name, each.measure}, StepReal(each.value));
            ids.push_back(Add(written.entity.c_str(), written.values));
        }
        if (!ids.empty()) {
            const int set = Add("IFCELEMENTQUANTITY", Root("quantities", std::to_string(owner), quantities.set) + ",'" + kOwnMethod + "'," + Refs(ids));
            Relation("IFCRELDEFINESBYPROPERTIES", set, Refs({owner}) + "," + Ref(set));
        }
    }

    void AddOwn(int owner, const std::string& id, std::map<std::string, std::string> properties) {
        if (!IsIfcId(id)) {
            properties["Id"] = id;
        }
        AddProperties(owner, kOwnSet, properties);
    }

    void WriteType(const IfcFamilyType& type, TypeBlock& block) {
        std::map<std::string, std::string> own{{"Family", type.familyName},
                                               {"Type", type.typeName},
                                               {"Material", type.materialName},
                                               {"FireRating", type.fireRating},
                                               {"Width", StepReal(type.defaultWidthOrThicknessM)},
                                               {"Height", StepReal(type.defaultHeightOrDepthM)},
                                               {"CostPerM3", StepReal(type.unitCostPerM3)},
                                               {"ThermalRValue", StepReal(type.thermalRValue)}};
        if (!IsIfcId(type.typeId)) {
            own["Id"] = type.typeId;
        }
        own.merge(TextOf(type.section));
        const auto known = type.ifcClass.empty() || TypeFor(EntityOf(type.ifcClass)) != type.category ? std::nullopt : bim::AfterTypeName(type.ifcClass);
        if (!type.ifcClass.empty() && !known) {
            own["Class"] = type.ifcClass;
        }
        std::vector<int> sets = SortedSets(last_ + 1, type.properties, kTypeHomes);
        if (hasQuantities_ && !type.fireRating.empty()) { // For other programs
            const auto home = FireRatingHome(homes_, type.category);
            const auto value = WriteProperty(home, type.fireRating);
            sets.push_back(Add("IFCPROPERTYSET", Root(home.set + "!", type.typeId, home.set) + "," + Refs({Add(value.entity.c_str(), value.values)})));
        }
        sets.insert(sets.begin(), PropertySet(kOwnSet, last_ + 1, own));
        std::string name = type.familyName + (type.typeName.empty() ? "" : ":" + type.typeName);
        name = name.empty() ? type.typeId : name;
        const std::string start = Root("type", type.typeId, name.empty() ? "Type" : name) + ",$," + Refs(sets) + ",$,$,$";
        const std::string entity = (known ? std::string(EntityOf(type.ifcClass)) : ToIfcEntityName(type.category)) + "TYPE";
        block.step = Add(entity.c_str(), start + (known ? *known : AfterTypeName(type.category)));
    }

    static std::string AfterTypeName(IfcElementType category) {
        switch (category) {
        case IfcElementType::Ceiling:
            return ",.CEILING.";
        case IfcElementType::Door:
        case IfcElementType::Window:
            return ",.NOTDEFINED.,.NOTDEFINED.,$,$";
        case IfcElementType::Space:
            return ",.NOTDEFINED.,$";
        case IfcElementType::Rebar:
            return ",.NOTDEFINED.,$,$,$,$,$,$";
        default:
            return ",.NOTDEFINED.";
        }
    }

    int Pushed(int area, double height) { return Add("IFCEXTRUDEDAREASOLID", Ref(area) + ",$," + Ref(up_) + "," + StepReal(height)); }

    /// An area with any outline, seen from the lowest corner of the box
    int Profile(const std::vector<std::vector<Vec3>>& loops, const Aabb3& box, const std::string& name = {}) {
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

    /// The section of a beam that is pushed along its line
    int AlongLine(const PartForm& form, const Aabb3& box) {
        const auto at = FrameOf(form);
        const auto way = [&](const Vec3& p) { return Add("IFCDIRECTION", "(" + StepReal(p.x) + "," + StepReal(p.y) + "," + StepReal(p.z) + ")"); };
        const int start = Point({at.start.x - box.min.x, at.start.y - box.min.y, at.start.z - box.min.z});
        const int along = way(at.along);
        const int place = Add("IFCAXIS2PLACEMENT3D", Ref(start) + "," + Ref(along) + "," + Ref(way(at.side)));
        return Add("IFCEXTRUDEDAREASOLID", Ref(Profile(form.section.edges, {}, form.section.name)) + "," + Ref(place) + "," + Ref(up_) + "," + StepReal(at.length));
    }

    static bool IsPushedUp(const IfcElement& element) {
        const bool isSpecial = element.type == IfcElementType::CurtainWall || (element.type == IfcElementType::Wall && element.properties.contains(kTopRoof));
        return !isSpecial && element.form && !element.form->footprint.empty() && !element.form->footprint.front().empty();
    }

    /// One set of faces for each color. They share their points.
    std::vector<int> Triangles(const ElementMesh& mesh, const Aabb3& box) {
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

    void Paint(int item, const PartColor& color) { Add("IFCSTYLEDITEM", Ref(item) + "," + Refs({StyleOf(color)}) + ",$"); }

    /// Many parts share a style. It stays in the text once it is there.
    int StyleOf(const PartColor& color) {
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

    /// The body as a box or an outline that is pushed up, or as triangles. "$" when there is none.
    std::string Shape(const IfcElement& element, const Aabb3& box, bool plain) {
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

    const Written& PlaceOf(const IfcElement& element) const {
        const auto level = levels_.find(element.levelGlobalId);
        return level == levels_.end() ? building_ : level->second;
    }

    static Vec3 Within(const Written& place, const Aabb3& box) {
        return {box.min.x, box.min.y, box.min.z - place.elevation};
    }

    /// What comes behind the shape: the tag, sizes and the predefined kind
    static std::string BehindShape(const IfcElement& element) {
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

    void WriteElement(const IfcElement& element, ElementBlock& block) {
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

    void WriteGrid() {
        if (document_->GridLines().empty()) {
            return;
        }
        std::vector<int> curves;
        std::array<std::vector<int>, 2> axes; // Along y, and along x
        const auto add = [&](const std::string& label, const Vec3& from, const Vec3& to) {
            const auto point = [&](const Vec3& p) { return Add("IFCCARTESIANPOINT", "(" + StepReal(p.x) + "," + StepReal(p.y) + ")"); };
            const int start = point(from);
            curves.push_back(Add("IFCPOLYLINE", Refs({start, point(to)})));
            const bool alongX = std::abs(to.x - from.x) > std::abs(to.y - from.y);
            axes[alongX ? 1 : 0].push_back(Add("IFCGRIDAXIS", OptionalText(label) + "," + Ref(curves.back()) + ",.T."));
        };
        for (const auto& line : document_->GridLines()) {
            add(line.label, line.start, line.end);
        }
        // IFC wants both directions. The line that is added for it has no name, and is not read again.
        const Vec3 at = document_->GridLines().front().start;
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

    void WriteSystems() {
        for (const auto& system : document_->Systems()) {
            const auto found = systems_.find(system.id);
            const bool isEmpty = found == systems_.end() || found->second.members.empty();
            if (isEmpty && !IsOptionPurpose(system.purpose) && !IsTeamPurpose(system.purpose)) {
                continue;
            }
            const std::string entity(EntityOf(system.kind));
            const std::string purpose = system.purpose.empty() ? "$" : StepText(system.purpose);
            const int step = Add(entity.c_str(), Root("system", system.id, system.name) + "," + purpose + AfterGroupName(system.kind));
            AddOwn(step, system.id, {});
            if (isEmpty) {
                continue;
            }
            const auto& [place, members] = found->second;
            if (assemblies_.contains(system.id)) {
                inside_[place].push_back(step);
                Relation("IFCRELAGGREGATES", step, Ref(step) + "," + Refs(members));
                continue;
            }
            Relation("IFCRELASSIGNSTOGROUP", step, Refs(members) + ",$," + Ref(step));
            if (entity != "IFCGROUP" && entity != "IFCZONE") {
                Relation("IFCRELSERVICESBUILDINGS", step, Ref(step) + "," + Refs({building_.step}));
            }
        }
    }

    std::string CategoryOf(const std::string& material) const {
        const auto& all = document_->MaterialCategories();
        const auto found = all.find(material);
        return found == all.end() ? "$" : StepText(found->second);
    }

    int MaterialStep(const std::string& name) {
        const auto found = materialSteps_.find(name);
        return found != materialSteps_.end() ? found->second : materialSteps_[name] = Add("IFCMATERIAL", StepText(name) + ",$," + CategoryOf(name));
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
        for (const auto& [type, use] : layered_) {
            std::vector<int> layers;
            for (const auto& layer : use.first) {
                layers.push_back(Add("IFCMATERIALLAYER", Ref(MaterialStep(layer.material)) + "," + StepReal(layer.thickness) + ",$,$,$,$,$"));
            }
            const int set = Add("IFCMATERIALLAYERSET", Refs(layers) + ",$,$");
            auto steps = use.second;
            steps.insert(steps.begin(), type);
            Relation("IFCRELASSOCIATESMATERIAL", set, Refs(steps) + "," + Ref(set));
        }
        for (const auto& [name, steps] : materials_) {
            const int material = MaterialStep(name);
            Relation("IFCRELASSOCIATESMATERIAL", material, Refs(steps) + "," + Ref(material));
        }
    }

    // --- What stays from one file to the next ---
    unsigned run_ = 0;
    std::string name_;
    std::vector<IfcLevel> storeys_;
    PropertyHomes homes_;
    bool hasQuantities_ = false;
    std::string styles_; // The text of the colors
    std::map<PartColor, int> styleSteps_;
    std::string project_; // Its text, with the storeys
    int last_ = 0;
    int context_ = 0;
    int body_ = 0;
    int up_ = 0;
    Written building_;
    std::map<std::string, Written> levels_;
    std::unordered_map<std::string, TypeBlock> typeBlocks_;
    std::unordered_map<std::string, ElementBlock> blocks_;
    std::unordered_set<std::string> ids_;

    // --- Only while a file is written ---
    const IfcDocument* document_ = nullptr;
    const PartAmounts* amounts_ = nullptr;
    std::string data_;
    struct Group {
        int place = 0; // Of its first part
        std::vector<int> members;
    };
    std::map<std::string, Group> systems_;
    std::set<std::string> assemblies_;
    bool inTail_ = false;
    std::unordered_set<std::string> tailIds_;
    std::vector<std::string> ownIds_; // Of the block that is written now
    std::map<std::string, std::pair<int, bool>> elements_; // And whether it is a space
    std::map<int, std::vector<int>> inside_;
    std::map<int, std::vector<int>> spaces_;
    std::map<int, std::vector<int>> ofType_;
    std::map<std::string, std::vector<int>> materials_;
    std::map<int, std::pair<std::vector<TypeLayer>, std::vector<int>>> layered_; // By the type: its layers and its parts
    std::map<std::string, int> materialSteps_;
};

} // namespace

struct BuildingText::Impl {
    Writer writer;
};

BuildingText::BuildingText() : impl_(std::make_unique<Impl>()) {}
BuildingText::~BuildingText() = default;
BuildingText::BuildingText(BuildingText&&) noexcept = default;
BuildingText& BuildingText::operator=(BuildingText&&) noexcept = default;

std::string BuildingText::Write(const IfcDocument& building) {
    return impl_->writer.Run(building);
}

std::string WriteIfc(const IfcDocument& document) {
    return Writer(true).Run(document);
}

} // namespace spark3d::bim
