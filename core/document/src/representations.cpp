#include "spark3d/document/representations.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;

json ToJson(const kernel::Plane3& p) {
    return {p.origin.x, p.origin.y, p.origin.z, p.normal.x, p.normal.y, p.normal.z, p.xDir.x, p.xDir.y, p.xDir.z};
}

kernel::Plane3 PlaneFrom(const json& j) {
    const auto v = j.get<std::array<double, 9>>();
    return {{v[0], v[1], v[2]}, {v[3], v[4], v[5]}, {v[6], v[7], v[8]}};
}

json ToJson(const AssemblyValues& state) {
    json values = json::object();
    for (const auto& [id, own] : state.values) {
        for (const auto& [name, value] : own) {
            values[id][name] = value.formula.empty() ? json(value.number) : json{{"number", value.number}, {"formula", value.formula}};
        }
    }
    json places = json::object();
    for (const auto& [id, place] : state.places) {
        places[id] = ToJson(place);
    }
    return {{"values", values}, {"suppressed", state.suppressed}, {"places", places}};
}

constexpr std::array<std::pair<ViewSection::Kind, const char*>, 3> kSections{
    {{ViewSection::Kind::Half, "half"}, {ViewSection::Kind::Quarter, "quarter"}, {ViewSection::Kind::ThreeQuarter, "threeQuarter"}}};

json ToJson(const ViewSection& section) {
    const auto name = std::find_if(kSections.begin(), kSections.end(), [&](const auto& entry) { return entry.first == section.kind; });
    json j{{"kind", name->second}, {"first", ToJson(section.first)}};
    if (section.second) {
        j["second"] = ToJson(*section.second);
    }
    return j;
}

/// Nothing for a kind that only a newer version has.
std::optional<ViewSection> SectionFrom(const json& j) {
    const auto kind = std::find_if(kSections.begin(), kSections.end(), [name = j.at("kind").get<std::string>()](const auto& entry) { return name == entry.second; });
    if (kind == kSections.end()) {
        return std::nullopt;
    }
    ViewSection section{kind->first, PlaneFrom(j.at("first")), std::nullopt};
    if (j.contains("second")) {
        section.second = PlaneFrom(j.at("second"));
    }
    return section;
}

AssemblyValues ValuesFrom(const json& j) {
    AssemblyValues state;
    state.suppressed = j.value("suppressed", state.suppressed);
    const auto values = j.value("values", std::map<std::string, std::map<std::string, json>>{});
    for (const auto& [id, own] : values) {
        for (const auto& [name, value] : own) {
            state.values[id][name] = value.is_object() ? AssemblyValues::Value{value.at("number").get<double>(), value.at("formula").get<std::string>()}
                                                       : AssemblyValues::Value{value.get<double>(), {}};
        }
    }
    const auto places = j.value("places", std::map<std::string, json>{});
    for (const auto& [id, place] : places) {
        state.places[id] = PlaneFrom(place);
    }
    return state;
}

/// How the parts are held now.
AssemblyValues Now(const ICommandSession& session) {
    AssemblyValues now;
    for (const auto& f : session.ListFeatures()) {
        if (f.type == FeatureType::Component) {
            now.places[f.id] = f.plane;
        } else if (f.type == FeatureType::Constraint) {
            // One that went along with something else is not a choice of its own.
            now.suppressed[f.id] = f.suppressed && f.suppressedWith.empty();
            for (const auto& [name, number] : f.parameters) {
                const auto formula = f.formulas.find(name);
                now.values[f.id][name] = {number, formula == f.formulas.end() ? std::string() : formula->second};
            }
        }
    }
    return now;
}

/// Puts what the active position has now into the place that it belongs to.
void KeepActive(Representations& r, AssemblyValues now) {
    if (r.activePosition == 0) {
        r.main = std::move(now);
        return;
    }
    Position* active = r.FindPosition(r.activePosition);
    if (!active) {
        return;
    }
    AssemblyValues own;
    for (auto& [id, values] : now.values) {
        // A constraint that was added meanwhile belongs to every position.
        auto& main = r.main.values.try_emplace(id, values).first->second;
        for (const auto& [name, value] : main) {
            values.try_emplace(name); // A value that is not there counts as 0.
        }
        for (const auto& [name, value] : values) {
            if (main.try_emplace(name).first->second != value) {
                own.values[id][name] = value;
            }
        }
    }
    for (const auto& [id, isSuppressed] : now.suppressed) {
        if (r.main.suppressed.try_emplace(id, isSuppressed).first->second != isSuppressed) {
            own.suppressed[id] = isSuppressed;
        }
    }
    for (const auto& [id, place] : now.places) {
        r.main.places.try_emplace(id, place);
    }
    own.places = std::move(now.places);
    active->own = std::move(own);
}

AssemblyValues Of(const Representations& r, const Position* position) {
    AssemblyValues all = r.main;
    if (!position) {
        return all;
    }
    for (const auto& [id, values] : position->own.values) {
        for (const auto& [name, value] : values) {
            all.values[id][name] = value;
        }
    }
    for (const auto& [id, isSuppressed] : position->own.suppressed) {
        all.suppressed[id] = isSuppressed;
    }
    for (const auto& [id, place] : position->own.places) {
        all.places[id] = place;
    }
    return all;
}

template <class Item>
int NextId(const std::vector<Item>& items) {
    int next = 1;
    for (const auto& item : items) {
        next = std::max(next, item.id + 1);
    }
    return next;
}

template <class Item>
Item* Find(std::vector<Item>& items, int id) {
    const auto it = std::find_if(items.begin(), items.end(), [id](const auto& item) { return item.id == id; });
    return it == items.end() ? nullptr : &*it;
}

} // namespace

bool operator==(const ViewSection& a, const ViewSection& b) {
    return ToJson(a) == ToJson(b);
}

const DesignView* Representations::ActiveView() const {
    return const_cast<Representations*>(this)->FindView(activeView);
}

DesignView* Representations::FindView(int id) {
    return Find(views, id);
}

Position* Representations::FindPosition(int id) {
    return Find(positions, id);
}

Representations ReadRepresentations(const ICommandSession& session) {
    const std::string text(session.Record(kRepresentationsRecord));
    if (text.empty()) {
        return {};
    }
    Representations r;
    try {
        const json j = json::parse(text);
        for (const auto& each : j.at("views")) {
            DesignView view;
            view.id = package::WholeNumber(each.at("id"));
            view.name = each.at("name").get<std::string>();
            view.hiddenBodies = each.value("hidden", view.hiddenBodies);
            view.bodyColors = each.value("colors", view.bodyColors);
            view.isLocked = each.value("locked", false);
            if (each.contains("camera")) {
                const auto& c = each.at("camera");
                using Three = std::array<double, 3>;
                view.camera = PresentationCamera{c.at("position").get<Three>(), c.at("focalPoint").get<Three>(), c.at("viewUp").get<Three>(),
                                                 c.at("scale").get<double>(), c.at("angle").get<double>(), c.at("parallel").get<bool>()};
            }
            if (each.contains("annotations")) {
                view.annotations.emplace();
                for (const auto& annotation : each.at("annotations")) {
                    view.annotations->insert(package::WholeNumber(annotation));
                }
            }
            view.section = each.contains("section") ? SectionFrom(each.at("section")) : std::nullopt;
            r.views.push_back(std::move(view));
        }
        for (const auto& each : j.at("positions")) {
            r.positions.push_back({package::WholeNumber(each.at("id")), each.at("name").get<std::string>(), ValuesFrom(each.at("own"))});
        }
        r.activeView = package::WholeNumber(j, "activeView", 0);
        r.activePosition = package::WholeNumber(j, "activePosition", 0);
        if (j.contains("main")) {
            r.main = ValuesFrom(j.at("main"));
        }
    } catch (const json::exception&) {
        return {};
    }
    return r;
}

std::string Serialize(const Representations& r) {
    if (r.views.empty() && r.positions.empty()) {
        return {};
    }
    json views = json::array();
    for (const auto& view : r.views) {
        json one{{"id", view.id}, {"name", view.name}, {"hidden", view.hiddenBodies}, {"colors", view.bodyColors}, {"locked", view.isLocked}};
        if (view.camera) {
            const auto& c = *view.camera;
            one["camera"] = {{"position", c.position}, {"focalPoint", c.focalPoint},     {"viewUp", c.viewUp},
                             {"scale", c.parallelScale}, {"angle", c.viewAngle}, {"parallel", c.parallelProjection}};
        }
        if (view.annotations) {
            one["annotations"] = *view.annotations;
        }
        if (view.section) {
            one["section"] = ToJson(*view.section);
        }
        views.push_back(std::move(one));
    }
    json positions = json::array();
    for (const auto& position : r.positions) {
        positions.push_back({{"id", position.id}, {"name", position.name}, {"own", ToJson(position.own)}});
    }
    json j{{"views", views}, {"activeView", r.activeView}, {"positions", positions}, {"activePosition", r.activePosition}};
    if (r.activePosition != 0) {
        j["main"] = ToJson(r.main);
    }
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

CommandResult StoreRepresentations(ICommandSession& session, const Representations& representations) {
    return session.SetRecord(kRepresentationsRecord, Serialize(representations));
}

int AddView(Representations& r, const std::string& name) {
    DesignView view;
    if (const auto* active = r.ActiveView()) {
        view = *active; // A new view begins with what is shown.
    }
    view.id = NextId(r.views);
    view.name = name;
    view.isLocked = false;
    r.views.push_back(view);
    return r.activeView = view.id;
}

CommandResult AddPosition(ICommandSession& session, const std::string& name) {
    auto r = ReadRepresentations(session);
    auto now = Now(session);
    KeepActive(r, now);
    Position position;
    if (const auto* active = r.FindPosition(r.activePosition)) {
        position = *active; // It begins with where the parts are.
    }
    position.id = NextId(r.positions);
    position.name = name;
    position.own.places = std::move(now.places);
    r.activePosition = position.id;
    r.positions.push_back(std::move(position));
    return StoreRepresentations(session, r);
}

CommandResult ActivatePosition(ICommandSession& session, int id) {
    auto r = ReadRepresentations(session);
    const auto* next = r.FindPosition(id);
    if (id != 0 && !next) {
        return CommandResult::Failure("ActivatePosition", "There is no such position");
    }
    if (id == r.activePosition) {
        return CommandResult::Success("ActivatePosition");
    }
    KeepActive(r, Now(session));
    r.activePosition = id;
    const auto values = Of(r, next);
    return session.SetAssemblyValues(values, kRepresentationsRecord, Serialize(r));
}

CommandResult RemovePosition(ICommandSession& session, int id) {
    auto r = ReadRepresentations(session);
    if (id == r.activePosition) {
        return CommandResult::Failure("RemovePosition", "Activate another position first");
    }
    std::erase_if(r.positions, [id](const auto& position) { return position.id == id; });
    return StoreRepresentations(session, r);
}

} // namespace spark3d::document
