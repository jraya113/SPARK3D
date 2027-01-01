#include "assistant_studies.hpp"

#include "simulation.hpp"
#include "simulation_names.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/simulation/optimize_shape.hpp"
#include "spark3d/simulation/refine.hpp"
#include "spark3d/simulation/study_answers.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using services::mcp::ToolAnswer;
using simulation::Study;
using simulation::StudyBook;
using Host = AssistantConnection::Host;

constexpr auto kSetSchema = R"({"type": "object", "required": ["study"], "properties": {"study": {"type": "object",
  "description": "The study. With the id of one that is there, only the fields that you give change, and a list replaces the old list. Without id, a new one is added", "properties": {
  "id": {"type": "integer"}, "name": {"type": "string"},
  "kind": {"type": "string", "enum": ["stress", "vibration", "buckling", "heat", "heatStress", "flow", "warping", "impact", "cooling", "fatigue"], "description": "stress when left out"},
  "body": {"type": "string", "description": "ID of the body"},
  "material": {"type": "object", "description": "Only {\"name\": ...} takes one of the materials library. Else also young, yield and breaks: [strength, stretch] in MPa, poisson, density in kg/m3, conductivity in W/(m K), expansion in 1/K"},
  "others": {"type": "array", "description": "More bodies that touch the first one: {\"body\": ID, \"material\": ...}. Add the bodies of the welds too: welded bodies then hold together only at their welds", "items": {"type": "object"}},
  "contact": {"type": "string", "enum": ["glued", "sliding", "touching", "none"], "description": "What happens where bodies touch"},
  "friction": {"type": "number", "description": "Between bodies that are touching"},
  "yields": {"type": "boolean", "description": "Stress: the material can bend for good, and the study also shows what stays after the load is gone"},
  "largeMovement": {"type": "boolean"},
  "welds": {"type": "object", "description": "How welds are checked. The loads must have their safety factors in them", "properties": {
    "code": {"type": "string", "enum": ["eurocode", "aisc"]}, "filler": {"type": "number", "description": "AISC: tensile strength in MPa"},
    "strongerAcross": {"type": "boolean", "description": "AISC: up to 1.5 times as strong across the weld"}}},
  "supports": {"type": "array", "items": {"type": "object", "required": ["kind", "faces"], "properties": {
    "kind": {"type": "string", "enum": ["fixed", "frictionless", "pin", "displacement"]}, "name": {"type": "string"},
    "faces": {"type": "array", "items": {"type": "string"}, "description": "IDs of faces. For another body than the first one, body#face"},
    "holds": {"type": "array", "items": {"type": "boolean"}, "description": "Pin: across, along and around its axis"},
    "move": {"type": "array", "description": "Displacement: mm along X, Y and Z, null is free"}}}},
  "loads": {"type": "array", "items": {"type": "object", "required": ["kind", "magnitude"], "properties": {
    "kind": {"type": "string", "enum": ["force", "pressure", "bearing", "moment", "gravity", "spin", "warming", "temperature", "heatFlow", "convection", "heatSource", "heatSpot", "wind", "flowSpeed", "flowVolume", "flowPressure", "speed", "fan", "preload"]},
    "name": {"type": "string"}, "faces": {"type": "array", "items": {"type": "string"}},
    "magnitude": {"type": "number", "description": "force, bearing, preload: N. pressure: MPa. moment: N m. gravity: m/s2. spin: rpm. warming: K. temperature: Celsius. heatFlow, heatSource, heatSpot: W. convection: W/(m2 K). wind, flowSpeed, speed: m/s. flowVolume: L/min. flowPressure: kPa. fan: m3/h"},
    "along": {"type": "string", "enum": ["face", "vector"], "description": "Against the face or around its axis, or along direction"},
    "direction": {"type": "array", "items": {"type": "number"}}, "ambient": {"type": "number", "description": "Convection: Celsius"},
    "at": {"type": "array", "items": {"type": "number"}}, "diameter": {"type": "number"}, "body": {"type": "string"},
    "hitsFloor": {"type": "boolean"}, "friction": {"type": "number"}}}},
  "fatigue": {"type": "object", "description": "How the loads come and go", "properties": {
    "cycle": {"type": "string", "enum": ["onAndOff", "backAndForth", "ratio", "history"]}, "ratio": {"type": "number", "description": "Lowest load as a part of the highest, -1 to 0.99"},
    "history": {"type": "array", "items": {"type": "number"}, "description": "Multiples of the loads, one after the other"},
    "mean": {"type": "string", "enum": ["goodman", "gerber", "soderberg", "none"]},
    "finish": {"type": "string", "enum": ["polished", "ground", "machined", "rolled", "forged", "welded"]},
    "wanted": {"type": "number", "description": "Cycles, or runs through the history, that it should last for"}, "survive": {"type": "number", "description": "Share of parts, 0.5 to 0.999"}}},
  "elementSize": {"type": "number", "description": "mm. 0 finds one"}, "modes": {"type": "integer"}, "impactMs": {"type": "number"}}}}})";

constexpr auto kIdSchema = R"({"type": "object", "required": ["id"], "properties": {"id": {"type": "integer", "description": "ID of the study"}}})";

constexpr auto kShapesSchema = R"({"type": "object", "required": ["id"], "properties": {
  "id": {"type": "integer", "description": "ID of a stress study of one body"},
  "share": {"type": "number", "description": "How much of the material stays, 0.1 to 0.9. 0.45 when left out"},
  "through": {"type": "string", "enum": ["x", "y", "z"], "description": "Only cuts straight through along this axis. Any shape when left out, which needs a 3D printer"},
  "kept_faces": {"type": "array", "items": {"type": "string"}, "description": "More faces that must stay. Those with supports and loads always do"}}})";

ToolAnswer Failed(const QString& reason) { return {false, reason.toStdString(), {}}; }
ToolAnswer Failed(const std::string& reason) { return {false, reason, {}}; }
ToolAnswer Stopped() { return Failed(AssistantConnection::tr("Spark Designer has stopped the connection")); }
ToolAnswer NoStudy() { return Failed(AssistantConnection::tr("There is no study with this ID")); }
ToolAnswer Done(const QJsonObject& answer) { return {true, QJsonDocument(answer).toJson(QJsonDocument::Compact).toStdString(), {}}; }
QJsonObject Parse(const std::string& text) { return QJsonDocument::fromJson(QByteArray::fromStdString(text)).object(); }
QString Text(const std::string& text) { return QString::fromStdString(text); }

const Study* Find(const StudyBook& book, int id) {
    const auto it = std::ranges::find(book.studies, id, &Study::id);
    return it == book.studies.end() ? nullptr : &*it;
}

QJsonArray StudiesOf(const StudyBook& book) { return Parse(simulation::Serialize(book))["studies"].toArray(); }

ToolAnswer List(const Simulation& simulation) {
    auto studies = StudiesOf(simulation.Book());
    for (auto each : studies) {
        auto study = each.toObject();
        study["missing"] = Text(simulation::MissingInput(*Find(simulation.Book(), study["id"].toInt())));
        each = study;
    }
    return Done({{"studies", studies}});
}

/// Reads the material as the file has it. A name alone stands for the one of the library.
kernel::Result<QJsonObject> WholeMaterial(const QJsonObject& given, const QJsonObject& before) {
    using Out = kernel::Result<QJsonObject>;
    QJsonObject out = before;
    if (given.size() == 1 && given.contains("name")) {
        const auto* known = materials::Find(given["name"].toString().toStdString());
        if (!known) {
            return Out::Failure(AssistantConnection::tr("The materials library has no \"%1\"").arg(given["name"].toString()).toStdString());
        }
        StudyBook book;
        book.studies.emplace_back().material = simulation::FromLibrary(*known);
        return Out::Success(StudiesOf(book)[0].toObject()["material"].toObject());
    }
    for (auto it = given.begin(); it != given.end(); ++it) {
        out[it.key()] = it.value();
    }
    out.remove("fatigue"); // Belongs to the material that was there before.
    return Out::Success(out);
}

/// Fills in what a support or a load needs and was not given.
QJsonArray Completed(const QJsonArray& items, const QJsonObject& usual, int& nextId) {
    QJsonArray out;
    for (const auto& item : items) {
        auto whole = usual;
        const auto given = item.toObject();
        for (auto it = given.begin(); it != given.end(); ++it) {
            whole[it.key()] = it.value();
        }
        if (whole["id"].toInt() <= 0) {
            whole["id"] = nextId++;
        }
        if (whole["name"].toString().isEmpty()) {
            const QString kind = whole["kind"].toString();
            whole["name"] = QStringLiteral("%1 %2").arg(kind.left(1).toUpper() + kind.mid(1)).arg(whole["id"].toInt());
        }
        if (given.contains("direction") && !given.contains("along")) {
            whole["along"] = "vector";
        }
        out.append(whole);
    }
    return out;
}

/// The study as the file has it, with what an assistant has given over it.
kernel::Result<QJsonObject> Joined(QJsonObject study, const QJsonObject& given, int& nextId) {
    using Out = kernel::Result<QJsonObject>;
    const QJsonObject usualSupport{{"faces", QJsonArray{}}, {"holds", QJsonArray{true, true, false}}, {"move", QJsonArray{0, 0, 0}}};
    const QJsonObject usualLoad{{"faces", QJsonArray{}}, {"along", "face"}, {"direction", QJsonArray{0, 0, -1}}, {"ambient", 20}, {"at", QJsonArray{0, 0, 0}}, {"diameter", 5}, {"friction", 0.3}};
    for (auto it = given.begin(); it != given.end(); ++it) {
        const QString key = it.key();
        if (key == "material") {
            const auto material = WholeMaterial(it.value().toObject(), study["material"].toObject());
            if (!material) {
                return Out::Failure(material.error);
            }
            study[key] = material.value;
        } else if (key == "supports" || key == "loads") {
            study[key] = Completed(it.value().toArray(), key == "loads" ? usualLoad : usualSupport, nextId);
        } else if (key == "fatigue" || key == "welds") {
            const QJsonObject usual = key == "welds" ? QJsonObject{{"code", "eurocode"}, {"filler", 482.0}, {"strongerAcross", false}}
                                                     : QJsonObject{{"cycle", "onAndOff"}, {"mean", "goodman"}, {"finish", "machined"}, {"wanted", 1.0e6}, {"survive", 0.99}};
            QJsonObject whole = QJsonValue(study[key]).toObject(usual);
            const auto settings = it.value().toObject();
            for (auto s = settings.begin(); s != settings.end(); ++s) {
                whole[s.key()] = s.value();
            }
            study[key] = whole;
        } else if (key == "others") {
            QJsonArray parts;
            for (const auto& entry : it.value().toArray()) {
                const auto material = WholeMaterial(entry.toObject()["material"].toObject(), study["material"].toObject());
                if (!material) {
                    return Out::Failure(material.error);
                }
                parts.append(QJsonObject{{"body", entry.toObject()["body"]}, {"material", material.value}});
            }
            study[key] = parts;
        } else {
            study[key] = it.value();
        }
    }
    if (study.contains("others")) {
        for (const auto& [key, value] : {std::pair<QString, QJsonValue>{"contacts", QJsonArray{}}, {"contact", "glued"}, {"friction", 0.0}, {"contactGap", 0.0}}) {
            if (!study.contains(key)) {
                study[key] = value;
            }
        }
    }
    return Out::Success(study);
}

/// The first body and mild steel, as in New Study.
Study NewStudy(const StudyBook& book, const document::ICommandSession& session) {
    Study study;
    study.id = book.nextId;
    study.name = FreshName(book.studies, "Study");
    if (const auto bodies = session.ListBodies(); !bodies.empty()) {
        study.bodyId = bodies.front().id;
    }
    if (const auto* steel = materials::Find("Steel, Mild")) {
        study.material = simulation::FromLibrary(*steel);
    }
    return study;
}

ToolAnswer SetNow(Simulation& simulation, const document::ICommandSession& session, const QJsonObject& given) {
    auto book = simulation.Book();
    int id = given["id"].toInt();
    if (id == 0) {
        book.studies.push_back(NewStudy(book, session));
        id = book.nextId++;
    }
    if (!Find(book, id)) {
        return NoStudy();
    }
    auto whole = Parse(simulation::Serialize(book));
    auto studies = whole["studies"].toArray();
    int nextId = book.nextId;
    for (auto each : studies) {
        if (each.toObject()["id"].toInt() != id) {
            continue;
        }
        auto wanted = given;
        wanted["id"] = id;
        const auto study = Joined(each.toObject(), wanted, nextId);
        if (!study) {
            return Failed(study.error);
        }
        each = study.value;
    }
    whole["studies"] = studies;
    whole["active"] = id;
    whole["nextId"] = nextId;
    auto read = simulation::Parse(QJsonDocument(whole).toJson(QJsonDocument::Compact).toStdString());
    if (!read) {
        return Failed(read.error);
    }
    const auto& study = *Find(read.value, id);
    for (const auto& body : simulation::BodiesOf(study)) {
        if (!session.GetBodyShape(body)) {
            return Failed(AssistantConnection::tr("There is no body with the ID \"%1\"").arg(Text(body)));
        }
    }
    const QString missing = Text(simulation::MissingInput(study));
    simulation.SetBook(std::move(read.value));
    return Done({{"id", id}, {"missing", missing}});
}

QJsonObject Describe(const simulation::StudyResult& result) {
    const auto answer = simulation::InWords(result);
    QJsonArray words;
    for (const auto& sentence : answer.sentences) {
        words.append(Text(sentence));
    }
    QJsonArray warnings;
    for (const auto& warning : result.warnings) {
        warnings.append(Text(warning));
    }
    QJsonArray steps;
    for (std::size_t i = 0; i < std::min<std::size_t>(result.steps.size(), 50); ++i) {
        QJsonObject step{{"value", result.steps[i].value}};
        for (const auto quantity : simulation::QuantitiesOf(result, i)) {
            const auto values = simulation::ValuesOf(result, i, quantity);
            const auto range = simulation::RangeOf(values);
            if (range.low.node < 0 || range.high.node < 0) {
                continue;
            }
            const auto place = [&](int node) {
                const auto n = static_cast<std::size_t>(node);
                return n < result.mesh.nodes.size() ? QJsonArray{result.mesh.nodes[n].x, result.mesh.nodes[n].y, result.mesh.nodes[n].z} : QJsonArray{};
            };
            step[QString::fromUtf8(simulation::TitleOf(quantity))] = QJsonObject{{"unit", QString::fromUtf8(simulation::UnitOf(quantity))},
                                                                               {"least", range.low.value},
                                                                               {"least_at", place(range.low.node)},
                                                                               {"most", range.high.value},
                                                                               {"most_at", place(range.high.node)}};
        }
        steps.append(step);
    }
    constexpr std::array kVerdicts{"good", "bad", "unknown"};
    QJsonObject out{{"answer", words}, {"verdict", kVerdicts.at(static_cast<std::size_t>(answer.verdict))}, {"warnings", warnings}, {"steps", steps}, {"mass_kg", result.massKg}, {"elements", static_cast<qint64>(result.mesh.elements.size())}};
    if (const auto drag = simulation::DragOf(result)) {
        out["drag_n"] = drag->force;
    }
    return out;
}

/// Runs `work` in another thread, and ends it when the person presses Stop.
template <typename Work>
auto Watched(const Host& host, simulation::RunRequest& request, Work work) {
    std::atomic<bool> cancelled = false;
    request.cancel = &cancelled;
    auto running = std::async(std::launch::async, [&]() { return work(request); });
    while (running.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready) {
        cancelled = cancelled || host.isStopped();
    }
    return running.get();
}

/// The study with this ID and what is needed to solve it. The answer says why there is none.
struct Asked {
    Study study;
    simulation::RunRequest request;
    ToolAnswer problem;
    bool ready = false;
};
Asked Ask(const Simulation& simulation, const Host& host, int id) {
    Asked out;
    const bool ran = host.run([&]() {
        const auto* study = Find(simulation.Book(), id);
        if (!study) {
            out.problem = NoStudy();
            return;
        }
        if (const auto missing = simulation::MissingInput(*study); !missing.empty()) {
            out.problem = Failed(missing);
            return;
        }
        auto request = simulation.Prepare(*study);
        if (!request) {
            out.problem = Failed(request.error);
            return;
        }
        out.study = *study;
        out.request = std::move(request.value);
        out.ready = true;
    });
    if (!ran) {
        out.problem = Stopped();
    }
    return out;
}

/// Shows the results, unless the person has changed the study meanwhile.
bool KeepResults(Simulation& simulation, const Host& host, const Study& study, Simulation::Solved solved) {
    return host.run([&]() {
        if (const auto* now = Find(simulation.Book(), study.id); now && *now == study) {
            simulation.Keep(study.id, std::move(solved));
        }
    });
}

ToolAnswer FailedRun(const std::string& error) { return error.empty() ? Failed(AssistantConnection::PausedReason()) : Failed(error); }

ToolAnswer Solve(Simulation& simulation, const Host& host, int id) {
    auto asked = Ask(simulation, host, id);
    if (!asked.ready) {
        return asked.problem;
    }
    auto solved = Watched(host, asked.request, [](const simulation::RunRequest& request) { return Simulation::Solve(request); });
    if (!solved) {
        return FailedRun(solved.error);
    }
    const auto answer = Describe(solved.value.result);
    return KeepResults(simulation, host, asked.study, std::move(solved.value)) ? Done(answer) : Stopped();
}

ToolAnswer Refine(Simulation& simulation, const Host& host, int id) {
    auto asked = Ask(simulation, host, id);
    if (!asked.ready) {
        return asked.problem;
    }
    if (!simulation::CanRefine(asked.study.kind)) {
        return Failed(AssistantConnection::tr("Only studies of stress, heat and stress, and fatigue can be refined"));
    }
    auto refined = Watched(host, asked.request, [](const simulation::RunRequest& request) { return simulation::RefineStudy(request); });
    if (!refined) {
        return FailedRun(refined.error);
    }
    auto answer = Describe(refined.value.result);
    QJsonArray rounds;
    for (const auto& round : refined.value.rounds) {
        rounds.append(QJsonObject{{"element_size", round.size}, {"elements", static_cast<qint64>(round.elements)}, {"highest_stress", round.stress}, {"at", QJsonArray{round.at.x, round.at.y, round.at.z}}});
    }
    answer["rounds"] = rounds;
    answer["mesh"] = Text(simulation::InWords(refined.value));
    return KeepResults(simulation, host, asked.study, {std::move(refined.value.result), {}, {}, {}}) ? Done(answer) : Stopped();
}

ToolAnswer AddLighterShape(document::ICommandSession& session, const Host& host, const simulation::LighterShapes& found) {
    const auto& shape = found.shapes.front();
    const auto mesh = kernel::MakeMeshShape(shape.surface);
    if (!mesh) {
        return Failed(mesh.error);
    }
    const auto body = document::MakeImportedBody("Lighter Shape", mesh.value);
    if (!body) {
        return Failed(body.error);
    }
    if (const auto added = session.AddFeatures({body.value}); !added.ok) {
        return Failed(added.error);
    }
    host.changed();
    QJsonArray warnings;
    for (const auto& warning : found.warnings) {
        warnings.append(Text(warning));
    }
    return Done({{"body", Text(session.ListBodies().back().id)}, {"mass_kg", shape.massKg}, {"mass_before_kg", found.massBefore}, {"stiffness_compared", shape.stiffness}, {"safety_estimate", shape.safety}, {"safety_before", found.safetyBefore}, {"only_for_3d_printing", shape.hollow}, {"warnings", warnings}});
}

ToolAnswer Lighten(const Simulation& simulation, document::ICommandSession& session, const Host& host, const QJsonObject& input) {
    auto asked = Ask(simulation, host, input["id"].toInt());
    if (!asked.ready) {
        return asked.problem;
    }
    if (asked.study.kind != simulation::StudyKind::Stress || !asked.study.others.empty()) {
        return Failed(AssistantConnection::tr("This needs a stress study of one body"));
    }
    simulation::ShapeOptions options;
    options.shares = {std::clamp(input["share"].toDouble(0.45), 0.1, 0.9)};
    options.through = input.contains("through") ? static_cast<int>(QStringLiteral("xyz").indexOf(input["through"].toString())) : -1;
    for (const auto& face : input["kept_faces"].toArray()) {
        options.keptFaces.push_back(face.toString().toStdString());
        if (!asked.request.faceIndices.contains(options.keptFaces.back())) {
            return Failed(AssistantConnection::tr("The body has no face \"%1\"").arg(face.toString()));
        }
    }
    const auto found = Watched(host, asked.request, [&options](const simulation::RunRequest& request) { return simulation::OptimizeShape(request, options); });
    if (!found) {
        return FailedRun(found.error);
    }
    ToolAnswer answer;
    return host.run([&]() { answer = AddLighterShape(session, host, found.value); }) ? answer : Stopped();
}

} // namespace

std::vector<services::mcp::ExtraTool> StudyTools(Simulation& simulation, document::ICommandSession& session, const Host& host) {
    auto* tab = &simulation;
    const auto once = [host](std::function<ToolAnswer(const QJsonObject&)> use) {
        return [host, use = std::move(use)](const std::string& arguments) {
            ToolAnswer answer;
            return host.run([&]() { answer = use(Parse(arguments)); }) ? answer : Stopped();
        };
    };
    return {{"list_studies", "The simulation studies of the document with their supports and loads, and what each still needs before it can be solved", R"({"type": "object", "properties": {}})", false,
             once([tab](const QJsonObject&) { return List(*tab); })},
            {"set_study",
             "Adds or changes a simulation study: whether a part holds (stress), stays bent (stress with yields), how often it can take a load (fatigue), whether bolted parts slip (stress with "
             "contact touching and a preload on the shank of each bolt), vibration, buckling, heat, flow, impact, cooling. The answer says what is still missing",
             kSetSchema, true, once([tab, &session](const QJsonObject& input) { return SetNow(*tab, session, input["study"].toObject()); })},
            {"solve_study", "Solves a study, shows its results in Spark Designer, and answers in words and with the lowest and highest values. Takes from seconds to minutes", kIdSchema, true,
             [tab, host](const std::string& arguments) { return Solve(*tab, host, Parse(arguments)["id"].toInt()); }},
            {"refine_study",
             "Solves a stress or fatigue study again with smaller elements at the highest stress until it stays the same. Says whether the peak is real or comes from a sharp corner. Takes several "
             "times as long as solve_study",
             kIdSchema, true, [tab, host](const std::string& arguments) { return Refine(*tab, host, Parse(arguments)["id"].toInt()); }},
            {"make_lighter_shape",
             "Finds a shape that carries the loads of a stress study with less material, and adds it as a new mesh body, which export_model can write as STL. Takes a minute or a few", kShapesSchema, true,
             [tab, &session, host](const std::string& arguments) { return Lighten(*tab, session, host, Parse(arguments)); }}};
}

} // namespace spark3d::ui::desktop
