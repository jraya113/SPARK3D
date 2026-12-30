#include "spark3d/bim/ifc_document.hpp"

#include "ifc_file.hpp"
#include "spark3d/bim/element_shape.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>

namespace spark3d::bim {

namespace {

/// The first entity that the value refers to and that is not there, or 0
int MissingIn(const StepFile& step, const StepValue& value) {
    if (value.kind == StepValue::Kind::Reference && step.TypeOf(value.id).empty()) {
        return value.id;
    }
    for (const auto& item : value.items) {
        if (const int missing = MissingIn(step, item); missing != 0) {
            return missing;
        }
    }
    return 0;
}

} // namespace

IfcDocument::IfcDocument(std::string projectName)
    : projectName_(std::move(projectName)) {}

void IfcDocument::AddLevel(const IfcLevel& level) {
    levels_.push_back(level);
}

bool IfcDocument::UpdateLevel(const IfcLevel& updated) {
    for (auto& lvl : levels_) {
        if (lvl.globalId == updated.globalId) {
            lvl = updated;
            return true;
        }
    }
    return false;
}

bool IfcDocument::RemoveLevel(std::string_view globalId) {
    const std::size_t before = levels_.size();
    std::erase_if(levels_, [&](const IfcLevel& lvl) { return lvl.globalId == globalId; });
    return levels_.size() != before;
}

std::optional<IfcLevel> IfcDocument::FindLevel(std::string_view globalId) const {
    for (const auto& lvl : levels_) {
        if (lvl.globalId == globalId) return lvl;
    }
    return std::nullopt;
}

void IfcDocument::AddGridLine(const IfcGridLine& grid) {
    grids_.push_back(grid);
}

bool IfcDocument::RemoveGridLine(std::string_view label) {
    const std::size_t before = grids_.size();
    std::erase_if(grids_, [&](const IfcGridLine& g) { return g.label == label; });
    return grids_.size() != before;
}

void IfcDocument::AddFamilyType(const IfcFamilyType& familyType) {
    for (auto& ft : familyTypes_) {
        if (ft.typeId == familyType.typeId) {
            ft = familyType;
            return;
        }
    }
    familyTypes_.push_back(familyType);
}

bool IfcDocument::UpdateFamilyType(const IfcFamilyType& updated, bool propagateToInstances) {
    for (auto& ft : familyTypes_) {
        if (ft.typeId == updated.typeId) {
            ft = updated;
            if (propagateToInstances) {
                (void)PropagateFamilyType(updated.typeId);
            }
            return true;
        }
    }
    return false;
}

std::optional<IfcFamilyType> IfcDocument::FindFamilyType(std::string_view typeId) const {
    for (const auto& ft : familyTypes_) {
        if (ft.typeId == typeId) return ft;
    }
    return std::nullopt;
}

int IfcDocument::PropagateFamilyType(std::string_view typeId) {
    const auto ft = FindFamilyType(typeId);
    if (!ft) return 0;
    int updatedCount = 0;
    for (auto& el : elements_) {
        if (el.familyTypeId == typeId) {
            if (!ft->materialName.empty()) {
                el.materialName = ft->materialName;
            }
            if (!ft->fireRating.empty()) {
                el.properties["FireRating"] = ft->fireRating;
            }
            if (ft->thermalRValue > 0.0) {
                std::ostringstream oss;
                oss << std::fixed << std::setprecision(2) << ft->thermalRValue;
                el.properties["ThermalRValue"] = oss.str();
            }
            el.properties["Family"] = ft->familyName;
            el.properties["TypeName"] = ft->typeName;
            ++updatedCount;
        }
    }
    return updatedCount;
}

void IfcDocument::AddElement(const IfcElement& element) {
    elements_.push_back(element);
}

bool IfcDocument::UpdateElement(const IfcElement& updated) {
    for (auto& el : elements_) {
        if (el.globalId == updated.globalId) {
            el = updated;
            return true;
        }
    }
    return false;
}

bool IfcDocument::RemoveElement(std::string_view globalId, bool cascadeHosted) {
    const std::size_t before = elements_.size();
    std::erase_if(elements_, [&](const IfcElement& el) {
        return el.globalId == globalId || (cascadeHosted && el.hostGlobalId == globalId);
    });
    return elements_.size() != before;
}

std::optional<IfcElement> IfcDocument::FindElement(std::string_view globalId) const {
    for (const auto& el : elements_) {
        if (el.globalId == globalId) return el;
    }
    return std::nullopt;
}

std::vector<IfcElement> IfcDocument::FilterElements(
    std::optional<std::string_view> levelGlobalId,
    std::optional<IfcDiscipline> discipline,
    const SectionBox3D& sectionBox) const {
    std::vector<IfcElement> out;
    for (const auto& el : elements_) {
        if (levelGlobalId && el.levelGlobalId != *levelGlobalId) continue;
        if (discipline && el.discipline != *discipline) continue;
        if (sectionBox.enabled && !el.bounds.Intersects(sectionBox.bounds)) continue;
        out.push_back(el);
    }
    return out;
}

std::vector<ClashIssue> IfcDocument::DetectClashes(
    bool crossDisciplineOnly,
    double clearanceToleranceMeters) const {
    std::vector<ClashIssue> clashes;
    int idx = 1;
    for (std::size_t i = 0; i < elements_.size(); ++i) {
        const auto& a = elements_[i];
        if (a.type == IfcElementType::Space) continue;
        for (std::size_t j = i + 1; j < elements_.size(); ++j) {
            const auto& b = elements_[j];
            if (b.type == IfcElementType::Space) continue;
            if (a.hostGlobalId == b.globalId || b.hostGlobalId == a.globalId) continue;
            if (crossDisciplineOnly && a.discipline == b.discipline) continue;
            if (!a.bounds.Intersects(b.bounds, clearanceToleranceMeters)) continue;

            const double ox = std::min(a.bounds.max.x, b.bounds.max.x) - std::max(a.bounds.min.x, b.bounds.min.x);
            const double oy = std::min(a.bounds.max.y, b.bounds.max.y) - std::max(a.bounds.min.y, b.bounds.min.y);
            const double oz = std::min(a.bounds.max.z, b.bounds.max.z) - std::max(a.bounds.min.z, b.bounds.min.z);
            const double pen = std::max(0.0, std::min({ox, oy, oz}));

            ClashIssue issue;
            issue.id = "CLASH-" + std::to_string(idx++);
            issue.elementAGlobalId = a.globalId;
            issue.elementBGlobalId = b.globalId;
            issue.elementAName = a.name;
            issue.elementBName = b.name;
            issue.disciplineA = a.discipline;
            issue.disciplineB = b.discipline;
            issue.penetrationDepthMeters = pen;
            issue.midpoint = {
                (std::max(a.bounds.min.x, b.bounds.min.x) + std::min(a.bounds.max.x, b.bounds.max.x)) * 0.5,
                (std::max(a.bounds.min.y, b.bounds.min.y) + std::min(a.bounds.max.y, b.bounds.max.y)) * 0.5,
                (std::max(a.bounds.min.z, b.bounds.min.z) + std::min(a.bounds.max.z, b.bounds.max.z)) * 0.5,
            };
            std::ostringstream desc;
            desc << ToDisciplineLabel(a.discipline) << " (" << a.name << ") clashes with "
                 << ToDisciplineLabel(b.discipline) << " (" << b.name << ") depth="
                 << std::fixed << std::setprecision(3) << pen << " m";
            issue.description = desc.str();
            clashes.push_back(std::move(issue));
        }
    }
    return clashes;
}

bool IfcDocument::AutoFixClash(std::string_view clashId, double extraClearanceMeters) {
    const auto clashes = DetectClashes(true, 0.0);
    for (const auto& c : clashes) {
        if (c.id != clashId) continue;
        const auto elA = FindElement(c.elementAGlobalId);
        const auto elB = FindElement(c.elementBGlobalId);
        if (!elA || !elB) return false;

        // Only a duct or a pipe gives way, below the other part.
        const bool moveB = elB->discipline == IfcDiscipline::MEP;
        if (!moveB && elA->discipline != IfcDiscipline::MEP) return false;
        const IfcElement& fixed = moveB ? *elA : *elB;
        IfcElement moved = moveB ? *elB : *elA;
        const double drop = (moved.bounds.max.z - fixed.bounds.min.z) + extraClearanceMeters;
        if (drop <= 0.0) return false;
        moved.bounds.min.z -= drop;
        moved.bounds.max.z -= drop;
        // Below a wall it would lie under the floor.
        const auto floor = FindLevel(moved.levelGlobalId);
        if (floor && moved.bounds.min.z < floor->elevationMeters) return false;
        return UpdateElement(moved);
    }
    return false;
}

std::vector<BcfTopic> IfcDocument::BuildBcfTopicsFromClashes(
    const std::vector<ClashIssue>& clashes) const {
    std::vector<BcfTopic> topics;
    topics.reserve(clashes.size());
    for (const auto& c : clashes) {
        BcfTopic t;
        t.guid = "BCF-" + c.id;
        t.title = c.elementAName + " vs " + c.elementBName;
        t.description = c.description;
        t.status = "Open";
        t.componentGlobalIds = {c.elementAGlobalId, c.elementBGlobalId};
        t.cameraTarget = c.midpoint;
        topics.push_back(std::move(t));
    }
    return topics;
}

Result<bool> IfcDocument::ExportBcfJson(
    const std::vector<BcfTopic>& topics,
    const std::filesystem::path& outputPath) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& t : topics) {
        arr.push_back({
            {"guid", t.guid},
            {"title", t.title},
            {"description", t.description},
            {"status", t.status},
            {"components", t.componentGlobalIds},
            {"cameraTarget", {t.cameraTarget.x, t.cameraTarget.y, t.cameraTarget.z}},
        });
    }
    nlohmann::json root = {{"schema", "BCF-JSON/1.0"}, {"topics", arr}};
    std::ofstream ofs(outputPath);
    if (!ofs) {
        return Result<bool>::Failure("Failed to open BCF output path: " + PathText(outputPath));
    }
    ofs << root.dump(2);
    return Result<bool>::Success(true);
}

Result<std::string> IfcDocument::SerializeBcf21Xml(const std::vector<BcfTopic>& topics) {
    auto esc = [](std::string_view s) {
        std::string o;
        for (char c : s) {
            if (c == '&') o += "&amp;";
            else if (c == '<') o += "&lt;";
            else if (c == '>') o += "&gt;";
            else if (c == '"') o += "&quot;";
            else o += c;
        }
        return o;
    };
    std::ostringstream out;
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out << "<Markup xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" version=\"2.1\">\n";
    for (const auto& t : topics) {
        out << "  <Topic Guid=\"" << esc(t.guid) << "\" TopicType=\"Clash\" TopicStatus=\"" << esc(t.status) << "\">\n"
            << "    <Title>" << esc(t.title) << "</Title>\n"
            << "    <Description>" << esc(t.description) << "</Description>\n"
            << "    <Components>\n";
        for (const auto& gid : t.componentGlobalIds) {
            out << "      <Component IfcGuid=\"" << esc(gid) << "\"/>\n";
        }
        out << "    </Components>\n"
            << "  </Topic>\n";
    }
    out << "</Markup>\n";
    return Result<std::string>::Success(out.str());
}

Result<bool> IfcDocument::ExportBcf21Xml(
    const std::vector<BcfTopic>& topics,
    const std::filesystem::path& outputPath) {
    const auto xml = SerializeBcf21Xml(topics);
    if (!xml.ok) return Result<bool>::Failure(xml.error);
    std::ofstream ofs(outputPath);
    if (!ofs) {
        return Result<bool>::Failure("Failed to open BCF 2.1 XML output path: " + PathText(outputPath));
    }
    ofs << xml.value;
    return Result<bool>::Success(true);
}

Result<std::vector<BcfTopic>> IfcDocument::ParseBcf21Xml(std::string_view xmlText) {
    if (xmlText.find("<Markup") == std::string_view::npos) {
        return Result<std::vector<BcfTopic>>::Failure("Invalid BCF 2.1 XML: missing <Markup> root.");
    }
    std::vector<BcfTopic> topics;
    std::size_t pos = 0;
    while ((pos = xmlText.find("<Topic ", pos)) != std::string_view::npos) {
        const auto endTopic = xmlText.find("</Topic>", pos);
        if (endTopic == std::string_view::npos) break;
        const std::string_view chunk = xmlText.substr(pos, endTopic - pos);
        BcfTopic t;
        auto extractAttr = [&](std::string_view attr) -> std::string {
            const auto a = chunk.find(attr);
            if (a == std::string_view::npos) return {};
            const auto q0 = chunk.find('"', a);
            const auto q1 = (q0 != std::string_view::npos) ? chunk.find('"', q0 + 1) : std::string_view::npos;
            return (q0 != std::string_view::npos && q1 != std::string_view::npos)
                       ? std::string(chunk.substr(q0 + 1, q1 - q0 - 1))
                       : std::string{};
        };
        auto extractTag = [&](std::string_view open, std::string_view close) -> std::string {
            const auto s = chunk.find(open);
            if (s == std::string_view::npos) return {};
            const auto e = chunk.find(close, s + open.size());
            return (e != std::string_view::npos)
                       ? std::string(chunk.substr(s + open.size(), e - s - open.size()))
                       : std::string{};
        };
        t.guid = extractAttr("Guid=");
        t.status = extractAttr("TopicStatus=");
        t.title = extractTag("<Title>", "</Title>");
        t.description = extractTag("<Description>", "</Description>");
        topics.push_back(std::move(t));
        pos = endTopic + 8;
    }
    return Result<std::vector<BcfTopic>>::Success(std::move(topics));
}

std::vector<ScheduleRow> IfcDocument::BuildSchedule() const {
    using Key = std::tuple<IfcElementType, std::string, std::string>;
    std::map<Key, ScheduleRow> agg;
    for (const auto& el : elements_) {
        const auto lvl = FindLevel(el.levelGlobalId);
        const std::string lvlName = lvl ? lvl->name : "Unassigned";
        const std::string matName = el.materialName.empty() ? "Unspecified" : el.materialName;
        auto& row = agg[{el.type, lvlName, matName}];
        row.type = el.type;
        row.levelName = lvlName;
        row.materialName = matName;
        ++row.count;
        const double vol = SolidVolume(el);
        row.totalVolumeM3 += vol;
        row.totalFootprintM2 += std::max(0.0, el.bounds.SizeX()) * std::max(0.0, el.bounds.SizeY());
        if (!el.familyTypeId.empty()) {
            if (const auto ft = FindFamilyType(el.familyTypeId); ft && ft->unitCostPerM3 > 0.0) {
                row.estimatedCost += vol * ft->unitCostPerM3;
            }
        }
    }
    std::vector<ScheduleRow> rows;
    rows.reserve(agg.size());
    for (auto& [k, r] : agg) {
        (void)k;
        rows.push_back(std::move(r));
    }
    return rows;
}

Result<std::string> IfcDocument::SerializeIfc4() const {
    return Result<std::string>::Success(WriteIfc(*this));
}

Result<bool> IfcDocument::ExportIfc4(const std::filesystem::path& outputPath) const {
    std::ofstream file(outputPath, std::ios::binary);
    file << WriteIfc(*this);
    file.close();
    if (!file) {
        return Result<bool>::Failure("The IFC file could not be written: " + PathText(outputPath));
    }
    return Result<bool>::Success(true);
}

Result<IfcDocument> IfcDocument::ImportIfc4(const std::filesystem::path& inputPath) {
    std::ifstream file(inputPath, std::ios::binary);
    if (!file) {
        return Result<IfcDocument>::Failure("The IFC file could not be opened: " + PathText(inputPath));
    }
    std::ostringstream text;
    text << file.rdbuf();
    return ParseIfc4(text.str());
}

Result<IfcDocument> IfcDocument::ParseIfc4(std::string_view ifcText) {
    const auto step = StepFile::Read(std::string(ifcText));
    return step.ok ? ReadIfc(step.value) : Result<IfcDocument>::Failure(step.error);
}

Result<int> IfcDocument::ValidateIfc4Text(std::string_view ifcText) {
    const auto step = StepFile::Read(std::string(ifcText));
    if (!step.ok) {
        return Result<int>::Failure(step.error);
    }
    bool project = false;
    for (const int id : step.value.Ids()) {
        project = project || step.value.TypeOf(id) == "IFCPROJECT";
        for (const auto& value : step.value.ValuesOf(id)) {
            const int missing = MissingIn(step.value, value);
            if (missing != 0) {
                return Result<int>::Failure("Entity #" + std::to_string(id) + " refers to #" + std::to_string(missing) +
                                            ", which is not in the file.");
            }
        }
    }
    if (!project) {
        return Result<int>::Failure("The file has no project.");
    }
    return Result<int>::Success(static_cast<int>(step.value.Ids().size()));
}

} // namespace spark3d::bim
