// The inputs of each type of feature. See feature_form.hpp.
#include "feature_form.hpp"

#include "feature_form_loft.hpp"
#include "feature_inputs.hpp"
#include "spark3d/document/plastic_rule.hpp"
#include "spark3d/document/route_lines.hpp"
#include "spark3d/generators/library.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;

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

/// The questions of an Extrude
class ExtrudeForm final : public QObject {
public:
    explicit ExtrudeForm(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    void AskSizes();
    bool IsSurface();
    void OnWall(bool on);
    void ReadExtrude(FeatureNode& f);
    void OnInput();

    FeatureForm& form_;
    PickField* endFace_ = nullptr;
    QComboBox* side_ = nullptr;
    QComboBox* extent_ = nullptr;
    ValueBox* distance_ = nullptr;
    ValueBox* second_ = nullptr;
    ValueBox* taper_ = nullptr;
    QComboBox* start_ = nullptr;
    ValueBox* offset_ = nullptr;
    PickField* startFace_ = nullptr;
    QCheckBox* wall_ = nullptr;
    ValueBox* thickness_ = nullptr;
    QComboBox* wallSide_ = nullptr;
    QComboBox* result_ = nullptr;
};

void ExtrudeForm::Run() {
    AskSizes();
    // A wall is a solid. With one of the two, the other goes.
    QObject::connect(wall_, &QCheckBox::toggled, result_, [this](bool on) { OnWall(on); });
    QObject::connect(result_, &QComboBox::currentIndexChanged, wall_, [this]() {
        if (IsSurface()) {
            wall_->setChecked(false);
        }
    });
    form_.OnRead([this](FeatureNode& f) { ReadExtrude(f); });
    form_.OnChange([this] { OnInput(); });
}

void ExtrudeForm::AskSizes() {
    auto* sketch = form_.Profile(FeatureForm::Shape::Outline);
    const auto* areas = form_.Areas(sketch);
    endFace_ = form_.ToolFace("endFace", form_.Tr("To:"), form_.Tr("Select the face to end at"));
    side_ = form_.Choice(param::kSide, "side", form_.Tr("Direction:"),
                         {form_.Tr("Default: out of the sketch plane"), form_.Tr("Flipped: into the sketch plane"),
                          form_.Tr("Symmetric: half of the distance each way"), form_.Tr("Asymmetric: a distance for each way")},
                         0);
    extent_ = form_.Choice(
        param::kExtent, "extent", form_.Tr("Extents:"),
        {form_.Tr("Distance"), form_.Tr("Through All"), form_.Tr("To Next: up to the next face"), form_.Tr("To: up to a face")},
        0);
    distance_ = form_.Positive(param::kDistance, "distance", form_.Tr("Distance A:"), 10.0);
    second_ = form_.Positive(param::kDistance2, "distance2", form_.Tr("Distance B:"), 10.0);
    taper_ = form_.Angle(param::kTaperDeg, "taper", form_.Tr("Taper:"), 0.0, -80.0, 80.0);
    taper_->setToolTip(form_.Tr("Positive makes the shape narrower towards its end"));
    start_ = form_.Choice(param::kStart, "start", form_.Tr("Start:"),
                          {form_.Tr("Sketch: at the sketch plane"), form_.Tr("Offset: at a distance from the sketch"),
                           form_.Tr("Face: at a face that is parallel to the sketch")},
                          0);
    offset_ = form_.Length(param::kOffset, "startOffset", form_.Tr("Start offset:"), 5.0);
    startFace_ = form_.Pick("startFace", form_.Tr("Start at:"), form_.Tr("Select the face to start at"), {FeatureForm::Kind::Face});
    if (!form_.start_.targetFaceIds.empty()) {
        form_.Fill(startFace_, FeatureForm::Kind::Face, document::BodyOfItem(form_.start_.targetFaceIds.front()),
                   {form_.start_.targetFaceIds.front()});
    }
    wall_ = form_.panel_.AddCheck(QStringLiteral("thinWall"), form_.Tr("Thin wall along the lines"), form_.Value(param::kThickness, 0.0) > 0.0);
    thickness_ = form_.Positive(param::kThickness, "thickness", form_.Tr("Wall thickness:"), 2.0);
    wallSide_ = form_.Choice(param::kWallSide, "wallSide", form_.Tr("Wall:"),
                             {form_.Tr("Outside, or left of an open line"), form_.Tr("Inside, or right of an open line"),
                              form_.Tr("Half on each side")},
                             0);
    result_ = form_.ResultInputs(sketch, side_, true);
    form_.AsIcons(side_, {"direction-default", "direction-flipped", "direction-symmetric", "direction-asymmetric"});
    form_.AsIcons(extent_, {"extent-distance", "extent-through-all", "extent-to-next", "extent-to-face"});
    form_.AsIcons(start_, {"start-sketch", "start-offset", "start-face"});
    form_.AsIcons(wallSide_, {"wall-outside", "wall-inside", "wall-middle"});
    const auto plane = [this, sketch]() {
        const auto f = form_.workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        return f ? f->plane : kernel::Plane3{};
    };
    form_.ExtrudeArrows(sketch, areas, side_, result_, distance_, second_, [=, this]() {
        if (start_->currentIndex() == static_cast<int>(document::ExtrudeStart::Offset)) {
            return offset_->value();
        }
        const auto face = start_->currentIndex() == static_cast<int>(document::ExtrudeStart::Face) ? form_.InfoOf(startFace_) : std::nullopt;
        const auto from = plane();
        return face ? (face->centroid.x - from.origin.x) * from.normal.x + (face->centroid.y - from.origin.y) * from.normal.y +
                          (face->centroid.z - from.origin.z) * from.normal.z
                    : 0.0;
    });
    form_.AddArrow("startOffset", offset_, [=, this]() -> std::optional<viewport::Handle> {
        const auto from = form_.MiddleOfAreas(sketch, areas);
        if (!from) {
            return std::nullopt;
        }
        viewport::Handle handle;
        handle.origin = *from;
        handle.direction = plane().normal;
        handle.value = offset_->value();
        return handle;
    });
}

bool ExtrudeForm::IsSurface() {
    return result_->currentIndex() == result_->count() - 1;
}

void ExtrudeForm::OnWall(bool on) {
    if (on && IsSurface()) {
        result_->setCurrentIndex(0);
    }
}

void ExtrudeForm::ReadExtrude(FeatureNode& f) {
    if (IsSurface()) { // It goes straight to a distance.
        f.toolBodyId.clear();
        f.toolFaceId.clear();
        Drop(f, {param::kExtent, param::kTaperDeg});
    }
    if (wall_->isChecked()) {
        Drop(f, {param::kTaperDeg});
    } else {
        Drop(f, {param::kThickness, param::kWallSide});
    }
    const auto from = static_cast<document::ExtrudeStart>(start_->currentIndex());
    f.targetFaceIds = from == document::ExtrudeStart::Face ? startFace_->Ids(FeatureForm::Kind::Face) : std::vector<std::string>{};
    if (from == document::ExtrudeStart::Sketch) {
        Drop(f, {param::kStart});
    }
    if (from != document::ExtrudeStart::Offset) {
        Drop(f, {param::kOffset});
    }
}

void ExtrudeForm::OnInput() {
    const bool surface = IsSurface();
    form_.panel_.SetShown(extent_, !surface);
    form_.panel_.SetShown(taper_, !surface && !wall_->isChecked());
    form_.panel_.SetShown(thickness_, wall_->isChecked());
    form_.panel_.SetShown(wallSide_, wall_->isChecked());
    form_.panel_.SetShown(offset_, start_->currentIndex() == static_cast<int>(document::ExtrudeStart::Offset));
    form_.panel_.SetShown(startFace_->button, start_->currentIndex() == static_cast<int>(document::ExtrudeStart::Face));
    const bool toDistance = surface || extent_->currentIndex() == static_cast<int>(document::ExtrudeExtent::Distance);
    form_.panel_.SetShown(endFace_->button, !surface && extent_->currentIndex() == static_cast<int>(document::ExtrudeExtent::ToFace));
    form_.panel_.SetShown(distance_, toDistance);
    const bool oneWay = !surface && extent_->currentIndex() == static_cast<int>(document::ExtrudeExtent::ToFace);
    form_.panel_.SetEntryShown(side_, 2, !oneWay); // To a face goes one way only.
    form_.panel_.SetEntryShown(side_, 3, !oneWay);
    form_.panel_.SetShown(second_, toDistance && side_->currentIndex() == static_cast<int>(document::ExtrudeSide::TwoDistances));
}

void FeatureForm::Extrude() {
    (new ExtrudeForm(*this))->Run();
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

} // namespace spark3d::ui::desktop
