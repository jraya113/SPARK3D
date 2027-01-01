#include "spark3d/ui/sheets/drawn_document.hpp"

#include "harness_sheets.hpp"
#include "spark3d/document/animation.hpp"
#include "spark3d/document/bom_settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/cut_list.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/noted_threads.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/sketch_sizes.hpp"
#include "spark3d/viewport/exploded_view.hpp"
#ifdef SPARK3D_HAS_BUILDINGS
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim_engines/building_drawing.hpp"
#endif

#include <QCoreApplication>
#include <QDate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::sheets {

namespace {

/// Whether this is a standard part that drawing standards do not cut along its length.
bool StaysWhole(const std::string& file) {
    using generators::LibraryGroup;
    const auto item = generators::ReadLibraryKey(file);
    const auto* family = item ? generators::FindLibraryFamily(item->family) : nullptr;
    if (!family) {
        return false;
    }
    const auto group = family->group;
    return group == LibraryGroup::Bolts || group == LibraryGroup::SetScrews || group == LibraryGroup::Nuts || group == LibraryGroup::Washers ||
           group == LibraryGroup::Pins || group == LibraryGroup::Rivets;
}

/// Gives the bodies the threads that are noted on their round faces.
void AddThreads(const document::ICommandSession& session, std::vector<drawing::ModelBody>& bodies) {
    const auto threads = document::NotedThreads(session);
    for (auto& body : bodies) {
        const auto found = threads.find(body.id);
        if (found == threads.end()) {
            continue;
        }
        for (const auto& thread : found->second) {
            if (thread.onlyShown) {
                continue;
            }
            body.threads.push_back({thread.face, thread.pitch, thread.length, thread.unified, thread.leftHanded, thread.tolerance, thread.fromFarEnd, thread.depth, thread.isCut});
        }
    }
}

/// A curve of a flat pattern, as a drawing keeps it.
drawing::Curve CurveOf(const kernel::ProfileCurve& curve) {
    const auto angle = [&](const kernel::Vec2& p) { return std::atan2(p.v - curve.points[0].v, p.u - curve.points[0].u); };
    constexpr double kTurn = 2.0 * std::numbers::pi;
    switch (curve.kind) {
    case kernel::SketchCurveKind::Line:
        return drawing::Line(curve.points[0], curve.points[1]);
    case kernel::SketchCurveKind::Circle:
        return drawing::Arc(curve.points[0], curve.radius, 0.0, kTurn);
    case kernel::SketchCurveKind::Arc: {
        const double start = angle(curve.points[1]);
        double sweep = std::fmod(angle(curve.points[2]) - start + 2.0 * kTurn, kTurn);
        if (sweep < 1.0e-9) {
            sweep = kTurn;
        }
        return drawing::Arc(curve.points[0], std::hypot(curve.points[1].u - curve.points[0].u, curve.points[1].v - curve.points[0].v), start, sweep);
    }
    default:
        break;
    }
    drawing::Curve line;
    line.kind = drawing::Curve::Kind::Polyline;
    line.points = kernel::SampleCurve(curve);
    return line;
}

std::vector<drawing::FlatSheet> FlatSheets(const document::ICommandSession& session) {
    std::vector<drawing::FlatSheet> sheets;
    const auto features = session.ListFeatures();
    for (const auto& body : session.ListBodies()) {
        if (!document::FindSheetMetalRule(features, body.id)) {
            continue;
        }
        const auto pattern = document::FlatPatternOf(session, body.id);
        if (!pattern) {
            continue; // It has a shape that cannot be unfolded.
        }
        drawing::FlatSheet sheet;
        sheet.body = body.id;
        for (const auto& curve : pattern.value.outline) {
            sheet.outline.push_back(CurveOf(curve));
        }
        for (const auto& curve : pattern.value.forms) {
            sheet.forms.push_back(CurveOf(curve));
        }
        for (const auto& bend : pattern.value.bends) {
            sheet.bends.push_back({bend.id, bend.angleDeg, bend.radiusMm, bend.up, bend.kFactor, bend.bendAllowanceMm, bend.lines});
        }
        for (const auto& [punch, places] : pattern.value.punches) {
            using Kind = drawing::FlatPunch::Kind;
            static constexpr Kind kKinds[] = {Kind::Round, Kind::Rectangle, Kind::Slot, Kind::Dimple, Kind::Outline};
            sheet.punches.push_back({punch.id, kKinds[static_cast<std::size_t>(punch.kind)], punch.lengthMm, punch.widthMm, punch.heightMm, punch.up, punch.reachMm, places});
        }
        sheets.push_back(std::move(sheet));
    }
    return sheets;
}

/// Moves a joint or changes a parameter for an overlay view. Empty when nothing in the document can.
drawing::Poser PoserOf(const document::ICommandSession& session, int source) {
    if (session.ListGlobalParameters().empty() && session.GetAssemblyState().joints.empty()) {
        return {};
    }
    // The document can change or close before a view asks for another position.
    return [copy = std::shared_ptr<const document::ICommandSession>(session.Copy()), source](const drawing::Overlay& overlay) {
        using Out = kernel::Result<std::vector<drawing::ModelBody>>;
        using Kind = document::AnimationAction::Kind;
        document::AnimationAction action;
        action.kind = overlay.kind == drawing::Overlay::Kind::Turn ? Kind::TurnJoint : overlay.kind == drawing::Overlay::Kind::Slide ? Kind::SlideJoint
                                                                                                                   : Kind::Parameter;
        action.target = overlay.target;
        action.from = action.to = overlay.value;
        const auto moved = copy->Copy();
        if (const auto result = document::ShowAt(*moved, {{action}}, 0.0); !result.ok) {
            return Out::Failure(result.error);
        }
        std::vector<drawing::ModelBody> bodies;
        for (const auto& body : moved->ListBodies()) {
            if (auto shape = moved->GetBodyShape(body.id)) {
                bodies.push_back({drawing::SourcePrefix(source) + body.id, std::move(shape.value), {}});
            }
        }
        return Out::Success(std::move(bodies));
    };
}

/// Puts what the user typed in the place of what the files say.
void Overwrite(std::vector<document::BomLine>& lines, const document::BomSettings& settings) {
    for (auto& line : lines) {
        for (const auto& [name, value] : {std::pair(document::kPartNumberCell, &line.partNumber), std::pair(document::kDescriptionCell, &line.description),
                                          std::pair(document::kRevisionCell, &line.revision)}) {
            if (auto text = settings.Cell(line, name); !text.empty()) {
                *value = std::move(text);
            }
        }
        Overwrite(line.children, settings);
    }
}

std::vector<std::vector<std::string>> VersionRows(const document::ICommandSession& session) {
    const auto table = session.Configurations();
    if (table.rows.empty()) {
        return {};
    }
    const auto features = session.ListFeatures();
    std::vector<std::vector<std::string>> rows{{"SIZE"}};
    auto& headings = rows.front();
    headings.insert(headings.end(), table.parameters.begin(), table.parameters.end());
    for (const auto& id : table.features) {
        const auto feature = std::find_if(features.begin(), features.end(), [&](const auto& each) { return each.id == id; });
        headings.push_back(feature == features.end() || feature->name.empty() ? id : feature->name);
    }
    for (const auto& property : table.properties) {
        headings.push_back(property == document::kMaterialColumn ? "MATERIAL" : property == document::kAppearanceColumn ? "APPEARANCE" : property);
    }
    for (const auto& version : table.rows) {
        auto& row = rows.emplace_back(std::vector<std::string>{version.name});
        for (const auto& name : table.parameters) {
            const auto value = version.parameters.find(name);
            row.push_back(value == version.parameters.end() ? std::string("-") : value->second);
        }
        for (const auto& id : table.features) {
            const auto isOff = version.suppressed.find(id);
            row.push_back(isOff != version.suppressed.end() && isOff->second ? "NO" : "YES");
        }
        for (const auto& name : table.properties) {
            const auto value = version.properties.find(name);
            row.push_back(value == version.properties.end() || value->second.empty() ? std::string("-") : value->second);
        }
    }
    return rows;
}

} // namespace

Spread ReadSpread(const std::string& text) {
    Spread spread;
    const auto all = QJsonDocument::fromJson(QByteArray::fromStdString(text)).object();
    spread.spacing = std::clamp(all.value(QStringLiteral("spacing")).toDouble(100.0), 0.0, 1000.0);
    const auto bodies = all.value(QStringLiteral("moved")).toObject();
    for (auto it = bodies.begin(); it != bodies.end(); ++it) {
        const auto by = it.value().toArray();
        spread.moved[it.key().toStdString()] = {by.at(0).toDouble(), by.at(1).toDouble(), by.at(2).toDouble()};
    }
    return spread;
}

std::vector<viewport::BodyShift> ShiftsOf(const document::ICommandSession& session, const Spread& spread) {
    auto shifts = viewport::ExplodedShifts(session, spread.spacing);
    for (auto& shift : shifts) {
        if (const auto hand = spread.moved.find(shift.bodyId); hand != spread.moved.end()) {
            const kernel::Vec3& by = shift.motion.origin;
            shift.motion.origin = {by.x + hand->second.x, by.y + hand->second.y, by.z + hand->second.z};
        }
    }
    return shifts;
}

std::shared_ptr<drawing::Model> MakeModel(const document::ICommandSession& session, const Arranged& arranged, int source,
                                          std::vector<drawing::ModelAnnotation> annotations) {
    std::vector<drawing::ModelBody> bodies;
    const auto features = session.ListFeatures();
    for (const auto& body : session.ListBodies()) {
        auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            continue;
        }
        drawing::ModelBody part{body.id, std::move(shape.value), {}};
        for (const auto& edge : session.ListEdges(body.id)) {
            const auto index = static_cast<std::size_t>(std::max(0, edge.currentIndex));
            if (index >= part.edgeIds.size()) {
                part.edgeIds.resize(index + 1);
            }
            part.edgeIds[index] = edge.id;
        }
        if (const auto color = arranged.colors.find(body.id); color != arranged.colors.end()) {
            part.color = color->second;
        }
        const auto placed = document::ComponentOfBody(features, body.id);
        part.staysWhole = placed.component && StaysWhole(placed.component->componentFile);
        bodies.push_back(std::move(part));
    }
    AddThreads(session, bodies);
    std::vector<drawing::Arrangement> arrangements;
    const auto add = [&](int id, const Spread& spread) -> drawing::Arrangement& {
        auto& arrangement = arrangements.emplace_back();
        arrangement.id = id;
        for (const auto& shift : ShiftsOf(session, spread)) {
            arrangement.moved[shift.bodyId] = shift.motion.origin;
        }
        return arrangement;
    };
    if (arranged.views) {
        for (const auto& view : arranged.views->views) {
            auto& arrangement = add(view.id, {view.spacing, view.moved});
            arrangement.hidden = {view.hidden.begin(), view.hidden.end()};
            arrangement.trails = view.trails;
        }
    } else {
        add(kExplodedParts, arranged.spread);
    }
    auto flats = FlatSheets(session);
    drawing::SetSource(source, bodies, arrangements, flats);
    auto model = std::make_shared<drawing::Model>(std::move(bodies), std::move(annotations), std::move(arrangements), std::move(flats));
    model->SetDimensions(mbd::ModelDimensions(session));
#ifdef SPARK3D_HAS_BUILDINGS
    if (auto building = session.Record(bim::kBuildingRecord); !building.empty()) {
        model->SetBuilding(bim_engines::PainterFor(std::move(building), source, document::UnitOf(session) == document::LengthUnit::Inch));
    }
#endif
    if (!arranged.views) { // The model of a presentation belongs to another file.
        model->SetPoser(PoserOf(session, source));
    }
    return model;
}

std::vector<document::BomLine> PartLines(const document::ICommandSession& session, const std::string& material, const document::DensityOf& density) {
    auto lines = document::BillOfMaterials(session, material, "Generic", density);
    Overwrite(lines, document::ReadBomSettings(session));
    return lines;
}

std::string PartNumberOfBody(const std::string& bodyId) {
    return "SPK-" + bodyId;
}

QString PartNumberOf(const document::BomLine& line) {
    if (!line.partNumber.empty()) {
        return QString::fromStdString(line.partNumber);
    }
    const bool hasOwnName = !line.file.empty() || line.isFastener; // Such as Hex bolt M16 x 55, which is all one needs to order it
    const std::string number = hasOwnName ? line.name : PartNumberOfBody(line.bodies.front());
    return QString::fromStdString(line.mirrored ? number + document::kOppositeHand : number);
}

QString PartNameOf(const document::BomLine& line) {
    const QString name = QString::fromStdString(line.name);
    return line.mirrored ? QCoreApplication::translate("Sheets", "%1 (opposite hand)").arg(name) : name;
}

drawing::DocumentInfo InfoOf(const document::ICommandSession& session, const std::string& name, const std::string& material, double density,
                             const std::vector<document::BomLine>& lines, const document::DensityOf& densityOf) {
    // The document does not know who drew it, and the program must not guess.
    drawing::DocumentInfo info{name, material, QDate::currentDate().toString(Qt::ISODate).toStdString()};
    for (const auto& row : document::BomRows(lines, document::ReadBomSettings(session), document::BomView::Structured)) {
        const auto& line = row.line;
        auto& part = info.parts.emplace_back(drawing::Part{line.bodies, PartNumberOf(line).toStdString(), PartNameOf(line).toStdString(), line.material, line.count, row.item});
        part.values = {{"description", line.description}, {"revision", line.revision}, {"configuration", line.configuration}, {"mass", drawing::MassText(line.massKg)}, {"totalMass", drawing::MassText(line.massKg * line.count)}};
        part.mass = line.massKg;
        for (const auto& [property, text] : line.properties) {
            part.values[std::string(drawing::kPropertyColumn) + QString::fromStdString(property).toUpper().toStdString()] = text;
        }
    }
    info.versions = VersionRows(session);
    for (const auto& row : document::CutListOf(session)) {
        auto& cut = info.cuts.emplace_back();
        cut.name = row.name + (row.bent ? QCoreApplication::translate("Sheets", ", bent").toStdString() : std::string()) + (row.material.empty() ? "" : ", " + row.material);
        cut.quantity = row.quantity;
        cut.bodies = row.bodyIds;
        cut.length = row.length;
        if (row.angles) {
            cut.angles = {row.startAngle, row.endAngle};
        }
        cut.mass = row.volume * 1.0e-9 * (row.material.empty() ? density : densityOf(row.material, nullptr));
    }
    info.density = density;
    for (const auto& line : lines) {
        for (const auto& body : line.isWeld ? line.bodies : std::vector<std::string>{}) {
            info.weldDensities[body] = densityOf(line.material, nullptr);
        }
    }
    info.unit = document::MillimetersIn(document::UnitOf(session));
    if (const auto annotations = mbd::Parse(session.Record(mbd::kAnnotationsRecord))) {
        info.tolerances = mbd::GeneralNote(annotations.value, info.unit);
    }
    info.harnesses = HarnessSheetsOf(session);
    for (const auto& [property, text] : document::PropertiesOf(session)) {
        info.properties[QString::fromStdString(property).toUpper().toStdString()] = text;
    }
    return info;
}

} // namespace spark3d::ui::sheets
