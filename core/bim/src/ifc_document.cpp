#include "spark3d/bim/ifc_document.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>

namespace spark3d::bim {

namespace {

std::string EscapeStepString(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\'') {
            out += "''";
        } else if (c == '\n' || c == '\r') {
            out += ' ';
        } else {
            out += c;
        }
    }
    return out;
}

IfcElementType ParseElementType(std::string_view entity) {
    if (entity == "IFCWALL" || entity == "IFCWALLSTANDARDCASE") return IfcElementType::Wall;
    if (entity == "IFCSLAB") return IfcElementType::Slab;
    if (entity == "IFCCOLUMN") return IfcElementType::Column;
    if (entity == "IFCBEAM") return IfcElementType::Beam;
    if (entity == "IFCFOOTING") return IfcElementType::Footing;
    if (entity == "IFCDOOR") return IfcElementType::Door;
    if (entity == "IFCWINDOW") return IfcElementType::Window;
    if (entity == "IFCROOF") return IfcElementType::Roof;
    if (entity == "IFCSTAIR") return IfcElementType::Stair;
    if (entity == "IFCDUCTSEGMENT" || entity == "IFCDUCTFITTING") return IfcElementType::Duct;
    if (entity == "IFCPIPESEGMENT" || entity == "IFCPIPEFITTING") return IfcElementType::Pipe;
    if (entity == "IFCSPACE") return IfcElementType::Space;
    return IfcElementType::Generic;
}

IfcDiscipline InferDiscipline(IfcElementType t) {
    switch (t) {
    case IfcElementType::Column:
    case IfcElementType::Beam:
    case IfcElementType::Footing:
        return IfcDiscipline::Structure;
    case IfcElementType::Duct:
    case IfcElementType::Pipe:
        return IfcDiscipline::MEP;
    default:
        return IfcDiscipline::Architecture;
    }
}

std::string ExtractQuotedArg(std::string_view text, std::size_t idx) {
    std::size_t pos = 0;
    std::size_t current = 0;
    while (pos < text.size()) {
        const auto start = text.find('\'', pos);
        if (start == std::string_view::npos) break;
        std::string val;
        std::size_t i = start + 1;
        while (i < text.size()) {
            if (text[i] == '\'' && i + 1 < text.size() && text[i + 1] == '\'') {
                val += '\'';
                i += 2;
            } else if (text[i] == '\'') {
                break;
            } else {
                val += text[i++];
            }
        }
        if (current == idx) {
            return val;
        }
        ++current;
        pos = i + 1;
    }
    return {};
}

Aabb3 ParseBoundsTag(std::string_view desc) {
    Aabb3 bb;
    const auto key = desc.find("AABB:");
    if (key == std::string_view::npos) {
        return bb;
    }
    std::istringstream iss(std::string(desc.substr(key + 5)));
    char sep = 0;
    iss >> bb.min.x >> sep >> bb.min.y >> sep >> bb.min.z >> sep
        >> bb.max.x >> sep >> bb.max.y >> sep >> bb.max.z;
    return bb;
}

std::string ParseTagValue(std::string_view desc, std::string_view tagPrefix) {
    const auto start = desc.find(tagPrefix);
    if (start == std::string_view::npos) return {};
    const auto valStart = start + tagPrefix.size();
    const auto end = desc.find(';', valStart);
    return std::string(desc.substr(valStart, end == std::string_view::npos ? end : end - valStart));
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

        // Prefer moving the MEP element downward below the obstructing structure
        const bool moveB = (elB->discipline == IfcDiscipline::MEP) ||
                           (elA->discipline != IfcDiscipline::MEP);
        const IfcElement& fixed = moveB ? *elA : *elB;
        IfcElement moved = moveB ? *elB : *elA;
        const double drop = (moved.bounds.max.z - fixed.bounds.min.z) + extraClearanceMeters;
        if (drop <= 0.0) return false;
        moved.bounds.min.z -= drop;
        moved.bounds.max.z -= drop;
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
        return Result<bool>::Failure("Failed to open BCF output path: " + outputPath.string());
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
        return Result<bool>::Failure("Failed to open BCF 2.1 XML output path: " + outputPath.string());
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
        const double vol = el.bounds.Volume();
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
    std::ostringstream out;
    out << std::fixed << std::setprecision(6);
    out << "ISO-10303-21;\n";
    out << "HEADER;\n";
    out << "FILE_DESCRIPTION(('ViewDefinition [CoordinationView]'),'2;1');\n";
    out << "FILE_NAME('spark3d_bim.ifc','2026-12-29T00:00:00',('SPARK3D-BIM'),('SPARK3D'),'SPARK3D-BIM','','');\n";
    out << "FILE_SCHEMA(('IFC4'));\n";
    out << "ENDSEC;\n";
    out << "DATA;\n";

    int id = 1;
    const int projStepId = id++;
    out << "#" << projStepId << "=IFCPROJECT('PROJ_001',$,'" << EscapeStepString(projectName_)
        << "',$,$,$,$,$,$);\n";
    out << "#" << id++ << "=IFCUNITASSIGNMENT(('METRE','SQUARE_METRE','CUBIC_METRE'));\n";
    out << "#" << id++ << "=IFCPOSTALADDRESS(.OFFICE.,'Project Address',$,$,$,$,$,$,$,$);\n";
    const int siteStepId = id++;
    out << "#" << siteStepId << "=IFCSITE('SITE_001',$,'Project Site',$,$,$,$,$,.ELEMENT.,$,$,$,$,$);\n";
    const int bldgStepId = id++;
    out << "#" << bldgStepId << "=IFCBUILDING('BLDG_001',$,'" << EscapeStepString(projectName_)
        << "',$,$,$,$,$,.ELEMENT.,$,$,$);\n";
    out << "#" << id++ << "=IFCRELAGGREGATES('REL_AGG_PROJ_SITE',$,$,$,#" << projStepId << ",(#" << siteStepId << "));\n";
    out << "#" << id++ << "=IFCRELAGGREGATES('REL_AGG_SITE_BLDG',$,$,$,#" << siteStepId << ",(#" << bldgStepId << "));\n";

    std::map<std::string, int> storeyStepIds;
    std::vector<int> allStoreyIds;
    for (const auto& lvl : levels_) {
        const int stepId = id++;
        storeyStepIds[lvl.globalId] = stepId;
        allStoreyIds.push_back(stepId);
        out << "#" << stepId << "=IFCBUILDINGSTOREY('" << EscapeStepString(lvl.globalId)
            << "',$,'" << EscapeStepString(lvl.name)
            << "',$,$,$,$,$,.ELEMENT.," << lvl.elevationMeters << ");\n";
    }
    if (!allStoreyIds.empty()) {
        out << "#" << id++ << "=IFCRELAGGREGATES('REL_AGG_BLDG_STOREYS',$,$,$,#" << bldgStepId << ",(";
        for (std::size_t i = 0; i < allStoreyIds.size(); ++i) {
            if (i > 0) out << ",";
            out << "#" << allStoreyIds[i];
        }
        out << "));\n";
    }

    std::map<std::string, int> typeStepIds;
    for (const auto& ft : familyTypes_) {
        std::ostringstream tmeta;
        tmeta << std::fixed << std::setprecision(4)
              << "CAT:" << ToIfcEntityName(ft.category)
              << ";MAT:" << ft.materialName
              << ";W:" << ft.defaultWidthOrThicknessM
              << ";H:" << ft.defaultHeightOrDepthM
              << ";COST:" << ft.unitCostPerM3
              << ";FIRE:" << ft.fireRating
              << ";RVAL:" << ft.thermalRValue;
        const int tid = id++;
        typeStepIds[ft.typeId] = tid;
        out << "#" << tid << "=IFCTYPEPRODUCT('" << EscapeStepString(ft.typeId)
            << "',$,'" << EscapeStepString(ft.familyName + ":" + ft.typeName)
            << "','" << EscapeStepString(tmeta.str()) << "',$,$,$);\n";
    }

    std::map<std::string, int> elementStepIds;
    std::map<std::string, std::vector<int>> elementsByStorey;
    for (const auto& el : elements_) {
        std::ostringstream propsSer;
        bool firstP = true;
        for (const auto& [k, v] : el.properties) {
            if (!firstP) propsSer << '|';
            firstP = false;
            propsSer << k << '=' << v;
        }
        std::ostringstream meta;
        meta << std::fixed << std::setprecision(4)
             << "LVL:" << el.levelGlobalId
             << ";DISC:" << ToDisciplineLabel(el.discipline)
             << ";MAT:" << el.materialName
             << ";HOST:" << el.hostGlobalId
             << ";TYPE:" << el.familyTypeId
             << ";PHASE:" << ToPhaseLabel(el.phase)
             << ";AABB:" << el.bounds.min.x << "," << el.bounds.min.y << "," << el.bounds.min.z
             << "," << el.bounds.max.x << "," << el.bounds.max.y << "," << el.bounds.max.z;
        if (!el.properties.empty()) {
            meta << ";PROPS:" << propsSer.str();
        }
        const int elStepId = id++;
        elementStepIds[el.globalId] = elStepId;
        elementsByStorey[el.levelGlobalId].push_back(elStepId);
        out << "#" << elStepId << "=" << ToIfcEntityName(el.type)
            << "('" << EscapeStepString(el.globalId)
            << "',$,'" << EscapeStepString(el.name)
            << "','" << EscapeStepString(meta.str())
            << "',$,$,$,$);\n";
    }

    // Emit true IFC4 IfcRelContainedInSpatialStructure links
    for (const auto& [lvlId, elIds] : elementsByStorey) {
        const auto sIt = storeyStepIds.find(lvlId);
        if (sIt == storeyStepIds.end() || elIds.empty()) continue;
        out << "#" << id++ << "=IFCRELCONTAINEDINSPATIALSTRUCTURE('REL_CONT_"
            << EscapeStepString(lvlId) << "',$,$,$,(";
        for (std::size_t i = 0; i < elIds.size(); ++i) {
            if (i > 0) out << ",";
            out << "#" << elIds[i];
        }
        out << "),#" << sIt->second << ");\n";
    }

    // Emit true IFC4 IfcOpeningElement + IfcRelVoidsElement + IfcRelFillsElement for hosted Doors & Windows
    for (const auto& el : elements_) {
        if (el.hostGlobalId.empty()) continue;
        if (el.type != IfcElementType::Door && el.type != IfcElementType::Window) continue;
        const auto hostIt = elementStepIds.find(el.hostGlobalId);
        const auto fillIt = elementStepIds.find(el.globalId);
        if (hostIt == elementStepIds.end() || fillIt == elementStepIds.end()) continue;
        const int opStepId = id++;
        out << "#" << opStepId << "=IFCOPENINGELEMENT('OPENING_" << EscapeStepString(el.globalId)
            << "',$,'Opening for " << EscapeStepString(el.name) << "',$,$,$,$,$,.OPENING.);\n";
        out << "#" << id++ << "=IFCRELVOIDSELEMENT('REL_VOID_" << EscapeStepString(el.globalId)
            << "',$,$,$,#" << hostIt->second << ",#" << opStepId << ");\n";
        out << "#" << id++ << "=IFCRELFILLSELEMENT('REL_FILL_" << EscapeStepString(el.globalId)
            << "',$,$,$,#" << opStepId << ",#" << fillIt->second << ");\n";
    }

    // Emit IFC4 IfcMaterial + IfcRelAssociatesMaterial grouped by material name
    std::map<std::string, std::vector<int>> elementsByMat;
    for (const auto& el : elements_) {
        if (!el.materialName.empty()) {
            const auto eIt = elementStepIds.find(el.globalId);
            if (eIt != elementStepIds.end()) {
                elementsByMat[el.materialName].push_back(eIt->second);
            }
        }
    }
    int matIdx = 1;
    for (const auto& [matName, elIds] : elementsByMat) {
        const int matId = id++;
        out << "#" << matId << "=IFCMATERIAL('" << EscapeStepString(matName) << "',$,$);\n";
        out << "#" << id++ << "=IFCRELASSOCIATESMATERIAL('REL_MAT_" << matIdx++ << "',$,$,$,(";
        for (std::size_t i = 0; i < elIds.size(); ++i) {
            if (i > 0) out << ",";
            out << "#" << elIds[i];
        }
        out << "),#" << matId << ");\n";
    }

    // Emit IFC4 IfcRelDefinesByType grouping instances by FamilyTypeId
    std::map<std::string, std::vector<int>> elementsByType;
    for (const auto& el : elements_) {
        if (!el.familyTypeId.empty()) {
            const auto eIt = elementStepIds.find(el.globalId);
            if (eIt != elementStepIds.end()) elementsByType[el.familyTypeId].push_back(eIt->second);
        }
    }
    int dtIdx = 1;
    for (const auto& [tIdStr, elIds] : elementsByType) {
        const auto tIt = typeStepIds.find(tIdStr);
        if (tIt == typeStepIds.end() || elIds.empty()) continue;
        out << "#" << id++ << "=IFCRELDEFINESBYTYPE('REL_TYPE_" << dtIdx++ << "',$,$,$,(";
        for (std::size_t i = 0; i < elIds.size(); ++i) {
            if (i > 0) out << ",";
            out << "#" << elIds[i];
        }
        out << "),#" << tIt->second << ");\n";
    }

    // Emit IFC4 IfcGrid / IfcGridAxis summary entity when grid lines exist
    if (!grids_.empty()) {
        std::vector<int> axisIds;
        for (const auto& g : grids_) {
            const int aid = id++;
            axisIds.push_back(aid);
            out << "#" << aid << "=IFCGRIDAXIS('" << EscapeStepString(g.label) << "',$,.T.);\n";
        }
        out << "#" << id++ << "=IFCGRID('GRID_001',$,'Structural Grid',$,$,$,$,(";
        for (std::size_t i = 0; i < axisIds.size(); ++i) {
            if (i > 0) out << ",";
            out << "#" << axisIds[i];
        }
        out << "),(),$);\n";
    }

    out << "ENDSEC;\n";
    out << "END-ISO-10303-21;\n";
    return Result<std::string>::Success(out.str());
}

Result<bool> IfcDocument::ExportIfc4(const std::filesystem::path& outputPath) const {
    const auto text = SerializeIfc4();
    if (!text.ok) return Result<bool>::Failure(text.error);
    std::ofstream ofs(outputPath);
    if (!ofs) {
        return Result<bool>::Failure("Failed to open IFC output file: " + outputPath.string());
    }
    ofs << text.value;
    return Result<bool>::Success(true);
}

Result<IfcDocument> IfcDocument::ImportIfc4(const std::filesystem::path& inputPath) {
    std::ifstream ifs(inputPath);
    if (!ifs) {
        return Result<IfcDocument>::Failure("Failed to open IFC input file: " + inputPath.string());
    }
    std::ostringstream buf;
    buf << ifs.rdbuf();
    return ParseIfc4(buf.str());
}

Result<IfcDocument> IfcDocument::ParseIfc4(std::string_view ifcText) {
    if (ifcText.find("ISO-10303-21;") == std::string_view::npos) {
        return Result<IfcDocument>::Failure("Invalid IFC4 STEP file: missing ISO-10303-21 header.");
    }

    IfcDocument doc;
    std::istringstream iss{std::string(ifcText)};
    std::string line;
    while (std::getline(iss, line)) {
        const auto eq = line.find('=');
        const auto lp = line.find('(');
        if (eq == std::string::npos || lp == std::string::npos || lp <= eq) continue;

        const std::string entity = line.substr(eq + 1, lp - eq - 1);
        const std::string_view args(line.data() + lp, line.size() - lp);

        if (entity == "IFCPROJECT") {
            const std::string name = ExtractQuotedArg(args, 1);
            if (!name.empty()) doc.SetProjectName(name);
        } else if (entity == "IFCBUILDINGSTOREY") {
            IfcLevel lvl;
            lvl.globalId = ExtractQuotedArg(args, 0);
            lvl.name = ExtractQuotedArg(args, 1);
            const auto comma = args.rfind(',');
            const auto rp = args.rfind(')');
            if (comma != std::string_view::npos && rp != std::string_view::npos && rp > comma) {
                try {
                    lvl.elevationMeters = std::stod(std::string(args.substr(comma + 1, rp - comma - 1)));
                } catch (...) {
                    lvl.elevationMeters = 0.0;
                }
            }
            doc.AddLevel(lvl);
        } else if (entity == "IFCTYPEPRODUCT") {
            IfcFamilyType ft;
            ft.typeId = ExtractQuotedArg(args, 0);
            const std::string famType = ExtractQuotedArg(args, 1);
            const auto colon = famType.find(':');
            if (colon != std::string::npos) {
                ft.familyName = famType.substr(0, colon);
                ft.typeName = famType.substr(colon + 1);
            } else {
                ft.familyName = famType;
                ft.typeName = "Standard";
            }
            const std::string desc = ExtractQuotedArg(args, 2);
            ft.category = ParseElementType(ParseTagValue(desc, "CAT:"));
            ft.materialName = ParseTagValue(desc, "MAT:");
            ft.fireRating = ParseTagValue(desc, "FIRE:");
            try {
                const auto w = ParseTagValue(desc, "W:");
                if (!w.empty()) ft.defaultWidthOrThicknessM = std::stod(w);
                const auto h = ParseTagValue(desc, "H:");
                if (!h.empty()) ft.defaultHeightOrDepthM = std::stod(h);
                const auto c = ParseTagValue(desc, "COST:");
                if (!c.empty()) ft.unitCostPerM3 = std::stod(c);
                const auto rv = ParseTagValue(desc, "RVAL:");
                if (!rv.empty()) ft.thermalRValue = std::stod(rv);
            } catch (...) {
            }
            doc.AddFamilyType(ft);
        } else if (entity.starts_with("IFC") && entity != "IFCPROJECT" &&
                   entity != "IFCUNITASSIGNMENT" && entity != "IFCPOSTALADDRESS" &&
                   entity != "IFCSITE" && entity != "IFCBUILDING" &&
                   entity != "IFCBUILDINGSTOREY" && entity != "IFCOPENINGELEMENT" &&
                   entity != "IFCMATERIAL" && entity != "IFCGRIDAXIS" &&
                   entity != "IFCGRID" && !entity.starts_with("IFCREL")) {
            IfcElement el;
            el.type = ParseElementType(entity);
            el.globalId = ExtractQuotedArg(args, 0);
            el.name = ExtractQuotedArg(args, 1);
            const std::string desc = ExtractQuotedArg(args, 2);
            el.levelGlobalId = ParseTagValue(desc, "LVL:");
            el.materialName = ParseTagValue(desc, "MAT:");
            el.hostGlobalId = ParseTagValue(desc, "HOST:");
            el.familyTypeId = ParseTagValue(desc, "TYPE:");
            const std::string phaseStr = ParseTagValue(desc, "PHASE:");
            if (!phaseStr.empty()) el.phase = ParsePhaseLabel(phaseStr);
            const std::string discStr = ParseTagValue(desc, "DISC:");
            if (discStr == "Architecture") el.discipline = IfcDiscipline::Architecture;
            else if (discStr == "Structure") el.discipline = IfcDiscipline::Structure;
            else if (discStr == "MEP") el.discipline = IfcDiscipline::MEP;
            else if (discStr == "Site") el.discipline = IfcDiscipline::Site;
            else el.discipline = InferDiscipline(el.type);
            el.bounds = ParseBoundsTag(desc);
            const std::string propsRaw = ParseTagValue(desc, "PROPS:");
            if (!propsRaw.empty()) {
                std::istringstream pss(propsRaw);
                std::string kv;
                while (std::getline(pss, kv, '|')) {
                    const auto eqPos = kv.find('=');
                    if (eqPos != std::string::npos && eqPos > 0) {
                        el.properties[kv.substr(0, eqPos)] = kv.substr(eqPos + 1);
                    }
                }
            }
            doc.AddElement(el);
        }
    }
    return Result<IfcDocument>::Success(std::move(doc));
}

Result<int> IfcDocument::ValidateIfc4Text(std::string_view ifcText) {
    if (ifcText.find("ISO-10303-21;") == std::string_view::npos) {
        return Result<int>::Failure("Missing ISO-10303-21 header.");
    }
    if (ifcText.find("END-ISO-10303-21;") == std::string_view::npos) {
        return Result<int>::Failure("Missing END-ISO-10303-21 footer.");
    }
    int entityCount = 0;
    std::istringstream iss{std::string(ifcText)};
    std::string line;
    while (std::getline(iss, line)) {
        if (line.empty() || line[0] != '#') continue;
        int depth = 0;
        for (char c : line) {
            if (c == '(') ++depth;
            else if (c == ')') --depth;
            if (depth < 0) return Result<int>::Failure("Unbalanced parentheses in STEP line: " + line);
        }
        if (depth != 0) return Result<int>::Failure("Unclosed parenthesis in STEP line: " + line);
        ++entityCount;
    }
    if (entityCount == 0) return Result<int>::Failure("No IFC entities found.");
    return Result<int>::Success(entityCount);
}

} // namespace spark3d::bim
