#include "assistant_motion.hpp"

#include "constraint_names.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/motion/run_motion.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using motion::MotionBook;
using services::mcp::ToolAnswer;
using Host = AssistantConnection::Host;

constexpr auto kSetSchema = R"({"type": "object", "required": ["study"], "properties": {"study": {"type": "object",
  "description": "The study. With the id of one that is there, only the fields that you give change. Without id, a new one is added", "properties": {
  "id": {"type": "integer"}, "name": {"type": "string"},
  "seconds": {"type": "number", "description": "0.05 to 120. 5 when left out"},
  "gravity": {"type": "boolean", "description": "true when left out"},
  "down": {"type": "array", "items": {"type": "number"}, "description": "Where gravity pulls, [0, 0, -1] when left out"},
  "collides": {"type": "boolean", "description": "Parts stop each other, except those that a joint connects. Slower"},
  "floor": {"type": "boolean"}, "floor_drop": {"type": "number", "description": "mm between the lowest point and the floor"},
  "friction": {"type": "number", "description": "Between parts that touch, 0 to 2"}, "bounce": {"type": "number", "description": "0 to 1"},
  "released": {"type": "array", "items": {"type": "string"}, "description": "IDs of joints that only say where the parts are at the beginning, such as angles"},
  "drivers": {"type": "array", "description": "All motors, springs and forces. A new list replaces the old one", "items": {"type": "object", "required": ["kind"], "properties": {
    "kind": {"type": "string", "enum": ["motor", "spring", "force"]}, "name": {"type": "string"}, "active": {"type": "boolean"},
    "joint": {"type": "string", "description": "Motor: ID of the joint from list_motion_studies"},
    "slides": {"type": "boolean", "description": "Motor: slides the joint instead of turning it"},
    "drive": {"type": "string", "enum": ["speed", "effort", "position"], "description": "Motor: what value is"},
    "value": {"type": "number", "description": "Motor: rpm or mm/s, N·m or N, degrees or mm. Force: N"},
    "most": {"type": "number", "description": "Motor: the largest torque in N·m or force in N. 0 is as much as it takes"},
    "body": {"type": "string"}, "item": {"type": "string", "description": "ID of a face, an edge or a corner of the body, where the force or the spring acts"},
    "other_body": {"type": "string"}, "other_item": {"type": "string", "description": "The other end of a spring"},
    "place": {"type": "array", "items": {"type": "number"}, "description": "The end of a spring that has no body: a fixed point in mm"},
    "n_per_mm": {"type": "number"}, "damping": {"type": "number", "description": "N·s/mm"}, "rest": {"type": "number", "description": "Length of the spring without load in mm. 0 is its length at the beginning"},
    "along_face": {"type": "boolean", "description": "Force: into the face or along the edge. false takes direction"},
    "direction": {"type": "array", "items": {"type": "number"}}, "flipped": {"type": "boolean"}, "turns": {"type": "boolean", "description": "Force: turns with the part"},
    "from": {"type": "number", "description": "Seconds"}, "until": {"type": "number", "description": "Seconds. 0 is for good"}}}}}}}})";

constexpr auto kRunSchema = R"({"type": "object", "required": ["id"], "properties": {
  "id": {"type": "integer", "description": "ID of the study"},
  "values_of": {"type": "array", "items": {"type": "string"}, "description": "Names of curves from an earlier answer, to get their values over time too"}}})";

ToolAnswer Failed(const QString& reason) { return {false, reason.toStdString(), {}}; }
ToolAnswer Stopped() { return Failed(AssistantConnection::tr("Spark Designer has stopped the connection")); }
ToolAnswer Done(const QJsonObject& answer) { return {true, QJsonDocument(answer).toJson(QJsonDocument::Compact).toStdString(), {}}; }
QJsonObject Parse(const std::string& text) { return QJsonDocument::fromJson(QByteArray::fromStdString(text)).object(); }

QJsonArray StudiesOf(const MotionBook& book) { return Parse(motion::ToJson(book))["studies"].toArray(); }

ToolAnswer List(const document::ICommandSession& session) {
    const auto book = motion::BookFromJson(session.Record(motion::kMotionRecord));
    if (!book) {
        return Failed(QString::fromStdString(book.error));
    }
    QJsonArray joints;
    for (const auto& f : session.ListFeatures()) {
        if (f.type == document::FeatureType::Constraint && !f.suppressed && !f.rolledBack) {
            joints.append(QJsonObject{{"id", QString::fromStdString(f.id)},
                                      {"name", QString::fromStdString(f.name)},
                                      {"can_turn", assembly::IsJoint(KindOf(f)) && assembly::CanTurn(KindOf(f))},
                                      {"can_slide", assembly::IsJoint(KindOf(f)) && assembly::CanSlide(KindOf(f))}});
        }
    }
    return Done({{"joints", joints}, {"studies", StudiesOf(book.value)}});
}

/// Puts what an assistant has given over the study with its ID, or over a new one.
kernel::Result<MotionBook> Changed(const document::ICommandSession& session, const QJsonObject& given, int& id) {
    using Out = kernel::Result<MotionBook>;
    auto book = motion::BookFromJson(session.Record(motion::kMotionRecord));
    if (!book) {
        return book;
    }
    id = given["id"].toInt();
    if (id == 0) {
        book.value.studies.push_back(motion::NewStudy(book.value, session));
        id = book.value.studies.back().id;
    }
    auto studies = StudiesOf(book.value);
    const auto found = std::find_if(studies.begin(), studies.end(), [&](const auto& s) { return s.toObject()["id"].toInt() == id; });
    if (found == studies.end()) {
        return Out::Failure(AssistantConnection::tr("There is no motion study with this ID").toStdString());
    }
    auto study = found->toObject();
    for (auto it = given.begin(); it != given.end(); ++it) {
        study[it.key()] = it.value();
    }
    study["id"] = id;
    *found = study;
    auto out = motion::BookFromJson(QJsonDocument(QJsonObject{{"version", 1}, {"studies", studies}}).toJson(QJsonDocument::Compact).toStdString());
    if (out) {
        for (auto& s : out.value.studies) {
            for (auto& d : s.drivers) {
                if (d.id == 0) {
                    const auto name = d.name;
                    motion::NameDriver(s, d);
                    d.name = name.empty() ? d.name : name;
                }
            }
        }
    }
    return out;
}

ToolAnswer Set(document::ICommandSession& session, const Host& host, const std::string& arguments) {
    ToolAnswer answer;
    const bool ran = host.run([&]() {
        int id = 0;
        const auto book = Changed(session, Parse(arguments)["study"].toObject(), id);
        if (!book) {
            answer = Failed(QString::fromStdString(book.error));
            return;
        }
        if (const auto stored = session.SetRecord(motion::kMotionRecord, motion::ToJson(book.value)); !stored.ok) {
            answer = Failed(QString::fromStdString(stored.error));
            return;
        }
        host.changed();
        answer = Done({{"id", id}});
    });
    return ran ? answer : Stopped();
}

QJsonObject Describe(const motion::MotionResult& result, const QStringList& valuesOf) {
    QJsonArray words;
    for (const auto& line : motion::InWords(result)) {
        words.append(QString::fromStdString(line));
    }
    QJsonArray notes;
    for (const auto& note : result.model.notes) {
        notes.append(QString::fromStdString(note));
    }
    QJsonArray curves;
    for (const auto& curve : motion::CurvesOf(result)) {
        const QString name = QString::fromStdString(curve.name);
        const auto [least, most] = std::minmax_element(curve.values.begin(), curve.values.end());
        QJsonObject each{{"name", name}, {"unit", QString::fromStdString(curve.unit)}, {"least", *least}, {"most", *most},
                         {"most_at_seconds", result.moments[static_cast<std::size_t>(most - curve.values.begin())].seconds}, {"last", curve.values.back()}};
        if (valuesOf.contains(name)) {
            constexpr std::size_t kValues = 200;
            const std::size_t step = std::max<std::size_t>(1, curve.values.size() / kValues);
            QJsonArray values;
            for (std::size_t i = 0; i < curve.values.size(); i += step) {
                values.append(QJsonArray{result.moments[i].seconds, curve.values[i]});
            }
            each["seconds_and_values"] = values;
        }
        curves.append(each);
    }
    return {{"answer", words}, {"left_out", notes}, {"curves", curves}, {"seconds", result.moments.back().seconds}};
}

ToolAnswer Run(const document::ICommandSession& session, const motion::DensityOf& densityOf, const Host& host, const std::string& arguments) {
    const auto asked = Parse(arguments);
    auto scene = kernel::Result<motion::StudyScene>::Failure(AssistantConnection::tr("There is no motion study with this ID").toStdString());
    double seconds = 0.0;
    const bool ran = host.run([&]() {
        const auto book = motion::BookFromJson(session.Record(motion::kMotionRecord));
        for (const auto& study : book.value.studies) {
            if (study.id == asked["id"].toInt()) {
                seconds = study.seconds;
                scene = motion::SceneOf(session, study, densityOf);
            }
        }
    });
    if (!ran) {
        return Stopped();
    }
    if (!scene) {
        return Failed(QString::fromStdString(scene.error));
    }
    const auto result = motion::RunMotion(std::move(scene.value), seconds, [&](double) { return !host.isStopped(); });
    if (host.isStopped()) {
        return Failed(AssistantConnection::PausedReason());
    }
    if (!result) {
        return Failed(QString::fromStdString(result.error));
    }
    QStringList names;
    for (const auto& name : asked["values_of"].toArray()) {
        names << name.toString();
    }
    return Done(Describe(result.value, names));
}

} // namespace

std::vector<services::mcp::ExtraTool> MotionTools(document::ICommandSession& session, motion::DensityOf densityOf, const Host& host) {
    return {{"list_motion_studies", "The motion studies of the assembly, and its joints, which motors can drive", R"({"type": "object", "properties": {}})", false,
             [&session, host](const std::string&) {
                 ToolAnswer answer;
                 return host.run([&]() { answer = List(session); }) ? answer : Stopped();
             }},
            {"set_motion_study",
             "Adds or changes a motion study: how the parts of the assembly move under gravity, motors, springs and forces. The parts need joints "
             "(Constraint features), and one that is grounded",
             kSetSchema, true, [&session, host](const std::string& arguments) { return Set(session, host, arguments); }},
            {"run_motion_study",
             "Works out a motion study, and answers in words and with the least and most of speeds, joint loads, motor torques and spring forces. The "
             "assembly stays where it is",
             kRunSchema, false, [&session, densityOf = std::move(densityOf), host](const std::string& arguments) { return Run(session, densityOf, host, arguments); }}};
}

} // namespace spark3d::ui::desktop
