// Writes a building as an IFC file.
#include "ifc_writer.hpp"

#include "ifc_file.hpp"
#include "ifc_text.hpp"
#include "spark3d/bim/building_text.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace spark3d::bim {

IfcWriter::IfcWriter(bool hasQuantities)
    : hasQuantities_(hasQuantities) {}

std::string IfcWriter::Run(const IfcDocument& document) {
    document_ = &document;
    ++run_;
    if (document.ProjectName() != name_ || document.Levels() != storeys_ || document.Homes() != homes_ || project_.empty() || !AreIdsUnique()) {
        *this = IfcWriter(hasQuantities_);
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
                      "',(''),(''),'" + std::string(kProgram) + "','" + kProgram + "','');\nFILE_SCHEMA(('IFC4'));\nENDSEC;\nDATA;\n";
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

bool IfcWriter::AreIdsUnique() const {
    std::unordered_set<std::string_view> parts;
    for (const auto& each : document_->Elements()) {
        if (!parts.insert(each.globalId).second) {
            return false;
        }
    }
    return true;
}

void IfcWriter::EndTail(int last) {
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

void IfcWriter::Note(const IfcElement& element, const ElementBlock& block, const TypeBlock* type) {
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

int IfcWriter::Add(const char* type, const std::string& values) {
    data_ += Ref(++last_) + "=" + type + "(" + values + ");\n";
    return last_;
}

std::string IfcWriter::Root(const std::string& kind, const std::string& id, const std::string& name) {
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

int IfcWriter::Relation(const char* type, int from, const std::string& values) {
    return Add(type, Root(type, std::to_string(from), "") + "," + values);
}

int IfcWriter::Point(const Vec3& p) {
    return Add("IFCCARTESIANPOINT", "(" + StepReal(p.x) + "," + StepReal(p.y) + "," + StepReal(p.z) + ")");
}

int IfcWriter::Placement(int within, const Vec3& at) {
    const int axes = Add("IFCAXIS2PLACEMENT3D", Ref(Point(at)) + ",$,$");
    return Add("IFCLOCALPLACEMENT", (within != 0 ? Ref(within) : "$") + "," + Ref(axes));
}

struct BuildingText::Impl {
    IfcWriter writer;
};

BuildingText::BuildingText() : impl_(std::make_unique<Impl>()) {}
BuildingText::~BuildingText() = default;
BuildingText::BuildingText(BuildingText&&) noexcept = default;
BuildingText& BuildingText::operator=(BuildingText&&) noexcept = default;

std::string BuildingText::Write(const IfcDocument& building) {
    return impl_->writer.Run(building);
}

std::string WriteIfc(const IfcDocument& document) {
    return IfcWriter(true).Run(document);
}

} // namespace spark3d::bim
