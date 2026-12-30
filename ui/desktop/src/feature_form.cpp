#include "feature_form.hpp"

#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/hole_place.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/viewport/camera_math.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QListWidget>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <memory>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

namespace {

constexpr int kPreviewDelayMs = 120;
constexpr int kLongestDelayMs = 1200;
constexpr int kWaitMs = 400; // The pointer shows that a preview takes longer than this

/// True for features that change a body by adding or removing a shape, which can be done again.
bool CanRepeat(const FeatureNode& f) {
    using document::FeatureType;
    switch (f.type) {
    case FeatureType::ExtrudeSketch:
    case FeatureType::RevolveSketch:
    case FeatureType::SweepSketch:
    case FeatureType::LoftSketch:
    case FeatureType::Coil:
    case FeatureType::RibSketch:
    case FeatureType::Emboss:
    case FeatureType::SheetMetalFlange:
    case FeatureType::SheetMetalHem:
    case FeatureType::SheetMetalFace:
    case FeatureType::SheetMetalRip:
    case FeatureType::SheetMetalCut:
    case FeatureType::SheetMetalPunch:
    case FeatureType::Slot:
    case FeatureType::Fillet:
    case FeatureType::Chamfer:
    case FeatureType::Hole: return !f.targetBodyId.empty();
    case FeatureType::Thread: return f.parameters.contains(param::kModeled) && f.parameters.at(param::kModeled) != 0.0;
    case FeatureType::PatternRectangular:
    case FeatureType::PatternCircular:
    case FeatureType::PatternSketch:
    case FeatureType::PatternPath:
    case FeatureType::Mirror: return !f.referenceFeatureIds.empty();
    default: return false;
    }
}

/// Whether the whole profile lies on one side of the vertical or the horizontal axis of its sketch.
bool StaysBeside(const document::SketchData& sketch, bool vertical) {
    constexpr double kNear = 1.0e-6;
    double low = 0.0;
    double high = 0.0;
    for (const auto& curve : document::ProfileOf(sketch)) {
        for (const auto& at : kernel::SampleCurve(curve, 24)) {
            low = std::min(low, vertical ? at.u : at.v);
            high = std::max(high, vertical ? at.u : at.v);
        }
    }
    return low > -kNear || high < kNear;
}

} // namespace

FeatureForm::FeatureForm(DesktopWorkspace& workspace, ParameterDialog& panel, FeatureNode start)
    : workspace_(workspace),
      panel_(panel),
      start_(std::move(start)) {
    if (IsNew()) {
        offered_ = workspace_.selection_;
        offeredItems_ = workspace_.selectedItems_;
        before_.items = offeredItems_;
    } else if (start_.placedFromArea) {
        CountFromBorder();
    }
    panel_.SetEvaluator(workspace_.FormulaEvaluator());
    panel_.SetCheck([this]() { return Problem(); });
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &FeatureForm::ShowPreview);
    connect(&panel_, &ParameterDialog::ValueChanged, this, &FeatureForm::Changed);
    connect(&panel_, &ParameterDialog::FieldActivated, this, [this]() { workspace_.ShowPickField(*panel_.ActiveField()); });
}

void FeatureForm::CountFromBorder() {
    if (start_.formulas.contains(param::kOffsetU) || start_.formulas.contains(param::kOffsetV)) {
        return; // The formulas are only right from the old center.
    }
    if (const auto plane = workspace_.session_.GetFacePlane(start_.targetBodyId, start_.targetFaceId)) {
        const auto& x = plane.value.xDir;
        const auto& n = plane.value.normal;
        const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
        for (const auto& face : workspace_.session_.ListFaces(start_.targetBodyId)) {
            if (face.id == start_.targetFaceId) {
                const auto& a = face.info.centroid;
                const auto& b = plane.value.origin;
                const kernel::Vec3 by{a.x - b.x, a.y - b.y, a.z - b.z};
                start_.parameters[param::kOffsetU] += by.x * x.x + by.y * x.y + by.z * x.z;
                start_.parameters[param::kOffsetV] += by.x * y.x + by.y * y.y + by.z * y.z;
            }
        }
    }
    start_.placedFromArea = false;
}

int FeatureForm::RoundFaceIn(const PickField* field) const {
    if (field->items.empty()) {
        return -1;
    }
    for (const auto& face : workspace_.session_.ListFaces(field->BodyId())) {
        if (face.id == field->FirstId()) {
            return face.info.surfaceType == kernel::FaceSurfaceType::Cylinder ? face.currentIndex : -1;
        }
    }
    return -1;
}

kernel::Result<kernel::Plane3> FeatureForm::PlacePlane(const PickField* field) const {
    auto plane = workspace_.session_.GetFacePlane(field->BodyId(), field->FirstId());
    if (const int round = aroundAxis_ ? RoundFaceIn(field) : -1; round >= 0) {
        const auto shape = workspace_.session_.GetBodyShape(field->BodyId());
        return shape ? document::PlaneOnRoundFace(shape.value, round, aroundAxis_->value()) : plane;
    }
    if (plane && start_.placedFromArea) {
        for (const auto& face : workspace_.session_.ListFaces(field->BodyId())) {
            if (face.id == field->FirstId()) {
                plane.value.origin = face.info.centroid;
            }
        }
    }
    return plane;
}

FeatureForm::~FeatureForm() {
    drawing_.reset();
    pointNet_.reset();
    if (std::exchange(workspace_.previewedDecal_, std::nullopt)) {
        workspace_.ShowBodyLooks();
    }
    if (workspace_.viewport_) {
        workspace_.viewport_->ClearPreview();
        workspace_.viewport_->SetAreas({});
        workspace_.viewport_->SetHandles({});
    }
    for (const auto& arrow : arrows_) {
        delete arrow.beside.data();
    }
    workspace_.typeValue_ = nullptr;
    workspace_.formDrag_ = nullptr;
    before_.many = false;
    workspace_.ShowPickField(before_); // Brings back what the user had selected.
    workspace_.ResetPicking();
}

bool FeatureForm::Run() {
    if (IsNew() && MoreOptions::IsFolding()) { // An existing feature shows all that it uses.
        panel_.FoldRareInputs(RareInputsOf(start_.type));
    }
    changed_ = false;
    timer_.start(0);
    return panel_.Run();
}

void FeatureForm::OnChange(std::function<void()> update) {
    update();
    updates_.push_back(std::move(update));
}

void FeatureForm::Changed() {
    if (updating_) {
        return;
    }
    updating_ = true; // One input may set another.
    for (const auto& update : updates_) {
        update();
    }
    updating_ = false;
    changed_ = true;
    fresh_ = false;
    panel_.FitSoon();
    PlaceArrows();
    if (previewMs_ < slowPreviewMs_ && !(dragging_ && timer_.isActive())) {
        timer_.start(std::clamp(2 * previewMs_, kPreviewDelayMs, kLongestDelayMs));
    } else if (previewMs_ >= slowPreviewMs_) {
        // The last one does not fit the inputs any more.
        if (workspace_.viewport_) {
            workspace_.viewport_->ClearPreview();
        }
        panel_.SetMessage({});
        emit workspace_.StatusMessage(Tr("This takes a while to calculate. Press OK to see the result."));
    }
}

void FeatureForm::ShowPreview() {
    timer_.stop();
    fresh_ = true;
    problem_.clear();
    if (!panel_.IsComplete()) {
        panel_.SetMessage({});
        if (workspace_.viewport_) {
            workspace_.viewport_->ClearPreview();
        }
        PlaceArrows();
        return;
    }
    QElapsedTimer clock;
    clock.start();
    auto feature = Read();
    if (forPreview_) {
        forPreview_(feature);
    }
    if (problemOfInputs_) {
        problem_ = problemOfInputs_();
    }
    const bool isSlow = previewMs_ > kWaitMs;
    if (isSlow) {
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    }
    auto preview = problem_.isEmpty() ? (previewWith_ ? previewWith_(feature) : workspace_.session_.PreviewFeature(feature))
                                      : kernel::Result<document::FeaturePreview>::Failure(problem_.toStdString());
    for (std::size_t i = 0; preview && i < alsoFor_.size(); ++i) {
        feature.targetBodyId = alsoFor_[i];
        auto more = workspace_.session_.PreviewFeature(feature);
        if (!more) {
            preview = std::move(more);
            break;
        }
        std::ranges::move(more.value.bodies, std::back_inserter(preview.value.bodies));
        std::ranges::move(more.value.changes, std::back_inserter(preview.value.changes));
    }
    if (!preview) {
        problem_ = QString::fromStdString(preview.error);
    }
    if (workspace_.viewport_) {
        preview ? workspace_.viewport_->ShowPreview(preview.value) : workspace_.viewport_->ClearPreview();
        if (preview) {
            FitNewPart(feature, preview.value);
        }
    }
    if (isSlow) {
        QGuiApplication::restoreOverrideCursor();
    }
    previewMs_ = static_cast<int>(clock.elapsed());
    PlaceArrows();
    panel_.SetMessage(problem_);
}

void FeatureForm::FitNewPart(const FeatureNode& feature, const document::FeaturePreview& preview) {
    auto item = generators::ReadLibraryKey(feature.componentFile);
    if (feature.type != document::FeatureType::Component || !item) {
        return;
    }
    const std::string part = item->family + "/" + item->size;
    const std::string before = std::exchange(partInPreview_, part);
    if (before.empty() || before == part) {
        return; // Another length or place leaves the view alone.
    }
    auto& view = *workspace_.viewport_;
    const auto camera = view.CaptureCameraState();
    for (const auto& body : preview.bodies) {
        const auto box = kernel::KernelAdapter::ComputeBoundingBox(body.shape);
        for (int i = 0; box && i < 8; ++i) {
            const auto& [low, high] = std::pair(box.value.min, box.value.max);
            const auto at = viewport::ProjectToScreen(camera, view.width(), view.height(), {i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z});
            if (!at || !view.rect().contains(QPointF(at->x, at->y).toPoint())) {
                view.FitAll();
                return;
            }
        }
    }
}

QString FeatureForm::Problem() {
    if (!fresh_) {
        ShowPreview();
    }
    if (!problem_.isEmpty()) {
        emit workspace_.StatusMessage(problem_);
    }
    return problem_;
}

FeatureNode FeatureForm::Read() const {
    FeatureNode f = start_;
    for (const auto& write : writers_) {
        write(f);
    }
    return f;
}

double FeatureForm::Value(const char* name, double fallback) const {
    const auto it = start_.parameters.find(name);
    return it == start_.parameters.end() ? fallback : it->second;
}

int FeatureForm::Whole(const char* name, int fallback) const {
    return static_cast<int>(std::lround(Value(name, fallback)));
}

// --- Single inputs ---

ValueBox* FeatureForm::Number(const char* name, const char* object, const QString& label, Unit unit, double fallback,
                              double min, double max) {
    const double value = Value(name, fallback);
    // An older document may hold a value that the panel would not accept.
    min = std::min(min, value);
    max = std::max(max, value);
    const QString id = QString::fromLatin1(object);
    ValueBox* box = nullptr;
    switch (unit) {
    case Unit::Length: box = panel_.AddLength(id, label, value, min, max); break;
    case Unit::Angle: box = panel_.AddAngle(id, label, value, min, max); break;
    case Unit::Ratio: box = panel_.AddRatio(id, label, value, min, max); break;
    case Unit::Count:
        box = panel_.AddWholeNumber(id, label, static_cast<int>(std::lround(value)), static_cast<int>(min),
                                    static_cast<int>(max));
        break;
    }
    if (const auto it = start_.formulas.find(name); it != start_.formulas.end()) {
        box->SetFormula(QString::fromStdString(it->second));
    }
    // A field that was not touched must not round the exact value.
    OnRead([name, box, value, shown = box->value()](FeatureNode& f) {
        f.parameters[name] = box->value() == shown ? value : box->value();
        if (const auto formula = box->Formula(); formula.isEmpty()) {
            f.formulas.erase(name);
        } else {
            f.formulas[name] = formula.toStdString();
        }
    });
    return box;
}

ValueBox* FeatureForm::Length(const char* name, const char* object, const QString& label, double fallback, double min,
                              double max) {
    return Number(name, object, label, Unit::Length, fallback, min, max);
}

ValueBox* FeatureForm::Positive(const char* name, const char* object, const QString& label, double fallback) {
    return Number(name, object, label, Unit::Length, fallback, 0.001, kReach);
}

ValueBox* FeatureForm::Angle(const char* name, const char* object, const QString& label, double fallback, double min,
                             double max) {
    return Number(name, object, label, Unit::Angle, fallback, min, max);
}

ValueBox* FeatureForm::Count(const char* name, const char* object, const QString& label, int fallback) {
    return Number(name, object, label, Unit::Count, fallback, 1.0, 2000.0);
}

QComboBox* FeatureForm::Choice(const char* name, const char* object, const QString& label, const QStringList& items,
                               int fallback) {
    auto* choice = panel_.AddChoice(QString::fromLatin1(object), label, items);
    choice->setCurrentIndex(Whole(name, fallback));
    OnRead([name, choice](FeatureNode& f) { f.parameters[name] = choice->currentIndex(); });
    return choice;
}

QCheckBox* FeatureForm::Check(const char* name, const char* object, const QString& label, bool fallback) {
    auto* check = panel_.AddCheck(QString::fromLatin1(object), label, Whole(name, fallback ? 1 : 0) != 0);
    OnRead([name, check](FeatureNode& f) { f.parameters[name] = check->isChecked() ? 1.0 : 0.0; });
    return check;
}

// --- Picks ---

PickField* FeatureForm::Pick(const char* name, const QString& label, const QString& request, std::vector<Kind> kinds,
                             bool many, bool optional) {
    PickField field;
    field.request = request;
    field.kinds = std::move(kinds);
    field.many = many;
    field.optional = optional;
    if (field.Takes(offered_.kind) && !optional) {
        for (const auto& item : offeredItems_) {
            if (field.Takes(item.kind) && item.bodyId == offered_.bodyId) {
                field.items.push_back(item);
            }
        }
        if (!many) {
            field.items = {offered_};
        }
        offered_ = {};
    }
    return panel_.AddPickField(QString::fromLatin1(name), label, std::move(field));
}

void FeatureForm::Fill(PickField* field, Kind kind, const std::string& bodyId, const std::vector<std::string>& ids) {
    std::vector<viewport::SelectionInfo> items = field->items;
    for (const auto& id : ids) {
        viewport::SelectionInfo item{kind, kind == Kind::Body ? id : bodyId, kind == Kind::Body ? std::string() : id, -1, id};
        if (kind != Kind::Body) {
            const auto index = kind == Kind::Face ? workspace_.session_.ResolveFaceIndex(bodyId, document::WithoutPoint(id))
                                                  : workspace_.session_.ResolveEdgeIndex(bodyId, document::WithoutPoint(id));
            if (!index) {
                continue; // The model has changed. The user can pick another one.
            }
            item.occtIndex = *index;
        } else if (!workspace_.session_.GetBodyShape(id)) {
            continue;
        }
        items.push_back(std::move(item));
    }
    panel_.SetItems(field, std::move(items));
}

PickField* FeatureForm::TargetFace(const QString& request) {
    auto* face = Pick("face", Tr("Face:"), request, {Kind::Face});
    if (!start_.targetFaceId.empty()) {
        Fill(face, Kind::Face, start_.targetBodyId, {start_.targetFaceId});
    }
    OnRead([face](FeatureNode& f) {
        if (face->shown) {
            f.targetBodyId = face->BodyId();
            f.targetFaceId = face->FirstId();
        } else {
            f.targetFaceId.clear();
        }
    });
    return face;
}

PickField* FeatureForm::TargetFaces(const QString& label, const QString& request) {
    auto* faces = Pick("faces", label, request, {Kind::Face}, true);
    Fill(faces, Kind::Face, start_.targetBodyId, start_.targetFaceIds);
    OnRead([faces](FeatureNode& f) {
        f.targetBodyId = faces->BodyId();
        f.targetFaceIds = faces->Ids(Kind::Face);
    });
    return faces;
}

PickField* FeatureForm::TargetBody(const QString& request) {
    auto* body = Pick("targetBody", Tr("Body:"), request, {Kind::Body});
    const auto bodies = workspace_.session_.ListBodies();
    if (!start_.targetBodyId.empty()) {
        Fill(body, Kind::Body, {}, {start_.targetBodyId});
    } else if (body->items.empty() && offered_.kind != Kind::None) {
        Fill(body, Kind::Body, {}, {offered_.bodyId}); // The body of the selected face or edge
        offered_ = {};
    } else if (body->items.empty() && bodies.size() == 1) {
        Fill(body, Kind::Body, {}, {bodies.front().id});
    }
    OnRead([body](FeatureNode& f) {
        if (body->shown) {
            f.targetBodyId = body->BodyId();
        }
    });
    return body;
}

PickField* FeatureForm::TargetBodies(const QString& request) {
    PickField wanted;
    wanted.request = request;
    wanted.kinds = {Kind::Body};
    wanted.many = wanted.manyBodies = true;
    std::ranges::copy_if(offeredItems_, std::back_inserter(wanted.items), [](const auto& item) { return item.kind == Kind::Body; });
    if (wanted.items.empty() && offered_.kind != Kind::None && !offered_.bodyId.empty()) {
        wanted.items = {{Kind::Body, offered_.bodyId, {}, -1, offered_.bodyId}}; // The body of the selected face or edge
    }
    offered_ = {};
    auto* bodies = panel_.AddPickField(QStringLiteral("targetBody"), Tr("Bodies:"), std::move(wanted));
    if (const auto all = workspace_.session_.ListBodies(); bodies->items.empty() && all.size() == 1) {
        Fill(bodies, Kind::Body, {}, {all.front().id});
    }
    OnRead([bodies](FeatureNode& f) { f.targetBodyId = bodies->BodyId(); });
    return bodies;
}

PickField* FeatureForm::ToolFace(const char* name, const QString& label, const QString& request, bool optional) {
    auto* face = Pick(name, label, request, {Kind::Face}, false, optional);
    if (!start_.toolFaceId.empty()) {
        Fill(face, Kind::Face, start_.toolBodyId, {start_.toolFaceId});
    }
    OnRead([face](FeatureNode& f) {
        f.toolBodyId = face->shown ? face->BodyId() : std::string();
        f.toolFaceId = face->shown ? face->FirstId() : std::string();
    });
    return face;
}

// --- Sketches ---

QComboBox* FeatureForm::SketchChoice(const char* name, const QString& label, Shape shape, const std::string& current,
                                     bool inSpace) {
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* choice = panel_.AddChoice(QString::fromLatin1(name), label, {});
    panel_.SetSection(ParameterDialog::Section::Behavior);
    workspace_.AddReferences(choice, FeatureType::Sketch);
    if (inSpace) {
        workspace_.AddReferences(choice, FeatureType::Sketch3D);
    }
    const auto fits = [&](const std::string& id) {
        const auto f = workspace_.session_.GetFeature(id);
        if (f && f->type == FeatureType::Sketch3D) {
            return !f->curves.IsNull();
        }
        if (!f || !f->sketch) {
            return false;
        }
        switch (shape) {
        case Shape::Any: break;
        case Shape::Closed: return document::IsClosedProfile(*f->sketch);
        case Shape::Open: return !document::ProfileOf(*f->sketch).empty() && !document::IsClosedProfile(*f->sketch);
        case Shape::Lines: return !document::ProfileOf(*f->sketch).empty();
        case Shape::Points: return !document::LoosePointsOf(*f->sketch).empty();
        case Shape::Outline: // Closed, or the lines that were drawn just now
            return document::IsClosedProfile(*f->sketch) ||
                   (id == workspace_.lastSketchId_ && !document::ProfileOf(*f->sketch).empty());
        }
        return true;
    };
    std::string best = current;
    for (int i = choice->count() - 1; best.empty() && i >= 0; --i) {
        if (const auto id = choice->itemData(i).toString().toStdString(); fits(id)) {
            best = fits(workspace_.lastSketchId_) ? workspace_.lastSketchId_ : id;
        }
    }
    // A sketch that nothing was made from yet is more likely meant than one that is used up.
    if (current.empty() && (shape == Shape::Closed || shape == Shape::Lines || shape == Shape::Outline) && workspace_.IsSketchUsed(best) &&
        workspace_.FocusedFeature().toStdString() != best) {
        for (int i = choice->count() - 1; i >= 0; --i) {
            if (const auto id = choice->itemData(i).toString().toStdString(); fits(id) && !workspace_.IsSketchUsed(id)) {
                best = id;
                break;
            }
        }
    }
    const int index = choice->findData(QString::fromStdString(best));
    choice->setCurrentIndex(index >= 0 ? index : choice->count() - 1);
    return choice;
}

QComboBox* FeatureForm::Profile(Shape shape) {
    auto* sketch = SketchChoice("sketch", Tr("Sketch:"), shape, start_.referenceFeatureId);
    OnRead([sketch](FeatureNode& f) { f.referenceFeatureId = sketch->currentData().toString().toStdString(); });
    return sketch;
}

QComboBox* FeatureForm::AxisLine(QComboBox* sketch) {
    auto* axis = panel_.AddChoice(QStringLiteral("axis"), Tr("Around:"), {});
    const auto list = [this, sketch, axis]() {
        axis->clear();
        axis->addItem(Tr("Vertical axis of the sketch"), document::kSketchAxisV);
        axis->addItem(Tr("Horizontal axis of the sketch"), document::kSketchAxisU);
        const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        if (!f || !f->sketch) {
            return;
        }
        int number = 0;
        bool hasCenterline = false;
        for (const auto& curve : f->sketch->curves) {
            if (curve.kind != kernel::SketchCurveKind::Line) {
                continue;
            }
            const auto ends = document::GeometryOf(*f->sketch, curve).points;
            axis->addItem((curve.centerline     ? Tr("Centerline %1 (%2, %3) to (%4, %5)")
                           : curve.construction ? Tr("Construction line %1 (%2, %3) to (%4, %5)")
                                              : Tr("Line %1 (%2, %3) to (%4, %5)"))
                              .arg(++number)
                              .arg(ends[0].u, 0, 'f', 1)
                              .arg(ends[0].v, 0, 'f', 1)
                              .arg(ends[1].u, 0, 'f', 1)
                              .arg(ends[1].v, 0, 'f', 1),
                          curve.id);
            if (curve.construction && !curve.fixed && axis->currentIndex() == 0) {
                axis->setCurrentIndex(axis->count() - 1); // Most likely drawn to be the axis
            }
            if (curve.centerline && !hasCenterline) {
                hasCenterline = true;
                axis->setCurrentIndex(axis->count() - 1); // Surely drawn to be the axis
            }
        }
        if (axis->currentData().toInt() == document::kSketchAxisV && !StaysBeside(*f->sketch, true) && StaysBeside(*f->sketch, false)) {
            axis->setCurrentIndex(axis->findData(document::kSketchAxisU));
        }
    };
    list();
    if (!IsNew()) {
        axis->setCurrentIndex(axis->findData(Whole(param::kAxisLine, document::kSketchAxisV)));
    }
    connect(sketch, &QComboBox::currentIndexChanged, axis, list);
    OnRead([axis](FeatureNode& f) { f.parameters[param::kAxisLine] = axis->currentData().toDouble(); });
    return axis;
}

bool FeatureForm::IsOpenSketch(const QComboBox* sketch) const {
    const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
    return f && f->sketch && !document::ProfileOf(*f->sketch).empty() && !document::IsClosedProfile(*f->sketch);
}

std::pair<bool, bool> FeatureForm::SidesOfSketch(const QComboBox* sketch, const std::string& bodyId) const {
    constexpr double kNear = 1.0e-3;
    const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
    const auto bodies = workspace_.session_.ListBodies();
    const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const auto& each) { return each.id == bodyId; });
    std::pair<bool, bool> sides{false, false};
    for (int i = 0; f && body != bodies.end() && i < 8; ++i) {
        const auto& [low, high] = std::pair(body->bounds.min, body->bounds.max);
        const auto& [at, n, x] = f->plane;
        const double height = ((i & 1 ? high.x : low.x) - at.x) * n.x + ((i & 2 ? high.y : low.y) - at.y) * n.y + ((i & 4 ? high.z : low.z) - at.z) * n.z;
        sides.first = sides.first || height < -kNear;
        sides.second = sides.second || height > kNear;
    }
    return sides;
}

QComboBox* FeatureForm::ResultInputs(QComboBox* sketch, QComboBox* side, bool surfaces) {
    panel_.SetSection(ParameterDialog::Section::Output);
    auto* operation = panel_.AddChoice(QStringLiteral("operation"), Tr("Result:"), {Tr("New Solid: a body of its own")});
    const auto bodies = workspace_.session_.ListBodies();
    const auto offerSurface = [this, operation, sketch, surfaces]() {
        if (!surfaces) {
            return;
        }
        operation->addItem(Tr("New surface"));
        const int last = operation->count() - 1;
        // Open lines have no area, so they can only make a surface.
        const auto choose = [this, operation, sketch, last]() {
            if (IsOpenSketch(sketch)) {
                operation->setCurrentIndex(last);
            }
        };
        if (IsNew()) {
            choose();
        } else if (Whole(param::kSurface, 0) != 0) {
            operation->setCurrentIndex(last);
        }
        connect(sketch, &QComboBox::currentIndexChanged, operation, choose);
        OnRead([operation, last](FeatureNode& f) {
            if (operation->currentIndex() == last) {
                f.parameters[param::kSurface] = 1.0;
                f.targetBodyId.clear();
            } else {
                f.parameters.erase(param::kSurface);
            }
        });
    };
    if (bodies.empty()) {
        panel_.SetSection(ParameterDialog::Section::Behavior);
        OnRead([](FeatureNode& f) { f.targetBodyId.clear(); });
        offerSurface();
        AsIcons(operation, {"output-new-solid", "output-surface"});
        return operation;
    }
    operation->addItems({Tr("Join: add to a body"), Tr("Cut: take away from a body"), Tr("Intersect: keep the overlap with a body")});
    auto* body = panel_.AddChoice(QStringLiteral("body"), Tr("Body:"), {});
    for (const auto& each : bodies) {
        body->addItem(workspace_.NameOfPart(each.id), QString::fromStdString(each.id));
    }
    panel_.SetSection(ParameterDialog::Section::Behavior);
    if (IsNew()) {
        const auto place = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        if (const int on = place ? body->findData(QString::fromStdString(place->targetBodyId)) : -1; on >= 0) {
            body->setCurrentIndex(on);
            operation->setCurrentIndex(1); // A sketch on a face usually adds to that body.
        }
        if (side) {
            // A cut goes into the face that the sketch lies on. The direction stays when the body is there already.
            connect(operation, &QComboBox::currentIndexChanged, side, [this, sketch, body, side, turned = false](int index) mutable {
                if (side->currentIndex() > 1) {
                    return;
                }
                const bool takesAway = index == 2 || index == 3;
                const int now = side->currentIndex();
                const auto [behind, before] = SidesOfSketch(sketch, body->currentData().toString().toStdString());
                if (takesAway ? (now == 0 ? !before && behind : before && !behind) : std::exchange(turned, false)) {
                    side->setCurrentIndex(1 - now);
                    turned = takesAway;
                }
            });
        }
    } else if (!start_.targetBodyId.empty()) {
        body->setCurrentIndex(body->findData(QString::fromStdString(start_.targetBodyId)));
        operation->setCurrentIndex(start_.booleanOp == kernel::BooleanOp::Fuse  ? 1
                                   : start_.booleanOp == kernel::BooleanOp::Cut ? 2
                                                                                : 3);
    }
    OnChange([this, operation, body]() {
        panel_.SetShown(body, operation->currentIndex() > 0 && operation->currentIndex() <= 3);
    });
    OnRead([operation, body](FeatureNode& f) {
        const int index = operation->currentIndex();
        f.targetBodyId = index == 0 ? std::string() : body->currentData().toString().toStdString();
        f.booleanOp = index == 2   ? kernel::BooleanOp::Cut
                      : index == 3 ? kernel::BooleanOp::Common
                                   : kernel::BooleanOp::Fuse;
    });
    offerSurface();
    AsIcons(operation, {"output-new-solid", "union", "subtract", "intersect", "output-surface"});
    return operation;
}

// --- Patterns ---

PickField* FeatureForm::RepeatInputs() {
    // A pattern that starts from a selected hole most likely repeats that hole.
    QString wanted = workspace_.FocusedFeature();
    if (IsNew() && wanted.isEmpty() && (offered_.kind == Kind::Face || offered_.kind == Kind::Edge)) {
        wanted = workspace_.FeatureOfSelection();
    }
    auto* body = IsNew() ? TargetBodies(Tr("Select the bodies to repeat")) : TargetBody(Tr("Select a body"));
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* what = panel_.AddChoice(QStringLiteral("repeat"), Tr("Repeat:"), {Tr("The whole body"), Tr("Chosen features")});
    auto* list = panel_.AddList(QStringLiteral("features"), Tr("Features:"), false);
    panel_.SetSection(ParameterDialog::Section::Behavior);
    auto listed = std::make_shared<std::string>();
    const auto chosen = [list]() {
        std::vector<std::string> ids;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() == Qt::Checked) {
                ids.push_back(list->item(i)->data(Qt::UserRole).toString().toStdString());
            }
        }
        return ids;
    };
    const auto fill = [this, body, list, listed](const std::vector<std::string>& checked) {
        *listed = body->BodyId();
        list->clear();
        for (const auto& f : workspace_.session_.ListFeatures()) {
            if (!document::IsActive(f) || f.targetBodyId != *listed || !CanRepeat(f)) {
                continue;
            }
            auto* item = new QListWidgetItem(QString::fromStdString(f.name.empty() ? f.id : f.name));
            item->setData(Qt::UserRole, QString::fromStdString(f.id));
            item->setCheckState(std::find(checked.begin(), checked.end(), f.id) != checked.end() ? Qt::Checked : Qt::Unchecked);
            list->addItem(item);
        }
    };
    fill(IsNew() ? std::vector<std::string>{wanted.toStdString()} : start_.referenceFeatureIds);
    what->setCurrentIndex(chosen().empty() ? 0 : 1);
    OnChange([this, body, what, list, listed, fill]() {
        if (*listed != body->BodyId()) {
            fill({});
        }
        panel_.SetShown(list, what->currentIndex() == 1);
    });
    OnRead([this, body, what, chosen](FeatureNode& f) {
        f.referenceFeatureIds = what->currentIndex() == 1 ? chosen() : std::vector<std::string>{};
        alsoFor_.clear();
        if (const auto bodies = body->Ids(Kind::Body); IsNew() && what->currentIndex() == 0 && bodies.size() > 1) {
            f.targetBodyId = bodies.front(); // The rest get the same step.
            alsoFor_.assign(bodies.begin() + 1, bodies.end());
        }
    });
    return body;
}

QComboBox* FeatureForm::PlaneInputs(const QString& label, int fallback, bool sketches) {
    auto* plane = panel_.AddChoice(QStringLiteral("plane"), label, {Tr("YZ Plane"), Tr("XZ Plane"), Tr("XY Plane")});
    workspace_.AddReferences(plane, FeatureType::WorkPlane);
    if (sketches) {
        workspace_.AddReferences(plane, FeatureType::Sketch);
    }
    plane->addItem(Tr("A flat face"));
    const int onFace = plane->count() - 1;
    auto* face = ToolFace("planeFace", Tr("Plane face:"), Tr("Select a flat face"));
    if (!start_.toolFaceId.empty() || !face->items.empty()) {
        plane->setCurrentIndex(onFace);
    } else if (!start_.referenceFeatureId.empty()) {
        plane->setCurrentIndex(plane->findData(QString::fromStdString(start_.referenceFeatureId)));
    } else {
        plane->setCurrentIndex(Whole(param::kPlane, fallback));
    }
    OnChange([this, plane, face, onFace]() { panel_.SetShown(face->button, plane->currentIndex() == onFace); });
    OnRead([plane](FeatureNode& f) {
        f.referenceFeatureId = plane->currentData().toString().toStdString();
        if (plane->currentIndex() < 3) {
            f.parameters[param::kPlane] = plane->currentIndex();
        } else {
            f.parameters.erase(param::kPlane);
        }
    });
    return plane;
}

QComboBox* FeatureForm::AxisInputs(const char* name, const QString& label, bool workAxes) {
    auto* axis = panel_.AddChoice(QString::fromLatin1(name), label, {Tr("X Axis"), Tr("Y Axis"), Tr("Z Axis")});
    if (!workAxes) {
        axis->setCurrentIndex(Whole(param::kAxis, 2));
        OnRead([axis](FeatureNode& f) { f.parameters[param::kAxis] = axis->currentIndex(); });
        return axis;
    }
    workspace_.AddReferences(axis, FeatureType::WorkAxis);
    axis->addItem(Tr("The axis of a round face"));
    const int onFace = axis->count() - 1;
    auto* face = ToolFace("axisFace", Tr("Axis face:"), Tr("Select a round face"));
    if (!start_.toolFaceId.empty() || !face->items.empty()) {
        axis->setCurrentIndex(onFace);
    } else if (!start_.referenceFeatureId.empty()) {
        axis->setCurrentIndex(axis->findData(QString::fromStdString(start_.referenceFeatureId)));
    } else {
        axis->setCurrentIndex(Whole(param::kAxis, 2));
    }
    OnChange([this, axis, face, onFace]() { panel_.SetShown(face->button, axis->currentIndex() == onFace); });
    OnRead([axis](FeatureNode& f) {
        f.referenceFeatureId = axis->currentData().toString().toStdString();
        if (axis->currentIndex() < 3) {
            f.parameters[param::kAxis] = axis->currentIndex();
        } else {
            f.parameters.erase(param::kAxis);
        }
    });
    return axis;
}

void FeatureForm::DirectionInputs(int which, int fallbackCount) {
    const bool first = which == 0;
    const char* axisName = first ? param::kAxis : param::kAxis2;
    const auto index = static_cast<std::size_t>(which);
    auto* axis = panel_.AddChoice(QString::fromLatin1(axisName), first ? Tr("1st direction:") : Tr("2nd direction:"),
                                  {Tr("X Axis"), Tr("Y Axis"), Tr("Z Axis"), Tr("Along an edge")});
    auto* edge = Pick(first ? "edge1" : "edge2", first ? Tr("1st edge:") : Tr("2nd edge:"), Tr("Select a straight edge"), {Kind::Edge});
    if (index < start_.targetEdgeIds.size() && !start_.targetEdgeIds[index].empty()) {
        Fill(edge, Kind::Edge, start_.targetBodyId, {start_.targetEdgeIds[index]});
        axis->setCurrentIndex(3);
    } else {
        axis->setCurrentIndex(edge->items.empty() ? Whole(axisName, which) : 3);
    }
    Count(first ? param::kCountX : param::kCountY, first ? "countX" : "countY", Tr("Count:"), fallbackCount);
    Length(first ? param::kSpacingX : param::kSpacingY, first ? "spacingX" : "spacingY", Tr("Distance:"), 50.0);
    AsIcons(Choice(first ? param::kTotal : param::kTotal2, first ? "total" : "total2", Tr("Distance is:"), {Tr("From one copy to the next"), Tr("Over the whole row")}, 0),
            {"spacing-each", "spacing-total"});
    Check(first ? param::kBothSides : param::kBothSides2, first ? "bothSides" : "bothSides2", Tr("To both sides of the original"));
    OnChange([this, axis, edge]() { panel_.SetShown(edge->button, axis->currentIndex() == 3); });
    OnRead([axis, edge, axisName, index](FeatureNode& f) {
        f.targetEdgeIds.resize(2);
        f.targetEdgeIds[index] = edge->shown ? edge->FirstId() : std::string();
        if (axis->currentIndex() < 3) {
            f.parameters[axisName] = axis->currentIndex();
        } else {
            f.parameters.erase(axisName);
        }
    });
}

void FeatureForm::SkipInputs(std::function<std::vector<std::pair<int, QString>>()> copies) {
    constexpr std::size_t kMostRows = 500; // More would take long to fill in, and nobody reads them.
    auto* some = panel_.AddCheck(QStringLiteral("leaveOut"), Tr("Leave out single copies"), !start_.skippedCopies.empty());
    auto* list = panel_.AddList(QStringLiteral("copies"), Tr("Copies to make:"), false);
    auto skipped = std::make_shared<std::vector<int>>(start_.skippedCopies); // Also of copies that are not there now
    OnChange([=, this]() {
        for (int i = 0; i < list->count(); ++i) {
            const int number = list->item(i)->data(Qt::UserRole).toInt();
            std::erase(*skipped, number);
            if (list->item(i)->checkState() != Qt::Checked) {
                skipped->push_back(number);
            }
        }
        auto wanted = some->isChecked() ? copies() : std::vector<std::pair<int, QString>>();
        if (wanted.size() > kMostRows) {
            wanted.resize(kMostRows);
        }
        bool same = wanted.size() == static_cast<std::size_t>(list->count());
        for (std::size_t i = 0; same && i < wanted.size(); ++i) {
            same = list->item(static_cast<int>(i))->data(Qt::UserRole).toInt() == wanted[i].first;
        }
        if (!same && some->isChecked()) {
            list->clear();
            for (const auto& [number, name] : wanted) {
                auto* item = new QListWidgetItem(name);
                item->setData(Qt::UserRole, number);
                const bool isOut = std::find(skipped->begin(), skipped->end(), number) != skipped->end();
                item->setCheckState(isOut ? Qt::Unchecked : Qt::Checked);
                list->addItem(item);
            }
        }
        panel_.SetShown(list, some->isChecked());
    });
    OnRead([some, skipped](FeatureNode& f) {
        f.skippedCopies = some->isChecked() ? *skipped : std::vector<int>();
        std::sort(f.skippedCopies.begin(), f.skippedCopies.end());
    });
}

void FeatureForm::SkipInputs(const ValueBox* count) {
    SkipInputs([this, count]() {
        std::vector<std::pair<int, QString>> copies;
        for (int i = 1; i < static_cast<int>(std::lround(count->value())); ++i) {
            copies.push_back({document::PatternCopy(i), Tr("Copy %1").arg(i)});
        }
        return copies;
    });
}

} // namespace spark3d::ui::desktop
