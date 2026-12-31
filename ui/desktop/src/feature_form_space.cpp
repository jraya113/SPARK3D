// The inputs of 3D sketches: lines drawn anywhere in space, helixes, lines laid on faces, and lines
// where shapes cross.
#include "feature_form.hpp"
#include "spark3d/kernel/bridge_curve.hpp"
#include "spark3d/kernel/space_curves.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/space_editor.hpp"
#endif

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::SpaceCurveKind;
using document::SpaceRule;
using document::SpaceSource;
using kernel::Vec3;
using viewport::ScreenPoint;

#ifdef SPARK3D_HAS_SKETCH

namespace {

enum Tool { kSelect, kLine, kSpline };

constexpr double kNearPoint = 9.0; // Pixels
constexpr double kNearLine = 6.0;
constexpr int kEdgeSteps = 200;

double& Part(Vec3& v, int axis) {
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}

double Distance(const ScreenPoint& a, const ScreenPoint& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

double Distance(const ScreenPoint& p, const ScreenPoint& a, const ScreenPoint& b) {
    const double length = (b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y);
    const double t = length > 0.0 ? std::clamp(((p.x - a.x) * (b.x - a.x) + (p.y - a.y) * (b.y - a.y)) / length, 0.0, 1.0) : 0.0;
    return Distance(p, {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)});
}

/// Points along one line of the sketch.
std::vector<std::vector<Vec3>> Drawn(document::SpaceSketch sketch, int curve) {
    for (auto& c : sketch.curves) {
        c.construction = c.id != curve;
    }
    for (auto& p : sketch.points) {
        p.bend = 0.0;
    }
    const auto shape = document::CurvesOf(sketch);
    return shape ? kernel::SampleEdges(shape.value) : std::vector<std::vector<Vec3>>{};
}

} // namespace

/// A 3D sketch while the user draws and changes it.
class FeatureForm::SpaceDrawing final : public QObject {
public:
    explicit SpaceDrawing(FeatureForm& form);
    ~SpaceDrawing() override;

private:
    using Error = sketch::SpaceEditor::Error;

    [[nodiscard]] QString Tr(const char* text) const { return DesktopWorkspace::tr(text); }
    [[nodiscard]] viewport::ViewportWidget* View() const { return form_.workspace_.viewport_; }
    [[nodiscard]] SpaceCurveKind Kind() const { return tool_->currentIndex() == kSpline ? SpaceCurveKind::Spline : SpaceCurveKind::Line; }
    [[nodiscard]] const document::SpacePoint* ChosenPoint() const;
    [[nodiscard]] const document::SpaceConstraint* ChosenSize() const;
    [[nodiscard]] std::vector<int> ChosenCurves() const;

    /// Shows what a change did, or why there was none.
    void After(const Error& error);
    void Refresh();
    void FillList();
    void FillBoxes();
    void ShowInputs();
    void ShowGuides();
    void AddTyped();
    void AddRule();
    void MoveTo(int axis, double value);

    void Click(double x, double y);
    void Toggle(int id);
    [[nodiscard]] int PointAt(const ScreenPoint& at) const;
    [[nodiscard]] int CurveAt(const ScreenPoint& at) const;
    [[nodiscard]] std::optional<ScreenPoint> OnScreen(const Vec3& p) const;
    /// A place on an edge or a corner of a body there.
    [[nodiscard]] std::optional<std::pair<document::EdgeAnchor, Vec3>> AnchorAt(const ScreenPoint& at);
    [[nodiscard]] std::optional<Vec3> PlaceAt(const ScreenPoint& at);

    FeatureForm& form_;
    sketch::SpaceEditor editor_;
    std::vector<int> chosen_; // In the order in which the user chose them
    bool filling_ = false;    // The inputs follow the sketch, and not the other way round
    bool dragged_ = false;    // An arrow has moved the point already

    QComboBox* tool_ = nullptr;
    QComboBox* plane_ = nullptr;
    std::array<ValueBox*, 3> next_{};
    QCheckBox* relative_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* end_ = nullptr;
    QPushButton* undo_ = nullptr;
    QListWidget* list_ = nullptr;
    std::array<ValueBox*, 3> at_{};
    ValueBox* bend_ = nullptr;
    QCheckBox* fixed_ = nullptr;
    QCheckBox* construction_ = nullptr;
    QComboBox* rule_ = nullptr;
    QPushButton* addRule_ = nullptr;
    ValueBox* length_ = nullptr;
    ValueBox* angle_ = nullptr;
    QPushButton* delete_ = nullptr;
};

FeatureForm::SpaceDrawing::SpaceDrawing(FeatureForm& form)
    : form_(form), editor_(form.start_.space ? *form.start_.space : document::SpaceSketch{}) {
    auto& panel = form_.panel_;
    const auto length = [&](const char* name, const QString& label, double least = -kReach) {
        return panel.AddLength(QString::fromLatin1(name), label, 0.0, least, kReach);
    };
    tool_ = panel.AddChoice(QStringLiteral("tool"), Tr("Tool:"), {Tr("Select and change"), Tr("Draw lines"), Tr("Draw a spline")});
    tool_->setCurrentIndex(form_.IsNew() ? kLine : kSelect);
    form_.AsIcons(tool_, {"select", "line", "spline"});
    plane_ = panel.AddChoice(QStringLiteral("clickPlane"), Tr("Click on:"), {Tr("XY Plane"), Tr("XZ Plane"), Tr("YZ Plane")});
    plane_->setToolTip(Tr("For clicks in empty space. The plane goes through the last point. Clicks on a body land on the body itself"));
    form_.AsIcons(plane_, {"plane-xy", "plane-xz", "plane-yz"});
    next_ = {length("nextX", Tr("Next point X:")), length("nextY", Tr("Next point Y:")), length("nextZ", Tr("Next point Z:"))};
    relative_ = panel.AddCheck(QStringLiteral("relative"), Tr("Measured from the last point"), true);
    add_ = panel.AddButton(QStringLiteral("addPoint"), Tr("Add Point"));
    end_ = panel.AddButton(QStringLiteral("endLine"), Tr("Start Somewhere Else"));
    list_ = panel.AddList(QStringLiteral("items"), Tr("Points, lines and constraints:"), false);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    at_ = {length("atX", Tr("X:")), length("atY", Tr("Y:")), length("atZ", Tr("Z:"))};
    bend_ = length("bend", Tr("Corner radius:"), 0.0);
    fixed_ = panel.AddCheck(QStringLiteral("fixed"), Tr("Stays in place"), false);
    construction_ = panel.AddCheck(QStringLiteral("construction"), Tr("Construction line"), false);
    rule_ = panel.AddChoice(QStringLiteral("rule"), Tr("Constraint:"),
                            {Tr("Along X"), Tr("Along Y"), Tr("Along Z"), Tr("Parallel"), Tr("At a right angle"), Tr("Equally long"),
                             Tr("Length"), Tr("Angle"), Tr("Smooth join")});
    addRule_ = panel.AddButton(QStringLiteral("addRule"), Tr("Add Constraint"));
    length_ = length("ruleLength", Tr("Length:"), 0.001);
    angle_ = panel.AddAngle(QStringLiteral("ruleAngle"), Tr("Angle:"), 90.0, 0.0, 180.0);
    delete_ = panel.AddButton(QStringLiteral("deleteItems"), Tr("Delete"));
    undo_ = panel.AddButton(QStringLiteral("undoStep"), Tr("Undo the Last Step"));

    connect(tool_, &QComboBox::currentIndexChanged, this, [this]() {
        editor_.EndLine();
        chosen_.clear();
        Refresh();
    });
    connect(add_, &QPushButton::clicked, this, &SpaceDrawing::AddTyped);
    connect(end_, &QPushButton::clicked, this, [this]() {
        editor_.EndLine();
        Refresh();
    });
    connect(undo_, &QPushButton::clicked, this, [this]() {
        editor_.Undo();
        After({});
    });
    connect(list_, &QListWidget::itemSelectionChanged, this, [this]() {
        if (filling_) {
            return;
        }
        std::vector<int> now;
        for (const auto* item : list_->selectedItems()) {
            now.push_back(item->data(Qt::UserRole).toInt());
        }
        std::erase_if(chosen_, [&](int id) { return std::find(now.begin(), now.end(), id) == now.end(); });
        for (const int id : now) {
            if (std::find(chosen_.begin(), chosen_.end(), id) == chosen_.end()) {
                chosen_.push_back(id);
            }
        }
        Refresh();
    });
    for (int axis = 0; axis < 3; ++axis) {
        connect(at_[static_cast<std::size_t>(axis)], &QDoubleSpinBox::valueChanged, this, [this, axis](double value) { MoveTo(axis, value); });
    }
    connect(bend_, &QDoubleSpinBox::valueChanged, this, [this](double radius) {
        if (const auto* p = ChosenPoint(); p && !filling_) {
            After(editor_.SetBend(p->id, radius));
        }
    });
    connect(fixed_, &QCheckBox::toggled, this, [this](bool on) {
        if (const auto* p = ChosenPoint(); p && !filling_) {
            After(editor_.SetFixed(p->id, on));
        }
    });
    connect(construction_, &QCheckBox::toggled, this, [this](bool on) {
        if (!filling_) {
            After(editor_.SetConstruction(ChosenCurves(), on));
        }
    });
    connect(addRule_, &QPushButton::clicked, this, &SpaceDrawing::AddRule);
    for (auto* box : {length_, angle_}) {
        connect(box, &QDoubleSpinBox::valueChanged, this, [this, box](double value) {
            if (const auto* c = ChosenSize(); c && !filling_) {
                After(editor_.SetSize(c->id, value, box->Formula().toStdString()));
            }
        });
    }
    connect(delete_, &QPushButton::clicked, this, [this]() {
        const auto ids = std::exchange(chosen_, {});
        After(editor_.Delete(ids));
    });

    form_.ArrowsAlongAxes(at_, []() { return std::optional(Vec3{}); });
    form_.OnRead([this](FeatureNode& f) { f.space = std::make_shared<const document::SpaceSketch>(editor_.Sketch()); });
    form_.OnChange([this]() { ShowInputs(); });
    if (auto* view = View()) {
        view->SetPlaceClicks(true);
        connect(view, &viewport::ViewportWidget::PlaceClicked, this, &SpaceDrawing::Click);
    }
    Refresh();
}

FeatureForm::SpaceDrawing::~SpaceDrawing() {
    if (auto* view = View()) {
        view->SetPlaceClicks(false);
        view->SetGuides({});
    }
}

const document::SpacePoint* FeatureForm::SpaceDrawing::ChosenPoint() const {
    return chosen_.size() == 1 ? document::FindPoint(editor_.Sketch(), chosen_.front()) : nullptr;
}

const document::SpaceConstraint* FeatureForm::SpaceDrawing::ChosenSize() const {
    const auto& all = editor_.Sketch().constraints;
    const auto found = chosen_.size() == 1 ? std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == chosen_.front(); }) : all.end();
    return found != all.end() && document::HasSize(found->rule) ? &*found : nullptr;
}

std::vector<int> FeatureForm::SpaceDrawing::ChosenCurves() const {
    std::vector<int> curves;
    std::copy_if(chosen_.begin(), chosen_.end(), std::back_inserter(curves),
                 [this](int id) { return document::FindCurve(editor_.Sketch(), id) != nullptr; });
    return curves;
}

void FeatureForm::SpaceDrawing::After(const Error& error) {
    if (!error.empty()) {
        Refresh(); // The inputs show again what the sketch really has.
        form_.panel_.SetMessage(QString::fromStdString(error));
        emit form_.workspace_.StatusMessage(QString::fromStdString(error));
        return;
    }
    Refresh();
    form_.Changed();
}

void FeatureForm::SpaceDrawing::Refresh() {
    const auto& s = editor_.Sketch();
    std::erase_if(chosen_, [&](int id) {
        return !document::FindPoint(s, id) && !document::FindCurve(s, id) &&
               std::none_of(s.constraints.begin(), s.constraints.end(), [&](const auto& c) { return c.id == id; });
    });
    const bool before = std::exchange(filling_, true);
    FillList();
    FillBoxes();
    filling_ = before;
    ShowInputs();
    ShowGuides();
    form_.PlaceArrows();
}

void FeatureForm::SpaceDrawing::FillList() {
    const auto& s = editor_.Sketch();
    const auto unit = form_.panel_.Unit();
    const QSignalBlocker quiet(list_);
    list_->clear();
    const auto add = [&](int id, const QString& text) {
        auto* item = new QListWidgetItem(text, list_);
        item->setData(Qt::UserRole, id);
        item->setSelected(std::find(chosen_.begin(), chosen_.end(), id) != chosen_.end());
    };
    int number = 0;
    for (const auto& p : s.points) {
        const auto size = [&](double value) { return viewport::LengthText(value, unit); };
        add(p.id, (p.anchor ? Tr("Point %1 on an edge: %2, %3, %4") : Tr("Point %1: %2, %3, %4"))
                      .arg(++number)
                      .arg(size(p.at.x), size(p.at.y), size(p.at.z)));
    }
    std::map<int, QString> names;
    number = 0;
    for (const auto& c : s.curves) {
        names[c.id] = (c.kind == SpaceCurveKind::Spline ? Tr("Spline %1") : Tr("Line %1")).arg(++number);
        add(c.id, c.construction ? Tr("%1, construction").arg(names[c.id]) : names[c.id]);
    }
    for (const auto& c : s.constraints) {
        QString text = QStringLiteral("%1: %2").arg(rule_->itemText(static_cast<int>(c.rule)), names[c.a]);
        if (c.b != 0) {
            text += QStringLiteral(", ") + names[c.b];
        }
        if (document::HasSize(c.rule)) {
            text += QStringLiteral(" = ") + (c.rule == SpaceRule::Length ? viewport::LengthText(c.value, unit)
                                                                         : QStringLiteral("%1°").arg(c.value, 0, 'g', 6));
        }
        add(c.id, text);
    }
    if (!list_->selectedItems().isEmpty()) {
        list_->scrollToItem(list_->selectedItems().constFirst());
    }
}

void FeatureForm::SpaceDrawing::FillBoxes() {
    if (const auto* p = ChosenPoint()) {
        const std::array<double, 3> at{p->at.x, p->at.y, p->at.z};
        for (std::size_t i = 0; i < 3; ++i) {
            at_[i]->setValue(at[i]);
        }
        bend_->setValue(p->bend);
        fixed_->setChecked(p->fixed);
    }
    if (const auto curves = ChosenCurves(); !curves.empty()) {
        construction_->setChecked(std::all_of(curves.begin(), curves.end(), [this](int id) {
            return document::FindCurve(editor_.Sketch(), id)->construction;
        }));
    }
    if (const auto* c = ChosenSize()) {
        auto* box = c->rule == SpaceRule::Length ? length_ : angle_;
        if (c->formula.empty()) {
            box->setValue(c->value);
        } else if (box->Formula().toStdString() != c->formula) {
            box->SetFormula(QString::fromStdString(c->formula));
        }
    }
}

void FeatureForm::SpaceDrawing::ShowInputs() {
    auto& panel = form_.panel_;
    const bool draws = tool_->currentIndex() != kSelect;
    const auto* point = ChosenPoint();
    const auto* size = ChosenSize();
    panel.SetShown(plane_, draws && View() != nullptr);
    for (auto* box : next_) {
        panel.SetShown(box, draws);
    }
    panel.SetShown(relative_, draws && editor_.LastPoint() != 0);
    panel.SetShown(add_, draws);
    panel.SetShown(end_, draws && editor_.LastPoint() != 0);
    panel.SetShown(list_, !draws);
    for (auto* box : at_) {
        panel.SetShown(box, !draws && point);
    }
    panel.SetShown(bend_, !draws && point && editor_.IsCorner(point->id));
    panel.SetShown(fixed_, !draws && point);
    const bool hasCurves = !draws && !ChosenCurves().empty();
    panel.SetShown(construction_, hasCurves);
    panel.SetShown(rule_, hasCurves);
    panel.SetShown(addRule_, hasCurves);
    panel.SetShown(length_, !draws && size && size->rule == SpaceRule::Length);
    panel.SetShown(angle_, !draws && size && size->rule == SpaceRule::Angle);
    panel.SetShown(delete_, !draws && !chosen_.empty());
    undo_->setEnabled(editor_.CanUndo());
}

void FeatureForm::SpaceDrawing::ShowGuides() {
    auto* view = View();
    if (!view) {
        return;
    }
    const auto& s = editor_.Sketch();
    viewport::Guides guides;
    for (const auto& p : s.points) {
        const bool isChosen = p.id == editor_.LastPoint() || std::find(chosen_.begin(), chosen_.end(), p.id) != chosen_.end();
        (isChosen ? guides.chosenPoints : guides.points).push_back(p.at);
    }
    for (const auto& c : s.curves) {
        const bool isChosen = std::find(chosen_.begin(), chosen_.end(), c.id) != chosen_.end();
        if (isChosen || c.construction) {
            auto& lines = isChosen ? guides.chosenLines : guides.helperLines;
            for (auto& line : Drawn(s, c.id)) {
                lines.push_back(std::move(line));
            }
        }
    }
    view->SetGuides(guides);
}

void FeatureForm::SpaceDrawing::AddTyped() {
    Vec3 at{next_[0]->value(), next_[1]->value(), next_[2]->value()};
    const auto* last = document::FindPoint(editor_.Sketch(), editor_.LastPoint());
    if (last && relative_->isChecked()) {
        at = {last->at.x + at.x, last->at.y + at.y, last->at.z + at.z};
    }
    // A place that has a point already joins the line to it.
    for (const auto& p : editor_.Sketch().points) {
        if (std::hypot(p.at.x - at.x, p.at.y - at.y, p.at.z - at.z) < 1.0e-6) {
            After(editor_.DrawToPoint(Kind(), p.id));
            return;
        }
    }
    After(editor_.DrawTo(Kind(), at));
}

void FeatureForm::SpaceDrawing::AddRule() {
    const auto count = editor_.Sketch().constraints.size();
    const auto error = editor_.AddConstraint(static_cast<SpaceRule>(rule_->currentIndex()), ChosenCurves());
    if (error.empty() && editor_.Sketch().constraints.size() > count && document::HasSize(editor_.Sketch().constraints.back().rule)) {
        chosen_ = {editor_.Sketch().constraints.back().id}; // Its box shows up, to type the size.
    }
    After(error);
}

void FeatureForm::SpaceDrawing::MoveTo(int axis, double value) {
    const auto* p = ChosenPoint();
    if (!p || filling_) {
        return;
    }
    Vec3 at = p->at;
    Part(at, axis) = value;
    const bool goesOn = std::exchange(dragged_, form_.dragging_) && form_.dragging_;
    const auto error = editor_.MovePoint(p->id, at);
    if (error.empty() && goesOn) {
        editor_.JoinSteps(); // The whole drag is one step to undo.
    }
    After(error);
}

// --- Clicks in the view ---

void FeatureForm::SpaceDrawing::Click(double x, double y) {
    const ScreenPoint at{x, y};
    const int point = PointAt(at);
    if (tool_->currentIndex() == kSelect) {
        Toggle(point != 0 ? point : CurveAt(at));
        return;
    }
    if (point != 0) {
        After(editor_.DrawToPoint(Kind(), point));
    } else if (const auto anchor = AnchorAt(at)) {
        After(editor_.DrawTo(Kind(), anchor->second, anchor->first));
    } else if (const auto place = PlaceAt(at)) {
        After(editor_.DrawTo(Kind(), *place));
    } else {
        After("This plane is seen from its side. Turn the view, or choose another plane");
    }
}

void FeatureForm::SpaceDrawing::Toggle(int id) {
    if (id == 0) {
        chosen_.clear();
    } else if (std::erase(chosen_, id) == 0) {
        chosen_.push_back(id);
    }
    Refresh();
}

std::optional<ScreenPoint> FeatureForm::SpaceDrawing::OnScreen(const Vec3& p) const {
    const auto* view = View();
    return viewport::ProjectToScreen(view->CaptureCameraState(), view->width(), view->height(), p);
}

int FeatureForm::SpaceDrawing::PointAt(const ScreenPoint& at) const {
    int best = 0;
    double least = kNearPoint * form_.workspace_.PointerReach();
    for (const auto& p : editor_.Sketch().points) {
        if (const auto place = OnScreen(p.at); place && Distance(at, *place) < least) {
            least = Distance(at, *place);
            best = p.id;
        }
    }
    return best;
}

int FeatureForm::SpaceDrawing::CurveAt(const ScreenPoint& at) const {
    int best = 0;
    double least = kNearLine * form_.workspace_.PointerReach();
    for (const auto& c : editor_.Sketch().curves) {
        for (const auto& line : Drawn(editor_.Sketch(), c.id)) {
            for (std::size_t i = 1; i < line.size(); ++i) {
                const auto from = OnScreen(line[i - 1]);
                const auto to = OnScreen(line[i]);
                if (from && to && Distance(at, *from, *to) < least) {
                    least = Distance(at, *from, *to);
                    best = c.id;
                }
            }
        }
    }
    return best;
}

std::optional<std::pair<document::EdgeAnchor, Vec3>> FeatureForm::SpaceDrawing::AnchorAt(const ScreenPoint& at) {
    using Kind = viewport::SelectionKind;
    auto& session = form_.workspace_.session_;
    const auto item = View()->ItemAt(at.x, at.y, viewport::SelectionFilter::Everything);
    if (item.kind != Kind::Edge && item.kind != Kind::Vertex) {
        return std::nullopt;
    }
    const auto body = session.GetBodyShape(item.bodyId);
    if (!body) {
        return std::nullopt;
    }
    const auto& shape = body.value;
    if (item.kind == Kind::Vertex) {
        const auto corner = View()->VertexPoint(item);
        for (const auto& edge : session.ListEdges(item.bodyId)) {
            for (const double end : {0.0, 1.0}) {
                const auto place = kernel::PointOnEdge(shape, edge.currentIndex, end);
                if (corner && place &&
                    std::hypot(place.value.x - corner->x, place.value.y - corner->y, place.value.z - corner->z) < 1.0e-5) {
                    return std::pair(document::EdgeAnchor{item.bodyId, edge.id, end}, place.value);
                }
            }
        }
        return std::nullopt;
    }
    const auto index = session.ResolveEdgeIndex(item.bodyId, item.subId);
    if (!index) {
        return std::nullopt;
    }
    // The ends and the middle attract the point.
    double best = -1.0;
    double least = std::numeric_limits<double>::max();
    const auto offer = [&](double t, double pull) {
        const auto place = kernel::PointOnEdge(shape, *index, t);
        const auto seen = place ? OnScreen(place.value) : std::nullopt;
        if (seen && Distance(at, *seen) - pull < least) {
            least = Distance(at, *seen) - pull;
            best = t;
        }
    };
    for (int i = 0; i <= kEdgeSteps; ++i) {
        offer(static_cast<double>(i) / kEdgeSteps, 0.0);
    }
    for (const double t : {0.0, 0.5, 1.0}) {
        offer(t, kNearPoint);
    }
    const auto place = kernel::PointOnEdge(shape, *index, best);
    return place ? std::optional(std::pair(document::EdgeAnchor{item.bodyId, item.subId, best}, place.value)) : std::nullopt;
}

std::optional<Vec3> FeatureForm::SpaceDrawing::PlaceAt(const ScreenPoint& at) {
    if (const auto onBody = View()->SurfacePoint(at.x, at.y)) {
        return onBody;
    }
    constexpr std::array kNormals{Vec3{0, 0, 1}, Vec3{0, 1, 0}, Vec3{1, 0, 0}};
    const int across = 2 - plane_->currentIndex(); // The axis that the plane has no part in
    kernel::Plane3 plane;
    plane.normal = kNormals[static_cast<std::size_t>(plane_->currentIndex())];
    plane.xDir = plane_->currentIndex() == 2 ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    if (const auto* last = document::FindPoint(editor_.Sketch(), editor_.LastPoint())) {
        plane.origin = last->at;
    }
    const auto camera = View()->CaptureCameraState();
    auto place = viewport::PointOnPlane(camera, View()->width(), View()->height(), at, plane);
    if (!place) {
        return std::nullopt;
    }
    const double step = viewport::DragStep(viewport::ModelPerPixel(camera, View()->height(), *place));
    for (int axis = 0; axis < 3; ++axis) {
        double& value = Part(*place, axis);
        value = axis == across ? Part(plane.origin, axis) : std::round(value / step) * step;
    }
    return place;
}

#else
class FeatureForm::SpaceDrawing {};
#endif

// --- The panels ---

void FeatureForm::SpaceSketchInputs() {
    switch (static_cast<SpaceSource>(Whole(param::kKind, 0))) {
    case SpaceSource::Drawn:
#ifdef SPARK3D_HAS_SKETCH
        drawing_ = std::make_shared<SpaceDrawing>(*this);
#else
        panel_.AddNote(QStringLiteral("noSketches"))->setText(Tr("This build cannot draw sketches."));
#endif
        break;
    case SpaceSource::Helix: HelixInputs(); break;
    case SpaceSource::Projected: ProjectedInputs(); break;
    case SpaceSource::Crossing: CrossingInputs(); break;
    case SpaceSource::Bridge: BridgeInputs(); break;
    }
}

void FeatureForm::HelixInputs() {
    using document::HelixBy;
    AxisInputs("axis", Tr("Around:"), true);
    Positive(param::kRadius, "radius", Tr("Radius at the start:"), 10.0);
    auto* by = Choice(param::kHelixBy, "helixBy", Tr("Given by:"), {Tr("Pitch and turns"), Tr("Pitch and height"), Tr("Turns and height")}, 0);
    auto* pitch = Length(param::kPitch, "pitch", Tr("Pitch:"), 5.0, 0.0);
    auto* turns = Number(param::kTurns, "turns", Tr("Turns:"), Unit::Ratio, 5.0, 0.01, 1000.0);
    auto* height = Length(param::kHeight, "height", Tr("Height:"), 25.0, 0.0);
    Angle(param::kTaperDeg, "taper", Tr("Taper:"), 0.0, -80.0, 80.0);
    Angle(param::kAngleDeg, "startAngle", Tr("Start angle:"), 0.0);
    Length(param::kOffset, "offset", Tr("Start offset:"), 0.0);
    Check(param::kLeftHanded, "leftHanded", Tr("Left-handed"));
    Check(param::kFlipped, "flipped", Tr("The other way along the axis"));
    OnChange([=, this]() {
        const auto how = static_cast<HelixBy>(by->currentIndex());
        panel_.SetShown(pitch, how != HelixBy::TurnsAndHeight);
        panel_.SetShown(turns, how != HelixBy::PitchAndHeight);
        panel_.SetShown(height, how != HelixBy::PitchAndTurns);
    });
}

std::vector<QWidget*> FeatureForm::BodyOrFaces(const QString& label) {
    auto* where = panel_.AddChoice(QStringLiteral("where"), label, {Tr("A whole body"), Tr("Chosen faces")});
    auto* faces = Pick("faces", Tr("Faces:"), Tr("Select faces of one body"), {Kind::Face}, true);
    Fill(faces, Kind::Face, start_.targetBodyId, start_.targetFaceIds);
    where->setCurrentIndex(faces->items.empty() ? 0 : 1);
    auto* body = TargetBody(Tr("Select a body"));
    OnChange([=, this]() {
        panel_.SetShown(faces->button, where->currentIndex() == 1);
        panel_.SetShown(body->button, where->currentIndex() == 0);
    });
    OnRead([faces](FeatureNode& f) {
        f.targetFaceIds.clear();
        if (faces->shown) {
            f.targetBodyId = faces->BodyId();
            f.targetFaceIds = faces->Ids(Kind::Face);
        }
    });
    return {where, faces->button, body->button};
}

void FeatureForm::ProjectedInputs() {
    const auto& used = start_.referenceFeatureIds;
    auto* source = SketchChoice("source", Tr("Sketch:"), Shape::Any, used.empty() ? std::string() : used.front(), true);
    BodyOrFaces(Tr("Onto:"));
    auto* how = Choice(param::kProjection, "projection", Tr("Each point goes:"), {Tr("In one direction"), Tr("The shortest way")}, 0);
    const bool hasOwn = start_.parameters.contains(param::kAxis) || !start_.referenceFeatureId.empty() || !start_.toolFaceId.empty();
    auto* own = panel_.AddCheck(QStringLiteral("ownDirection"), Tr("Choose the direction"), hasOwn);
    auto* axis = AxisInputs("direction", Tr("Direction:"), true);
    auto* axisFace = panel_.findChild<QToolButton*>(QStringLiteral("axisFace"));
    const auto needsAxis = [=, this]() {
        const auto f = workspace_.session_.GetFeature(source->currentData().toString().toStdString());
        const bool isFlat = !f || f->type == FeatureType::Sketch;
        return how->currentIndex() == 0 && (own->isChecked() || !isFlat);
    };
    OnChange([=, this]() {
        const auto f = workspace_.session_.GetFeature(source->currentData().toString().toStdString());
        panel_.SetShown(own, how->currentIndex() == 0 && (!f || f->type == FeatureType::Sketch));
        panel_.SetShown(axis, needsAxis());
        if (!needsAxis()) {
            panel_.SetShown(axisFace, false);
        }
    });
    OnRead([=](FeatureNode& f) {
        f.referenceFeatureIds = {source->currentData().toString().toStdString()};
        if (!needsAxis()) {
            f.referenceFeatureId.clear();
            f.toolBodyId.clear();
            f.toolFaceId.clear();
            f.parameters.erase(param::kAxis);
        }
    });
}

void FeatureForm::CrossingInputs() {
    using document::CrossingOf;
    const int wanted = IsNew() && workspace_.session_.ListBodies().empty() ? static_cast<int>(CrossingOf::TwoSketches) : 0;
    auto* of = Choice(param::kCrossing, "crossing", Tr("Crossing:"), {Tr("Body and plane"), Tr("Two bodies"), Tr("Two sketches")}, wanted);
    const auto first = BodyOrFaces(Tr("First:"));
    auto* plane = PlaneInputs(Tr("Plane:"), 2);
    auto* planeFace = panel_.findChild<QToolButton*>(QStringLiteral("planeFace"));
    auto* offset = Length(param::kOffset, "offset", Tr("Offset:"), 0.0);
    auto* second = ToolBody("toolBody", Tr("Second body:"), Tr("Select the body that crosses the first one"));
    const auto& used = start_.referenceFeatureIds;
    auto* one = SketchChoice("sketch1", Tr("First sketch:"), Shape::Any, used.empty() ? std::string() : used[0]);
    auto* two = SketchChoice("sketch2", Tr("Second sketch:"), Shape::Any, used.size() < 2 ? std::string() : used[1]);
    if (IsNew() && one->count() > 1) {
        one->setCurrentIndex(one->count() - 2);
        two->setCurrentIndex(two->count() - 1);
    }
    OnChange([=, this]() {
        const auto now = static_cast<CrossingOf>(of->currentIndex());
        if (now == CrossingOf::TwoSketches) {
            for (auto* input : first) {
                panel_.SetShown(input, false);
            }
        } else {
            panel_.SetShown(first.front(), true);
        }
        panel_.SetShown(plane, now == CrossingOf::BodyAndPlane);
        panel_.SetShown(offset, now == CrossingOf::BodyAndPlane);
        if (now != CrossingOf::BodyAndPlane) {
            panel_.SetShown(planeFace, false);
        }
        panel_.SetShown(second->button, now == CrossingOf::TwoBodies);
        panel_.SetShown(one, now == CrossingOf::TwoSketches);
        panel_.SetShown(two, now == CrossingOf::TwoSketches);
    });
    OnRead([=](FeatureNode& f) {
        const auto now = static_cast<CrossingOf>(of->currentIndex());
        f.referenceFeatureIds.clear();
        if (now == CrossingOf::TwoSketches) {
            f.referenceFeatureIds = {one->currentData().toString().toStdString(), two->currentData().toString().toStdString()};
            f.targetBodyId.clear();
            f.targetFaceIds.clear();
        }
        if (now != CrossingOf::BodyAndPlane) {
            f.referenceFeatureId.clear();
            f.parameters.erase(param::kPlane);
            f.parameters.erase(param::kOffset);
            f.formulas.erase(param::kOffset);
        }
    });
}

void FeatureForm::BridgeInputs() {
    struct Side {
        PickField* edge = nullptr;
        QComboBox* from = nullptr;
        QComboBox* sketch = nullptr;
        ValueBox* at = nullptr;
        QComboBox* smoothness = nullptr;
        ValueBox* tension = nullptr;
        QCheckBox* turned = nullptr;
    };
    const auto& used = start_.referenceFeatureIds;
    const auto usedAt = [&](std::size_t i) { return i < used.size() ? used[i] : std::string(); };
    const auto make = [&](bool first) {
        Side side;
        const auto name = [first](const char* text) { return QString::fromLatin1(text) + (first ? QString() : QStringLiteral("2")); };
        const std::string sketch = usedAt(first ? 0 : 1);
        panel_.SetSection(ParameterDialog::Section::Input);
        side.from = panel_.AddChoice(name("from"), first ? Tr("From:") : Tr("To:"), {Tr("An edge"), Tr("A sketch")});
        panel_.SetSection(ParameterDialog::Section::Behavior);
        side.edge = Pick(first ? "edge" : "edge2", first ? Tr("First edge:") : Tr("Second edge:"), Tr("Select an edge near the end that the curve should meet"), {Kind::Edge});
        Fill(side.edge, Kind::Edge, first ? start_.targetBodyId : start_.toolBodyId, first ? start_.targetEdgeIds : start_.toolEdgeIds);
        side.sketch = SketchChoice(first ? "sketch1" : "sketch2", first ? Tr("First sketch:") : Tr("Second sketch:"), Shape::Lines, sketch, true);
        const bool noBodies = IsNew() && workspace_.session_.ListBodies().empty();
        side.from->setCurrentIndex(!sketch.empty() || noBodies ? 1 : 0);
        side.at = Number(first ? param::kAtPercent : param::kAtPercent2, first ? "at" : "at2", first ? Tr("Leaves at (%):") : Tr("Arrives at (%):"),
                         Unit::Ratio, first ? 100.0 : 0.0, 0.0, 100.0);
        side.at->setToolTip(Tr("0 is one end of the line, and 100 the other end"));
        side.smoothness = SmoothnessInput(first ? param::kSmoothness : param::kSmoothness2, first ? "smoothness" : "smoothness2",
                                          first ? Tr("Leaves:") : Tr("Arrives:"));
        side.tension = Number(first ? param::kTension : param::kTension2, first ? "tension" : "tension2",
                              first ? Tr("First tension:") : Tr("Second tension:"), Unit::Ratio, 1.0, 0.05, 5.0);
        side.turned = Check(first ? param::kOtherSide : param::kOtherSide2, first ? "turned" : "turned2",
                            first ? Tr("Leave the other way") : Tr("Arrive from the other way"));
        return side;
    };
    const Side one = make(true);
    const Side two = make(false);
    FillTwoEdges(one.edge, two.edge);
    if (IsNew() && one.sketch->count() > 1) {
        one.sketch->setCurrentIndex(one.sketch->count() - 2);
        two.sketch->setCurrentIndex(two.sketch->count() - 1);
    }

    const auto idOf = [](const Side& side) {
        return side.from->currentIndex() == 1 ? side.sketch->currentData().toString().toStdString()
               : side.edge->items.empty()     ? std::string()
                                              : side.edge->BodyId() + "|" + side.edge->FirstId();
    };
    const auto lineOf = [this](const Side& side) -> std::optional<kernel::Shape> {
        auto& session = workspace_.session_;
        if (side.from->currentIndex() == 0) {
            const auto body = session.GetBodyShape(side.edge->BodyId());
            const auto index = session.ResolveEdgeIndex(side.edge->BodyId(), side.edge->FirstId());
            const auto line = body && index ? kernel::EdgeAsLine(body.value, *index) : kernel::Result<kernel::Shape>::Failure({});
            return line ? std::optional(line.value) : std::nullopt;
        }
        const auto sketch = session.GetFeature(side.sketch->currentData().toString().toStdString());
        const auto line = sketch ? document::PathOf(*sketch) : kernel::Result<kernel::Shape>::Failure({});
        return line ? std::optional(line.value) : std::nullopt;
    };
    // A new choice of lines starts with the two ends that are nearest to each other.
    auto known = std::make_shared<std::string>(IsNew() ? std::string() : idOf(one) + "/" + idOf(two));
    OnChange([=, this]() {
        const std::string now = idOf(one) + "/" + idOf(two);
        if (now != *known && !idOf(one).empty() && !idOf(two).empty()) {
            *known = now;
            const auto a = lineOf(one);
            const auto b = lineOf(two);
            double least = std::numeric_limits<double>::max();
            std::pair best{1.0, 0.0};
            for (const double i : {1.0, 0.0}) {
                for (const double j : {0.0, 1.0}) {
                    const auto p = a ? kernel::PointOnLine(*a, i) : kernel::Result<Vec3>::Failure({});
                    const auto q = b ? kernel::PointOnLine(*b, j) : kernel::Result<Vec3>::Failure({});
                    if (const double d = p && q ? std::hypot(p.value.x - q.value.x, p.value.y - q.value.y, p.value.z - q.value.z) : least;
                        d < least - 1.0e-9) {
                        least = d;
                        best = {i, j};
                    }
                }
            }
            one.at->setValue(100.0 * best.first);
            two.at->setValue(100.0 * best.second);
        }
        for (const auto& side : {one, two}) {
            panel_.SetShown(side.edge->button, side.from->currentIndex() == 0);
            panel_.SetShown(side.sketch, side.from->currentIndex() == 1);
            panel_.SetShown(side.tension, side.smoothness->currentIndex() > 0);
            panel_.SetShown(side.turned, side.smoothness->currentIndex() > 0);
        }
    });
    OnRead([=](FeatureNode& f) {
        const auto read = [&](const Side& side, std::string& body, std::vector<std::string>& edges) {
            const bool isEdge = side.from->currentIndex() == 0;
            body = isEdge ? side.edge->BodyId() : std::string();
            edges = isEdge ? side.edge->Ids(Kind::Edge) : std::vector<std::string>();
            return isEdge ? std::string() : side.sketch->currentData().toString().toStdString();
        };
        const auto first = read(one, f.targetBodyId, f.targetEdgeIds);
        const auto second = read(two, f.toolBodyId, f.toolEdgeIds);
        f.referenceFeatureIds.clear();
        if (!first.empty() || !second.empty()) {
            f.referenceFeatureIds = {first, second};
        }
    });
}

} // namespace spark3d::ui::desktop
