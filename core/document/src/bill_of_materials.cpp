#include "spark3d/document/bill_of_materials.hpp"

#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/mirror_symmetry.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <utility>

namespace spark3d::document {

namespace {

constexpr double kCubicMetersPerCubicMillimeter = 1.0e-9;

/// Adds to the line of the same part, or makes a new line.
void Add(std::vector<BomLine>& lines, BomLine line) {
    const auto same = std::find_if(lines.begin(), lines.end(), [&](const auto& other) { return IsSamePart(other, line); });
    if (same == lines.end()) {
        lines.push_back(std::move(line));
        return;
    }
    if (line.isWeld) { // Not pieces that someone counts, but metal that someone weighs
        same->volume = same->ownVolume += line.volume;
        same->massKg = same->ownMassKg += line.massKg;
    } else {
        same->count += line.count;
    }
    same->bodies.insert(same->bodies.end(), line.bodies.begin(), line.bodies.end());
}

using PartPointer = std::shared_ptr<const ComponentPart>;

/// Whether the opposite hand is the same part again. The answer is kept, because the lines are made after each change.
bool HasNoHands(const PartPointer& part) {
    static std::mutex guard;
    static std::map<std::weak_ptr<const ComponentPart>, bool, std::owner_less<>> known;
    {
        const std::lock_guard lock(guard);
        if (const auto found = known.find(part); found != known.end()) {
            return found->second;
        }
    }
    const bool answer = generators::IsLibraryKey(part->file) || kernel::HasMirrorPlane(part->shape); // A mirrored bolt is the same bolt.
    const std::lock_guard lock(guard);
    std::erase_if(known, [](const auto& entry) { return entry.first.expired(); });
    known.emplace(part, answer);
    return answer;
}

BomLine LineOf(const PartPointer& placed, bool mirrored, const std::string& fallback, const DensityOf& density) {
    const ComponentPart& part = *placed;
    BomLine line;
    line.name = part.shownConfiguration.empty() ? part.name : part.name + " (" + part.shownConfiguration + ")";
    line.file = generators::OrderKey(part.file); // The thread in the model makes no other part.
    line.properties = PropertiesOf(part);
    line.partNumber = TextOf(line.properties, "Part Number");
    line.description = TextOf(line.properties, "Description");
    line.revision = TextOf(line.properties, "Revision");
    line.configuration = part.shownConfiguration;
    line.mirrored = mirrored && !HasNoHands(placed);
    if (line.mirrored && !line.partNumber.empty()) {
        line.partNumber += kOppositeHand;
    }
    line.count = 1;
    const auto material = part.properties.find("material");
    line.material = material == part.properties.end() || material->second.empty() ? fallback : material->second;
    line.ownVolume = part.ownVolume;
    double rest = part.ownVolume;
    for (const auto& [name, volume] : part.otherMaterials) {
        rest -= volume;
        line.ownMassKg += volume * kCubicMetersPerCubicMillimeter * density(name, &part);
    }
    if (part.otherMaterials.empty() || rest > 1.0e-9 * part.ownVolume) {
        line.ownMassKg += rest * kCubicMetersPerCubicMillimeter * DensityOfPart(part, density(line.material, &part));
    } else {
        line.material.clear(); // Nothing has the material of the document.
    }
    for (const auto& [name, volume] : part.otherMaterials) {
        line.material += (line.material.empty() ? "" : "; ") + name;
    }
    for (const auto& child : part.children) {
        if (child.part) {
            Add(line.children, LineOf(child.part, child.mirrored != line.mirrored, fallback, density));
        }
    }
    line.volume = line.ownVolume;
    line.massKg = line.ownMassKg + TotalMassKg(line.children);
    for (const auto& child : line.children) {
        line.volume += child.count * child.volume;
    }
    if (!line.children.empty() && line.ownVolume <= 0.0) {
        line.material.clear(); // It has no material of its own.
    }
    return line;
}

void AddParts(std::vector<BomLine>& out, const std::vector<BomLine>& lines, int times) {
    for (const auto& line : lines) {
        if (line.children.empty() || line.ownVolume > 0.0) {
            BomLine part = line;
            part.children.clear();
            part.volume = part.ownVolume;
            part.massKg = part.ownMassKg;
            part.count *= times;
            Add(out, std::move(part));
        }
        AddParts(out, line.children, times * line.count);
    }
}

} // namespace

bool IsSamePart(const BomLine& a, const BomLine& b) {
    if (a.isWeld || b.isWeld) {
        return a.isWeld && b.isWeld && a.name == b.name && a.material == b.material;
    }
    if (a.file != b.file || a.configuration != b.configuration || a.mirrored != b.mirrored) {
        return false;
    }
    // Modeled bodies are the same part when neither their name nor their size tells them apart.
    return !a.file.empty() || (a.name == b.name && a.material == b.material && std::abs(a.volume - b.volume) <= 1.0e-6 * a.volume);
}

std::vector<BomLine> BillOfMaterials(const ICommandSession& session, const std::string& material,
                                     const std::string& fallback, const DensityOf& density) {
    const auto features = session.ListFeatures();
    const auto materials = BodyMaterials(session);
    const auto notes = ReadBrowserNotes(session);
    const auto fasteners = FastenerBodies(session);
    std::vector<BomLine> lines;
    for (const auto& body : session.ListBodies()) {
        const auto placed = ComponentOfBody(features, body.id);
        BomLine line;
        const auto weld = std::find_if(features.begin(), features.end(), [&](const FeatureNode& f) { return f.type == FeatureType::Weld && f.outputBodyId == body.id; });
        if (weld != features.end()) {
            const auto own = materials.find(body.id);
            line.name = weld->text.empty() ? "Weld metal" : "Weld metal " + weld->text;
            line.material = own == materials.end() ? material : own->second;
            line.isWeld = true;
            line.count = 1;
            line.volume = line.ownVolume = body.volume;
            line.massKg = line.ownMassKg = body.volume * kCubicMetersPerCubicMillimeter * density(line.material, nullptr);
        } else if (placed.component && placed.component->component) {
            line = LineOf(placed.component->component, placed.mirrored, fallback, density);
        } else {
            const auto named = notes.bodyNames.find(body.id);
            line.name = named != notes.bodyNames.end() ? named->second : body.name.empty() ? body.id : body.name;
            const auto own = materials.find(body.id);
            line.material = own == materials.end() ? material : own->second;
            line.isFastener = fasteners.contains(body.id);
            line.count = 1;
            line.volume = line.ownVolume = body.volume;
            line.massKg = line.ownMassKg = body.volume * kCubicMetersPerCubicMillimeter * density(line.material, nullptr);
        }
        line.bodies = {body.id};
        Add(lines, std::move(line));
    }
    // Parts that are not loaded belong to the assembly all the same.
    for (const auto& f : features) {
        if (!f.notLoaded || f.rolledBack || !f.component || !f.component->read) {
            continue;
        }
        const auto part = f.component->read();
        BomLine line = LineOf(part, false, fallback, density);
        for (const auto& copies : features) {
            const bool isPattern = copies.suppressedWith == f.id && copies.targetBodyId == f.outputBodyId && !copies.rolledBack;
            if (isPattern && copies.type == FeatureType::Mirror) {
                Add(lines, LineOf(part, true, fallback, density));
            } else if (isPattern && copies.type != FeatureType::Constraint) {
                line.count += static_cast<int>(copies.frames.size());
            }
        }
        Add(lines, std::move(line));
    }
    return lines;
}

std::vector<BomLine> PartsOnly(const std::vector<BomLine>& lines) {
    std::vector<BomLine> out;
    AddParts(out, lines, 1);
    return out;
}

double TotalMassKg(const std::vector<BomLine>& lines) {
    double sum = 0.0;
    for (const auto& line : lines) {
        sum += line.count * line.massKg;
    }
    return sum;
}

} // namespace spark3d::document
