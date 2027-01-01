// What the program does when it is told to. The window is in voice_window.cpp.
#include "voice_control.hpp"

#include "parameter_dialog.hpp"
#include "sketch_canvas.hpp"
#include "view_cube_controller.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/services/automation/live_drawing.hpp"
#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QApplication>
#include <QLabel>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

namespace spark3d::ui::desktop {

namespace {

using json = nlohmann::json;
using document::FeatureNode;
using document::FeatureType;
using services::automation::FaceOnSide;
using services::automation::ModelApi;
using viewport::SelectionKind;
using Action = services::voice::SpokenCommand::Action;

/// "Extrusion 1", "extrude1" and "Extrude 1" are the same name.
std::string Plain(const std::string& name) {
    QString text = QString::fromStdString(name).toLower();
    text.replace(QStringLiteral("extrusion"), QStringLiteral("extrude"));
    QString plain;
    for (const QChar c : text) {
        if (c.isLetterOrNumber()) {
            plain += c;
        }
    }
    return plain.toStdString();
}

/// Which open end the next line starts from. The first is where the lines began.
struct LineEnds {
    std::optional<kernel::Vec2> first;
    std::optional<kernel::Vec2> last;
};

/// Follows the lines back from the end of the newest one.
LineEnds OpenEnds(const document::SketchData& sketch) {
    std::vector<const document::SketchCurve*> lines;
    for (const auto& curve : sketch.curves) {
        if (curve.kind == kernel::SketchCurveKind::Line && !curve.construction && curve.sourceEdgeId.empty()) {
            lines.push_back(&curve);
        }
    }
    if (lines.empty()) {
        return {};
    }
    const int end = lines.back()->points.at(1);
    int at = lines.back()->points.at(0);
    const auto* line = lines.back();
    for (std::size_t steps = 0; steps < lines.size(); ++steps) {
        const auto next = std::find_if(lines.begin(), lines.end(), [&](const auto* other) {
            return other != line && std::find(other->points.begin(), other->points.end(), at) != other->points.end();
        });
        if (next == lines.end()) {
            break;
        }
        line = *next;
        at = line->points.at(0) == at ? line->points.at(1) : line->points.at(0);
        if (at == end) {
            return {}; // The shape is closed
        }
    }
    return {document::FindPoint(sketch, at)->at, document::FindPoint(sketch, end)->at};
}

/// Where a hole goes when nobody says it: through a plate, not along it.
std::string LargestSide(const document::ICommandSession& session, const std::string& body) {
    std::string largest = "top";
    double area = 0.0;
    const auto faces = session.ListFaces(body);
    for (const auto* side : {"top", "front", "right", "back", "left", "bottom"}) {
        const auto id = FaceOnSide(session, body, side);
        const auto face = std::find_if(faces.begin(), faces.end(), [&](const auto& f) { return id && f.id == id.value; });
        if (face != faces.end() && face->info.area > 1.01 * area) {
            largest = side;
            area = face->info.area;
        }
    }
    return largest;
}

double Dot(const kernel::Vec3& a, const kernel::Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

} // namespace

void VoiceControl::Obey(const QString& speech) {
    const auto commands = services::voice::ParseSpeech(speech.toStdString());
    const bool idle = waiting_.empty();
    waiting_.insert(waiting_.end(), commands.begin(), commands.end());
    if (idle && !waiting_.empty()) {
        Next();
    }
}

void VoiceControl::Next() {
    if (waiting_.empty()) {
        return;
    }
    const auto command = waiting_.front();
    // The view can turn while a panel is open. Everything else needs the panel to close first.
    auto* panel = ParameterDialog::Current();
    const bool leavesPanel = command.action == Action::View || command.action == Action::Accept || command.action == Action::Cancel ||
                             command.action == Action::Help || command.action == Action::StopListening;
    Answer answer;
    if (auto* modal = QApplication::activeModalWidget(); modal && modal != panel) {
        answer = {false, tr("Close the open window first.")};
    } else if (panel && !leavesPanel) {
        panel->reject();
        QTimer::singleShot(0, this, &VoiceControl::Next); // The command that opened it must return first.
        return;
    } else {
        answer = Run(command);
    }
    waiting_.pop_front();
    if (!answer.done) {
        waiting_.clear(); // The rest was meant to follow this one.
        workspace_.Refuse(answer.text);
    }
    emit Answered(QString::fromStdString(command.heard), answer.text, answer.done);
    if (!waiting_.empty()) {
        QTimer::singleShot(0, this, &VoiceControl::Next);
    }
}

VoiceControl::Answer VoiceControl::Run(const Command& command) {
    if (!command.problem.empty()) {
        // "Extrude" alone opens the panel, where the sizes can be entered.
        if (command.heard.find(' ') == std::string::npos) {
            if (auto pressed = Press(command.heard); pressed.done) {
                return pressed;
            }
        }
        return {false, QString::fromStdString(command.problem) + QStringLiteral(".")};
    }
    switch (command.action) {
        case Action::StartSketch: return StartSketch(command.name);
        case Action::FinishSketch:
        case Action::CancelSketch:
            if (!workspace_.inSketch_) {
                return {false, tr("No sketch is open.")};
            }
            return RunRegistered(command.action == Action::FinishSketch ? "sketch.finish" : "sketch.cancel");
        case Action::Draw: return Draw(command.arguments);
        case Action::CloseShape: return CloseShape();
        case Action::AddFeature: return AddFeature(command.arguments);
        case Action::ChangeValue: return ChangeValue(command.name, command.value);
        case Action::DeleteLast: return DeleteLast();
        case Action::Delete: return Delete(command.name);
        case Action::Select: return Select(command.name);
        case Action::View: return Look(command.name);
        case Action::Undo: return RunRegistered("edit.undo");
        case Action::Redo: return RunRegistered("edit.redo");
        case Action::NewPart: // In the unit of the last one, because there is no way to answer a question by voice.
            QTimer::singleShot(0, &workspace_, [this]() { workspace_.StartPart(); });
            return {true, tr("Starting a new part.")};
        case Action::Save:
            QTimer::singleShot(0, &workspace_, [this]() { workspace_.ExecuteRegistryCommand(QStringLiteral("file.save")); });
            return {true, tr("Saving.")};
        case Action::Accept:
        case Action::Cancel: {
            auto* panel = ParameterDialog::Current();
            if (!panel) {
                return {false, tr("No command is open.")};
            }
            if (command.action == Action::Cancel) {
                panel->reject();
                return {true, tr("Canceled.")};
            }
            panel->accept();
            return ParameterDialog::Current() == panel && panel->isVisible() ? Answer{false, tr("The panel says what is missing.")} : Answer{true, tr("Done.")};
        }
        case Action::Help: ShowWindow(); return {true, tr("The window lists what you can say.")};
        case Action::StopListening: SetListening(false); return {true, tr("Stopped listening.")};
        case Action::Unknown: break;
    }
    return Press(command.name);
}

VoiceControl::Answer VoiceControl::RunRegistered(const char* id) {
    status_.clear();
    workspace_.ClearError();
    workspace_.RunRegistryCommand(id);
    const bool refused = !workspace_.errorLabel_->text().isEmpty();
    return {!refused, status_.isEmpty() ? tr("Done.") : status_};
}

VoiceControl::Answer VoiceControl::Call(const char* command, const std::string& arguments, const QString& success) {
    const auto result = ModelApi(workspace_.session_).Call(command, arguments);
    if (!result) {
        return {false, QString::fromStdString(result.error)};
    }
    workspace_.ClearError();
    emit workspace_.DocumentMutated();
    emit workspace_.StatusMessage(success);
    return {true, success};
}

std::string VoiceControl::Body() const {
    const auto bodies = workspace_.session_.ListBodies();
    const auto exists = [&](const std::string& id) { return std::any_of(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == id; }); };
    if (exists(workspace_.selection_.bodyId)) {
        return workspace_.selection_.bodyId;
    }
    const auto features = workspace_.session_.ListFeatures();
    for (auto f = features.rbegin(); f != features.rend(); ++f) {
        for (const auto& id : {f->outputBodyId, f->targetBodyId}) {
            if (exists(id)) {
                return id;
            }
        }
    }
    return bodies.empty() ? std::string() : bodies.back().id;
}

// --- Sketches ---

VoiceControl::Answer VoiceControl::StartSketch(const std::string& place) {
    if (!workspace_.OnFinishSketch()) {
        return {false, status_};
    }
    FeatureNode sketch;
    static const std::map<std::string, int> kPlanes{{"YZ", 0}, {"XZ", 1}, {"XY", 2}};
    QString where;
    if (const auto plane = kPlanes.find(place); plane != kPlanes.end()) {
        sketch = workspace_.NewFeature(FeatureType::Sketch, "Sketch");
        sketch.parameters[document::param::kPlane] = plane->second;
        where = tr("the %1 plane").arg(QString::fromStdString(place));
    } else if (place.empty() && workspace_.SelectedPlane()) {
        sketch = workspace_.NewFeature(FeatureType::Sketch, "Sketch");
        document::PlaceOnDatum(sketch, workspace_.session_, workspace_.selectedDatum_);
        where = tr("the selected plane");
    } else if (place.empty()) {
        if (workspace_.selection_.kind != SelectionKind::Face) {
            return {false, tr("Select a flat face or a plane first, or say one such as \"XZ plane\".")};
        }
        sketch = workspace_.OnSelectedFace(FeatureType::Sketch, "Sketch");
        where = tr("the selected face");
    } else {
        sketch = workspace_.NewFeature(FeatureType::Sketch, "Sketch");
        sketch.targetBodyId = Body();
        const auto face = FaceOnSide(workspace_.session_, sketch.targetBodyId, place);
        if (sketch.targetBodyId.empty() || !face) {
            return {false, tr("There is no flat face on this side yet.")};
        }
        sketch.targetFaceId = face.value;
        where = tr("the %1 face").arg(QString::fromStdString(place));
    }
    status_.clear();
    workspace_.LeaveDrawing();
    workspace_.ShowHome(false);
    workspace_.PlaceSketch(sketch);
    return workspace_.inSketch_ ? Answer{true, tr("Started a sketch on %1.").arg(where)} : Answer{false, status_};
}

VoiceControl::Answer VoiceControl::Draw(const std::string& shape) {
    if (!workspace_.inSketch_) {
        return {false, tr("Start a sketch first, such as \"start a sketch on the XZ plane\".")};
    }
    auto& editor = workspace_.sketchCanvas_->Editor();
    auto what = json::parse(shape);
    if (what.at("kind") == "line" && !what.contains("from")) {
        const auto start = OpenEnds(editor.Data()).last.value_or(kernel::Vec2{});
        what["from"] = {start.u, start.v};
        if (what.contains("length")) {
            const double length = what["length"];
            const auto way = what["direction"].get<std::string>();
            const double u = way == "right" ? length : way == "left" ? -length : 0.0;
            const double v = way == "up" ? length : way == "down" ? -length : 0.0;
            what["to"] = {start.u + u, start.v + v};
            what.erase("length"); // The drawing knows lines by their ends only.
            what.erase("direction");
        }
    }
    const auto error = services::automation::DrawInSketch(editor, workspace_.openSketch_.plane, workspace_.session_, what.dump());
    const auto kind = QString::fromStdString(what["kind"].get<std::string>());
    if (!workspace_.EditedSketch(error, tr("Drew the %1.").arg(kind))) {
        return {false, QString::fromStdString(error)};
    }
    workspace_.FitSketch();
    return {true, tr("Drew the %1.").arg(kind)};
}

VoiceControl::Answer VoiceControl::CloseShape() {
    if (!workspace_.inSketch_) {
        return {false, tr("No sketch is open.")};
    }
    const auto ends = OpenEnds(workspace_.sketchCanvas_->Editor().Data());
    if (!ends.first || !ends.last) {
        return {false, tr("There are no open lines to close.")};
    }
    auto answer = Draw(json{{"kind", "line"}, {"from", {ends.last->u, ends.last->v}}, {"to", {ends.first->u, ends.first->v}}}.dump());
    return answer.done ? Answer{true, tr("Closed the shape.")} : answer;
}

// --- Features ---

/// Adds a feature that the user said
class FeatureByVoice {
public:
    FeatureByVoice(VoiceControl& voice, const std::string& text) : voice_(voice), text_(text) {}

    VoiceControl::Answer Run();

private:
    json Selected(SelectionKind kind);
    std::optional<VoiceControl::Answer> FillSweep();
    std::optional<VoiceControl::Answer> FillChange();
    std::optional<VoiceControl::Answer> ChooseEdges(const std::string& body);
    std::optional<VoiceControl::Answer> PlaceHole(const std::string& body);

    VoiceControl& voice_;
    const std::string& text_;
    document::ICommandSession* session_ = nullptr;
    json fields_;
    std::string type_;
    std::vector<document::FeatureNode> features_;
};

VoiceControl::Answer FeatureByVoice::Run() {
    if (!voice_.workspace_.OnFinishSketch()) {
        return {false, voice_.status_};
    }
    session_ = &voice_.workspace_.session_;
    fields_ = json::parse(text_);
    type_ = fields_.at("type").get<std::string>();
    features_ = session_->ListFeatures();

    if (type_ == "Box" || type_ == "Cylinder" || type_ == "Sphere") {
        const double reach = fields_.contains("radius") ? fields_["radius"].get<double>() : 0.0;
        const auto at = voice_.workspace_.FreeSpot(reach);
        fields_["origin"] = {at.x, at.y, at.z};
    } else if (type_ == "ExtrudeSketch" || type_ == "RevolveSketch") {
        if (auto early = FillSweep()) {
            return std::move(*early);
        }
    } else {
        if (auto early = FillChange()) {
            return std::move(*early);
        }
    }

    voice_.workspace_.LeaveDrawing();
    voice_.workspace_.ShowHome(false);
    const auto result = ModelApi(*session_).Call("add_feature", fields_.dump());
    if (!result) {
        return {false, QString::fromStdString(result.error)};
    }
    if (voice_.workspace_.viewport_) {
        voice_.workspace_.viewport_->ClearSelection(); // The selected face or edge may be gone.
    }
    voice_.workspace_.ClearError();
    emit voice_.workspace_.DocumentMutated();
    const auto made = QString::fromStdString(json::parse(result.value).value("name", std::string()));
    emit voice_.workspace_.StatusMessage(VoiceControl::tr("Added %1.").arg(made));
    return {true, VoiceControl::tr("Added %1.").arg(made)};
}

json FeatureByVoice::Selected(SelectionKind kind) {
    json ids = json::array();
    for (const auto& item : voice_.workspace_.selectedItems_) {
        if (item.kind == kind) {
            ids.push_back(item.subId);
        }
    }
    return ids;
}

std::optional<VoiceControl::Answer> FeatureByVoice::FillSweep() {
    auto sketch = session_->GetFeature(voice_.workspace_.lastSketchId_);
    for (auto f = features_.rbegin(); !sketch && f != features_.rend(); ++f) {
        if (f->sketch) {
            sketch = *f;
        }
    }
    if (!sketch || !sketch->sketch || document::ProfileOf(*sketch->sketch).empty()) {
        return VoiceControl::Answer{
            false, VoiceControl::tr("Draw something first, such as \"start a sketch on the XZ plane\" and then \"rectangle 40 by 25\".")};
    }
    fields_["sketch"] = sketch->id;
    const auto operation = fields_.value("operation", std::string());
    fields_.erase("operation");
    if (operation == "Cut") {
        const auto body = sketch->targetBodyId.empty() ? voice_.Body() : sketch->targetBodyId;
        const auto box = session_->GetBodyBoundingBox(body);
        if (!box) {
            return VoiceControl::Answer{false, VoiceControl::tr("There is no body to cut yet.")};
        }
        fields_["operation"] = "Cut";
        fields_["body"] = body;
        if (type_ == "ExtrudeSketch" && !fields_.contains("side")) {
            // Cut to where the material is.
            const auto& plane = sketch->plane;
            const kernel::Vec3 middle{0.5 * (box.value.min.x + box.value.max.x) - plane.origin.x,
                                      0.5 * (box.value.min.y + box.value.max.y) - plane.origin.y,
                                      0.5 * (box.value.min.z + box.value.max.z) - plane.origin.z};
            const bool onFace = !sketch->targetBodyId.empty();
            fields_["side"] = fields_.value("extent", std::string()) == "ThroughAll" && !onFace ? "BothSides"
                              : onFace || Dot(middle, plane.normal) < 0.0                       ? "AgainstNormal"
                                                                                                : "AlongNormal";
        }
    } else if (operation.empty() && !sketch->targetBodyId.empty()) {
        fields_["operation"] = "Fuse"; // A sketch on a face usually adds to that body.
        fields_["body"] = sketch->targetBodyId;
    }
    return std::nullopt;
}

std::optional<VoiceControl::Answer> FeatureByVoice::FillChange() {
    const auto body = voice_.Body();
    if (body.empty()) {
        return VoiceControl::Answer{false, VoiceControl::tr("There is no body yet. Draw a sketch and extrude it first.")};
    }
    fields_["body"] = body;
    if (type_ == "Fillet" || type_ == "Chamfer") {
        if (auto early = ChooseEdges(body)) {
            return std::move(*early);
        }
    } else if (type_ == "Shell") {
        const auto which = fields_["faces"].get<std::string>();
        const auto faces = Selected(SelectionKind::Face);
        fields_["faces"] = which != "selected" ? json{which} : faces.empty() ? json{"top"}
                                                                             : faces;
    } else if (fields_.value("face", std::string()) == "selected") {
        if (voice_.workspace_.selection_.kind == SelectionKind::Face) {
            fields_["face"] = voice_.workspace_.selection_.subId;
        } else if (type_ == "Hole") {
            fields_["face"] = LargestSide(*session_, body);
        } else {
            return VoiceControl::Answer{false, VoiceControl::tr("Select a face first, or say which one: \"pull the top face 5\".")};
        }
    }
    if (type_ == "Hole") {
        if (auto early = PlaceHole(body)) {
            return std::move(*early);
        }
    }
    if (fields_.contains("repeat")) {
        fields_.erase("repeat");
        const auto last = std::find_if(features_.rbegin(), features_.rend(), [](const FeatureNode& f) {
            return f.type != FeatureType::Sketch && !document::IsWorkFeature(f.type) && !f.suppressed && !f.rolledBack;
        });
        // What made the body stands for the whole body.
        if (last != features_.rend() && last->outputBodyId.empty() && last->targetBodyId == body) {
            fields_["references"] = {last->id};
        }
    }
    return std::nullopt;
}

std::optional<VoiceControl::Answer> FeatureByVoice::ChooseEdges(const std::string& body) {
    const auto which = fields_["edges"].get<std::string>();
    fields_.erase("edges");
    if (which == "selected") {
        fields_["edges"] = Selected(SelectionKind::Edge);
        if (const auto faces = Selected(SelectionKind::Face); !faces.empty()) {
            fields_["faces"] = faces;
        } else if (fields_["edges"].empty()) {
            return VoiceControl::Answer{false, VoiceControl::tr("Select edges first, or say which ones: \"%1 all edges 2\".")
                                                   .arg(QString::fromStdString(type_).toLower())};
        }
    } else if (which == "vertical") {
        fields_["edges"] = json::array();
        for (const auto& edge : session_->ListEdges(body)) {
            const auto& e = edge.info;
            const bool upright = e.curveType == kernel::EdgeCurveType::Line && std::hypot(e.start.x - e.end.x, e.start.y - e.end.y) < 1e-6;
            // The seam of a round face is no real edge.
            const auto faces = session_->ListFaces(body);
            const bool isSeam =
                upright && std::any_of(faces.begin(), faces.end(), [&](const auto& face) {
                    return face.info.surfaceType != kernel::FaceSurfaceType::Plane &&
                           std::abs(face.info.bounds.SizeX() - face.info.bounds.SizeY()) < 1e-3 &&
                           e.midpoint.x > face.info.bounds.min.x - 1e-3 && e.midpoint.x < face.info.bounds.max.x + 1e-3 &&
                           e.midpoint.y > face.info.bounds.min.y - 1e-3 && e.midpoint.y < face.info.bounds.max.y + 1e-3;
                });
            if (upright && !isSeam) {
                fields_["edges"].push_back(edge.id);
            }
        }
        if (fields_["edges"].empty()) {
            return VoiceControl::Answer{false, VoiceControl::tr("The body has no vertical edges.")};
        }
    } else if (which == "all") {
        fields_["faces"] = json::array();
        for (const auto& face : session_->ListFaces(body)) {
            fields_["faces"].push_back(face.id);
        }
    } else {
        fields_["faces"] = {which};
    }
    return std::nullopt;
}

std::optional<VoiceControl::Answer> FeatureByVoice::PlaceHole(const std::string& body) {
    // Counted from the middle of the face, along the same directions as a sketch on it.
    FeatureNode place;
    place.type = FeatureType::Sketch;
    place.targetBodyId = body;
    const auto side = fields_["face"].get<std::string>();
    const auto face = FaceOnSide(*session_, body, side);
    place.targetFaceId = face ? face.value : side;
    const auto plane = session_->PlaneForSketch(place);
    const auto middle = session_->GetFacePlane(body, place.targetFaceId);
    if (!plane || !middle) {
        return VoiceControl::Answer{false, VoiceControl::tr("There is no flat face on this side yet.")};
    }
    const double u = fields_["offsetU"];
    const double v = fields_["offsetV"];
    const auto& x = plane.value.xDir;
    const auto& n = plane.value.normal;
    const auto& o = middle.value.origin;
    fields_.erase("offsetU");
    fields_.erase("offsetV");
    fields_["at"] = {o.x + u * x.x + v * (n.y * x.z - n.z * x.y), o.y + u * x.y + v * (n.z * x.x - n.x * x.z),
                     o.z + u * x.z + v * (n.x * x.y - n.y * x.x)};
    return std::nullopt;
}

VoiceControl::Answer VoiceControl::AddFeature(const std::string& text) {
    return FeatureByVoice(*this, text).Run();
}

std::string VoiceControl::FeatureCalled(const std::string& name) const {
    const auto wanted = Plain(name);
    const auto features = workspace_.session_.ListFeatures();
    for (const auto& f : features) {
        if (Plain(f.name) == wanted) {
            return f.id;
        }
    }
    // "The hole", when it is the only one
    std::string found;
    for (const auto& f : features) {
        auto kind = Plain(f.name);
        kind.erase(kind.find_last_not_of("0123456789") + 1);
        if (kind == wanted) {
            if (!found.empty()) {
                return {};
            }
            found = f.id;
        }
    }
    return found;
}

VoiceControl::Answer VoiceControl::ChangeValue(const std::string& name, double value) {
    auto& session = workspace_.session_;
    if (workspace_.inSketch_) {
        return {false, tr("Double-click a dimension to change it, or finish the sketch first.")};
    }
    const auto wanted = Plain(name);
    const auto number = QString::number(value);
    for (const auto& p : session.ListGlobalParameters()) {
        if (Plain(p.name) == wanted) {
            return Call("set_parameters", json{{"values", {{p.name, value}}}}.dump(), tr("Set %1 to %2.").arg(QString::fromStdString(p.name), number));
        }
    }
    // "Diameter of hole 1" and "hole 1 diameter": a part of the words is the feature, the rest is what to change.
    const auto words = QString::fromStdString(name).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    static const QStringList kFiller{QStringLiteral("of"), QStringLiteral("the"), QStringLiteral("in"), QStringLiteral("for"), QStringLiteral("on")};
    std::string feature;
    QStringList rest;
    for (qsizetype length = words.size(); feature.empty() && length > 0; --length) {
        for (qsizetype start = 0; feature.empty() && start + length <= words.size(); ++start) {
            feature = FeatureCalled(words.mid(start, length).join(QLatin1Char(' ')).toStdString());
            if (!feature.empty()) {
                rest = words.mid(0, start) + words.mid(start + length);
            }
        }
    }
    if (feature.empty()) {
        rest = words;
    }
    rest.removeIf([](const QString& word) { return kFiller.contains(word); });
    const auto what = Plain(rest.join(QString()).toStdString());
    static const std::map<std::string, std::vector<std::string>> kAlso{
        {"height", {"distance", "dz"}}, {"length", {"distance", "dx"}}, {"depth", {"distance"}}, {"thickness", {"distance"}}, {"size", {"radius", "distance", "diameter"}},
        {"", {"distance", "radius", "diameter", "thickness"}}, {"angle", {"angledeg"}}, {"taper", {"taperdeg"}}, {"width", {"dx"}}, {"copies", {"count", "countx"}}, {"spacing", {"spacingx"}}};
    std::vector<std::string> keys{what};
    if (const auto also = kAlso.find(what); also != kAlso.end()) {
        keys.insert(keys.end(), also->second.begin(), also->second.end());
    }
    const auto features = session.ListFeatures();
    for (auto f = features.rbegin(); f != features.rend(); ++f) {
        if (!feature.empty() && f->id != feature) {
            continue;
        }
        for (const auto& key : keys) {
            for (const auto& [parameter, old] : f->parameters) {
                if (Plain(parameter) == key) {
                    const double signedValue = f->type == FeatureType::Shell && old < 0.0 ? -std::abs(value) : value;
                    return Call("change_feature", json{{"feature", f->id}, {parameter, signedValue}}.dump(),
                                tr("Changed %1 to %2.").arg(QString::fromStdString(f->name), number));
                }
            }
        }
    }
    return {false, tr("I found nothing called \"%1\" to change.").arg(QString::fromStdString(name))};
}

VoiceControl::Answer VoiceControl::Delete(const std::string& name) {
    const auto id = FeatureCalled(name);
    if (id.empty()) {
        return {false, tr("There is no \"%1\" in the model browser.").arg(QString::fromStdString(name))};
    }
    if (workspace_.inSketch_) {
        return {false, tr("Finish the sketch first.")};
    }
    return Call("remove_feature", json{{"feature", id}}.dump(), tr("Deleted %1.").arg(QString::fromStdString(workspace_.session_.GetFeature(id)->name)));
}

VoiceControl::Answer VoiceControl::DeleteLast() {
    if (workspace_.inSketch_) {
        if (!workspace_.SketchHasChanges()) {
            return {false, tr("There is nothing to delete.")};
        }
        workspace_.SketchUndo(false);
        return {true, tr("Took back the last shape.")};
    }
    const auto features = workspace_.session_.ListFeatures();
    if (features.empty()) {
        return {false, tr("There is nothing to delete.")};
    }
    return Call("remove_feature", json{{"feature", features.back().id}}.dump(), tr("Deleted %1.").arg(QString::fromStdString(features.back().name)));
}

// --- Selection, view and buttons ---

VoiceControl::Answer VoiceControl::Select(const std::string& side) {
    if (workspace_.inSketch_) {
        return {false, tr("Finish the sketch first.")};
    }
    if (side.empty()) {
        workspace_.Select({});
        return {true, tr("Nothing is selected.")};
    }
    const auto body = Body();
    const auto face = FaceOnSide(workspace_.session_, body, side);
    if (body.empty() || !face) {
        return {false, tr("There is no flat face on this side.")};
    }
    for (const auto& f : workspace_.session_.ListFaces(body)) {
        if (f.id == face.value) {
            workspace_.Select({SelectionKind::Face, body, f.id, f.currentIndex, f.id});
        }
    }
    return {true, tr("Selected the %1 face.").arg(QString::fromStdString(side))};
}

VoiceControl::Answer VoiceControl::Look(const std::string& view) {
    static const std::map<std::string, const char*> kCommands{{"fit", "view.fit_all"}, {"home", "view.iso"}, {"previous", "view.previous"}, {"face", "view.look_at"}};
    static const std::map<std::string, kernel::Vec3> kSides{{"top", {0, 0, 1}}, {"bottom", {0, 0, -1}}, {"front", {0, -1, 0}}, {"back", {0, 1, 0}}, {"left", {-1, 0, 0}}, {"right", {1, 0, 0}}};
    if (const auto command = kCommands.find(view); command != kCommands.end()) {
        workspace_.ClearError();
        workspace_.ExecuteRegistryCommand(QString::fromLatin1(command->second));
        return {workspace_.errorLabel_->text().isEmpty(), workspace_.errorLabel_->text().isEmpty() ? tr("Turned the view.") : workspace_.errorLabel_->text()};
    }
    workspace_.LeaveDrawing();
    workspace_.viewCube_->LookFrom(kSides.at(view));
    return {true, tr("Turned the view.")};
}

VoiceControl::Answer VoiceControl::Press(const std::string& name) {
    const auto wanted = Plain(name);
    if (!wanted.empty()) {
        for (auto* button : workspace_.ribbon_->findChildren<QToolButton*>()) {
            if (Plain(button->text().toStdString()) != wanted) {
                continue;
            }
            const auto label = button->text().remove(QStringLiteral("\n▾")).simplified(); // Not every font has the sign for a list.
            if (!button->isEnabled()) {
                return {false, tr("%1 is not available right now.").arg(label)};
            }
            QTimer::singleShot(0, button, &QToolButton::click); // It may open a window that stays open.
            return {true, tr("Opened %1.").arg(label)};
        }
    }
    return {false, tr("I did not understand \"%1\". Say \"help\" for examples.").arg(QString::fromStdString(name))};
}

} // namespace spark3d::ui::desktop
