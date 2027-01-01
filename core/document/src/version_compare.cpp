#include "spark3d/document/version_compare.hpp"

#include "spark3d/document/document_file.hpp"
#include "spark3d/document/parameter_notes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::document {

namespace {

std::string NumberText(double value) {
    char text[40];
    std::snprintf(text, sizeof text, "%.6g", value);
    return text;
}

/// Writes the values of a document in the unit in which they are shown.
class ValueWriter {
public:
    ValueWriter(const ICommandSession& session, LengthUnit unit)
        : unit_(unit) {
        if (unit_ == LengthUnit::Millimeter) {
            return; // The numbers are in millimeters already.
        }
        parameters_ = KindsOfParameters(session);
        for (const auto& value : ModelValues(session)) {
            values_[{value.featureId, value.parameter}] = value.kind;
        }
    }

    [[nodiscard]] std::string Parameter(const GlobalParameter& p) const {
        const auto kind = parameters_.find(p.name);
        return Text(p.value, kind != parameters_.end() && kind->second == ValueKind::Length);
    }
    [[nodiscard]] std::string OfFeature(const std::string& feature, const std::string& name, double value) const {
        const auto kind = values_.find({feature, name});
        return Text(value, kind != values_.end() && kind->second == ValueKind::Length);
    }

private:
    [[nodiscard]] std::string Text(double value, bool isLength) const {
        return isLength ? NumberText(value / MillimetersIn(unit_)) + " " + SymbolOf(unit_) : NumberText(value);
    }

    LengthUnit unit_;
    std::map<std::string, ValueKind> parameters_;
    std::map<std::pair<std::string, std::string>, ValueKind> values_;
};

/// How much of the space of both boxes they share, from 0 to 1.
double Shared(const kernel::BoundingBox& a, const kernel::BoundingBox& b) {
    const auto along = [](double lowA, double highA, double lowB, double highB) { return std::max(0.0, std::min(highA, highB) - std::max(lowA, lowB)); };
    const double both = along(a.min.x, a.max.x, b.min.x, b.max.x) * along(a.min.y, a.max.y, b.min.y, b.max.y) * along(a.min.z, a.max.z, b.min.z, b.max.z);
    const double all = a.SizeX() * a.SizeY() * a.SizeZ() + b.SizeX() * b.SizeY() * b.SizeZ() - both;
    return all > 0.0 ? both / all : 0.0;
}

std::string NameOf(const BodySummary& body) { return body.name.empty() ? body.id : body.name; }

/// Each body of the newer version with the one that it was, by index.
std::vector<std::optional<std::size_t>> Pair(const std::vector<BodySummary>& older, const std::vector<BodySummary>& newer) {
    std::vector<std::optional<std::size_t>> out(newer.size());
    std::vector<bool> taken(older.size(), false);
    const auto pair = [&](const auto& fits) {
        for (std::size_t n = 0; n < newer.size(); ++n) {
            for (std::size_t o = 0; o < older.size() && !out[n]; ++o) {
                if (!taken[o] && fits(older[o], newer[n])) {
                    out[n] = o;
                    taken[o] = true;
                }
            }
        }
    };
    // Other files number their bodies in the same way, so an ID alone is no proof.
    pair([](const auto& o, const auto& n) { return o.id == n.id && Shared(o.bounds, n.bounds) > 0.05; });
    pair([](const auto& o, const auto& n) { return !o.name.empty() && o.name == n.name; });
    for (const double least : {0.9, 0.5, 0.1}) {
        pair([least](const auto& o, const auto& n) { return Shared(o.bounds, n.bounds) >= least; });
    }
    return out;
}

void CompareHistory(const ICommandSession& older, const ICommandSession& newer, LengthUnit unit, std::vector<ValueChange>& out) {
    const ValueWriter wrote(older, unit);
    const ValueWriter writes(newer, unit);
    std::map<std::string, GlobalParameter> before;
    for (const auto& p : older.ListGlobalParameters()) {
        before[p.name] = p;
    }
    for (const auto& p : newer.ListGlobalParameters()) {
        const auto was = before.find(p.name);
        if (was == before.end()) {
            out.push_back({p.name, {}, {}, writes.Parameter(p)});
            continue;
        }
        if (std::abs(was->second.value - p.value) > 1.0e-9 * std::max(1.0, std::abs(p.value))) {
            out.push_back({p.name, {}, wrote.Parameter(was->second), writes.Parameter(p)});
        }
        before.erase(was);
    }
    for (const auto& [name, p] : before) {
        out.push_back({name, {}, wrote.Parameter(p), {}});
    }

    std::map<std::string, FeatureNode> had;
    for (auto& f : older.ListFeatures()) {
        had.emplace(f.id, std::move(f));
    }
    const auto known = had.size();
    std::vector<ValueChange> features;
    std::size_t kept = 0;
    for (const auto& f : newer.ListFeatures()) {
        const auto was = had.find(f.id);
        const std::string name = f.name.empty() ? FeatureTypeName(f.type) : f.name;
        if (was == had.end() || was->second.type != f.type) {
            features.push_back({name, {}, {}, FeatureTypeName(f.type), true});
            continue;
        }
        ++kept;
        if (was->second.suppressed != f.suppressed) {
            features.push_back({name, "suppressed", was->second.suppressed ? "yes" : "no", f.suppressed ? "yes" : "no"});
        }
        std::set<std::string> values;
        for (const auto& [value, number] : was->second.parameters) {
            values.insert(value);
        }
        for (const auto& [value, number] : f.parameters) {
            values.insert(value);
        }
        for (const auto& value : values) {
            const auto a = was->second.parameters.find(value);
            const auto b = f.parameters.find(value);
            const bool hadIt = a != was->second.parameters.end();
            const bool hasIt = b != f.parameters.end();
            if (hadIt && hasIt && std::abs(a->second - b->second) <= 1.0e-9 * std::max(1.0, std::abs(b->second))) {
                continue;
            }
            features.push_back({name, value, hadIt ? wrote.OfFeature(f.id, value, a->second) : std::string(),
                                hasIt ? writes.OfFeature(f.id, value, b->second) : std::string()});
        }
        had.erase(was);
    }
    for (const auto& [id, f] : had) {
        features.push_back({f.name.empty() ? FeatureTypeName(f.type) : f.name, {}, FeatureTypeName(f.type), {}, true});
    }
    // Two documents that only share a feature or two by chance are not versions of one another.
    if (known > 0 && 2 * kept >= known) {
        out.insert(out.end(), features.begin(), features.end());
    }
}

} // namespace

bool VersionChanges::IsSame() const {
    return values.empty() && std::all_of(bodies.begin(), bodies.end(), [](const auto& b) { return b.kind == BodyChange::Kind::Same; });
}

VersionChanges CompareVersions(const ICommandSession& older, const ICommandSession& newer, LengthUnit unit, const std::function<bool()>& goesOn) {
    using Kind = BodyChange::Kind;
    VersionChanges out;
    const auto before = older.ListBodies();
    const auto after = newer.ListBodies();
    const auto pairs = Pair(before, after);
    std::vector<bool> found(before.size(), false);
    for (std::size_t i = 0; i < after.size(); ++i) {
        if (goesOn && !goesOn()) {
            return out;
        }
        BodyChange change{Kind::Added, after[i].id, NameOf(after[i])};
        const auto now = newer.GetBodyShape(after[i].id);
        if (!now) {
            continue;
        }
        if (!pairs[i]) {
            change.difference.rebuiltVolume = after[i].volume;
            change.difference.extra.push_back({now.value, after[i].volume, after[i].bounds});
            out.added += after[i].volume;
            out.bodies.push_back(std::move(change));
            continue;
        }
        found[*pairs[i]] = true;
        const auto was = older.GetBodyShape(before[*pairs[i]].id);
        auto difference = was ? kernel::CompareShapes(was.value, now.value) : kernel::Result<kernel::ShapeDifference>::Failure(was.error);
        if (!difference) {
            change.kind = Kind::Unknown;
            change.error = difference.error;
        } else {
            change.difference = std::move(difference.value);
            change.kind = change.difference.missing.empty() && change.difference.extra.empty() ? Kind::Same : Kind::Changed;
            for (const auto& region : change.difference.extra) {
                out.added += region.volume;
            }
            for (const auto& region : change.difference.missing) {
                out.removed += region.volume;
            }
        }
        out.bodies.push_back(std::move(change));
    }
    for (std::size_t i = 0; i < before.size(); ++i) {
        const auto was = found[i] ? kernel::Result<kernel::Shape>::Failure("") : older.GetBodyShape(before[i].id);
        if (was) {
            BodyChange change{Kind::Removed, before[i].id, NameOf(before[i])};
            change.difference.originalVolume = before[i].volume;
            change.difference.missing.push_back({was.value, before[i].volume, before[i].bounds});
            out.removed += before[i].volume;
            out.bodies.push_back(std::move(change));
        }
    }
    CompareHistory(older, newer, unit, out.values);
    return out;
}

} // namespace spark3d::document
