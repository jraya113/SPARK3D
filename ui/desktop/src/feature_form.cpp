#include "feature_form.hpp"

#include "spark3d/document/hole_place.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/viewport/camera_math.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QGuiApplication>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

namespace {

constexpr int kPreviewDelayMs = 120;
constexpr int kLongestDelayMs = 1200;
constexpr int kWaitMs = 400; // The pointer shows that a preview takes longer than this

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
        const QString why = Tr("This takes a while to calculate. Press OK to see the result.");
        panel_.SetHint(why); // A tablet has no status bar.
        panel_.SetMessage({});
        emit workspace_.StatusMessage(why);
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
    std::vector<FeatureNode> others = alsoMake_;
    for (const auto& body : alsoFor_) {
        others.push_back(feature);
        others.back().targetBodyId = body;
    }
    for (std::size_t i = 0; preview && i < others.size(); ++i) {
        auto more = workspace_.session_.PreviewFeature(others[i]);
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

} // namespace spark3d::ui::desktop
