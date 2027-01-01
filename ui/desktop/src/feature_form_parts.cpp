// The inputs of the part commands Slot, Grill, Rule Fillet, Sculpt, Copy Object, Bend Part, Unwrap, Mark,
// Finish and Decal. See feature_form.hpp.
#include "feature_form.hpp"
#include "document_address.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/document/glue_joints.hpp"
#include "picture_file.hpp"
#include "spark3d/document/decals.hpp"
#include "spark3d/document/finishes.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QLabel>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QFileInfo>
#include <QIcon>
#include <QImage>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::BendMethod;
using document::FeatureNode;
using document::FeatureType;
using document::FilletRule;
using document::FinishKind;
using document::SlotKind;
using kernel::Vec3;

namespace {

/// Leaves out inputs that the panel does not show, so that they have no hidden effect.
void Without(FeatureNode& f, std::initializer_list<const char*> names) {
    for (const char* name : names) {
        f.parameters.erase(name);
        f.formulas.erase(name);
    }
}

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

bool Holds(const std::vector<std::string>& ids, const std::string& id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

/// The checked entries of a list of features.
std::vector<std::string> CheckedIn(const QListWidget* list) {
    std::vector<std::string> ids;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked) {
            ids.push_back(list->item(i)->data(Qt::UserRole).toString().toStdString());
        }
    }
    return ids;
}

void AddFeature(QListWidget* list, const FeatureNode& f, bool checked) {
    auto* item = new QListWidgetItem(QString::fromStdString(f.name.empty() ? f.id : f.name));
    item->setData(Qt::UserRole, QString::fromStdString(f.id));
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    list->addItem(item);
}

/// Makes a list only as high as its entries need.
void FitHeight(QListWidget* list) {
    list->setFixedHeight(std::clamp(list->count(), 2, 5) * (list->fontMetrics().height() + 6));
}

} // namespace

// --- Slot ---

void FeatureForm::Slot() {
    const bool hadFace = offered_.kind == Kind::Face;
    auto* place = panel_.AddChoice(QStringLiteral("place"), Tr("Place:"), {Tr("On a face")});
    auto* face = TargetFace(Tr("Click where the slot goes on a flat face"));
    QComboBox* sketch = nullptr;
    PickField* body = nullptr;
    QCheckBox* flipped = nullptr;
    if (workspace_.HasSketch()) {
        place->addItem(Tr("Along the lines of a sketch"));
        sketch = SketchChoice("sketch", Tr("Sketch:"), Shape::Open, start_.referenceFeatureId);
        body = TargetBody(Tr("Select a body"));
        flipped = Check(param::kFlipped, "flipped", Tr("Cut the other way"));
        const auto chosen = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        const bool hasLines = chosen && !workspace_.IsSketchUsed(chosen->id) && IsOpenSketch(sketch);
        place->setCurrentIndex(IsNew() ? (!hadFace && hasLines ? 1 : 0) : (start_.referenceFeatureId.empty() ? 0 : 1));
    }
    auto* kind = Choice(param::kKind, "kind", Tr("Slot:"), {Tr("Plain"), Tr("Wide at the top"), Tr("T-slot, wide at the bottom")}, 0);
    AsIcons(kind, {"slot-plain", "slot-stepped", "slot-t"});
    auto* length = Positive(param::kLength, "length", Tr("Length between centers:"), 20.0);
    auto* turn = Angle(param::kTurnDeg, "turn", Tr("Turned by:"), 0.0);
    auto* u = Length(param::kOffsetU, "offsetU", Tr("Offset along 1:"), 0.0);
    auto* v = Length(param::kOffsetV, "offsetV", Tr("Offset along 2:"), 0.0);
    Positive(param::kWidth, "width", Tr("Width:"), 6.0);
    auto* extent = Choice(param::kThroughAll, "extent", Tr("Termination:"), {Tr("Distance"), Tr("Through All")}, 0);
    AsIcons(extent, {"extent-distance", "extent-through-all"});
    auto* depth = Positive(param::kDepth, "depth", Tr("Depth:"), 5.0);
    auto* headWidth = Positive(param::kHeadDiameter, "headWidth", Tr("Width of the wide part:"), 12.0);
    auto* headDepth = Positive(param::kHeadDepth, "headDepth", Tr("Depth of the wide part:"), 2.0);
    const auto onFace = [place]() { return place->currentIndex() == 0; };
    OnRead([=](FeatureNode& f) {
        f.referenceFeatureId = onFace() ? std::string() : sketch->currentData().toString().toStdString();
        if (onFace()) {
            Without(f, {param::kFlipped});
        } else {
            Without(f, {param::kLength, param::kTurnDeg, param::kOffsetU, param::kOffsetV});
        }
        if (static_cast<SlotKind>(kind->currentIndex()) == SlotKind::Plain) {
            Without(f, {param::kHeadDiameter, param::kHeadDepth});
        }
    });
    const auto planeOf = [this, face]() -> std::optional<kernel::Plane3> {
        const auto plane = face->items.empty() || !face->shown ? kernel::Result<kernel::Plane3>::Failure("") : PlacePlane(face);
        return plane ? std::optional(plane.value) : std::nullopt;
    };
    auto known = std::make_shared<std::string>(face->FirstId());
    OnChange([=, this]() {
        for (QWidget* input : std::initializer_list<QWidget*>{face->button, length, turn, u, v}) {
            panel_.SetShown(input, onFace());
        }
        if (sketch) {
            for (QWidget* input : std::initializer_list<QWidget*>{sketch, body->button, flipped}) {
                panel_.SetShown(input, !onFace());
            }
        }
        const bool wide = static_cast<SlotKind>(kind->currentIndex()) != SlotKind::Plain;
        panel_.SetShown(headWidth, wide);
        panel_.SetShown(headDepth, wide);
        panel_.SetShown(depth, extent->currentIndex() == 0);
        // The slot goes to the point that was clicked.
        if (*known != face->FirstId()) {
            *known = face->FirstId();
            const auto plane = planeOf();
            const auto at = workspace_.viewport_ ? workspace_.viewport_->ClickedPoint() : std::nullopt;
            if (plane && at) {
                const Vec3 from{at->x - plane->origin.x, at->y - plane->origin.y, at->z - plane->origin.z};
                u->setValue(std::round(10.0 * Dot(from, plane->xDir)) / 10.0); // A click is not more exact than this.
                v->setValue(std::round(10.0 * Dot(from, Cross(plane->normal, plane->xDir))) / 10.0);
            }
        }
    });
    const auto arrow = [=](ValueBox* box, int along) {
        return [=]() -> std::optional<viewport::Handle> {
            const auto plane = planeOf();
            if (!plane || !box->isVisibleTo(box->window())) {
                return std::nullopt;
            }
            auto handle = OnPlane(*plane, along == 0 ? 0.0 : u->value(), along == 1 ? 0.0 : v->value(), along);
            handle.value = box->value();
            return handle;
        };
    };
    AddArrow("offsetU", u, arrow(u, 0));
    AddArrow("offsetV", v, arrow(v, 1));
    AddArrow("depth", depth, arrow(depth, -1));
}

// --- Grill ---

void FeatureForm::Grill() {
    panel_.FitWidth();
    auto* border = Profile(Shape::Closed);
    Areas(border);
    const auto features = workspace_.session_.ListFeatures();
    auto* body = TargetBody(Tr("Select the body with the wall"));
    if (const auto on = workspace_.session_.GetFeature(border->currentData().toString().toStdString());
        IsNew() && body->items.empty() && on && !on->targetBodyId.empty()) {
        Fill(body, Kind::Body, {}, {on->targetBodyId});
    }
    // The stored sketches lie one after the other, as many of each part as its number says.
    std::size_t next = 0;
    int unused = 0;
    const auto listOf = [&](const char* name, const QString& label, const char* count, bool closed) {
        panel_.SetSection(ParameterDialog::Section::Input);
        auto* list = panel_.AddList(QString::fromLatin1(name), label, false);
        panel_.SetSection(ParameterDialog::Section::Behavior);
        std::vector<std::string> stored;
        for (int i = 0; i < Whole(count, 0) && next < start_.referenceFeatureIds.size(); ++i) {
            stored.push_back(start_.referenceFeatureIds[next++]);
        }
        bool taken = false;
        int open = 0;
        for (const auto& f : features) {
            if (f.type != FeatureType::Sketch || !document::IsActive(f) || !f.sketch || document::ProfileOf(*f.sketch).empty()) {
                continue;
            }
            const bool isClosed = document::IsClosedProfile(*f.sketch);
            if (closed && !isClosed) {
                continue;
            }
            // The first open sketch that nothing uses makes the ribs, and the second one the spars.
            const bool fits = IsNew() && !closed && !taken && !isClosed && !workspace_.IsSketchUsed(f.id) && open++ == unused;
            taken = taken || fits;
            AddFeature(list, f, fits || Holds(stored, f.id));
        }
        unused += taken ? 1 : 0;
        FitHeight(list);
        return list;
    };
    auto* ribs = listOf("ribs", Tr("Ribs along:"), param::kRibSketches, false);
    auto* spars = listOf("spars", Tr("Spars along:"), param::kSparSketches, false);
    auto* islands = listOf("islands", Tr("Islands:"), param::kIslandSketches, true);
    islands->setToolTip(Tr("Closed sketches inside the border whose area stays filled"));
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Rib thickness:"), 2.0);
    auto* height = Length(param::kHeight, "height", Tr("Rib height (0 is the wall):"), 0.0, 0.0);
    auto* offset = Length(param::kOffset, "offset", Tr("Ribs below the face:"), 0.0, 0.0);
    auto* thickness2 = Positive(param::kThickness2, "sparThickness", Tr("Spar thickness:"), 2.0);
    auto* height2 = Length(param::kHeight2, "sparHeight", Tr("Spar height (0 is the wall):"), 0.0, 0.0);
    auto* offset2 = Length(param::kOffset2, "sparOffset", Tr("Spars below the face:"), 0.0, 0.0);
    Length(param::kFrameWidth, "frameWidth", Tr("Frame width (0 is none):"), 0.0, 0.0);
    Length(param::kFrameHeight, "frameHeight", Tr("Frame height:"), 0.0, 0.0);
    Check(param::kFlipped, "flipped", Tr("The wall is on the other side of the sketch"));
    OnChange([=, this]() {
        const bool hasRibs = !CheckedIn(ribs).empty();
        const bool hasSpars = !CheckedIn(spars).empty();
        for (QWidget* input : std::initializer_list<QWidget*>{thickness, height, offset}) {
            panel_.SetShown(input, hasRibs);
        }
        for (QWidget* input : std::initializer_list<QWidget*>{thickness2, height2, offset2}) {
            panel_.SetShown(input, hasSpars);
        }
    });
    OnRead([=](FeatureNode& f) {
        f.referenceFeatureIds.clear();
        const auto write = [&f](const QListWidget* list, const char* count) {
            const auto ids = CheckedIn(list);
            f.referenceFeatureIds.insert(f.referenceFeatureIds.end(), ids.begin(), ids.end());
            f.parameters[count] = static_cast<double>(ids.size());
        };
        write(ribs, param::kRibSketches);
        write(spars, param::kSparSketches);
        write(islands, param::kIslandSketches);
    });
}

// --- Rule Fillet ---

void FeatureForm::RuleFillet() {
    auto* rule = Choice(param::kRule, "rule", Tr("Round:"), {Tr("All edges of a body"), Tr("The edges of faces"), Tr("The edges that features made")},
                        offered_.kind == Kind::Face ? static_cast<int>(FilletRule::Faces) : static_cast<int>(FilletRule::WholeBody));
    auto* faces = TargetFaces(Tr("Faces:"), Tr("Select one or more faces"));
    auto* body = TargetBody(Tr("Select a body"));
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* list = panel_.AddList(QStringLiteral("features"), Tr("Features:"), false);
    panel_.SetSection(ParameterDialog::Section::Behavior);
    auto listed = std::make_shared<std::string>();
    const auto fill = [this, body, list, listed](const std::vector<std::string>& checked) {
        *listed = body->BodyId();
        list->clear();
        for (const auto& f : workspace_.session_.ListFeatures()) {
            if (document::IsActive(f) && !listed->empty() && (f.targetBodyId == *listed || f.outputBodyId == *listed) &&
                document::BodyEffectOf(f.type) != document::BodyEffect::None) {
                AddFeature(list, f, Holds(checked, f.id));
            }
        }
    };
    const QString focused = workspace_.FocusedFeature();
    fill(IsNew() ? std::vector<std::string>{focused.toStdString()} : start_.referenceFeatureIds);
    if (IsNew() && !CheckedIn(list).empty()) {
        rule->setCurrentIndex(static_cast<int>(FilletRule::Features));
    }
    auto* which = Choice(param::kWhich, "which", Tr("Edges:"), {Tr("All"), Tr("Outer corners only"), Tr("Inner corners only")}, 0);
    AsIcons(which, {"bends-all", "bends-outward", "bends-inward"});
    Choice(param::kAlong, "along", Tr("Direction:"), {Tr("Any"), Tr("Along X"), Tr("Along Y"), Tr("Along Z")}, 0);
    Positive(param::kRadius, "radius", Tr("Radius:"), 1.0);
    const auto at = [rule](FilletRule wanted) { return rule->currentIndex() == static_cast<int>(wanted); };
    OnChange([=, this]() {
        if (*listed != body->BodyId()) {
            fill({});
        }
        panel_.SetShown(faces->button, at(FilletRule::Faces));
        panel_.SetShown(body->button, !at(FilletRule::Faces));
        panel_.SetShown(list, at(FilletRule::Features));
    });
    OnRead([=](FeatureNode& f) {
        if (!at(FilletRule::Faces)) {
            f.targetFaceIds.clear();
        } else {
            f.targetBodyId = faces->BodyId();
        }
        f.referenceFeatureIds = at(FilletRule::Features) ? CheckedIn(list) : std::vector<std::string>();
    });
}

// --- Sculpt ---

void FeatureForm::Sculpt() {
    auto* surfaces = panel_.AddPickField(QStringLiteral("toolBodies"), Tr("Surfaces:"),
                                         {nullptr, Tr("Select the surfaces that enclose the solid"), {Kind::Body}, true, true, false, true, {}});
    const auto open = SurfaceBodies();
    Fill(surfaces, Kind::Body, {}, IsNew() ? open : start_.toolBodyIds);
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* planes = panel_.AddList(QStringLiteral("planes"), Tr("Work planes:"), false);
    panel_.SetSection(ParameterDialog::Section::Behavior);
    for (const auto& f : workspace_.session_.ListFeatures()) {
        if (f.type == FeatureType::WorkPlane && document::IsActive(f)) {
            AddFeature(planes, f, Holds(start_.referenceFeatureIds, f.id));
        }
    }
    FitHeight(planes);
    panel_.SetShown(planes, planes->count() > 0);
    auto* operation = panel_.AddChoice(QStringLiteral("operation"), Tr("Result:"), {Tr("New Solid: a body of its own"), Tr("Join: add to a body"), Tr("Cut: take away from a body")});
    AsIcons(operation, {"output-new-solid", "union", "subtract"});
    operation->setCurrentIndex(start_.targetBodyId.empty() ? 0 : start_.booleanOp == kernel::BooleanOp::Cut ? 2 : 1);
    auto* body = panel_.AddChoice(QStringLiteral("body"), Tr("Body:"), {});
    for (const auto& each : workspace_.session_.ListBodies()) {
        if (!Holds(open, each.id)) {
            body->addItem(workspace_.NameOfPart(each.id), QString::fromStdString(each.id));
        }
    }
    if (const int at = body->findData(QString::fromStdString(start_.targetBodyId)); at >= 0) {
        body->setCurrentIndex(at);
    }
    if (body->count() == 0) {
        panel_.SetEntryShown(operation, 1, false);
        panel_.SetEntryShown(operation, 2, false);
    } else if (IsNew() && open.size() == 1 && planes->count() == 0) {
        operation->setCurrentIndex(2); // One surface encloses nothing by itself.
    }
    auto* flipped = Check(param::kFlipped, "flipped", Tr("Cut the other side of the surfaces"));
    OnChange([=, this]() {
        panel_.SetShown(body, operation->currentIndex() != 0);
        panel_.SetShown(flipped, operation->currentIndex() == 2);
    });
    OnRead([=](FeatureNode& f) {
        f.toolBodyIds = surfaces->Ids(Kind::Body);
        f.referenceFeatureIds = CheckedIn(planes);
        const int now = operation->currentIndex();
        f.targetBodyId = now == 0 ? std::string() : body->currentData().toString().toStdString();
        f.booleanOp = now == 2 ? kernel::BooleanOp::Cut : kernel::BooleanOp::Fuse;
        if (now != 2) {
            Without(f, {param::kFlipped});
        }
    });
}

// --- Whole bodies or faces ---

QComboBox* FeatureForm::BodyOrFaces(const QString& label, const QStringList& items) {
    const bool startsWithFaces = offered_.kind == Kind::Face || !start_.targetFaceIds.empty();
    auto* what = panel_.AddChoice(QStringLiteral("what"), label, items);
    auto* faces = TargetFaces(Tr("Faces:"), Tr("Select one or more faces"));
    auto* body = TargetBody(Tr("Select a body"));
    what->setCurrentIndex(startsWithFaces ? 1 : 0);
    OnChange([=, this]() {
        panel_.SetShown(faces->button, what->currentIndex() == 1);
        panel_.SetShown(body->button, what->currentIndex() != 1);
    });
    OnRead([=](FeatureNode& f) {
        if (what->currentIndex() == 1) {
            f.targetBodyId = faces->BodyId();
        } else {
            f.targetFaceIds.clear();
        }
    });
    return what;
}

void FeatureForm::CopyObject() {
    constexpr int kFaces = 1;
    auto* what = BodyOrFaces(Tr("Copy:"), {Tr("A body"), Tr("Faces, as a surface")});
    auto* surface = Check(param::kSurface, "surface", Tr("Copy only its surface"));
    OnChange([=, this]() { panel_.SetShown(surface, what->currentIndex() != kFaces); });
    OnRead([=](FeatureNode& f) {
        if (what->currentIndex() == kFaces) {
            Without(f, {param::kSurface});
        }
    });
}

void FeatureForm::Finish() {
    BodyOrFaces(Tr("Finish:"), {Tr("A whole body"), Tr("Faces")});
    QStringList kinds;
    for (int i = 0; i <= static_cast<int>(FinishKind::Other); ++i) {
        kinds << Tr(document::NameOfFinish(static_cast<FinishKind>(i)));
    }
    auto* kind = Choice(param::kKind, "kind", Tr("Process:"), kinds, 0);
    auto* text = panel_.AddText(QStringLiteral("text"), Tr("Description:"), QString::fromStdString(start_.text));
    text->setPlaceholderText(Tr("Such as RAL 5015, matte"));
    Length(param::kThickness, "thickness", Tr("Coating thickness (0 is not known):"), 0.0, 0.0);
    // The stored color, or -1 for the usual one
    auto color = std::make_shared<int>(Whole(param::kColor, -1));
    auto* button = panel_.AddButton(QStringLiteral("color"), Tr("Color..."));
    auto* usual = panel_.AddCheck(QStringLiteral("usualColor"), Tr("Usual color of the process"), *color < 0);
    const auto now = [=]() {
        return usual->isChecked() || *color < 0 ? document::UsualColor(static_cast<FinishKind>(kind->currentIndex())) : *color;
    };
    connect(button, &QPushButton::clicked, &panel_, [=, this]() {
        const QColor chosen = QColorDialog::getColor(QColor::fromRgb(static_cast<QRgb>(now())), &panel_, Tr("Color"));
        if (chosen.isValid()) {
            *color = static_cast<int>(chosen.rgb() & 0xffffffU);
            usual->setChecked(false);
            Changed(); // Also when the mark was off already
        }
    });
    OnChange([=]() {
        QPixmap swatch(16, 16);
        swatch.fill(QColor::fromRgb(static_cast<QRgb>(now())));
        button->setIcon(QIcon(swatch));
    });
    OnRead([=](FeatureNode& f) {
        f.text = text->text().trimmed().toStdString();
        f.parameters[param::kColor] = now();
    });
}

void FeatureForm::GlueJoint() {
    TargetFaces(Tr("Faces with glue:"), Tr("Select the faces of one part that get glue"));
    auto* other = Pick("otherBody", Tr("Other part:"), Tr("Select the part that is glued to them"), {Kind::Body});
    if (!start_.toolBodyId.empty()) {
        Fill(other, Kind::Body, {}, {start_.toolBodyId});
    }
    auto* text = panel_.AddText(QStringLiteral("text"), Tr("Glue:"), QString::fromStdString(start_.text));
    text->setPlaceholderText(Tr("Such as two-part epoxy"));
    Length(param::kThickness, "thickness", Tr("Thickness of the layer:"), 0.1, 0.0);
    Number(param::kShearStrength, "shearStrength", Tr("Shear strength, MPa:"), Unit::Ratio, 0.0, 0.0, 1000.0)
        ->setToolTip(Tr("From the data sheet of the glue. 0 is not known"));
    Number(param::kSurplus, "surplus", Tr("Surplus of glue, %:"), Unit::Ratio, 20.0, 0.0, 1000.0);
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    OnRead([=](FeatureNode& f) {
        f.toolBodyId = other->items.empty() ? std::string() : other->BodyId();
        f.text = text->text().trimmed().toStdString();
    });
    OnChange([=, this]() {
        FeatureNode f = start_;
        for (const auto& write : writers_) {
            write(f);
        }
        note->clear();
        if (f.targetFaceIds.empty() || f.toolBodyId.empty()) {
            return;
        }
        const auto facts = document::DescribeGlueJoint(workspace_.session_, f);
        if (!facts) {
            note->setText(QString::fromStdString(facts.error));
            return;
        }
        const auto& s = facts.value;
        if (s.area <= 0.0) {
            note->setText(Tr("These faces are further from the other part than %1. Move the parts together, or make the layer thicker.")
                              .arg(viewport::LengthText(document::WidestGlueGap(s.layer), panel_.Unit())));
            return;
        }
        QStringList lines{Tr("Glued area %1, %2 of glue").arg(viewport::AreaText(s.area, panel_.Unit(), 1), viewport::VolumeText(s.volume, panel_.Unit(), 1))};
        if (s.shearLoad > 0.0) {
            lines << Tr("Breaks at about %1 N in shear, if the load is even. Real joints carry less, because their ends are loaded most")
                         .arg(s.shearLoad, 0, 'f', 0);
        }
        note->setText(lines.join(QLatin1Char('\n')));
    });
}

/// The questions of a Decal
class DecalForm final : public QObject {
public:
    explicit DecalForm(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    void OnChoose();
    /// Where the picture is with these numbers, seen from the face
    std::optional<kernel::DecalPlace> Placed(double toRight, double up, double turned);
    void FitToFace();
    void AddArrows();

    FeatureForm& form_;
    std::shared_ptr<std::shared_ptr<const document::PictureFile>> picture_;
    QPushButton* choose_ = nullptr;
    PickField* faces_ = nullptr;
    ValueBox* width_ = nullptr;
    ValueBox* u_ = nullptr;
    ValueBox* v_ = nullptr;
    ValueBox* turn_ = nullptr;
    std::shared_ptr<std::string> fits_;
};

void DecalForm::Run() {
    picture_ = std::make_shared<std::shared_ptr<const document::PictureFile>>(form_.start_.picture);
    choose_ = form_.panel_.AddButton(QStringLiteral("picture"), form_.Tr("Picture..."));
    faces_ = form_.TargetFaces(form_.Tr("Faces:"), form_.Tr("Click the face for the picture, and others that it reaches onto"));
    width_ = form_.Positive(param::kWidth, "width", form_.Tr("Width:"), 20.0);
    u_ = form_.Length(param::kOffsetU, "offsetU", form_.Tr("To the right:"), 0.0);
    v_ = form_.Length(param::kOffsetV, "offsetV", form_.Tr("Up:"), 0.0);
    turn_ = form_.Angle(param::kTurnDeg, "turn", form_.Tr("Turned by:"), 0.0);
    form_.Check(param::kFlipped, "flipped", form_.Tr("Mirrored"));
    form_.Number(param::kOpacity, "opacity", form_.Tr("Opacity in percent:"), FeatureForm::Unit::Ratio, 100.0, 0.0, 100.0);
    form_.OnRead([this, picture = picture_](FeatureNode& f) { f.picture = *picture; });
    QObject::connect(choose_, &QPushButton::clicked, &form_.panel_, [this] { OnChoose(); });

    // A new picture fills most of the face, until the user says how wide it is.
    fits_ = std::make_shared<std::string>(form_.IsNew() ? "none" : "");
    QObject::connect(width_, &QDoubleSpinBox::valueChanged, &form_.panel_, [this]() {
        if (!form_.updating_) {
            fits_->clear();
        }
    });
    form_.OnChange([this] { FitToFace(); });
    form_.OnChange([this]() {
        FeatureNode f = form_.Read();
        const auto now = document::DecalOf(form_.workspace_.session_, f);
        form_.workspace_.previewedDecal_ = now;
        form_.workspace_.ShowBodyLooks();
    });

    AddArrows();
}

void DecalForm::OnChoose() {
    const QString file = AskForPicture(&form_.panel_, form_.Tr("Decal"), FolderWith(form_.workspace_.documentPath_));
    QString problem;
    if (file.isEmpty()) {
        return;
    }
    if (auto read = ReadPictureFile(file, problem)) {
        *picture_ = std::move(read);
        form_.Changed();
    } else {
        form_.panel_.SetMessage(problem);
    }
}

std::optional<kernel::DecalPlace> DecalForm::Placed(double toRight, double up, double turned) {
    FeatureNode f = form_.start_;
    f.targetBodyId = faces_->BodyId();
    f.targetFaceIds = faces_->Ids(FeatureForm::Kind::Face);
    f.picture = *picture_;
    f.parameters = {{param::kWidth, width_->value()}, {param::kOffsetU, toRight}, {param::kOffsetV, up}, {param::kTurnDeg, turned}};
    const auto decal = document::DecalOf(form_.workspace_.session_, f);
    if (decal.faces.empty()) {
        return std::nullopt;
    }
    auto place = decal.place;
    const double out = place.isHole ? -place.radius : place.radius; // From the axis to the wall
    place.middle = {place.middle.x + out * place.normal.x, place.middle.y + out * place.normal.y, place.middle.z + out * place.normal.z};
    return place;
}

void DecalForm::FitToFace() {
    const auto shown = *picture_ ? PictureOf(**picture_) : QImage();
    choose_->setIcon(shown.isNull() ? QIcon() : QIcon(QPixmap::fromImage(shown.scaled(32, 32, Qt::KeepAspectRatio, Qt::SmoothTransformation))));
    choose_->setText(*picture_ ? QString::fromStdString((*picture_)->name) : form_.Tr("Picture..."));
    const std::string face = faces_->FirstId() + (*picture_ ? (*picture_)->name : std::string());
    if (fits_->empty() || *fits_ == face || faces_->items.empty()) {
        return;
    }
    const auto info = form_.InfoOf(faces_);
    const auto place = Placed(0.0, 0.0, 0.0);
    if (!info || !place) {
        return;
    }
    const auto across = [&](const Vec3& way) {
        const auto& b = info->bounds;
        return std::abs(way.x) * (b.max.x - b.min.x) + std::abs(way.y) * (b.max.y - b.min.y) + std::abs(way.z) * (b.max.z - b.min.z);
    };
    const double most = 0.6 * std::min(across(place->right), across(place->up) / (*picture_)->aspect);
    const double step = std::pow(10.0, std::floor(std::log10(std::max(most, 1.0e-3))) - 1.0);
    width_->setValue(std::max(step, std::round(most / step) * step));
    *fits_ = face;
}

void DecalForm::AddArrows() {
    const auto arrow = [](const Vec3& from, const Vec3& way, double value) {
        viewport::Handle handle;
        handle.origin = from;
        handle.direction = way;
        handle.value = value;
        return handle;
    };
    form_.AddArrow("offsetU", u_, [=, this]() -> std::optional<viewport::Handle> {
        const auto place = Placed(0.0, v_->value(), 0.0);
        return place ? std::optional(arrow(place->middle, place->right, u_->value())) : std::nullopt;
    });
    form_.AddArrow("offsetV", v_, [=, this]() -> std::optional<viewport::Handle> {
        const auto place = Placed(u_->value(), 0.0, 0.0);
        return place ? std::optional(arrow(place->middle, place->up, v_->value())) : std::nullopt;
    });
    form_.AddArrow("width", width_, [=, this]() -> std::optional<viewport::Handle> {
        const auto place = Placed(u_->value(), v_->value(), turn_->value());
        if (!place) {
            return std::nullopt;
        }
        auto handle = arrow(place->middle, {-place->right.x, -place->right.y, -place->right.z}, width_->value());
        handle.travel = 0.5;
        return handle;
    });
}

void FeatureForm::Decal() {
    (new DecalForm(*this))->Run();
}

// --- Bend Part, Unwrap and Mark ---

void FeatureForm::BendPart() {
    auto* body = TargetBody(Tr("Select the body to bend"));
    auto* sketch = Profile(Shape::Open);
    if (const auto on = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        IsNew() && body->items.empty() && on && !on->targetBodyId.empty()) {
        Fill(body, Kind::Body, {}, {on->targetBodyId});
    }
    auto* line = panel_.AddChoice(QStringLiteral("line"), Tr("Bend line:"), {});
    const auto list = [this, sketch, line]() {
        line->clear();
        const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        if (!f || !f->sketch) {
            return;
        }
        for (const auto& curve : f->sketch->curves) {
            if (curve.kind == kernel::SketchCurveKind::Line && !curve.fixed) {
                const auto ends = document::GeometryOf(*f->sketch, curve).points;
                line->addItem(Tr("Line %1 (%2, %3) to (%4, %5)")
                                  .arg(line->count() + 1)
                                  .arg(ends[0].u, 0, 'f', 1)
                                  .arg(ends[0].v, 0, 'f', 1)
                                  .arg(ends[1].u, 0, 'f', 1)
                                  .arg(ends[1].v, 0, 'f', 1),
                              curve.id);
            }
        }
    };
    list();
    if (const int at = line->findData(Whole(param::kAxisLine, -1)); at >= 0) {
        line->setCurrentIndex(at);
    }
    connect(sketch, &QComboBox::currentIndexChanged, line, list);
    auto* method = Choice(param::kMethod, "method", Tr("Give:"), {Tr("Radius and angle"), Tr("Radius and arc length"), Tr("Arc length and angle")}, 0);
    AsIcons(method, {"bend-radius-angle", "bend-radius-length", "bend-length-angle"});
    auto* radius = Positive(param::kRadius, "radius", Tr("Radius:"), 20.0);
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Angle:"), 90.0, 0.1, 350.0);
    auto* arc = Positive(param::kArcLength, "arcLength", Tr("Arc length:"), 30.0);
    Check(param::kFlipped, "flipped", Tr("Bend down instead of up"));
    Check(param::kOtherSide, "otherSide", Tr("Bend the other side of the line"));
    Check(param::kCentered, "centered", Tr("The line is the middle of the bend"));
    const auto at = [method](BendMethod wanted) { return method->currentIndex() == static_cast<int>(wanted); };
    OnChange([=, this]() {
        panel_.SetShown(line, line->count() > 1);
        panel_.SetShown(radius, !at(BendMethod::LengthAngle));
        panel_.SetShown(angle, !at(BendMethod::RadiusLength));
        panel_.SetShown(arc, !at(BendMethod::RadiusAngle));
    });
    OnRead([=](FeatureNode& f) {
        if (line->count() > 0) {
            f.parameters[param::kAxisLine] = line->currentData().toDouble();
        } else {
            Without(f, {param::kAxisLine});
        }
        Without(f, {at(BendMethod::RadiusAngle) ? param::kArcLength : at(BendMethod::RadiusLength) ? param::kAngleDeg : param::kRadius});
    });
}

void FeatureForm::Unwrap() {
    TargetFaces(Tr("Faces:"), Tr("Select faces that touch"));
    Length(param::kOffset, "offset", Tr("Distance from the body:"), 10.0);
}

void FeatureForm::Mark() {
    Profile(Shape::Any);
    TargetFaces(Tr("Faces:"), Tr("Select the faces to mark"));
}

void FeatureForm::CutParts() {
    const auto cutting = static_cast<std::size_t>(std::max(0, Whole(param::kCuttingParts, 0)));
    auto* tool = panel_.AddChoice(QStringLiteral("cutWith"), Tr("Cut with:"), {Tr("A sketch"), Tr("Parts that pass through")});
    tool->setCurrentIndex(IsNew() ? (workspace_.HasSketch() ? 0 : 1) : (start_.referenceFeatureId.empty() ? 1 : 0));
    auto* sketch = Profile();
    auto* areas = Areas(sketch);
    const auto pick = [this](const char* name, const QString& label, const QString& request) {
        return panel_.AddPickField(QLatin1String(name), label, {nullptr, request, {Kind::Body}, true, true, false, true, {}});
    };
    auto* parts = pick("parts", Tr("Parts:"), Tr("Select the parts to cut"));
    auto* cutters = pick("cuttingParts", Tr("Cutting parts:"), Tr("Select the rods, tubes or other parts that pass through"));
    auto ids = start_.toolBodyIds;
    if (IsNew()) {
        ids = workspace_.SelectedBodies();
    } else {
        ids.insert(ids.begin(), start_.targetBodyId);
        const auto first = ids.end() - static_cast<std::ptrdiff_t>(std::min(cutting, ids.size()));
        Fill(cutters, Kind::Body, {}, {first, ids.end()});
        ids.erase(first, ids.end());
    }
    Fill(parts, Kind::Body, {}, ids);
    auto* clearance = Length(param::kClearance, "clearance", Tr("Clearance:"), 0.0, 0.0);
    clearance->setToolTip(Tr("The space between a cutting part and its hole, on every side"));
    auto* side = Choice(param::kSide, "side", Tr("Direction:"),
                        {Tr("Default: out of the sketch plane"), Tr("Flipped: into the sketch plane"), Tr("Symmetric: half of the distance each way")}, 1);
    AsIcons(side, {"direction-default", "direction-flipped", "direction-symmetric"});
    auto* through = panel_.AddCheck(QStringLiteral("throughAll"), Tr("Through all of these parts"), Value(param::kDistance, 0.0) == 0.0);
    const double depth = Value(param::kDistance, 0.0);
    auto* distance = panel_.AddLength(QStringLiteral("distance"), Tr("Depth:"), depth > 0.0 ? depth : 10.0, 0.001, kReach);
    OnChange([=, this]() {
        const bool isSketch = tool->currentIndex() == 0;
        panel_.SetShown(sketch, isSketch);
        if (areas) {
            panel_.SetShown(areas->button, isSketch);
        }
        panel_.SetShown(side, isSketch);
        panel_.SetShown(through, isSketch);
        panel_.SetShown(distance, isSketch && !through->isChecked());
        panel_.SetShown(cutters->button, !isSketch);
        panel_.SetShown(clearance, !isSketch);
    });
    OnRead([=](FeatureNode& f) {
        auto bodies = parts->Ids(Kind::Body);
        if (tool->currentIndex() == 0) {
            Without(f, {param::kCuttingParts, param::kClearance});
            f.parameters[param::kDistance] = through->isChecked() ? 0.0 : distance->value();
        } else {
            const auto tools = cutters->Ids(Kind::Body);
            bodies.insert(bodies.end(), tools.begin(), tools.end());
            Without(f, {param::kSide, param::kDistance});
            f.parameters[param::kCuttingParts] = static_cast<double>(tools.size());
            f.referenceFeatureId.clear();
            f.areas.clear();
        }
        f.targetBodyId = bodies.empty() ? std::string() : bodies.front();
        f.toolBodyIds = bodies.empty() ? bodies : std::vector<std::string>(bodies.begin() + 1, bodies.end());
    });
}

} // namespace spark3d::ui::desktop
