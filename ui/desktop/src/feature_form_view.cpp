// What a command shows in the 3D view: the areas of a sketch to click, and arrows to drag with a
// number box beside them. See feature_form.hpp.
#include "feature_form.hpp"
#include "panel_presets.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using kernel::Vec3;
using viewport::Handle;

namespace {

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Along(const Vec3& from, const Vec3& way, double t) {
    return {from.x + way.x * t, from.y + way.y * t, from.z + way.z * t};
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
/// `a` with a length of one, or nothing when it has none.
std::optional<Vec3> UnitOf(const Vec3& a) {
    const double length = std::sqrt(Dot(a, a));
    return length > 1.0e-9 ? std::optional(Vec3{a.x / length, a.y / length, a.z / length}) : std::nullopt;
}
Vec3 InSpace(const kernel::Plane3& plane, const kernel::Vec2& p) {
    return Along(Along(plane.origin, plane.xDir, p.u), Cross(plane.normal, plane.xDir), p.v);
}
Handle ArrowAt(const Vec3& origin, const Vec3& direction, double value) {
    Handle handle;
    handle.origin = origin;
    handle.direction = direction;
    handle.value = value;
    return handle;
}

} // namespace

bool FeatureForm::Build() {
    if (!AddInputs()) {
        return false;
    }
    if (IsNew() && !pull_) {
        KeepWhenRepeated(panel_, QString::fromStdString(document::FeatureTypeName(start_.type)));
    }
    if (OnDesktop() && !pull_ && !panel_.findChildren<ValueBox*>().isEmpty()) {
        panel_.AddOnTop(new PresetRow(panel_, QString::fromStdString(document::FeatureTypeName(start_.type))));
    }
    if (HasArrows() && workspace_.viewport_) {
        connect(workspace_.viewport_, &viewport::ViewportWidget::HandleDragged, this, &FeatureForm::DragArrow);
    }
    if (OnDesktop() && workspace_.viewport_) {
        auto* view = workspace_.viewport_;
        connect(view, &viewport::ViewportWidget::CameraChanged, this, &FeatureForm::PlaceArrows);
        view->installEventFilter(this); // The model also moves on the screen when the view changes its size.
        workspace_.typeValue_ = [this](const QKeyEvent& key) { return TypeValue(key); };
    }
    return true;
}

bool FeatureForm::OnDesktop() const {
    return !workspace_.OnTablet();
}

bool FeatureForm::HasArrows() const {
    return OnDesktop() || pointNet_;
}

// --- Areas of a sketch ---

/// The choice of the areas of a sketch
class AreaPicks final : public QObject {
public:
    AreaPicks(FeatureForm& form, QComboBox* sketch) : QObject(&form.panel_), form_(form), sketch_(sketch) {}

    PickField* Run();

private:
    std::string Current();
    void Find(const std::string& id);
    void Show();
    /// What is chosen without a click
    void Choose(bool stored);
    void FollowSketch();

    FeatureForm& form_;
    QComboBox* sketch_;
    PickField* field_ = nullptr;
};

PickField* AreaPicks::Run() {
    if (!form_.OnDesktop()) {
        return nullptr;
    }
    for (int i = 0; i < sketch_->count(); ++i) {
        if (const auto id = sketch_->itemData(i).toString().toStdString(); id == Current() || !form_.workspace_.IsSketchUsed(id, form_.start_.id)) {
            Find(id);
        }
    }
    Show();

    field_ = form_.panel_.AddPickField(QStringLiteral("profiles"), form_.Tr("Profiles:"),
                                       {nullptr, form_.Tr("Click the areas to use"), {FeatureForm::Kind::Area}, true, false, false, true, {}});
    FollowSketch();
    return field_;
}

std::string AreaPicks::Current() {
    return sketch_->currentData().toString().toStdString();
}

void AreaPicks::Find(const std::string& id) {
    if (form_.areas_.contains(id)) {
        return;
    }
    const auto f = form_.workspace_.session_.GetFeature(id);
    if (f && f->sketch) {
        if (auto found = document::AreasOf(*f->sketch, f->plane)) {
            form_.areas_[id] = std::move(found.value);
        }
    }
}

void AreaPicks::Show() {
    if (!form_.workspace_.viewport_) {
        return;
    }
    std::vector<viewport::AreaGeometry> all;
    for (const auto& [id, areas] : form_.areas_) {
        for (std::size_t i = 0; i < areas.size(); ++i) {
            all.push_back({id, static_cast<int>(i), areas[i].face});
        }
    }
    form_.workspace_.viewport_->SetAreas(all);
}

void AreaPicks::Choose(bool stored) {
    const auto known = form_.areas_.find(Current());
    const auto f = form_.workspace_.session_.GetFeature(Current());
    std::vector<viewport::SelectionInfo> items;
    if (known != form_.areas_.end() && f) {
        const auto& areas = known->second;
        const auto add = [&](int index) { items.push_back(viewport::AreaItem(known->first, index)); };
        if (stored && form_.start_.areas.empty()) {
            for (std::size_t i = 0; i < areas.size(); ++i) {
                if (areas[i].filled) {
                    add(static_cast<int>(i));
                }
            }
        } else if (stored) {
            for (const auto& ref : form_.start_.areas) {
                if (const int index = document::FindArea(areas, f->plane, ref); index >= 0) {
                    add(index);
                }
            }
        } else if (areas.size() == 1) {
            add(0);
        } else if (f->sketch->curves.empty()) {
            for (std::size_t i = 0; i < areas.size(); ++i) {
                if (areas[i].filled) {
                    add(static_cast<int>(i)); // The letters of a text
                }
            }
        }
    }
    const bool wasActive = form_.panel_.ActiveField() == field_;
    form_.panel_.SetItems(field_, std::move(items));
    if (wasActive || field_->items.empty()) {
        form_.panel_.Activate(field_);
    }
}

void AreaPicks::FollowSketch() {
    Choose(!form_.IsNew());
    QObject::connect(sketch_, &QComboBox::currentIndexChanged, field_->button, [this]() {
        if (field_->BodyId() != Current()) {
            Find(Current());
            Show();
            Choose(false);
        }
    });
    auto seen = std::make_shared<std::string>(field_->BodyId()); // The sketch of the areas after the last change
    form_.OnChange([=, this]() {
        const bool clicked = *seen != field_->BodyId(); // Otherwise the user chose another sketch in the list.
        *seen = field_->BodyId();
        const int at = field_->items.empty() ? -1 : sketch_->findData(QString::fromStdString(field_->BodyId()));
        if (clicked && at >= 0 && at != sketch_->currentIndex()) {
            sketch_->setCurrentIndex(at); // The user clicked an area of another sketch.
        }
        const auto* result = form_.panel_.findChild<QComboBox*>(QStringLiteral("operation"));
        const bool isSurface = result && result->currentText() == form_.Tr("New surface");
        const auto known = form_.areas_.find(Current());
        const bool hasAreas = known != form_.areas_.end() && !known->second.empty() && !isSurface; // An open line has none.
        form_.panel_.SetShown(field_->button, hasAreas);
        form_.panel_.SetShown(sketch_, !hasAreas || sketch_->count() > 1);
    });
    const auto before = field_->items;
    form_.OnRead([=, this](FeatureNode& f) {
        const auto known = form_.areas_.find(f.referenceFeatureId);
        if (!field_->shown || known == form_.areas_.end() || known->second.size() < 2) {
            f.areas.clear(); // The whole sketch
            return;
        }
        if (!form_.IsNew() && field_->items == before) {
            return;
        }
        f.areas.clear();
        const auto sketched = form_.workspace_.session_.GetFeature(f.referenceFeatureId);
        const auto letters = std::count_if(known->second.begin(), known->second.end(), [](const auto& area) { return area.filled; });
        if (sketched && sketched->sketch && sketched->sketch->curves.empty() &&
            static_cast<std::ptrdiff_t>(field_->items.size()) == letters &&
            std::all_of(field_->items.begin(), field_->items.end(), [&](const auto& item) {
                return known->second.at(static_cast<std::size_t>(item.occtIndex)).filled;
            })) {
            return; // The whole text, also after its words change
        }
        for (const auto& item : field_->items) {
            f.areas.push_back(known->second.at(static_cast<std::size_t>(item.occtIndex)).ref);
        }
    });
}

PickField* FeatureForm::Areas(QComboBox* sketch) {
    return (new AreaPicks(*this, sketch))->Run();
}

std::optional<Vec3> FeatureForm::MiddleOfAreas(const QComboBox* sketch, const PickField* areas) const {
    const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
    if (!f || !f->sketch) {
        return std::nullopt;
    }
    const auto known = areas_.find(f->id);
    const document::SketchArea* largest = nullptr;
    if (areas && areas->shown && known != areas_.end()) {
        for (const auto& item : areas->items) {
            const auto& area = known->second.at(static_cast<std::size_t>(item.occtIndex));
            if (!largest || area.size > largest->size) {
                largest = &area;
            }
        }
    }
    if (largest) {
        return InSpace(f->plane, largest->ref.inside);
    }
    const auto profile = document::ProfileOf(*f->sketch);
    if (profile.empty() || profile.front().points.empty()) {
        return std::nullopt;
    }
    return InSpace(f->plane, profile.front().points.front()); // Of an open line
}

// --- Arrows ---

void FeatureForm::AddArrow(const char* id, ValueBox* box, std::function<std::optional<Handle>()> place,
                           std::function<void(double)> set) {
    arrows_.push_back({id, box, nullptr, std::move(place), std::move(set)});
}

std::optional<kernel::FaceInfo> FeatureForm::InfoOf(const PickField* face) const {
    if (face->items.empty() || face->items.back().kind != Kind::Face) {
        return std::nullopt;
    }
    for (const auto& f : workspace_.session_.ListFaces(face->BodyId())) {
        if (f.id == face->FirstId()) {
            return f.info;
        }
    }
    return std::nullopt;
}

void FeatureForm::ArrowOnFace(const char* id, ValueBox* box, const PickField* face, double turn) {
    ArrowOnFace(id, box, face, [turn]() { return turn; });
}

void FeatureForm::ArrowOnFace(const char* id, ValueBox* box, const PickField* face, const std::function<double()>& turnNow) {
    AddArrow(id, box, [this, box, face, turnNow]() -> std::optional<Handle> {
        const auto info = InfoOf(face);
        const double turn = turnNow();
        if (!info || turn == 0.0) {
            return std::nullopt;
        }
        return ArrowAt(info->centroid, {info->normal.x * turn, info->normal.y * turn, info->normal.z * turn}, box->value());
    });
}

void FeatureForm::ArrowsAlongAxes(const std::array<ValueBox*, 3>& boxes, const std::function<std::optional<Vec3>()>& from) {
    constexpr std::array<Vec3, 3> kAxes{Vec3{1.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0}, Vec3{0.0, 0.0, 1.0}};
    constexpr std::array<const char*, 3> kNames{"x", "y", "z"};
    for (std::size_t i = 0; i < 3; ++i) {
        AddArrow(kNames[i], boxes[i], [=]() -> std::optional<Handle> {
            auto at = from();
            if (!at) {
                return std::nullopt;
            }
            // Each arrow starts where the others have moved it.
            for (std::size_t other = 0; other < 3; ++other) {
                if (other != i) {
                    at = Along(*at, kAxes[other], boxes[other]->value());
                }
            }
            return ArrowAt(*at, kAxes[i], boxes[i]->value());
        });
    }
}

void FeatureForm::ArrowAtEdge(const char* id, ValueBox* box, const PickField* edges) {
    AddArrow(id, box, [this, box, edges]() -> std::optional<Handle> {
        const auto chosen = std::find_if(edges->items.begin(), edges->items.end(), [](const auto& item) { return item.kind == Kind::Edge; });
        const auto bounds = workspace_.session_.GetBodyBoundingBox(edges->BodyId());
        if (chosen == edges->items.end() || !bounds) {
            return std::nullopt;
        }
        for (const auto& edge : workspace_.session_.ListEdges(chosen->bodyId)) {
            if (edge.id != chosen->subId) {
                continue;
            }
            const Vec3 at = edge.info.closed ? edge.info.start : edge.info.midpoint;
            const Vec3 middle{0.5 * (bounds.value.min.x + bounds.value.max.x), 0.5 * (bounds.value.min.y + bounds.value.max.y),
                              0.5 * (bounds.value.min.z + bounds.value.max.z)};
            Vec3 way = Along(at, middle, -1.0);
            if (const auto line = UnitOf(Along(edge.info.end, edge.info.start, -1.0))) {
                way = Along(way, *line, -Dot(way, *line)); // Square to the edge
            }
            Handle handle = ArrowAt(at, UnitOf(way).value_or(Vec3{0.0, 0.0, 1.0}), box->value());
            handle.atOrigin = true;
            return handle;
        }
        return std::nullopt;
    });
}

std::optional<Handle> FeatureForm::AroundAxis(const kernel::Axis3& axis, const Vec3& from, double degrees) {
    const auto way = UnitOf(axis.direction);
    if (!way) {
        return std::nullopt;
    }
    Handle handle;
    handle.kind = Handle::Kind::Angle;
    handle.direction = *way;
    handle.origin = Along(axis.origin, *way, Dot(Along(from, axis.origin, -1.0), *way));
    handle.arm = Along(from, handle.origin, -1.0);
    handle.value = degrees;
    return UnitOf(handle.arm) ? std::optional(handle) : std::nullopt;
}

Handle FeatureForm::OnPlane(const kernel::Plane3& plane, double u, double v, int along) {
    const Vec3 across = Cross(plane.normal, plane.xDir);
    const Vec3 down{-plane.normal.x, -plane.normal.y, -plane.normal.z};
    return ArrowAt(InSpace(plane, {u, v}), along < 0 ? down : along == 0 ? plane.xDir : across, 0.0);
}

std::optional<Vec3> FeatureForm::MiddleOfBody(const PickField* body) const {
    const auto bounds = workspace_.session_.GetBodyBoundingBox(body->BodyId());
    if (body->items.empty() || !bounds) {
        return std::nullopt;
    }
    return Vec3{0.5 * (bounds.value.min.x + bounds.value.max.x), 0.5 * (bounds.value.min.y + bounds.value.max.y),
                0.5 * (bounds.value.min.z + bounds.value.max.z)};
}

void FeatureForm::AsIcons(QComboBox* choice, const QStringList& icons) {
    if (OnDesktop()) {
        panel_.ShowAsIcons(choice, icons);
    }
}

void FeatureForm::ExtrudeArrows(QComboBox* sketch, const PickField* areas, QComboBox* side,
                                QComboBox* result, ValueBox* distance, ValueBox* second,
                                const std::function<double()>& lift) {
    using document::ExtrudeSide;
    const auto at = [side](ExtrudeSide wanted) { return side->currentIndex() == static_cast<int>(wanted); };
    // The way that the user goes decides between adding and cutting, until the user says which.
    auto predicts = std::make_shared<bool>(IsNew());
    connect(result, &QComboBox::activated, &panel_, [predicts]() { *predicts = false; });
    const auto predict = [this, sketch, result, predicts, at]() {
        const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        const int now = result->currentIndex();
        if (*predicts && f && !f->targetBodyId.empty() && (now == 1 || now == 2) &&
            (at(ExtrudeSide::AlongNormal) || at(ExtrudeSide::AgainstNormal))) {
            result->setCurrentIndex(at(ExtrudeSide::AgainstNormal) ? 2 : 1);
        }
    };
    connect(side, &QComboBox::activated, &panel_, predict);
    const auto turn = [side, predict](bool against) {
        side->setCurrentIndex(static_cast<int>(against ? ExtrudeSide::AgainstNormal : ExtrudeSide::AlongNormal));
        predict();
    };
    const auto normal = [this, sketch]() {
        const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        return f ? f->plane.normal : Vec3{0.0, 0.0, 1.0};
    };
    const auto from = [this, sketch, areas, normal, lift]() {
        const auto middle = MiddleOfAreas(sketch, areas);
        return middle ? std::optional(Along(*middle, normal(), lift())) : std::nullopt;
    };
    AddArrow("distance", distance, [=]() -> std::optional<Handle> {
        const auto start = from();
        if (!start) {
            return std::nullopt;
        }
        Handle handle = ArrowAt(*start, normal(), at(ExtrudeSide::AgainstNormal) ? -distance->value() : distance->value());
        handle.travel = at(ExtrudeSide::BothSides) ? 0.5 : 1.0;
        return handle;
    }, [=](double value) {
        if (at(ExtrudeSide::AlongNormal) || at(ExtrudeSide::AgainstNormal)) {
            turn(value < 0.0);
            distance->setValue(std::abs(value));
        } else {
            distance->setValue(value);
        }
    });
    AddArrow("distance2", second, [=]() -> std::optional<Handle> {
        const auto start = from();
        const Vec3 n = normal();
        return start ? std::optional(ArrowAt(*start, {-n.x, -n.y, -n.z}, second->value())) : std::nullopt;
    });
    AddArrow("direction", nullptr, [=]() -> std::optional<Handle> {
        const auto start = from();
        if (!start || !distance->isHidden() || at(ExtrudeSide::BothSides) || at(ExtrudeSide::TwoDistances)) {
            return std::nullopt;
        }
        Handle handle = ArrowAt(*start, normal(), at(ExtrudeSide::AgainstNormal) ? -1.0 : 1.0);
        handle.atOrigin = true;
        return handle;
    }, [=](double value) {
        if ((value < 0.0) != at(ExtrudeSide::AgainstNormal)) {
            turn(value < 0.0);
        }
    });
}

void FeatureForm::PlaceArrows() {
    auto* view = workspace_.viewport_;
    if (!view || !HasArrows() || arrows_.empty()) {
        return;
    }
    std::vector<Handle> handles;
    for (const auto& arrow : arrows_) {
        if ((arrow.box && arrow.box->isHidden()) || !panel_.IsComplete()) {
            continue;
        }
        if (auto handle = arrow.place()) {
            handle->id = arrow.id;
            handles.push_back(std::move(*handle));
        }
    }
    view->SetHandles(handles);
    const auto isDrawn = [&](const Arrow& arrow) {
        return arrow.box && std::any_of(handles.begin(), handles.end(), [&](const auto& handle) { return handle.id == arrow.id; });
    };
    if (std::none_of(arrows_.begin(), arrows_.end(), [&](const auto& a) { return a.id == shownArrow_ && isDrawn(a); })) {
        const auto first = std::find_if(arrows_.begin(), arrows_.end(), isDrawn);
        shownArrow_ = first == arrows_.end() ? std::string() : first->id;
    }
    for (auto& arrow : arrows_) {
        const auto at = arrow.id == shownArrow_ ? view->HandlePoint(arrow.id) : std::nullopt;
        if (!at) {
            if (arrow.beside) {
                arrow.beside->hide();
            }
            continue;
        }
        if (!arrow.beside) {
            auto* box = new ValueBox(workspace_.FormulaEvaluator(), workspace_.viewportHost_);
            box->setObjectName(QStringLiteral("handleValue"));
            box->setDecimals(arrow.box->decimals());
            if (arrow.box->suffix().trimmed() == QLatin1String("deg")) {
                box->setSuffix(arrow.box->suffix());
            } else {
                box->ShowAsLength(panel_.Unit());
            }
            box->setRange(arrow.box->minimum(), arrow.box->maximum());
            box->setFixedWidth(96);
            box->setFocusPolicy(Qt::ClickFocus);
            box->installEventFilter(this);
            auto* own = arrow.box;
            connect(box, &QDoubleSpinBox::valueChanged, this, [this, box, own](double value) {
                if (copying_) {
                    return;
                }
                copying_ = true;
                if (const QString formula = box->Formula(); formula.isEmpty()) {
                    own->setValue(value);
                } else {
                    own->SetFormula(formula);
                }
                copying_ = false;
            });
            arrow.beside = box;
        }
        auto* box = arrow.beside.data();
        if (!copying_ && !(box->hasFocus() && box->value() == arrow.box->value())) {
            copying_ = true;
            if (const QString formula = arrow.box->Formula(); formula.isEmpty()) {
                box->setValue(arrow.box->value());
            } else if (box->Formula() != formula) {
                box->SetFormula(formula);
            }
            copying_ = false;
        }
        // On the side that the arrow points to, so that it hides neither the arrow nor where it starts
        const auto shown = std::find_if(handles.begin(), handles.end(), [&](const auto& handle) { return handle.id == arrow.id; });
        const auto start = viewport::ProjectToScreen(view->CaptureCameraState(), view->width(), view->height(), shown->origin);
        const bool pointsLeft = start && at->x() < start->x - 8.0;
        const QPoint place = view->mapTo(workspace_.viewportHost_, at->toPoint()) + QPoint(pointsLeft ? -30 - box->width() : 30, 8);
        const QWidget* host = workspace_.viewportHost_;
        box->move(std::clamp(place.x(), 0, std::max(0, host->width() - box->width())),
                  std::clamp(place.y(), 0, std::max(0, host->height() - box->height())));
        if (box->isHidden()) {
            box->show();
            box->raise();
            panel_.raise();
        }
    }
}

void FeatureForm::DragArrow(const std::string& id, double value, double pixel, bool done) {
    const auto arrow = std::find_if(arrows_.begin(), arrows_.end(), [&](const auto& a) { return a.id == id; });
    if (arrow == arrows_.end()) {
        return;
    }
    shownArrow_ = arrow->box ? id : shownArrow_;
    dragging_ = !done;
    // A round number in the unit that the user reads
    const bool isAngle = arrow->box && arrow->box->suffix().trimmed() == QLatin1String("deg");
    const double unit = isAngle ? 1.0 : document::MillimetersIn(panel_.Unit());
    const auto* chosen = isAngle ? angleStep_ : lengthStep_;
    const double step = chosen && chosen->value() > 0.0 ? chosen->value() : viewport::DragStep(pixel / unit) * unit;
    const double rounded = std::round(value / step) * step;
    if (arrow->set) {
        arrow->set(rounded);
    } else {
        arrow->box->setValue(rounded);
    }
    if (done) {
        Changed(); // The preview may have skipped the last step.
    }
}

bool FeatureForm::TypeValue(const QKeyEvent& key) {
    const auto arrow = std::find_if(arrows_.begin(), arrows_.end(), [&](const auto& a) { return a.id == shownArrow_; });
    if (arrow == arrows_.end() || !arrow->beside || arrow->beside->isHidden() || key.text().size() != 1 ||
        (key.modifiers() & (Qt::ControlModifier | Qt::AltModifier)) != 0) {
        return false;
    }
    const QChar letter = key.text().front();
    if (!letter.isDigit() && letter != QLatin1Char('.') && letter != QLatin1Char(',') && letter != QLatin1Char('-')) {
        return false;
    }
    arrow->beside->setFocus();
    arrow->beside->selectAll();
    QKeyEvent typed(QEvent::KeyPress, key.key(), key.modifiers(), key.text());
    QCoreApplication::sendEvent(arrow->beside, &typed);
    return true;
}

bool FeatureForm::eventFilter(QObject* watched, QEvent* event) {
    if (watched == workspace_.viewport_) {
        if (event->type() == QEvent::Resize) {
            QTimer::singleShot(0, this, &FeatureForm::PlaceArrows); // The area around the view may still follow.
        }
        return QObject::eventFilter(watched, event);
    }
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride) {
        return QObject::eventFilter(watched, event);
    }
    const int key = static_cast<const QKeyEvent*>(event)->key();
    const bool accepts = key == Qt::Key_Return || key == Qt::Key_Enter;
    if (!accepts && key != Qt::Key_Escape && key != Qt::Key_Tab) {
        return QObject::eventFilter(watched, event);
    }
    event->accept();
    if (event->type() == QEvent::ShortcutOverride) {
        return true;
    }
    if (key == Qt::Key_Tab) {
        // On to the next arrow that has a box
        const auto now = std::find_if(arrows_.begin(), arrows_.end(), [&](const auto& a) { return a.id == shownArrow_; });
        for (std::size_t i = 1; now != arrows_.end() && i <= arrows_.size(); ++i) {
            const auto& next = arrows_[(static_cast<std::size_t>(now - arrows_.begin()) + i) % arrows_.size()];
            if (next.box && !next.box->isHidden() && next.place()) {
                shownArrow_ = next.id;
                PlaceArrows();
                next.beside->setFocus();
                next.beside->selectAll();
                break;
            }
        }
    } else if (accepts) {
        static_cast<ValueBox*>(watched)->interpretText();
        panel_.accept();
    } else {
        panel_.reject();
    }
    return true;
}

} // namespace spark3d::ui::desktop
