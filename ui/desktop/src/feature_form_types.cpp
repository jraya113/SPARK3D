// The inputs of each type of feature. See feature_form.hpp.
#include "feature_form.hpp"
#include "feature_form_loft.hpp"
#include "sweep_table.hpp"
#include "spark3d/document/plastic_rule.hpp"
#include "spark3d/document/route_lines.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/generators/threads.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <map>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;

namespace {

/// Leaves out inputs that the panel does not show, so that they have no hidden effect.
void Drop(FeatureNode& f, std::initializer_list<const char*> names) {
    for (const char* name : names) {
        f.parameters.erase(name);
        f.formulas.erase(name);
    }
}

} // namespace

bool FeatureForm::AddInputs() {
    using Type = FeatureType;
    if (pull_) {
        PressPullInputs();
        return true;
    }
    switch (start_.type) {
    case Type::ExtrudeSketch: Extrude(); return true;
    case Type::RevolveSketch: Revolve(); return true;
    case Type::SweepSketch: Sweep(); return true;
    case Type::LoftSketch: Loft(); return true;
    case Type::RibSketch: Rib(); return true;
    case Type::Coil: Coil(); return true;
    case Type::Emboss: Emboss(); return true;
    case Type::Hole: Hole(); return true;
    case Type::Fillet: Fillet(); return true;
    case Type::Chamfer: Chamfer(); return true;
    case Type::Shell: Shell(); return true;
    case Type::Thread: Thread(); return true;
    case Type::CombineBodies: Combine(); return true;
    case Type::SplitBody: Split(); return true;
    case Type::SplitFace: SplitFaces(); return true;
    case Type::WorkPlane: WorkPlane(); return true;
    case Type::WorkAxis: WorkAxis(); return true;
    case Type::WorkPoint: WorkPoint(); return true;
    case Type::SheetMetalFace: SheetFace(); return true;
    case Type::SheetMetalFlange: EdgeFold(false); return true;
    case Type::SheetMetalHem: EdgeFold(true); return true;
    case Type::SheetMetalContour: SheetContour(); return true;
    case Type::SheetMetalFold: SheetFold(); return true;
    case Type::SheetMetalRip: SheetRip(); return true;
    case Type::SheetMetalJoin: SheetJoin(); return true;
    case Type::SheetMetalCut: SheetCut(); return true;
    case Type::SheetMetalCorner: SheetCorner(); return true;
    case Type::SheetMetalConvert: SheetConvert(); return true;
    case Type::Component:
        if (start_.componentFile.empty()) {
            NewPart();
            return true;
        }
        generators::IsLibraryKey(start_.componentFile) ? StandardPart() : static_cast<void>((Version(), Placement()));
        return true;
    case Type::Derive:
    case Type::DerivedParameters: Derived(); return true;
    case Type::Sketch: Derived(); return document::IsDerived(start_);
    case Type::GearPair: GearPair(); return true;
    case Type::BeltDrive: BeltDrive(); return true;
    case Type::Track: Track(); return true;
    case Type::Cam: Cam(); return true;
    case Type::SplineCut: SplineCut(); return true;
    case Type::ORing: SealRing(); return true;
    case Type::CutParts: CutParts(); return true;
    case Type::Shaft: Shaft(); return true;
    case Type::Spring: Spring(); return true;
    case Type::Bearing: Bearing(); return true;
    case Type::BoltedJoint: BoltedJoint(); return true;
    case Type::Frame: Frame(); return true;
    case Type::TrimMember: TrimMember(); return true;
    case Type::EndCap: EndCap(); return true;
    case Type::Gusset: Gusset(); return true;
    case Type::Pipe: Pipe(); return true;
    case Type::Harness: Harness(); return true;
    case Type::Constraint: {
        const auto kind = static_cast<document::ConstraintKind>(Whole(param::kKind, 0));
        assembly::IsSet(kind) ? PartSet() : assembly::IsMotion(kind) ? Motion() : Hold();
        return true;
    }
    case Type::JointOrigin: JointOrigin(); return true;
    case Type::Freeform: start_.cage ? EditForm() : NewForm(); return true;
    case Type::MoldSplit: MoldSplit(); return true;
    case Type::MoldCooling: MoldCooling(); return true;
    case Type::EjectorPins: EjectorPins(); return true;
    case Type::MoldBase: MoldBase(); return true;
    case Type::SheetMetalUnfold: SheetUnfold(); return true;
    case Type::SheetMetalRefold: SheetRefold(); return true;
    case Type::SheetMetalPunch: SheetPunch(); return true;
    case Type::SheetMetalSide: SheetSideFace(); return true;
    case Type::SheetMetalMark: SheetMark(); return true;
    case Type::SheetMetalRoll: SheetRoll(); return true;
    case Type::SheetMetalLoft: SheetLoft(); return true;
    case Type::BoundaryPatch: Patch(); return true;
    case Type::StitchSurfaces: Stitch(); return true;
    case Type::ThickenFace: Thicken(); return true;
    case Type::FittedSurface: EditFitted(); return true;
    case Type::FreeSurface: EditFreeform(); return true;
    case Type::ScanSolid: EditScanSolid(); return true;
    case Type::OffsetSurface: OffsetSurfaces(); return true;
    case Type::ExtendEdges: ExtendSurfaceEdges(); return true;
    case Type::Untrim: UndoTrim(); return true;
    case Type::Unstitch: TakeApart(); return true;
    case Type::ReverseNormal: TurnOver(); return true;
    case Type::RuledSurface: Ruled(); return true;
    case Type::TrimSurface: Trim(); return true;
    case Type::ReplaceFace: ReplaceFaces(); return true;
    case Type::BlendSurface: Blend(); return true;
    case Type::MatchSurface: Match(); return true;
    case Type::HealSurfaces: Heal(); return true;
    case Type::ControlPoints: ControlPoints(); return true;
    case Type::MeshEdit: ChangeMesh(); return true;
    case Type::Lattice: Lattice(); return true;
    case Type::FacePattern: FacePattern(); return true;
    case Type::ConnectFaces: ConnectFaces(); return true;
    case Type::RocketNose: RocketNose(); return true;
    case Type::RocketTube: RocketTube(); return true;
    case Type::RocketTransition: RocketTransition(); return true;
    case Type::RocketFins: RocketFins(); return true;
    case Type::RocketMotorMount: RocketMotorMount(); return true;
    case Type::RocketLug: RocketLug(); return true;
    case Type::RocketLoad: RocketLoad(); return true;
    case Type::DeleteFaces:
        TargetFaces(Tr("Faces:"), Tr("Select faces, for example of a fillet or a hole"));
        return true;
    case Type::PushPullFace:
    case Type::OffsetFace: {
        const auto* face = TargetFace(Tr("Select a flat face"));
        auto* offset = Length(param::kOffset, "offset", Tr("Distance (negative goes in):"), 5.0);
        ArrowOnFace("offset", offset, face);
        return true;
    }
    case Type::MoveFace: {
        const auto* face = TargetFace(Tr("Select a flat face"));
        auto* x = Length(param::kDx, "x", Tr("X:"), 0.0);
        auto* y = Length(param::kDy, "y", Tr("Y:"), 0.0);
        auto* z = Length(param::kDz, "z", Tr("Z:"), 0.0);
        ArrowsAlongAxes({x, y, z}, [this, face]() -> std::optional<kernel::Vec3> {
            const auto info = InfoOf(face);
            return info ? std::optional(info->centroid) : std::nullopt;
        });
        return true;
    }
    case Type::Draft: Draft(); return true;
    case Type::AlignBody: Align(); return true;
    case Type::Boss: Boss(); return true;
    case Type::SnapFit: SnapFit(); return true;
    case Type::Lip: Lip(); return true;
    case Type::Rest: Rest(); return true;
    case Type::Teardrop:
    case Type::Knurl:
    case Type::Lightening:
    case Type::BoltPocket:
    case Type::TwistLock:
    case Type::EdgeJoint:
    case Type::BodyJoint:
    case Type::PrintHinge:
    case Type::SplitForBed:
    case Type::FitCoupon: return PrintInputs();
    case Type::MoldedPart: MoldedPart(); return true;
    case Type::EditFaces: EditFaces(); return true;
    case Type::MoldedElement: MoldedElement(); return true;
    case Type::Slot: Slot(); return true;
    case Type::Grill: Grill(); return true;
    case Type::RuleFillet: RuleFillet(); return true;
    case Type::Sculpt: Sculpt(); return true;
    case Type::CopyObject: CopyObject(); return true;
    case Type::BendPart: BendPart(); return true;
    case Type::Unwrap: Unwrap(); return true;
    case Type::Mark: Mark(); return true;
    case Type::Finish: Finish(); return true;
    case Type::GlueJoint: GlueJoint(); return true;
    case Type::Weld: Weld(); return true;
    case Type::CompositeLayup: CompositeLayup(); return true;
    case Type::Decal: Decal(); return true;
    case Type::Sketch3D: SpaceSketchInputs(); return true;
    case Type::Rib:
        TargetFace(Tr("Select the flat face the rib stands on"));
        Positive(param::kLength, "length", Tr("Length:"), 30.0);
        Positive(param::kThickness, "thickness", Tr("Thickness:"), 4.0);
        Positive(param::kDepth, "depth", Tr("Height:"), 12.0);
        Angle(param::kAngleDeg, "angle", Tr("Turn on the face:"), 0.0);
        return true;
    case Type::PatternRectangular:
        RepeatInputs();
        DirectionInputs(0, 3);
        DirectionInputs(1, IsNew() ? 2 : 1);
        SkipInputs([this]() {
            const auto count = [this](const char* name) {
                const auto* box = panel_.findChild<ValueBox*>(QString::fromLatin1(name));
                return static_cast<int>(std::lround(box->value()));
            };
            const int columns = count("countX");
            const int rows = count("countY");
            std::vector<std::pair<int, QString>> copies;
            for (int row = 0; row < rows; ++row) {
                for (int column = row == 0 ? 1 : 0; column < columns; ++column) {
                    copies.push_back({document::PatternCopy(column, row),
                                      rows == 1 ? Tr("Copy %1").arg(column)
                                                : Tr("Place %1 in row %2").arg(column + 1).arg(row + 1)});
                }
            }
            return copies;
        });
        return true;
    case Type::PatternCircular: {
        RepeatInputs();
        AxisInputs("axis", Tr("Around:"), true);
        const auto* count = Count(param::kCount, "count", Tr("Count:"), 6);
        Angle(param::kAngleDeg, "angle", Tr("Angle:"), 360.0);
        AsIcons(Choice(param::kTotal, "total", Tr("Angle is:"), {Tr("From one copy to the next"), Tr("Over all copies")}, 1),
                {"spacing-each", "spacing-total"});
        Check(param::kBothSides, "bothSides", Tr("To both sides of the original"));
        SkipInputs(count);
        return true;
    }
    case Type::Mirror:
        RepeatInputs();
        PlaneInputs(Tr("Mirror plane:"), 0);
        return true;
    case Type::PatternSketch: {
        RepeatInputs();
        auto* sketch = Profile(Shape::Points);
        sketch->setToolTip(Tr("The first point stands for the original, and each other one gets a copy"));
        SkipInputs([this, sketch]() {
            const auto chosen = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
            const std::size_t points = chosen && chosen->sketch ? document::LoosePointsOf(*chosen->sketch).size() : 0;
            std::vector<std::pair<int, QString>> copies;
            for (int i = 1; i < static_cast<int>(points); ++i) {
                copies.push_back({document::PatternCopy(i), Tr("Copy %1").arg(i)});
            }
            return copies;
        });
        return true;
    }
    case Type::PatternFollow: {
        PickField wanted;
        wanted.request = Tr("Select the part to repeat");
        wanted.kinds = {Kind::Body};
        if (IsNew()) {
            wanted.request = Tr("Select the parts to repeat");
            wanted.many = wanted.manyBodies = true;
            std::ranges::copy_if(offeredItems_, std::back_inserter(wanted.items), [](const auto& item) { return item.kind == Kind::Body; });
            if (wanted.items.empty() && offered_.kind != Kind::None && !offered_.bodyId.empty()) {
                wanted.items = {{Kind::Body, offered_.bodyId, {}, -1, offered_.bodyId}}; // The part of the selected face or edge
            }
            offered_ = {};
        }
        auto* parts = panel_.AddPickField(QStringLiteral("targetBody"), Tr("Parts:"), std::move(wanted));
        if (!IsNew()) {
            Fill(parts, Kind::Body, {}, {start_.targetBodyId});
        }
        auto* pattern = panel_.AddChoice(QStringLiteral("pattern"), Tr("Follows:"), {});
        const auto features = workspace_.session_.ListFeatures();
        for (const auto& f : features) {
            if (f.type != Type::Component || !f.component || !document::IsActive(f)) {
                continue;
            }
            for (const auto& each : f.component->patterns) {
                pattern->addItem(Tr("%1 of %2").arg(QString::fromStdString(each.name), QString::fromStdString(f.name)),
                                 QStringList{QString::fromStdString(f.outputBodyId), QString::fromStdString(each.id), QString::number(each.places.size())});
                if (f.outputBodyId == start_.toolBodyId && each.id == start_.sourceId) {
                    pattern->setCurrentIndex(pattern->count() - 1);
                }
            }
        }
        if (pattern->count() == 0) {
            workspace_.Refuse(Tr("No placed part has a pattern inside. Open a part and add one, such as a circular pattern or a mirror of a hole."));
            return false;
        }
        // A click on the other part takes its pattern. The list is there for parts with more than one.
        auto* holder = Pick("patternPart", Tr("Pattern in:"), Tr("Click the part whose pattern it follows"), {Kind::Body});
        const auto partNow = [pattern]() { return pattern->currentData().toStringList().value(0).toStdString(); };
        Fill(holder, Kind::Body, {}, {partNow()}); // So the parts stay the ones to click, until someone clicks this field.
        OnChange([this, pattern, holder, partNow]() {
            if (holder->items.empty() || holder->BodyId() == partNow()) {
                return;
            }
            for (int i = 0; i < pattern->count(); ++i) {
                if (pattern->itemData(i).toStringList().value(0).toStdString() == holder->BodyId()) {
                    pattern->setCurrentIndex(i);
                    return;
                }
            }
            workspace_.Refuse(Tr("%1 has no pattern inside.").arg(workspace_.NameOfPart(holder->BodyId())));
            holder->items.clear();
            Fill(holder, Kind::Body, {}, {partNow()});
        });
        QObject::connect(pattern, &QComboBox::activated, &panel_, [this, holder, partNow]() {
            holder->items.clear();
            Fill(holder, Kind::Body, {}, {partNow()});
        });
        OnRead([this, parts, pattern](FeatureNode& f) {
            const auto chosen = pattern->currentData().toStringList();
            f.toolBodyId = chosen.value(0).toStdString();
            f.sourceId = chosen.value(1).toStdString();
            auto repeated = parts->Ids(Kind::Body);
            if (repeated.size() > 1) {
                std::erase(repeated, f.toolBodyId); // Selected along with the others
            }
            f.targetBodyId = repeated.empty() ? std::string() : repeated.front();
            alsoFor_.assign(repeated.begin() + (repeated.empty() ? 0 : 1), repeated.end());
        });
        auto* at = Count(param::kCopyNumber, "copyNumber", Tr("The part is at place:"), 1);
        at->setToolTip(Tr("Place 1 is the first one of the pattern. Change it when the part sits at another one"));
        SkipInputs([this, pattern]() {
            std::vector<std::pair<int, QString>> copies;
            for (int i = 1; i <= pattern->currentData().toStringList().value(2).toInt(); ++i) {
                copies.push_back({document::PatternCopy(i), Tr("Copy %1").arg(i)});
            }
            return copies;
        });
        return true;
    }
    case Type::PatternPath: {
        RepeatInputs();
        auto* path = SketchChoice("sketch", Tr("Sketch:"), Shape::Open, start_.referenceFeatureId, true);
        path->setToolTip(Tr("The start of the path stands for the original"));
        OnRead([path](FeatureNode& f) { f.referenceFeatureId = path->currentData().toString().toStdString(); });
        const auto* count = Count(param::kCount, "count", Tr("Count:"), 6);
        Length(param::kSpacing, "spacing", Tr("Spacing (0 spreads them):"), 0.0, 0.0);
        Check(param::kParallel, "parallel", Tr("Keep the direction of the original"));
        SkipInputs(count);
        return true;
    }
    case Type::MoveBody: {
        const auto* body = TargetBody(Tr("Select a body"));
        auto* x = Length(param::kDx, "x", Tr("X:"), 0.0);
        auto* y = Length(param::kDy, "y", Tr("Y:"), 0.0);
        auto* z = Length(param::kDz, "z", Tr("Z:"), 0.0);
        ArrowsAlongAxes({x, y, z}, [this, body]() { return MiddleOfBody(body); });
        Angle(param::kAngleDeg, "angle", Tr("Turn by:"), 0.0);
        if (Whole(param::kFreeAxis, 0) == 0) {
            AxisInputs("axis", Tr("Around:"), true);
        } else {
            panel_.AddNote(QStringLiteral("facts"))->setText(Tr("It turns around the axis that Place Scan found."));
        }
        return true;
    }
    case Type::ScaleBody: {
        TargetBody(Tr("Select a body"));
        Number(param::kFactor, "factor", Tr("Factor:"), Unit::Ratio, IsNew() ? 2.0 : 1.0, 0.001, 1000.0);
        const auto* x = panel_.AddLength(QStringLiteral("x"), Tr("Around X:"), start_.origin.x, -kReach, kReach);
        const auto* y = panel_.AddLength(QStringLiteral("y"), Tr("Around Y:"), start_.origin.y, -kReach, kReach);
        const auto* z = panel_.AddLength(QStringLiteral("z"), Tr("Around Z:"), start_.origin.z, -kReach, kReach);
        OnRead([x, y, z](FeatureNode& f) { f.origin = {x->value(), y->value(), z->value()}; });
        return true;
    }
    default: return Values();
    }
}

void FeatureForm::Extrude() {
    auto* sketch = Profile(Shape::Outline);
    const auto* areas = Areas(sketch);
    auto* endFace = ToolFace("endFace", Tr("To:"), Tr("Select the face to end at"));
    auto* side = Choice(param::kSide, "side", Tr("Direction:"),
                        {Tr("Default: out of the sketch plane"), Tr("Flipped: into the sketch plane"),
                         Tr("Symmetric: half of the distance each way"), Tr("Asymmetric: a distance for each way")}, 0);
    auto* extent = Choice(param::kExtent, "extent", Tr("Extents:"),
                          {Tr("Distance"), Tr("Through All"), Tr("To Next: up to the next face"), Tr("To: up to a face")}, 0);
    auto* distance = Positive(param::kDistance, "distance", Tr("Distance A:"), 10.0);
    auto* second = Positive(param::kDistance2, "distance2", Tr("Distance B:"), 10.0);
    auto* taper = Angle(param::kTaperDeg, "taper", Tr("Taper:"), 0.0, -80.0, 80.0);
    taper->setToolTip(Tr("Positive makes the shape narrower towards its end"));
    auto* start = Choice(param::kStart, "start", Tr("Start:"),
                         {Tr("Sketch: at the sketch plane"), Tr("Offset: at a distance from the sketch"),
                          Tr("Face: at a face that is parallel to the sketch")}, 0);
    auto* offset = Length(param::kOffset, "startOffset", Tr("Start offset:"), 5.0);
    auto* startFace = Pick("startFace", Tr("Start at:"), Tr("Select the face to start at"), {Kind::Face});
    if (!start_.targetFaceIds.empty()) {
        Fill(startFace, Kind::Face, document::BodyOfItem(start_.targetFaceIds.front()), {start_.targetFaceIds.front()});
    }
    auto* wall = panel_.AddCheck(QStringLiteral("thinWall"), Tr("Thin wall along the lines"), Value(param::kThickness, 0.0) > 0.0);
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Wall thickness:"), 2.0);
    auto* wallSide = Choice(param::kWallSide, "wallSide", Tr("Wall:"),
                            {Tr("Outside, or left of an open line"), Tr("Inside, or right of an open line"), Tr("Half on each side")}, 0);
    auto* result = ResultInputs(sketch, side, true);
    AsIcons(side, {"direction-default", "direction-flipped", "direction-symmetric", "direction-asymmetric"});
    AsIcons(extent, {"extent-distance", "extent-through-all", "extent-to-next", "extent-to-face"});
    AsIcons(start, {"start-sketch", "start-offset", "start-face"});
    AsIcons(wallSide, {"wall-outside", "wall-inside", "wall-middle"});
    const auto plane = [this, sketch]() {
        const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        return f ? f->plane : kernel::Plane3{};
    };
    ExtrudeArrows(sketch, areas, side, result, distance, second, [=, this]() {
        if (start->currentIndex() == static_cast<int>(document::ExtrudeStart::Offset)) {
            return offset->value();
        }
        const auto face = start->currentIndex() == static_cast<int>(document::ExtrudeStart::Face) ? InfoOf(startFace) : std::nullopt;
        const auto from = plane();
        return face ? (face->centroid.x - from.origin.x) * from.normal.x + (face->centroid.y - from.origin.y) * from.normal.y +
                          (face->centroid.z - from.origin.z) * from.normal.z
                    : 0.0;
    });
    AddArrow("startOffset", offset, [=, this]() -> std::optional<viewport::Handle> {
        const auto from = MiddleOfAreas(sketch, areas);
        if (!from) {
            return std::nullopt;
        }
        viewport::Handle handle;
        handle.origin = *from;
        handle.direction = plane().normal;
        handle.value = offset->value();
        return handle;
    });
    const auto isSurface = [result]() { return result->currentIndex() == result->count() - 1; };
    // A wall is a solid. With one of the two, the other goes.
    connect(wall, &QCheckBox::toggled, result, [=](bool on) {
        if (on && isSurface()) {
            result->setCurrentIndex(0);
        }
    });
    connect(result, &QComboBox::currentIndexChanged, wall, [=]() {
        if (isSurface()) {
            wall->setChecked(false);
        }
    });
    OnRead([=](FeatureNode& f) {
        if (isSurface()) { // It goes straight to a distance.
            f.toolBodyId.clear();
            f.toolFaceId.clear();
            Drop(f, {param::kExtent, param::kTaperDeg});
        }
        if (wall->isChecked()) {
            Drop(f, {param::kTaperDeg});
        } else {
            Drop(f, {param::kThickness, param::kWallSide});
        }
        const auto from = static_cast<document::ExtrudeStart>(start->currentIndex());
        f.targetFaceIds = from == document::ExtrudeStart::Face ? startFace->Ids(Kind::Face) : std::vector<std::string>{};
        if (from == document::ExtrudeStart::Sketch) {
            Drop(f, {param::kStart});
        }
        if (from != document::ExtrudeStart::Offset) {
            Drop(f, {param::kOffset});
        }
    });
    OnChange([=, this]() {
        const bool surface = isSurface();
        panel_.SetShown(extent, !surface);
        panel_.SetShown(taper, !surface && !wall->isChecked());
        panel_.SetShown(thickness, wall->isChecked());
        panel_.SetShown(wallSide, wall->isChecked());
        panel_.SetShown(offset, start->currentIndex() == static_cast<int>(document::ExtrudeStart::Offset));
        panel_.SetShown(startFace->button, start->currentIndex() == static_cast<int>(document::ExtrudeStart::Face));
        const bool toDistance = surface || extent->currentIndex() == static_cast<int>(document::ExtrudeExtent::Distance);
        panel_.SetShown(endFace->button, !surface && extent->currentIndex() == static_cast<int>(document::ExtrudeExtent::ToFace));
        panel_.SetShown(distance, toDistance);
        const bool oneWay = !surface && extent->currentIndex() == static_cast<int>(document::ExtrudeExtent::ToFace);
        panel_.SetEntryShown(side, 2, !oneWay); // To a face goes one way only.
        panel_.SetEntryShown(side, 3, !oneWay);
        panel_.SetShown(second, toDistance && side->currentIndex() == static_cast<int>(document::ExtrudeSide::TwoDistances));
    });
}

void FeatureForm::Revolve() {
    auto* sketch = Profile(Shape::Outline);
    const auto* areas = Areas(sketch);
    AxisLine(sketch);
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Angle:"), 360.0, 0.1, 360.0);
    ResultInputs(sketch, nullptr, true);
    AddArrow("angle", angle, [=, this]() -> std::optional<viewport::Handle> {
        const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        const auto middle = MiddleOfAreas(sketch, areas);
        const auto axis = f && f->sketch ? document::SketchAxis(Read(), *f) : kernel::Result<kernel::Axis3>::Failure("");
        if (!axis || !middle) {
            return std::nullopt;
        }
        return AroundAxis(axis.value, *middle, angle->value());
    });
}

void FeatureForm::Sweep() {
    auto* sketch = Profile();
    Areas(sketch);
    const auto hasRail = static_cast<std::size_t>(std::max(0, Whole(param::kRails, 0)));
    const std::string path = start_.referenceFeatureIds.size() <= hasRail ? std::string() : start_.referenceFeatureIds.front();
    auto* line = SketchChoice("path", Tr("Path:"), Shape::Open, path, true);
    line->addItem(Tr("Edges of a body"));
    auto* edges = Pick("pathEdges", Tr("Path edges:"), Tr("Select edges that join end to end"), {Kind::Edge}, true);
    Fill(edges, Kind::Edge, start_.toolBodyId, start_.targetEdgeIds);
    if (!edges->items.empty() || line->count() < 3) {
        line->setCurrentIndex(line->count() - 1); // The only sketch is the profile.
    }
    OnChange([=, this]() { panel_.SetShown(edges->button, line->currentData().isNull()); });
    OnRead([line, edges](FeatureNode& f) {
        f.referenceFeatureIds.clear();
        f.targetEdgeIds.clear();
        f.toolBodyId.clear();
        if (edges->shown) {
            f.toolBodyId = edges->BodyId();
            f.targetEdgeIds = edges->Ids(Kind::Edge);
        } else {
            f.referenceFeatureIds = {line->currentData().toString().toStdString()};
        }
    });
    auto* follows = Choice(param::kParallel, "parallel", Tr("Orientation:"), {Tr("Follow Path: turns with the path"), Tr("Fixed: keeps its direction")}, 0);
    AsIcons(follows, {"sweep-follow-path", "sweep-parallel"});
    auto* rail = panel_.AddChoice(QStringLiteral("rail"), Tr("Guide rail:"), {Tr("None")});
    rail->setToolTip(Tr("A line beside the path. The profile turns so that the same side always points to it"));
    workspace_.AddReferences(rail, FeatureType::Sketch);
    workspace_.AddReferences(rail, FeatureType::Sketch3D);
    if (hasRail > 0 && !start_.referenceFeatureIds.empty()) {
        rail->setCurrentIndex(std::max(0, rail->findData(QString::fromStdString(start_.referenceFeatureIds.back()))));
    }
    auto* scale = Check(param::kScaleToRail, "scaleToRail", Tr("Grow with the distance to the rail"));
    auto* twist = Number(param::kTwistDeg, "twist", Tr("Twist:"), Unit::Angle, 0.0, -36000.0, 36000.0);
    twist->setToolTip(Tr("How far the profile turns from the start of the path to its end"));
    auto* taper = Angle(param::kTaperDeg, "taper", Tr("Taper:"), 0.0, -80.0, 80.0);
    taper->setToolTip(Tr("Positive makes the shape narrower towards its end"));
    auto* change = panel_.AddChoice(QStringLiteral("sizeAndTwist"), Tr("Size and twist:"), {Tr("Even"), Tr("From a table")});
    change->setCurrentIndex(start_.law.empty() ? 0 : 1);
    change->setToolTip(Tr("A table says how large and how far turned the profile is at places along the path"));
    sweepTable_ = std::make_shared<SweepTable>(panel_, start_.law);
    auto* table = sweepTable_.get();
    QObject::connect(table, &SweepTable::Changed, &panel_, [this]() { Changed(); });
    auto* straight = Check(param::kLawStraight, "lawStraight", Tr("Straight between the rows"));
    auto* result = ResultInputs(sketch, nullptr, true);
    const auto hasTable = [=]() {
        const bool isPlain = follows->currentIndex() != 0 || result->currentIndex() == result->count() - 1;
        return !isPlain && rail->currentIndex() == 0 && change->currentIndex() == 1;
    };
    OnChange([=, this]() {
        const bool isPlain = follows->currentIndex() != 0 || result->currentIndex() == result->count() - 1;
        const bool isFree = !isPlain && rail->currentIndex() == 0;
        panel_.SetShown(rail, !isPlain);
        panel_.SetShown(scale, !isPlain && rail->currentIndex() > 0);
        panel_.SetShown(change, isFree);
        panel_.SetShown(twist, isFree && !hasTable());
        panel_.SetShown(taper, isFree && !hasTable());
        table->SetShown(hasTable());
        panel_.SetShown(straight, hasTable());
    });
    OnRead([=](FeatureNode& f) {
        const bool isPlain = follows->currentIndex() != 0 || result->currentIndex() == result->count() - 1;
        Drop(f, {param::kRails});
        if (!isPlain && rail->currentIndex() > 0) {
            f.referenceFeatureIds.push_back(rail->currentData().toString().toStdString());
            f.parameters[param::kRails] = 1.0;
        } else {
            Drop(f, {param::kScaleToRail});
        }
        f.law = hasTable() ? table->Rows() : std::vector<kernel::LawPoint>();
        if (f.law.empty()) {
            Drop(f, {param::kLawStraight});
        }
        if (isPlain || hasTable() || rail->currentIndex() > 0 || twist->value() == 0.0) {
            Drop(f, {param::kTwistDeg});
        }
        if (isPlain || hasTable() || rail->currentIndex() > 0 || taper->value() == 0.0) {
            Drop(f, {param::kTaperDeg});
        }
    });
}

void FeatureForm::Loft() {
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* sections = panel_.AddList(QStringLiteral("sections"), Tr("Sections, in order:"), true);
    panel_.SetSection(ParameterDialog::Section::Behavior);
    const auto features = workspace_.session_.ListFeatures();
    std::vector<std::string> order = start_.referenceFeatureIds;
    const auto railCount = std::min(order.size(), static_cast<std::size_t>(std::max(0, Whole(param::kRails, 0))));
    const std::vector<std::string> usedRails(order.end() - static_cast<std::ptrdiff_t>(railCount), order.end());
    order.resize(order.size() - railCount);
    std::vector<std::string> used = order;
    std::vector<std::string> lines; // Open sketches that nothing uses
    for (const auto& f : features) {
        const bool inSpace = f.type == FeatureType::Sketch3D && !f.curves.IsNull();
        if ((!inSpace && (f.type != FeatureType::Sketch || !f.sketch)) || !document::IsActive(f) ||
            std::find(order.begin(), order.end(), f.id) != order.end()) {
            continue;
        }
        order.push_back(f.id);
        if (inSpace) {
            continue; // It may be a rail, so the user says what it is for.
        }
        const bool isPoint = document::ProfileOf(*f.sketch).empty() && document::LoosePointsOf(*f.sketch).size() == 1;
        const bool isTaken = std::any_of(features.begin(), features.end(), [&](const auto& user) {
            return user.referenceFeatureId == f.id ||
                   std::find(user.referenceFeatureIds.begin(), user.referenceFeatureIds.end(), f.id) != user.referenceFeatureIds.end();
        });
        if (IsNew() && !isTaken && (isPoint || document::IsClosedProfile(*f.sketch))) {
            used.push_back(f.id);
        } else if (IsNew() && !isTaken && !document::ProfileOf(*f.sketch).empty()) {
            lines.push_back(f.id);
        }
    }
    // Without closed sketches, the open ones can make a surface.
    const bool onlyOpen = used.empty() && lines.size() > 1;
    if (onlyOpen) {
        used = lines;
    }
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* rails = panel_.AddList(QStringLiteral("rails"), Tr("Guide rails:"), false);
    rails->setToolTip(Tr("Lines from the first section to the last one that the sides follow. Each must touch every section"));
    // A bridge between two bodies begins and ends at their faces.
    auto* startFace = Pick("startFace", Tr("Begin at a face:"), Tr("Select a flat face, or leave this empty"), {Kind::Face}, false, true);
    auto* endFace = Pick("endFace", Tr("End at a face:"), Tr("Select a flat face, or leave this empty"), {Kind::Face}, false, true);
    if (!start_.toolFaceId.empty()) {
        Fill(startFace, Kind::Face, start_.toolBodyId, {start_.toolFaceId});
    }
    if (!start_.targetFaceId.empty() && !start_.toolBodyIds.empty()) {
        Fill(endFace, Kind::Face, start_.toolBodyIds.front(), {start_.targetFaceId});
    }
    OnRead([startFace, endFace](FeatureNode& f) {
        f.toolBodyId = startFace->BodyId();
        f.toolFaceId = startFace->FirstId();
        f.toolBodyIds.clear();
        if (!endFace->items.empty()) {
            f.toolBodyIds.push_back(endFace->BodyId());
        }
        f.targetFaceId = endFace->FirstId();
    });
    panel_.SetSection(ParameterDialog::Section::Behavior);
    for (const auto& id : order) {
        const auto f = workspace_.session_.GetFeature(id);
        if (!f) {
            continue;
        }
        const bool isLine = f->sketch && !document::ProfileOf(*f->sketch).empty() && !document::IsClosedProfile(*f->sketch);
        if (isLine || f->type == FeatureType::Sketch3D) {
            auto* rail = new QListWidgetItem(QString::fromStdString(f->name.empty() ? f->id : f->name));
            rail->setData(Qt::UserRole, QString::fromStdString(id));
            rail->setCheckState(std::find(usedRails.begin(), usedRails.end(), id) != usedRails.end() ? Qt::Checked : Qt::Unchecked);
            rails->addItem(rail);
        }
        auto* item = new QListWidgetItem(QString::fromStdString(f->name.empty() ? f->id : f->name));
        item->setData(Qt::UserRole, QString::fromStdString(id));
        item->setFlags((item->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsDropEnabled);
        item->setCheckState(std::find(used.begin(), used.end(), id) != used.end() ? Qt::Checked : Qt::Unchecked);
        sections->addItem(item);
    }
    const auto checkedRails = [rails]() {
        QStringList ids;
        for (int i = 0; i < rails->count(); ++i) {
            if (rails->item(i)->checkState() == Qt::Checked) {
                ids.push_back(rails->item(i)->data(Qt::UserRole).toString());
            }
        }
        return ids;
    };
    OnRead([sections](FeatureNode& f) {
        f.referenceFeatureIds.clear();
        for (int i = 0; i < sections->count(); ++i) {
            if (sections->item(i)->checkState() == Qt::Checked) {
                f.referenceFeatureIds.push_back(sections->item(i)->data(Qt::UserRole).toString().toStdString());
            }
        }
    });
    auto* center = panel_.AddChoice(QStringLiteral("centerline"), Tr("Centerline:"), {Tr("None")});
    workspace_.AddReferences(center, FeatureType::Sketch);
    workspace_.AddReferences(center, FeatureType::Sketch3D);
    if (!start_.referenceFeatureId.empty()) {
        center->setCurrentIndex(center->findData(QString::fromStdString(start_.referenceFeatureId)));
    }
    OnRead([center](FeatureNode& f) { f.referenceFeatureId = center->currentData().toString().toStdString(); });
    auto* ruled = Choice(param::kRuled, "ruled", Tr("Sides:"), {Tr("Smooth"), Tr("Straight between sections")}, 0);
    const auto end = [this](const char* param, const char* condition, const char* weight, const QString& label) {
        auto* choice = panel_.AddChoice(QString::fromLatin1(condition), label, {Tr("Free"), Tr("At a right angle")});
        choice->setToolTip(Tr("At a face, the sides go on smoothly from the faces around it. At a section that is a point, a right angle makes a rounded tip"));
        choice->setCurrentIndex(Value(param, 0.0) > 0.0 ? 1 : 0);
        return std::pair(choice, Number(param, weight, Tr("Strength:"), Unit::Ratio, 1.0, 0.01, 10.0));
    };
    const auto start = end(param::kStartWeight, "startCondition", "startWeight", Tr("First section:"));
    const auto finish = end(param::kEndWeight, "endCondition", "endWeight", Tr("Last section:"));
    // Clang cannot capture the names of a structured binding.
    auto* first = start.first;
    auto* firstWeight = start.second;
    auto* last = finish.first;
    auto* lastWeight = finish.second;
    auto* result = ResultInputs(center, nullptr, true);
    // Whoever starts at a face usually wants to go on smoothly from it.
    const auto follow = [this](const PickField* face, QComboBox* condition) {
        OnChange([this, face, condition, was = !face->items.empty()]() mutable {
            if (!face->items.empty() && !was) {
                condition->setCurrentIndex(1);
            }
            condition->setItemText(1, face->items.empty() ? Tr("At a right angle") : Tr("Smooth from the face"));
            was = !face->items.empty();
        });
    };
    follow(startFace, first);
    follow(endFace, last);
    const auto isPlain = [=]() {
        return ruled->currentIndex() != 0 || center->currentIndex() > 0 || result->currentIndex() == result->count() - 1;
    };
    OnChange([=, this]() {
        const bool plain = isPlain();
        panel_.SetShown(rails, !plain && rails->count() > 0);
        panel_.SetShown(first, !plain);
        panel_.SetShown(firstWeight, !plain && first->currentIndex() == 1);
        panel_.SetShown(last, !plain);
        panel_.SetShown(lastWeight, !plain && last->currentIndex() == 1);
        const QStringList taken = plain ? QStringList() : checkedRails();
        for (int i = 0; i < sections->count(); ++i) { // A rail cannot be a section as well.
            auto* item = sections->item(i);
            const bool isRail = taken.contains(item->data(Qt::UserRole).toString());
            item->setFlags(isRail ? item->flags() & ~Qt::ItemIsEnabled : item->flags() | Qt::ItemIsEnabled);
            if (isRail) {
                item->setCheckState(Qt::Unchecked);
            }
        }
    });
    OnRead([=](FeatureNode& f) {
        const QStringList taken = isPlain() ? QStringList() : checkedRails();
        for (const auto& id : taken) {
            f.referenceFeatureIds.push_back(id.toStdString());
        }
        f.parameters[param::kRails] = static_cast<double>(taken.size());
        if (taken.empty()) {
            Drop(f, {param::kRails});
        }
        if (isPlain() || first->currentIndex() == 0) {
            Drop(f, {param::kStartWeight});
        }
        if (isPlain() || last->currentIndex() == 0) {
            Drop(f, {param::kEndWeight});
        }
    });
    panel_.SetSection(ParameterDialog::Section::Behavior);
    loftPoints_ = std::make_shared<LoftPoints>(
        *this, sections, [center]() { return center->currentIndex() <= 0; },
        [result]() { return result->currentIndex() == result->count() - 1; });
    if (IsNew() && onlyOpen) {
        result->setCurrentIndex(result->count() - 1);
    }
}

void FeatureForm::Rib() {
    Profile(Shape::Open);
    TargetBody(Tr("Select the body to support"));
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 3.0);
    auto* grow = Choice(param::kGrow, "grow", Tr("Grows:"), {Tr("Within the sketch plane"), Tr("At a right angle to the sketch")}, 0);
    AsIcons(grow, {"rib-within", "rib-normal"});
    Check(param::kFlipped, "flipped", Tr("To the other side"));
    auto* draft = Angle(param::kTaperDeg, "taper", Tr("Draft angle:"), 0.0, 0.0, 45.0);
    OnChange([=, this]() { panel_.SetShown(draft, grow->currentIndex() == 1); });
    OnRead([=](FeatureNode& f) {
        if (grow->currentIndex() == 0) {
            Drop(f, {param::kTaperDeg});
        }
    });
}

void FeatureForm::Coil() {
    auto* sketch = Profile();
    Areas(sketch);
    AxisLine(sketch);
    using document::CoilMethod;
    auto* method = Choice(param::kMethod, "method", Tr("Method:"), {Tr("Pitch and turns"), Tr("Turns and height"), Tr("Pitch and height"), Tr("Spiral")}, 0);
    AsIcons(method, {"coil-pitch-turns", "coil-turns-height", "coil-pitch-height", "coil-spiral"});
    auto* pitch = Length(param::kPitch, "pitch", Tr("Pitch:"), 5.0);
    auto* turns = Number(param::kTurns, "turns", Tr("Turns:"), Unit::Ratio, 5.0, 0.01, 1000.0);
    auto* height = Positive(param::kHeight, "height", Tr("Height:"), 25.0);
    auto* taper = Angle(param::kTaperDeg, "taper", Tr("Taper:"), 0.0, -80.0, 80.0);
    Check(param::kLeftHanded, "leftHanded", Tr("Left-handed"));
    struct End {
        QCheckBox* flat;
        ValueBox* fade;
        ValueBox* level;
        const char* fadeName;
        const char* levelName;
    };
    const auto end = [this](const char* name, const QString& label, const char* fadeName, const char* levelName) {
        const QString object = QString::fromLatin1(name);
        auto* flat = panel_.AddCheck(object, label, Value(fadeName, 0.0) + Value(levelName, 0.0) > 0.0);
        const bool stored = flat->isChecked();
        return End{flat, Angle(fadeName, qPrintable(object + QStringLiteral("Fade")), Tr("Transition angle:"), stored ? 0.0 : 90.0, 0.0, 3600.0),
                   Angle(levelName, qPrintable(object + QStringLiteral("Flat")), Tr("Flat angle:"), stored ? 0.0 : 90.0, 0.0, 3600.0), fadeName, levelName};
    };
    const std::array<End, 2> ends{end("flatStart", Tr("Flat at the start"), param::kStartFade, param::kStartFlat),
                                  end("flatEnd", Tr("Flat at the end"), param::kEndFade, param::kEndFlat)};
    OnChange([=, this]() {
        const auto now = static_cast<CoilMethod>(method->currentIndex());
        panel_.SetShown(pitch, now != CoilMethod::TurnsHeight);
        panel_.SetShown(turns, now != CoilMethod::PitchHeight);
        panel_.SetShown(height, now == CoilMethod::TurnsHeight || now == CoilMethod::PitchHeight);
        panel_.SetShown(taper, now != CoilMethod::Spiral);
        for (const auto& each : ends) {
            panel_.SetShown(each.flat, now != CoilMethod::Spiral);
            panel_.SetShown(each.fade, now != CoilMethod::Spiral && each.flat->isChecked());
            panel_.SetShown(each.level, now != CoilMethod::Spiral && each.flat->isChecked());
        }
    });
    OnRead([=](FeatureNode& f) {
        const auto now = static_cast<CoilMethod>(method->currentIndex());
        if (now == CoilMethod::PitchTurns || now == CoilMethod::Spiral) {
            Drop(f, {param::kHeight});
        }
        if (now == CoilMethod::Spiral) {
            Drop(f, {param::kTaperDeg});
        }
        for (const auto& each : ends) {
            if (now == CoilMethod::Spiral || !each.flat->isChecked()) {
                Drop(f, {each.fadeName, each.levelName});
            }
        }
    });
    ResultInputs(sketch);
}

void FeatureForm::Emboss() {
    Areas(Profile());
    TargetFace(Tr("Select a flat or round face"));
    AsIcons(Choice(param::kEngrave, "engrave", Tr("Effect:"), {Tr("Raise from the face"), Tr("Engrave into the face")}, 0),
            {"emboss-raise", "emboss-engrave"});
    Positive(param::kDepth, "depth", Tr("Depth:"), 1.0);
    Angle(param::kTaperDeg, "taper", Tr("Taper (flat faces only):"), 0.0, -80.0, 80.0);
}

void FeatureForm::Chamfer() {
    auto* edges = RoundedEdges();
    auto* mode = panel_.AddChoice(QStringLiteral("mode"), Tr("Size:"),
                                  {Tr("Equal distances"), Tr("Two distances"), Tr("Distance and angle")});
    mode->setCurrentIndex(Value(param::kAngleDeg, 0.0) > 0.0 ? 2 : Value(param::kDistance2, 0.0) > 0.0 ? 1 : 0);
    AsIcons(mode, {"chamfer-equal", "chamfer-two-distances", "chamfer-angle"});
    ArrowAtEdge("distance", Positive(param::kDistance, "distance", Tr("Distance:"), 2.0), edges);
    auto* second = Positive(param::kDistance2, "distance2", Tr("2nd distance:"), 4.0);
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Angle:"), 30.0, 0.1, 89.9);
    auto* flipped = Check(param::kFlipped, "flipped", Tr("Swap the two sides"));
    auto* part = panel_.AddCheck(QStringLiteral("partial"), Tr("Only a part of one straight edge"), Value(param::kPartLength, 0.0) > 0.0);
    auto* partStart = Length(param::kPartStart, "partStart", Tr("Begins at:"), 0.0, 0.0);
    auto* partLength = Positive(param::kPartLength, "partLength", Tr("Length of the chamfer:"), 10.0);
    auto* fromEnd = Check(param::kPartFromEnd, "partFromEnd", Tr("Measure from the other end"));
    AddArrow("partLength", partLength, [=, this]() -> std::optional<viewport::Handle> {
        const auto lines = EdgesIn(edges);
        if (!part->isChecked() || lines.size() != 1 || lines.front().length <= 0.0) {
            return std::nullopt;
        }
        const auto& line = lines.front();
        const auto& from = fromEnd->isChecked() ? line.end : line.start;
        const auto& to = fromEnd->isChecked() ? line.start : line.end;
        viewport::Handle handle;
        handle.direction = {(to.x - from.x) / line.length, (to.y - from.y) / line.length, (to.z - from.z) / line.length};
        const double at = partStart->value();
        handle.origin = {from.x + handle.direction.x * at, from.y + handle.direction.y * at, from.z + handle.direction.z * at};
        handle.value = partLength->value();
        return handle;
    });
    OnChange([=, this]() {
        panel_.SetShown(second, mode->currentIndex() == 1);
        panel_.SetShown(angle, mode->currentIndex() == 2);
        panel_.SetShown(flipped, mode->currentIndex() > 0);
        panel_.SetShown(partStart, part->isChecked());
        panel_.SetShown(partLength, part->isChecked());
        panel_.SetShown(fromEnd, part->isChecked());
    });
    OnRead([mode, part](FeatureNode& f) {
        if (!part->isChecked()) {
            Drop(f, {param::kPartStart, param::kPartLength, param::kPartFromEnd});
        }
        const auto drop = [&f](const char* name) {
            f.parameters.erase(name);
            f.formulas.erase(name);
        };
        if (mode->currentIndex() != 1) {
            drop(param::kDistance2);
        }
        if (mode->currentIndex() != 2) {
            drop(param::kAngleDeg);
        }
        if (mode->currentIndex() == 0) {
            drop(param::kFlipped);
        }
    });
}

void FeatureForm::Draft() {
    auto* faces = TargetFaces(Tr("Faces:"), Tr("Select the side faces to lean"));
    if (!start_.targetFaceId.empty()) { // Older files name a single face.
        Fill(faces, Kind::Face, start_.targetBodyId, {start_.targetFaceId});
    }
    auto* kind = Choice(param::kKind, "kind", Tr("Type:"),
                        {Tr("From the base of the body"), Tr("From a plane"), Tr("Both sides of a parting plane")}, 0);
    AsIcons(kind, {"draft-from-base", "draft-from-plane", "draft-both-sides"});
    UseRule(Angle(param::kAngleDeg, "angle", Tr("Draft angle:"), 3.0, 0.01, 80.0), document::kPlasticDraft);
    auto* other = panel_.AddCheck(QStringLiteral("twoAngles"), Tr("Another angle behind the plane"),
                                  Value(param::kAngle2Deg, 0.0) > 0.0 &&
                                      Value(param::kAngle2Deg, 0.0) != Value(param::kAngleDeg, 0.0));
    auto* second = Angle(param::kAngle2Deg, "angle2", Tr("Angle behind it:"), 3.0, 0.01, 80.0);
    auto* axis = AxisInputs("axis", Tr("Pull direction:"), false);
    auto* plane = PlaneInputs(Tr("Plane:"), 2);
    auto* face = panel_.findChild<QWidget*>(QStringLiteral("planeFace"));
    auto* offset = Length(param::kOffset, "offset", Tr("Offset of the plane:"), 0.0);
    auto* flipped = Check(param::kFlipped, "flipped", Tr("Pull to the other side"));
    OnChange([=, this]() {
        const auto now = static_cast<document::DraftKind>(kind->currentIndex());
        const bool onPlane = now != document::DraftKind::FromBase;
        panel_.SetShown(axis, !onPlane);
        panel_.SetShown(plane, onPlane);
        if (!onPlane) {
            panel_.SetShown(face, false);
        }
        panel_.SetShown(offset, onPlane);
        panel_.SetShown(flipped, onPlane);
        panel_.SetShown(other, now == document::DraftKind::BothSides);
        panel_.SetShown(second, now == document::DraftKind::BothSides && other->isChecked());
    });
    OnRead([=](FeatureNode& f) {
        f.targetFaceId.clear();
        const auto now = static_cast<document::DraftKind>(kind->currentIndex());
        if (now == document::DraftKind::FromBase) {
            Drop(f, {param::kKind, param::kPlane, param::kOffset, param::kFlipped});
            f.referenceFeatureId.clear();
        } else {
            Drop(f, {param::kAxis});
        }
        if (now != document::DraftKind::BothSides || !other->isChecked()) {
            Drop(f, {param::kAngle2Deg});
        }
    });
}

void FeatureForm::Align() {
    TargetFace(Tr("Select a flat or round face of the body that moves"));
    auto* fixed = ToolFace("fixedFace", Tr("To:"), Tr("Select the face to put it on, on another body"));
    ArrowOnFace("offset", Length(param::kOffset, "offset", Tr("Gap:"), 0.0), fixed);
    Angle(param::kAngleDeg, "angle", Tr("Turn:"), 0.0);
    Check(param::kFlipped, "flipped", Tr("Turn it over"));
}

void FeatureForm::Shell() {
    // The faces with a wall of their own are at the end of the same list.
    const auto others = std::min(start_.targetFaceIds.size(), static_cast<std::size_t>(std::max(0, Whole(param::kOtherWalls, 0))));
    const std::vector<std::string> ownWalls(start_.targetFaceIds.end() - static_cast<std::ptrdiff_t>(others), start_.targetFaceIds.end());
    start_.targetFaceIds.resize(start_.targetFaceIds.size() - others);
    const auto* faces = TargetFaces(Tr("Open faces:"), Tr("Select one or more faces to leave open"));
    // The document counts a wall that goes inwards as negative.
    const double stored = Value(param::kThickness, -2.0);
    auto* thickness = panel_.AddLength(QStringLiteral("thickness"), Tr("Wall thickness:"), std::abs(stored), 0.001, kReach);
    auto* side = panel_.AddChoice(QStringLiteral("side"), Tr("Walls:"), {Tr("Inside the shape"), Tr("Outside the shape"), Tr("To both sides")});
    side->setCurrentIndex(Value(param::kThickness2, 0.0) > 0.0 ? 2 : stored < 0.0 ? 0 : 1);
    AsIcons(side, {"shell-inside", "shell-outside", "shell-both"});
    auto* outside = Positive(param::kThickness2, "thickness2", Tr("Thickness outside:"), 2.0);
    auto* unequal = panel_.AddCheck(QStringLiteral("unequal"), Tr("Another thickness for some faces"), !ownWalls.empty());
    auto* own = Pick("otherFaces", Tr("Their faces:"), Tr("Select the faces"), {Kind::Face}, true, true);
    Fill(own, Kind::Face, start_.targetBodyId, ownWalls);
    auto* otherThickness = Positive(param::kOtherThickness, "otherThickness", Tr("Their thickness:"), 4.0);
    OnChange([=, this]() {
        const bool both = side->currentIndex() == 2;
        const bool differ = !both && unequal->isChecked();
        panel_.SetShown(outside, both);
        panel_.SetShown(unequal, !both);
        panel_.SetShown(own->button, differ);
        panel_.SetShown(otherThickness, differ);
    });
    AddArrow("thickness", thickness, [=, this]() -> std::optional<viewport::Handle> {
        const auto info = InfoOf(faces);
        if (!info) {
            return std::nullopt;
        }
        viewport::Handle handle;
        const double turn = side->currentIndex() != 1 ? -1.0 : 1.0;
        handle.origin = info->centroid;
        handle.direction = {info->normal.x, info->normal.y, info->normal.z};
        handle.value = turn * thickness->value();
        return handle;
    }, [=](double value) {
        if (side->currentIndex() != 2) {
            side->setCurrentIndex(value < 0.0 ? 0 : 1);
        }
        thickness->setValue(std::abs(value));
    });
    if (const auto it = start_.formulas.find(param::kThickness); it != start_.formulas.end()) {
        QString formula = QString::fromStdString(it->second);
        if (stored < 0.0) {
            formula = formula.startsWith(QStringLiteral("-(")) && formula.endsWith(QLatin1Char(')'))
                          ? formula.sliced(2).chopped(1)
                          : QStringLiteral("-(%1)").arg(formula);
        }
        thickness->SetFormula(formula);
    }
    UseRule(thickness, document::kPlasticWall);
    OnRead([=](FeatureNode& f) {
        const bool inside = side->currentIndex() != 1;
        if (side->currentIndex() != 2) {
            Drop(f, {param::kThickness2});
        }
        const auto ids = own->shown ? own->Ids(Kind::Face) : std::vector<std::string>();
        f.targetFaceIds.insert(f.targetFaceIds.end(), ids.begin(), ids.end());
        f.parameters[param::kOtherWalls] = static_cast<double>(ids.size());
        if (ids.empty()) {
            Drop(f, {param::kOtherWalls, param::kOtherThickness});
        }
        f.parameters[param::kThickness] = inside ? -thickness->value() : thickness->value();
        const QString formula = thickness->Formula();
        if (formula.isEmpty()) {
            f.formulas.erase(param::kThickness);
        } else {
            f.formulas[param::kThickness] = (inside ? QStringLiteral("-(%1)").arg(formula) : formula).toStdString();
        }
    });
}

void FeatureForm::Combine() {
    auto* body = TargetBody(Tr("Select the body to keep"));
    auto* tools = panel_.AddPickField(QStringLiteral("toolBodies"), Tr("Other bodies:"),
                                      {nullptr, Tr("Select one or more bodies"), {Kind::Body}, true, true, false, true, {}});
    Fill(tools, Kind::Body, {}, start_.toolBodyIds);
    if (IsNew() && workspace_.session_.ListBodies().size() == 2 && !body->items.empty()) {
        for (const auto& other : workspace_.session_.ListBodies()) {
            if (other.id != body->BodyId()) {
                Fill(tools, Kind::Body, {}, {other.id});
            }
        }
    }
    auto* operation = panel_.AddChoice(QStringLiteral("operation"), Tr("Operation:"),
                                       {Tr("Join"), Tr("Cut the others away"), Tr("Keep the overlap")});
    operation->setCurrentIndex(start_.booleanOp == kernel::BooleanOp::Fuse  ? 0
                               : start_.booleanOp == kernel::BooleanOp::Cut ? 1
                                                                            : 2);
    AsIcons(operation, {"union", "subtract", "intersect"});
    OnRead([tools, operation](FeatureNode& f) {
        f.toolBodyIds = tools->Ids(Kind::Body);
        f.booleanOp = operation->currentIndex() == 0   ? kernel::BooleanOp::Fuse
                      : operation->currentIndex() == 1 ? kernel::BooleanOp::Cut
                                                       : kernel::BooleanOp::Common;
    });
    Check(param::kKeepTools, "keepTools", Tr("Keep the other bodies"));
}

void FeatureForm::Split() {
    TargetBody(Tr("Select the body to split"));
    auto* plane = PlaneInputs(Tr("Split at:"), 2, true);
    auto* offset = Length(param::kOffset, "offset", Tr("Offset:"), 0.0);
    AsIcons(Choice(param::kKeep, "keep", Tr("Keep:"), {Tr("Both sides"), Tr("The front side"), Tr("The back side")}, 0),
            {"keep-both", "keep-front", "keep-back"});
    OnChange([=, this]() {
        const auto reference = workspace_.session_.GetFeature(plane->currentData().toString().toStdString());
        panel_.SetShown(offset, !reference || reference->type != FeatureType::Sketch);
    });
}

void FeatureForm::SplitFaces() {
    TargetFaces(Tr("Faces:"), Tr("Select the faces to split"));
    auto* plane = PlaneInputs(Tr("Split at:"), 2, true);
    auto* offset = Length(param::kOffset, "offset", Tr("Offset:"), 0.0);
    OnChange([=, this]() {
        const auto reference = workspace_.session_.GetFeature(plane->currentData().toString().toStdString());
        panel_.SetShown(offset, !reference || reference->type != FeatureType::Sketch);
    });
}

// --- Types without inputs of their own ---

namespace {

/// How to show one numeric parameter of a feature for editing.
struct ParameterView {
    enum class Unit { Length, Angle, Radians, Ratio, Count, Choice, Hidden };
    QString label;
    Unit unit = Unit::Length;
    QStringList choices;
};

ParameterView ViewOf(FeatureType type, const std::string& name) {
    const auto tr = [](const char* text) { return DesktopWorkspace::tr(text); };
    using Unit = ParameterView::Unit;
    namespace param = document::param;
    if (name == param::kKind) {
        switch (type) {
        case FeatureType::Hole:
            return {tr("Type:"), Unit::Choice,
                    {tr("Simple"), tr("Counterbore"), tr("Countersink"), tr("Clearance for a metric screw")}};
        case FeatureType::Fastener:
            return {tr("Fastener:"), Unit::Choice,
                    {tr("Hex Bolt"), tr("Socket Head Cap Screw"), tr("Hex Nut"), tr("Flat Washer")}};
        case FeatureType::Mate: return {tr("Type:"), Unit::Choice, {tr("Mate"), tr("Flush"), tr("Angle")}};
        case FeatureType::Joint:
            return {tr("Type:"), Unit::Choice, {tr("Rigid"), tr("Rotational"), tr("Slider"), tr("Cylindrical")}};
        default: return {{}, Unit::Hidden, {}};
        }
    }
    const std::map<std::string, ParameterView> known{
        {param::kThroughAll, {tr("Extent:"), Unit::Choice, {tr("To a depth"), tr("Through all")}}},
        {param::kSide,
         {tr("Direction:"), Unit::Choice,
          {tr("Out of the sketch plane"), tr("Into the sketch plane"), tr("Both ways")}}},
        {param::kStandard, {tr("Standard:"), Unit::Choice, {tr("ISO"), tr("ANSI")}}},
        {param::kPlane, {tr("Plane:"), Unit::Choice, {tr("YZ Plane"), tr("XZ Plane"), tr("XY Plane")}}},
        {param::kAxis, {tr("Axis:"), Unit::Choice, {tr("X Axis"), tr("Y Axis"), tr("Z Axis")}}},
        {param::kAxisLine, {{}, Unit::Hidden, {}}}, // Chosen from the lines of the sketch
        {param::kAngleRadians, {tr("Angle:"), Unit::Radians, {}}},
        {param::kAngleDeg, {tr("Angle:"), Unit::Angle, {}}},
        {param::kHeadAngleDeg, {tr("Head angle:"), Unit::Angle, {}}},
        {param::kKFactor, {tr("K-Factor:"), Unit::Ratio, {}}},
        {param::kCount, {tr("Count:"), Unit::Count, {}}},
        {param::kCountX, {tr("Count X:"), Unit::Count, {}}},
        {param::kCountY, {tr("Count Y:"), Unit::Count, {}}},
        {param::kDx, {tr("X:"), Unit::Length, {}}},
        {param::kDy, {tr("Y:"), Unit::Length, {}}},
        {param::kDz, {tr("Z:"), Unit::Length, {}}},
        {param::kWidth, {tr("Width:"), Unit::Length, {}}},
        {param::kHeight, {tr("Height:"), Unit::Length, {}}},
        {param::kDistance, {tr("Distance:"), Unit::Length, {}}},
        {param::kRadius, {tr("Radius:"), Unit::Length, {}}},
        {param::kRadiusBottom, {tr("Bottom radius:"), Unit::Length, {}}},
        {param::kRadiusTop, {tr("Top radius:"), Unit::Length, {}}},
        {param::kMajorRadius, {tr("Major radius:"), Unit::Length, {}}},
        {param::kMinorRadius, {tr("Minor radius:"), Unit::Length, {}}},
        {param::kOffset, {tr("Offset:"), Unit::Length, {}}},
        {param::kThickness, {tr("Thickness:"), Unit::Length, {}}},
        {param::kDepth, {tr("Depth:"), Unit::Length, {}}},
        {param::kLength, {tr("Length:"), Unit::Length, {}}},
        {param::kRise, {tr("Rise:"), Unit::Length, {}}},
        {param::kPitch, {tr("Pitch:"), Unit::Length, {}}},
        {param::kDiameter, {tr("Diameter:"), Unit::Length, {}}},
        {param::kHeadDiameter, {tr("Head diameter:"), Unit::Length, {}}},
        {param::kHeadDepth, {tr("Head depth:"), Unit::Length, {}}},
        {param::kOffsetU, {tr("Offset, 1st direction:"), Unit::Length, {}}},
        {param::kOffsetV, {tr("Offset, 2nd direction:"), Unit::Length, {}}},
        {param::kSpacingX, {tr("Spacing X:"), Unit::Length, {}}},
        {param::kSpacingY, {tr("Spacing Y:"), Unit::Length, {}}},
        {param::kBendRadius, {tr("Bend radius:"), Unit::Length, {}}},
        {param::kGap, {tr("Gap:"), Unit::Length, {}}},
    };
    const auto it = known.find(name);
    return it == known.end() ? ParameterView{QString::fromStdString(name) + QLatin1Char(':'), Unit::Ratio, {}}
                             : it->second;
}

} // namespace

bool FeatureForm::Values() {
    using View = ParameterView::Unit;
    bool any = false;
    for (const auto allowed : document::AllowedParameters(start_.type)) {
        const auto it = start_.parameters.find(std::string(allowed));
        if (it == start_.parameters.end()) {
            continue;
        }
        const char* name = allowed.data(); // A literal from feature_params.hpp
        const ParameterView view = ViewOf(start_.type, it->first);
        if (view.unit == View::Hidden) {
            continue;
        }
        any = true;
        switch (view.unit) {
        case View::Choice: Choice(name, name, view.label, view.choices, 0); break;
        case View::Count: Count(name, name, view.label, 1); break;
        case View::Ratio: Number(name, name, view.label, Unit::Ratio, 0.0, -kReach, kReach); break;
        case View::Angle: Angle(name, name, view.label, 0.0); break;
        case View::Radians: {
            constexpr double kDegrees = 180.0 / std::numbers::pi;
            const auto* angle = panel_.AddAngle(QString::fromLatin1(name), view.label, it->second * kDegrees, -360.0, 360.0);
            OnRead([name, angle, shown = angle->value()](FeatureNode& f) {
                if (angle->value() != shown) {
                    f.parameters[name] = angle->value() / kDegrees;
                }
            });
            break;
        }
        case View::Length:
        case View::Hidden: Length(name, name, view.label, 0.0); break;
        }
    }
    using document::FeatureType;
    const auto type = start_.type;
    if (type == FeatureType::Box || type == FeatureType::Cylinder || type == FeatureType::Sphere || type == FeatureType::Cone ||
        type == FeatureType::Torus) {
        const QString place = type == FeatureType::Box ? Tr("Corner at %1:") : Tr("Center at %1:");
        const auto* x = panel_.AddLength(QStringLiteral("x"), place.arg(QLatin1Char('X')), start_.origin.x, -kReach, kReach);
        const auto* y = panel_.AddLength(QStringLiteral("y"), place.arg(QLatin1Char('Y')), start_.origin.y, -kReach, kReach);
        const auto* z = panel_.AddLength(QStringLiteral("z"), place.arg(QLatin1Char('Z')), start_.origin.z, -kReach, kReach);
        OnRead([x, y, z](FeatureNode& f) { f.origin = {x->value(), y->value(), z->value()}; });
        any = true;
    }
    return any;
}

} // namespace spark3d::ui::desktop
