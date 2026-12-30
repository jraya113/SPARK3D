// The Building tab: the tools that let AI assistants work on the building.
#include "building_controller.hpp"

#include "assistant_paths.hpp"
#include "document_address.hpp"
#include "picked_file.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_requests.hpp"
#include "spark3d/bim_engines/building_files.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using services::mcp::ToolAnswer;

ToolAnswer Failed(const QString& reason) {
    return {false, reason.toStdString(), {}};
}

const char* const kLookSchema = R"({"type": "object", "required": [], "properties": {
  "find": {"type": "string", "description": "Only parts whose ID, name, kind or material contains this"}}})";

const char* const kChangeSchema = R"({"type": "object", "required": ["steps"], "properties": {
  "steps": {"type": "array", "minItems": 1, "items": {"type": "object", "required": ["do"], "properties": {
    "do": {"type": "string", "enum": ["level", "wall", "door", "window", "floor", "roof", "room", "column", "footing", "beam", "stair", "ramp", "railing", "ceiling", "glass_wall", "duct", "pipe", "move", "copy", "set", "delete", "lead_below"]},
    "name": {"type": "string", "description": "Name of the new part or level, or with set the new name. Later steps can use it. set also changes from, to, outline, holes, slope, shape, thickness, width, height, offset and sill of the part"},
    "material": {"type": "string"},
    "level": {"type": "string", "description": "ID or name of the level of the part. The first one when left out. With copy the level of the copy, and with delete the level to delete"},
    "top_level": {"type": "string", "description": "Where a column or a stair ends. The next level when left out"},
    "elevation": {"type": "number", "description": "Height of a new level"},
    "part": {"type": "string", "description": "ID or name of the part, for move, copy, set and delete"},
    "wall": {"type": "string", "description": "ID or name of the wall that a door or a window goes into"},
    "from": {"type": "array", "items": {"type": "number"}, "description": "[x, y] where a wall or a beam starts, or a corner of a floor, a roof or a room. For ducts and pipes [x, y, height above the level]"},
    "to": {"type": "array", "items": {"type": "number"}, "description": "The other end or the opposite corner"},
    "outline": {"type": "array", "items": {"type": "array", "items": {"type": "number"}}, "description": "Corners [x, y] of a floor, a roof or a room in order, in place of from and to"},
    "holes": {"type": "array", "items": {"type": "array", "items": {"type": "array", "items": {"type": "number"}}}, "description": "Openings in a floor or a roof, each with its corners like outline"},
    "slope": {"type": "number", "description": "Degrees. Makes a roof a sloped one, over the walls of the level when it has no outline. The walls go up to it"},
    "shape": {"type": "string", "enum": ["hip", "gable", "shed"], "description": "Of a sloped roof"},
    "overhang": {"type": "number", "description": "Of a sloped roof past its outline"},
    "points": {"type": "array", "items": {"type": "array", "items": {"type": "number"}}, "description": "[x, y] from corner to corner of a railing or a ramp, in place of from and to"},
    "at": {"type": "array", "items": {"type": "number"}, "description": "[x, y] of the middle of a column or a footing, or of the lower left corner of a straight stair along x"},
    "start": {"type": "array", "items": {"type": "number"}, "description": "[x, y] of the middle of the first step of a stair, in place of at. Such stairs take plan, direction, turn, tread and railings"},
    "plan": {"type": "string", "enum": ["straight", "quarter", "half"], "description": "How far a stair turns on its landing"},
    "direction": {"type": "number", "description": "The way a stair starts in, degrees counterclockwise from x"},
    "turn": {"type": "string", "enum": ["left", "right"]},
    "tread": {"type": "number", "description": "Depth of a step"},
    "railings": {"type": "boolean", "description": "Railings on both sides of the stair"},
    "stair": {"type": "string", "description": "For railing: ID or name of the stair or ramp that gets one on each side"},
    "rise": {"type": "number", "description": "How far a ramp goes up"},
    "pane_width": {"type": "number", "description": "The largest width of a pane of a glass wall"},
    "pane_height": {"type": "number"},
    "by": {"type": "array", "items": {"type": "number"}, "description": "[x, y] or [x, y, z] for move and copy"},
    "offset": {"type": "number", "description": "From the start of the wall to the door or the window"},
    "sill": {"type": "number", "description": "Height of a window above the floor"},
    "thickness": {"type": "number"}, "width": {"type": "number"}, "height": {"type": "number", "description": "Of a ceiling: its lower side above the floor"},
    "size": {"type": "number", "description": "Side of a square column or footing"},
    "length": {"type": "number", "description": "Length of a stair"},
    "steps": {"type": "integer", "description": "Number of steps of a stair"},
    "below": {"type": "number", "description": "How far the top of a beam lies below its level"},
    "collision": {"type": "string", "description": "For lead_below: the ID of a collision from check_building"}}}}}})";

const char* const kSaveSchema = R"({"type": "object", "required": ["file"], "properties": {
  "file": {"type": "string", "description": "Whole path, or only a name to put it beside the document. The ending decides about the format"},
  "replace": {"type": "boolean", "description": "Replace a file that is there already. Only when the person wants that. They can forbid it"}}})";

std::string CheckSchema() {
    QJsonArray names;
    for (const auto& name : bim::BuildingChecks()) {
        names.append(QString::fromStdString(name));
    }
    return QJsonDocument(QJsonObject{{"type", "object"},
                                     {"required", QJsonArray{"check"}},
                                     {"properties", QJsonObject{{"check", QJsonObject{{"type", "string"}, {"enum", names}}}}}})
        .toJson(QJsonDocument::Compact)
        .toStdString();
}

QString Endings() {
    QStringList out;
    for (const auto& format : bim_engines::BuildingFormats()) {
        out << QString::fromStdString(format.extension);
    }
    return out.join(QStringLiteral(", "));
}

} // namespace

std::vector<BuildingController::Tool> BuildingController::Tools(std::shared_ptr<FileLimits> limits) {
    DesktopWorkspace* const w = &workspace_;
    const auto none = []() { return Failed(tr("The document has no building. change_building starts one")); };
    const auto change = [this, w](const QJsonObject& input) {
        if (const QString busy = w->BusyReason(); !busy.isEmpty()) {
            return Failed(busy);
        }
        Read();
        if (!record_.Building() && record_.HasText()) {
            return Failed(tr("The building in this document could not be read, so it stays as it is."));
        }
        auto building = record_.Building() ? *record_.Building() : bim::EmptyBuilding(tr("Building").toStdString());
        const auto made = bim::ChangeBuilding(building, QJsonDocument(input["steps"].toArray()).toJson(QJsonDocument::Compact).toStdString());
        if (!made) {
            return Failed(QString::fromStdString(made.error));
        }
        if (!Store(std::move(building), tr("An assistant changed the building."))) {
            return Failed(tr("The building could not be kept"));
        }
        return ToolAnswer{true, made.value, {}};
    };
    const auto save = [this, w, none, limits = std::move(limits)](const QJsonObject& input) {
        if (const QString busy = w->BusyReason(); !busy.isEmpty()) {
            return Failed(busy);
        }
        const auto* building = Building();
        if (!building) {
            return none();
        }
        const QString folder = w->documentPath_.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : FolderWith(w->documentPath_);
        const auto wanted = WantedFile(input["file"].toString(), w->documentPath_, folder);
        if (!wanted.error.isEmpty()) {
            return Failed(wanted.error);
        }
        const auto formats = bim_engines::BuildingFormats();
        if (std::none_of(formats.begin(), formats.end(),
                         [&](const auto& each) { return wanted.file.endsWith(QString::fromStdString(each.extension), Qt::CaseInsensitive); })) {
            return Failed(tr("The name has to end in one of these: %1").arg(Endings()));
        }
        if (const QString reason = limits->WhyNot(wanted.file, input, folder); !reason.isEmpty()) {
            return Failed(reason);
        }
        if (const QString reason = WhyNotInVault(wanted.file); !reason.isEmpty()) {
            return Failed(reason);
        }
        const auto written = WritePickedFile(wanted.file, [building](const std::filesystem::path& path) {
            const auto saved = bim_engines::SaveBuilding(*building, path);
            return saved ? kernel::Result<bool>::Success(true) : kernel::Result<bool>::Failure(saved.error);
        });
        if (!written) {
            return Failed(QString::fromStdString(written.error));
        }
        limits->Remember(wanted.file);
        const QJsonObject answer{{"file", QDir::toNativeSeparators(wanted.file)}, {"bytes", QFileInfo(wanted.file).size()}};
        return ToolAnswer{true, QJsonDocument(answer).toJson(QJsonDocument::Compact).toStdString(), {}};
    };
    return {
        {"look_at_building", "The building of the document: its levels, and its parts with their place, all in mm. It is separate from the bodies", kLookSchema, false,
         [this, none](const QJsonObject& input) {
             const auto* building = Building();
             return building ? ToolAnswer{true, bim::DescribeBuilding(*building, input["find"].toString().toStdString()), {}} : none();
         }},
        {"change_building",
         "Plans a building: adds, moves, copies and deletes levels, walls, doors, windows, floors, roofs, rooms, columns, footings, beams, stairs, ramps, railings, ceilings, glass walls, ducts and pipes. All lengths are mm. All steps together are one step for undo, and when one fails, nothing is changed. The answer lists the ID of what each step made. Without a building, this starts one with one level at height 0",
         kChangeSchema, true, change},
        {"check_building",
         "Checks the building, or lists what it takes. The rules and loads are first estimates with usual values from the United States, not a proof for a permit: tell the person so", CheckSchema(), false,
         [this, none](const QJsonObject& input) {
             const auto* building = Building();
             if (!building) {
                 return none();
             }
             const auto checked = bim::CheckBuilding(*building, input["check"].toString().toStdString());
             return checked ? ToolAnswer{true, checked.value, {}} : Failed(QString::fromStdString(checked.error));
         }},
        {"save_building", "Writes the building to a file for other programs. Endings: " + Endings().toStdString(), kSaveSchema, true, save},
    };
}

} // namespace spark3d::ui::desktop
