#include "spark3d/document/part_parameters.hpp"

#include "spark3d/document/adaptive_parts.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/parameter_table.hpp"
#include "spark3d/generators/library.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <utility>

namespace spark3d::document {

namespace {

using json = nlohmann::json;

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string NumberText(double value) {
    char text[64];
    std::snprintf(text, sizeof text, "%.12g", value);
    std::string out = text;
    std::replace(out.begin(), out.end(), ',', '.');
    return out;
}

bool IsNumber(std::string_view formula) { return NamesInFormula(formula).empty(); }

bool IsSame(double a, double b) { return std::abs(a - b) <= 1.0e-9 * std::max({1.0, std::abs(a), std::abs(b)}); }

/// What the record holds: the formulas, and the names that parts have in them. A part keeps its name when others come
/// or go, because the formulas use it.
struct Kept {
    std::vector<PartDriver> drivers;
    std::map<std::string, std::string> prefixes; // By the ID of a component
};

Kept ReadKept(const ICommandSession& session) {
    Kept out;
    const auto all = json::parse(session.Record(kPartParametersRecord), nullptr, false);
    if (!all.is_object()) {
        return out;
    }
    const auto text = [](const json& j, const char* key) {
        const auto it = j.find(key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    if (const auto drivers = all.find("drivers"); drivers != all.end() && drivers->is_array()) {
        for (const auto& j : *drivers) {
            if (!j.is_object()) {
                continue;
            }
            PartDriver driver{text(j, "part"), text(j, "feature"), text(j, "parameter"), text(j, "formula")};
            if (!driver.componentId.empty() && !driver.parameter.empty() && !driver.formula.empty()) {
                out.drivers.push_back(std::move(driver));
            }
        }
    }
    if (const auto names = all.find("names"); names != all.end() && names->is_object()) {
        for (const auto& [id, name] : names->items()) {
            if (name.is_string() && NameForFormula(name.get<std::string>()) == name.get<std::string>()) {
                out.prefixes[id] = name.get<std::string>();
            }
        }
    }
    return out;
}

struct Placed {
    std::string prefix;
    std::string componentId; // The first place
    std::vector<std::string> places;
    std::string file;
    std::shared_ptr<const ComponentPart> part;
};

/// Each part file once
std::vector<Placed> PartsOf(const ICommandSession& session, ComponentLibrary& library, const Kept& kept) {
    std::vector<Placed> out;
    for (const auto& f : session.ListFeatures()) {
        if (f.type != FeatureType::Component || !f.component || f.notLoaded || generators::IsLibraryKey(f.componentFile)) {
            continue;
        }
        const auto known = std::find_if(out.begin(), out.end(), [&](const auto& p) { return p.file == f.componentFile; });
        if (known != out.end()) {
            known->places.push_back(f.id);
            continue;
        }
        // A part that the assembly keeps a copy of stays as that copy is.
        auto part = f.componentCopy.empty() ? library.Load(f.componentFile, f.componentConfiguration) : f.component;
        if (part && IsUsable(*part)) {
            out.push_back({{}, f.id, {f.id}, f.componentFile, std::move(part)});
        }
    }
    std::set<std::string> taken;
    for (auto& p : out) {
        for (const auto& id : p.places) {
            if (const auto name = kept.prefixes.find(id); p.prefix.empty() && name != kept.prefixes.end() && taken.insert(Lower(name->second)).second) {
                p.prefix = name->second;
            }
        }
    }
    std::set<std::string> ofAssembly;
    for (const auto& p : session.ListGlobalParameters()) {
        ofAssembly.insert(Lower(p.name));
    }
    for (auto& p : out) {
        const std::string wanted = NameForFormula(p.part->name);
        const auto isFree = [&](const std::string& prefix) {
            return !taken.contains(Lower(prefix)) && std::none_of(p.part->sizes.begin(), p.part->sizes.end(), [&](const auto& size) {
                return ofAssembly.contains(Lower(prefix + "_" + size.name));
            });
        };
        for (int number = 2; p.prefix.empty(); ++number) {
            const std::string name = number == 2 ? wanted : wanted + std::to_string(number - 1);
            if (isFree(name)) {
                p.prefix = name;
                taken.insert(Lower(name));
            }
        }
    }
    return out;
}

/// The formula of a part with the names that the assembly has for them
std::string Outside(std::string formula, const Placed& placed) {
    std::vector<std::string> names;
    for (const auto& size : placed.part->sizes) {
        names.push_back(size.name);
    }
    // A longer name first: one that is there already must not get its prefix twice.
    std::sort(names.begin(), names.end(), [](const auto& a, const auto& b) { return a.size() > b.size(); });
    for (const auto& name : names) {
        formula = RenameInFormula(formula, name, placed.prefix + "_" + name);
    }
    return formula;
}

std::string WhyFixed(const Placed& placed, const PartParameter& own, const std::vector<AdaptiveSize>& adaptive) {
    if (!placed.part->copy.empty()) {
        return "The assembly keeps an older copy of '" + placed.part->name + "'. Choose Update Parts first";
    }
    if (!placed.part->configurations.empty()) {
        return "'" + placed.part->name + "' has a table of sizes. Choose a version of it instead";
    }
    if (own.isTaken) {
        return "It comes from another file. Change it there";
    }
    const bool adapts = own.featureId.empty() && std::any_of(adaptive.begin(), adaptive.end(), [&](const auto& size) {
        return size.parameter == own.parameter && std::find(placed.places.begin(), placed.places.end(), size.componentId) != placed.places.end();
    });
    return adapts ? "It follows a distance in the assembly, see Adapt Size" : std::string();
}

/// With `drivers` in place of those of the assembly
kernel::Result<std::vector<PlacedParameter>> Evaluate(const ICommandSession& session, const std::vector<Placed>& parts, const std::vector<PartDriver>& drivers) {
    using Out = kernel::Result<std::vector<PlacedParameter>>;
    std::vector<PlacedParameter> out;
    std::vector<ParameterInput> inputs;
    for (const auto& p : session.ListGlobalParameters()) {
        inputs.push_back({p.name, p.expression});
    }
    const auto adaptive = ReadAdaptiveSizes(session);
    for (const auto& placed : parts) {
        std::set<std::string> known;
        for (const auto& own : placed.part->sizes) {
            known.insert(Lower(own.name));
        }
        for (const auto& own : placed.part->sizes) {
            PlacedParameter one{placed.prefix + "_" + own.name, placed.part->name, placed.file, placed.componentId, own};
            one.whyFixed = WhyFixed(placed, own, adaptive);
            const auto driver = std::find_if(drivers.begin(), drivers.end(), [&](const auto& d) {
                return d.featureId == own.featureId && d.parameter == own.parameter &&
                       std::find(placed.places.begin(), placed.places.end(), d.componentId) != placed.places.end();
            });
            if (driver != drivers.end()) {
                one.driver = driver->formula;
            }
            const auto names = NamesInFormula(own.expression);
            const bool follows = !names.empty() && std::all_of(names.begin(), names.end(), [&](const auto& name) { return known.contains(name); });
            inputs.push_back({one.name, !one.driver.empty() ? one.driver : follows ? Outside(own.expression, placed) : NumberText(own.value)});
            out.push_back(std::move(one));
        }
    }
    ParameterTable table;
    if (std::string error; !table.SetExpressions(inputs, &error)) {
        return Out::Failure(std::move(error));
    }
    for (auto& one : out) {
        one.value = table.GetValue(one.name).value_or(one.own.value);
    }
    return Out::Success(std::move(out));
}

} // namespace

std::vector<PartDriver> ReadPartDrivers(const ICommandSession& session) { return ReadKept(session).drivers; }

CommandResult WritePartDrivers(ICommandSession& session, ComponentLibrary& library, const std::vector<PartDriver>& drivers) {
    const auto parts = PartsOf(session, library, ReadKept(session));
    if (const auto works = Evaluate(session, parts, drivers); !works) {
        return CommandResult::Failure("PartParameters", works.error);
    }
    if (drivers.empty()) {
        return session.SetRecord(kPartParametersRecord, {});
    }
    json out{{"drivers", json::array()}, {"names", json::object()}};
    for (const auto& d : drivers) {
        out["drivers"].push_back({{"part", d.componentId}, {"feature", d.featureId}, {"parameter", d.parameter}, {"formula", d.formula}});
    }
    for (const auto& p : parts) {
        for (const auto& id : p.places) {
            out["names"][id] = p.prefix;
        }
    }
    return session.SetRecord(kPartParametersRecord, out.dump(-1, ' ', false, json::error_handler_t::replace));
}

kernel::Result<std::vector<PlacedParameter>> PlacedParameters(const ICommandSession& session, ComponentLibrary& library) {
    const auto kept = ReadKept(session);
    return Evaluate(session, PartsOf(session, library, kept), kept.drivers);
}

kernel::Result<PartEdit> PlanPartEdit(const ICommandSession& session, ComponentLibrary& library, std::string_view name, std::string_view formula) {
    using Out = kernel::Result<PartEdit>;
    const auto kept = ReadKept(session);
    const auto parts = PartsOf(session, library, kept);
    // Works also while the formulas have no result, so that they can be corrected.
    const auto all = Evaluate(session, parts, {});
    if (!all) {
        return Out::Failure(all.error);
    }
    const auto found = std::find_if(all.value.begin(), all.value.end(), [&](const auto& p) { return Lower(p.name) == Lower(std::string(name)); });
    if (found == all.value.end()) {
        return Out::Failure("There is no parameter '" + std::string(name) + "'");
    }
    if (!found->whyFixed.empty()) {
        return Out::Failure(found->whyFixed);
    }
    const auto placed = std::find_if(parts.begin(), parts.end(), [&](const auto& p) { return p.file == found->file; });

    std::set<std::string> ofAssembly;
    for (const auto& p : session.ListGlobalParameters()) {
        ofAssembly.insert(Lower(p.name));
    }
    std::string whole(formula); // With the names of the assembly
    std::string inside(formula); // With the names of the part
    bool reachesOutside = false;
    const auto names = NamesInFormula(formula);
    for (const auto& used : std::set<std::string>(names.begin(), names.end())) {
        const auto isOwn = [&](const PartParameter& own) { return Lower(own.name) == used || Lower(placed->prefix + "_" + own.name) == used; };
        const auto own = std::find_if(placed->part->sizes.begin(), placed->part->sizes.end(), isOwn);
        if (ofAssembly.contains(used)) {
            reachesOutside = true;
        } else if (own != placed->part->sizes.end()) {
            whole = RenameInFormula(whole, used, placed->prefix + "_" + own->name);
            inside = RenameInFormula(inside, used, own->name);
            // A size of a feature has a name only here, so its part cannot use it.
            reachesOutside = reachesOutside || !own->featureId.empty();
        } else {
            reachesOutside = reachesOutside || std::any_of(all.value.begin(), all.value.end(), [&](const auto& p) { return Lower(p.name) == used; });
        }
    }
    PartEdit out{kept.drivers, std::nullopt, found->file};
    std::erase_if(out.drivers, [&](const auto& d) {
        return d.featureId == found->own.featureId && d.parameter == found->own.parameter &&
               std::find(placed->places.begin(), placed->places.end(), d.componentId) != placed->places.end();
    });
    if (reachesOutside) {
        out.drivers.push_back({placed->componentId, found->own.featureId, found->own.parameter, whole});
        if (const auto works = Evaluate(session, parts, out.drivers); !works) {
            return Out::Failure(works.error);
        }
    } else {
        out.change = PartChange{found->file};
        if (found->own.featureId.empty()) {
            out.change->parameters.push_back({found->own.parameter, inside});
        } else {
            out.change->links.push_back({found->own.featureId, found->own.parameter, inside});
        }
    }
    return Out::Success(std::move(out));
}

kernel::Result<std::vector<PartChange>> ChangesFromDrivers(const ICommandSession& session, ComponentLibrary& library) {
    using Out = kernel::Result<std::vector<PartChange>>;
    std::vector<PartChange> out;
    const auto kept = ReadKept(session);
    if (kept.drivers.empty()) {
        return Out::Success(std::move(out));
    }
    const auto all = Evaluate(session, PartsOf(session, library, kept), kept.drivers);
    if (!all) {
        return Out::Failure(all.error);
    }
    for (const auto& p : all.value) {
        if (p.driver.empty() || !p.whyFixed.empty() || (IsSame(p.value, p.own.value) && IsNumber(p.own.expression))) {
            continue;
        }
        auto found = std::find_if(out.begin(), out.end(), [&](const auto& c) { return c.file == p.file; });
        if (found == out.end()) {
            out.push_back({p.file});
            found = std::prev(out.end());
        }
        if (p.own.featureId.empty()) {
            found->parameters.push_back({p.own.parameter, NumberText(p.value)});
        } else {
            found->links.push_back({p.own.featureId, p.own.parameter, NumberText(p.value)});
        }
    }
    return Out::Success(std::move(out));
}

CommandResult ChangePart(ICommandSession& part, const PartChange& change) { return part.ChangeParameters({change.parameters, {}, change.links}); }

namespace {

/// The part with the change, as it would be saved
kernel::Result<DocumentState> Changed(const PartChange& change, ComponentLibrary& library) {
    using Out = kernel::Result<DocumentState>;
    const auto draft = library.Drafts().Find(change.file);
    const auto state = draft ? kernel::Result<DocumentState>::Success(*draft) : LoadDocument(PresentPath(change.file), &library);
    if (!state) {
        return Out::Failure(state.error);
    }
    DocumentSession part;
    if (const auto loaded = part.LoadState(state.value); !loaded.ok) {
        return Out::Failure(loaded.error);
    }
    if (const auto changed = ChangePart(part, change); !changed.ok) {
        return Out::Failure(changed.error);
    }
    auto now = part.ExportState();
    now.properties = state.value.properties; // The material and the like, which a session does not know
    return Out::Success(std::move(now));
}

} // namespace

std::optional<std::string> WhyRefused(const PartChange& change, ComponentLibrary& library) {
    const auto changed = Changed(change, library);
    return changed ? std::nullopt : std::optional(changed.error);
}

bool IsReached(const PlacedParameter& size) {
    // One that is fixed gets no number from the assembly, and says why.
    return size.driver.empty() || !size.whyFixed.empty() || IsSame(size.value, size.own.value);
}

std::string SizesNotReached(const std::vector<PlacedParameter>& all) {
    std::string out;
    for (const auto& size : all) {
        if (!IsReached(size)) {
            out += (out.empty() ? "" : ", ") + size.name;
        }
    }
    return out;
}

kernel::Result<bool> ChangeDraft(const PartChange& change, ComponentLibrary& library) {
    auto changed = Changed(change, library);
    if (!changed) {
        return kernel::Result<bool>::Failure(changed.error);
    }
    library.Drafts().Put(change.file, std::move(changed.value));
    return kernel::Result<bool>::Success(true);
}

std::vector<std::string> DraftsUsedBy(const ICommandSession& session, const ComponentLibrary& library) {
    std::vector<std::string> out;
    std::set<const ComponentPart*> seen;
    const auto visit = [&](const auto& self, const std::shared_ptr<const ComponentPart>& part) -> void {
        if (!part || !seen.insert(part.get()).second || generators::IsLibraryKey(part->file)) {
            return;
        }
        for (const auto& child : part->children) {
            self(self, child.part);
        }
        for (const auto& source : part->sources) {
            self(self, source);
        }
        if (part->copy.empty() && library.Drafts().Find(part->file) && std::find(out.begin(), out.end(), part->file) == out.end()) {
            out.push_back(part->file);
        }
    };
    for (const auto& f : session.ListFeatures()) {
        if (!f.notLoaded) {
            visit(visit, f.component);
        }
    }
    return out;
}

} // namespace spark3d::document
