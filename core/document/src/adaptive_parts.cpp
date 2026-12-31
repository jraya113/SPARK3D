#include "spark3d/document/adaptive_parts.hpp"

#include "feature_support.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/part_parameters.hpp"
#include "spark3d/generators/library.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace spark3d::document {

namespace {

using json = nlohmann::json;
using Form = assembly::Datum::Form;
using support::Cross;
using support::Dot;
using support::Length;
using support::operator-;

/// Why this part cannot follow a size, or nothing.
std::string Problem(const ICommandSession& session, const AdaptiveSize& size) {
    const auto f = session.GetFeature(size.componentId);
    if (!f || f->type != FeatureType::Component || !f->component) {
        return "The part is not in the assembly any more";
    }
    if (generators::IsLibraryKey(f->componentFile)) {
        return "A standard part cannot follow the assembly. Choose another size of it";
    }
    if (!f->component->configurations.empty()) {
        return "'" + f->component->name + "' has a table of sizes. Choose a version of it instead";
    }
    if (!f->component->parameters.contains(size.parameter)) {
        return "'" + f->component->name + "' has no parameter with the name '" + size.parameter + "'";
    }
    if (BodyOfItem(size.firstItem) == f->outputBodyId || (!size.secondItem.empty() && BodyOfItem(size.secondItem) == f->outputBodyId)) {
        return "Measure on other parts, because this one changes with the size";
    }
    const auto measured = MeasureFor(session, size);
    return measured ? std::string() : measured.error;
}

} // namespace

std::vector<AdaptiveSize> ReadAdaptiveSizes(const ICommandSession& session) {
    std::vector<AdaptiveSize> out;
    const auto all = json::parse(session.Record(kAdaptiveRecord), nullptr, false);
    if (!all.is_array()) {
        return out;
    }
    for (const auto& j : all) {
        if (!j.is_object()) {
            continue;
        }
        const auto text = [&](const char* key) {
            const auto it = j.find(key);
            return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
        };
        const auto number = [&](const char* key) {
            const auto it = j.find(key);
            const double value = it != j.end() && it->is_number() ? it->get<double>() : 0.0;
            return std::isfinite(value) ? value : 0.0;
        };
        AdaptiveSize size{text("part"), text("parameter"), number("measure") == 1.0 ? AdaptiveMeasure::Diameter : AdaptiveMeasure::Distance, text("first"), text("second"), number("added")};
        if (!size.componentId.empty() && !size.parameter.empty()) {
            out.push_back(std::move(size));
        }
    }
    return out;
}

CommandResult WriteAdaptiveSizes(ICommandSession& session, const std::vector<AdaptiveSize>& all) {
    const auto before = ReadAdaptiveSizes(session);
    json out = json::array();
    for (auto it = all.begin(); it != all.end(); ++it) {
        if (std::find(before.begin(), before.end(), *it) == before.end()) {
            if (auto problem = Problem(session, *it); !problem.empty()) {
                return CommandResult::Failure("Adaptive", std::move(problem));
            }
        }
        const auto file = [&](const AdaptiveSize& size) {
            const auto f = session.GetFeature(size.componentId);
            return f ? f->componentFile : std::string();
        };
        if (std::any_of(all.begin(), it, [&](const auto& other) { return other.parameter == it->parameter && file(other) == file(*it); })) {
            return CommandResult::Failure("Adaptive", "The parameter '" + it->parameter + "' follows another size already");
        }
        out.push_back({{"part", it->componentId}, {"parameter", it->parameter}, {"measure", static_cast<int>(it->measure)}, {"first", it->firstItem}, {"second", it->secondItem}, {"added", it->added}});
    }
    return session.SetRecord(kAdaptiveRecord, all.empty() ? std::string() : out.dump(-1, ' ', false, json::error_handler_t::replace));
}

kernel::Result<double> MeasureFor(const ICommandSession& session, const AdaptiveSize& size) {
    using Out = kernel::Result<double>;
    const auto first = FindHeldItem(session, BodyOfItem(size.firstItem), size.firstItem, false);
    if (!first) {
        return Out::Failure(first.error);
    }
    double measured = 0.0;
    if (size.measure == AdaptiveMeasure::Diameter) {
        if (first.value.radius <= 0.0) {
            return Out::Failure("Select a round face or edge");
        }
        measured = 2.0 * first.value.radius;
    } else {
        const auto second = FindHeldItem(session, BodyOfItem(size.secondItem), size.secondItem, false);
        if (!second) {
            return Out::Failure(second.error);
        }
        const auto& a = first.value;
        const auto& b = second.value;
        const auto way = b.point - a.point;
        const auto lies = [](const assembly::Datum& d, Form form) { return d.form == form || (form == Form::Plane && d.form == Form::Circle); };
        const bool parallel = Length(Cross(a.direction, b.direction)) < 1.0e-6;
        if (lies(a, Form::Plane) || lies(b, Form::Plane)) {
            const auto& plane = lies(a, Form::Plane) ? a : b;
            const bool both = lies(a, Form::Plane) && lies(b, Form::Plane);
            const bool withAxis = a.form == Form::Axis || b.form == Form::Axis;
            if ((both && !parallel) || (withAxis && std::abs(Dot(a.direction, b.direction)) > 1.0e-6)) {
                return Out::Failure("The two places are not parallel, so they have no distance");
            }
            measured = std::abs(Dot(way, plane.direction));
        } else if (a.form == Form::Axis || b.form == Form::Axis) {
            if (a.form == b.form && !parallel) {
                return Out::Failure("The two places are not parallel, so they have no distance");
            }
            measured = Length(Cross(way, a.form == Form::Axis ? a.direction : b.direction));
        } else {
            measured = Length(way);
        }
    }
    const double value = measured + size.added;
    return value > 1.0e-6 ? Out::Success(value) : Out::Failure("The size would be 0 or less");
}

std::vector<AdaptiveChange> ChangesToAdapt(const ICommandSession& session) {
    std::vector<AdaptiveChange> out;
    for (const auto& size : ReadAdaptiveSizes(session)) {
        if (!Problem(session, size).empty()) {
            continue;
        }
        const auto f = session.GetFeature(size.componentId);
        const double wanted = MeasureFor(session, size).value;
        if (std::abs(f->component->parameters.at(size.parameter) - wanted) < 1.0e-6) {
            continue;
        }
        char text[40];
        std::snprintf(text, sizeof(text), "%.9g", wanted);
        auto found = std::find_if(out.begin(), out.end(), [&](const auto& c) { return c.file == f->componentFile; });
        if (found == out.end()) {
            out.push_back({f->componentFile, {}});
            found = std::prev(out.end());
        }
        found->parameters.push_back({size.parameter, text});
    }
    return out;
}

kernel::Result<bool> AdaptFile(const AdaptiveChange& change, ComponentLibrary& library) {
    using Out = kernel::Result<bool>;
    if (library.Drafts().Find(change.file)) {
        return ChangeDraft({change.file, change.parameters, {}}, library); // The file is not the newest.
    }
    const auto path = PresentPath(change.file);
    const auto state = LoadDocument(path, &library);
    if (!state) {
        return Out::Failure(state.error);
    }
    DocumentSession part;
    if (const auto loaded = part.LoadState(state.value); !loaded.ok) {
        return Out::Failure(loaded.error);
    }
    if (const auto changed = part.SetGlobalParameters(change.parameters); !changed.ok) {
        return Out::Failure(changed.error);
    }
    auto now = part.ExportState();
    now.properties = state.value.properties; // The material and the like, which a session does not know
    return SaveDocument(now, path);
}

} // namespace spark3d::document
