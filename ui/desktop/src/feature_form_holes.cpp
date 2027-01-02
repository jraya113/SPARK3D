// The inputs of holes and threads. See feature_form.hpp.
#include "feature_form.hpp"
#include "spark3d/document/hole_place.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/generators/hole_sizes.hpp"
#include "spark3d/generators/threads.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using generators::HoleFastener;
using generators::HoleFit;
using generators::TaperStandard;
using generators::ThreadSeries;
using kernel::Vec3;

namespace {

enum class HoleUse { Plain, Screw, Thread, PipeThread };

// The places in the list of threads after the series of generators::ThreadSizes
constexpr int kOwnThread = 4;

// The entries of the list of seats, which are those of kernel::HoleType and document::kSpotfaceHole
constexpr int kNoSeat = static_cast<int>(kernel::HoleType::Simple);
constexpr int kCounterbore = static_cast<int>(kernel::HoleType::Counterbore);
constexpr int kCountersink = static_cast<int>(kernel::HoleType::Countersink);
constexpr int kOldClearance = static_cast<int>(kernel::HoleType::Clearance); // Of older files

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Along(const Vec3& from, const Vec3& way, double t) {
    return {from.x + way.x * t, from.y + way.y * t, from.z + way.z * t};
}
Vec3 Across(const kernel::Plane3& plane) {
    const Vec3& n = plane.normal;
    const Vec3& x = plane.xDir;
    return {n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
}

void Remove(FeatureNode& f, std::initializer_list<const char*> names) {
    for (const char* name : names) {
        f.parameters.erase(name);
        f.formulas.erase(name);
    }
}

/// Fills a list with sizes, and chooses the one whose number is nearest to `wanted`.
template <typename Sizes, typename NumberOf>
void ListSizes(QComboBox* list, const Sizes& sizes, double wanted, const NumberOf& numberOf) {
    list->clear();
    int nearest = 0;
    double least = 1.0e9;
    for (const auto& size : sizes) {
        const double away = std::abs(numberOf(size) - wanted);
        if (away < least - 1.0e-9) {
            least = away;
            nearest = list->count();
        }
        list->addItem(QString::fromStdString(size.name), size.diameter);
    }
    list->setCurrentIndex(nearest);
}

bool IsUnified(int series) {
    return series == static_cast<int>(ThreadSeries::Unc) || series == static_cast<int>(ThreadSeries::Unf);
}

void ListClasses(QComboBox* list, bool unified, bool isHole) {
    const auto& classes = generators::ThreadClasses(unified, isHole);
    const int before = std::max(0, list->currentIndex());
    if (list->count() > 0 && list->itemText(0).toStdString() == classes.front()) {
        return;
    }
    list->clear();
    for (const auto& name : classes) {
        list->addItem(QString::fromStdString(name));
    }
    list->setCurrentIndex(std::min(before, list->count() - 1));
}

} // namespace

std::vector<kernel::EdgeInfo> FeatureForm::EdgesIn(const PickField* field) const {
    std::vector<kernel::EdgeInfo> found;
    const auto all = field->items.empty() ? std::vector<document::EdgeRef>() : workspace_.session_.ListEdges(field->BodyId());
    for (const auto& item : field->items) {
        const auto it = std::find_if(all.begin(), all.end(), [&](const auto& edge) { return edge.id == item.subId; });
        if (it != all.end()) {
            found.push_back(it->info);
        }
    }
    return found;
}

/// Lets clicks on the face and on edges place a hole. What the form calls later holds it.
class HolePlacing : public std::enable_shared_from_this<HolePlacing> {
public:
    HolePlacing(FeatureForm& form, FeatureForm::HolePlaceInputs in)
        : form_(form), in_(std::move(in)), knownFace_(in_.face->FirstId()), knownEdges_(in_.edges->items) {}

    void Start();

private:
    [[nodiscard]] std::optional<kernel::Plane3> Plane() const;
    /// Where the hole is without edges
    [[nodiscard]] Vec3 Free(const kernel::Plane3& plane) const;
    /// Where the hole is with the first edges
    [[nodiscard]] Vec3 PlaceWith(const kernel::Plane3& plane, std::size_t count) const;
    void MoveTo(const kernel::Plane3& plane, const Vec3& at);
    void OnInput();
    /// Puts the hole where the face was clicked.
    void OnNewFace(const std::optional<kernel::Plane3>& plane, bool dropEdges);
    /// A round edge gives the center alone, and of straight edges the last two count.
    [[nodiscard]] std::vector<viewport::SelectionInfo> EdgesThatCount() const;
    void OnNewEdges(const kernel::Plane3& plane);
    /// The arrow for the distance from one of the edges
    [[nodiscard]] std::optional<viewport::Handle> EdgeArrow(std::size_t i) const;
    /// The arrow for the place along one direction of the face
    [[nodiscard]] std::optional<viewport::Handle> OffsetArrow(bool first) const;

    FeatureForm& form_;
    FeatureForm::HolePlaceInputs in_;
    std::string knownFace_;
    std::vector<viewport::SelectionInfo> knownEdges_;
};

std::optional<kernel::Plane3> HolePlacing::Plane() const {
    if (in_.face->items.empty() || !in_.face->shown) {
        return std::nullopt;
    }
    const auto plane = form_.PlacePlane(in_.face);
    return plane ? std::optional(plane.value) : std::nullopt;
}

Vec3 HolePlacing::Free(const kernel::Plane3& plane) const {
    return Along(Along(plane.origin, plane.xDir, in_.u->value()), Across(plane), in_.v->value());
}

Vec3 HolePlacing::PlaceWith(const kernel::Plane3& plane, std::size_t count) const {
    std::vector<document::EdgeDistance> edges;
    for (const auto& edge : form_.EdgesIn(in_.edges)) {
        if (edges.size() < count) {
            edges.push_back({edge, in_.distances.at(std::min<std::size_t>(edges.size(), 1))->value()});
        }
    }
    const auto at = document::PlaceHole(plane, Free(plane), edges);
    return at ? at.value : Free(plane);
}

void HolePlacing::MoveTo(const kernel::Plane3& plane, const Vec3& at) {
    const Vec3 from = Along(at, plane.origin, -1.0);
    in_.u->setValue(Dot(from, plane.xDir));
    in_.v->setValue(Dot(from, Across(plane)));
}

void HolePlacing::Start() {
    const auto self = shared_from_this();
    form_.OnChange([self]() { self->OnInput(); });
    for (std::size_t i = 0; i < 2; ++i) {
        form_.AddArrow(i == 0 ? "edge1" : "edge2", in_.distances.at(i), [self, i]() { return self->EdgeArrow(i); });
    }
    form_.AddArrow("offsetU", in_.u, [self]() { return self->OffsetArrow(true); });
    form_.AddArrow("offsetV", in_.v, [self]() { return self->OffsetArrow(false); });
}

void HolePlacing::OnInput() {
    if (!in_.onFace()) {
        return;
    }
    const bool hadEdges = !in_.edges->items.empty();
    // A click on a face puts the hole there, also while edges are being picked.
    const auto clicked = std::find_if(in_.edges->items.begin(), in_.edges->items.end(),
                                      [](const auto& item) { return item.kind == viewport::SelectionKind::Face; });
    const bool onSame = clicked != in_.edges->items.end();
    if (onSame) {
        in_.face->items = {*clicked};
        in_.edges->items.clear();
        form_.panel_.SetItems(in_.face, in_.face->items);
        form_.panel_.SetItems(in_.edges, {});
    }
    if (onSame || knownFace_ != in_.face->FirstId()) {
        form_.TurnToClick(in_.face);
    }
    const auto plane = Plane();
    if (onSame || knownFace_ != in_.face->FirstId()) {
        OnNewFace(plane, !onSame && hadEdges);
    }
    if (plane && in_.edges->items != knownEdges_) {
        OnNewEdges(*plane);
    }
    knownEdges_ = in_.edges->items;
}

void HolePlacing::OnNewFace(const std::optional<kernel::Plane3>& plane, bool dropEdges) {
    knownFace_ = in_.face->FirstId();
    if (dropEdges) {
        form_.panel_.SetItems(in_.edges, {}); // They belong to another face.
    }
    const auto at = form_.ClickedPoint();
    if (plane && at) {
        MoveTo(*plane, *at);
        for (auto* box : {in_.u, in_.v}) { // A click is not more exact than this.
            box->setValue(std::round(10.0 * box->value()) / 10.0);
        }
    }
    if (plane) {
        form_.panel_.Activate(in_.edges);
    }
}

std::vector<viewport::SelectionInfo> HolePlacing::EdgesThatCount() const {
    auto items = in_.edges->items;
    const auto infos = form_.EdgesIn(in_.edges);
    if (infos.size() != items.size() || infos.empty()) {
        return items;
    }
    if (infos.back().curveType == kernel::EdgeCurveType::Circle) {
        items.erase(items.begin(), items.end() - 1);
        return items;
    }
    for (std::size_t i = infos.size(); i-- > 0;) {
        if (infos[i].curveType == kernel::EdgeCurveType::Circle) {
            items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    if (items.size() > 2) {
        items.erase(items.begin(), items.end() - 2);
    }
    return items;
}

void HolePlacing::OnNewEdges(const kernel::Plane3& plane) {
    const auto items = EdgesThatCount();
    // The hole stays where it is until a distance changes.
    const std::vector<viewport::SelectionInfo> before = knownEdges_;
    in_.edges->items = before;
    const Vec3 at = PlaceWith(plane, before.size());
    in_.edges->items = items;
    MoveTo(plane, at);
    const auto left = form_.EdgesIn(in_.edges);
    for (std::size_t i = 0; i < std::min<std::size_t>(left.size(), 2); ++i) {
        if (const auto way = document::AwayFromEdge(plane, at, left[i])) {
            in_.distances.at(i)->setValue(std::max(0.0, Dot(Along(at, left[i].start, -1.0), *way)));
        }
    }
    knownEdges_ = items;
    form_.panel_.SetItems(in_.edges, items);
    form_.panel_.Activate(in_.edges);
}

std::optional<viewport::Handle> HolePlacing::EdgeArrow(std::size_t i) const {
    const auto plane = Plane();
    const auto edges = form_.EdgesIn(in_.edges);
    if (!plane || i >= edges.size()) {
        return std::nullopt;
    }
    const Vec3 at = PlaceWith(*plane, edges.size());
    const auto way = document::AwayFromEdge(*plane, at, edges[i]);
    if (!way) {
        return std::nullopt;
    }
    viewport::Handle handle;
    handle.value = in_.distances.at(i)->value();
    handle.origin = Along(at, *way, -handle.value);
    handle.direction = *way;
    return handle;
}

std::optional<viewport::Handle> HolePlacing::OffsetArrow(bool first) const {
    const auto plane = Plane();
    if (!plane || !in_.edges->items.empty()) {
        return std::nullopt;
    }
    auto handle = FeatureForm::OnPlane(*plane, first ? 0.0 : in_.u->value(), first ? in_.v->value() : 0.0, first ? 0 : 1);
    handle.value = (first ? in_.u : in_.v)->value();
    return handle;
}

void FeatureForm::PlaceByClicks(const HolePlaceInputs& in) {
    const auto placing = std::make_shared<HolePlacing>(*this, in);
    if (OnDesktop() && !in.face->items.empty()) {
        panel_.Activate(in.edges);
    }
    placing->Start();
}

std::optional<Vec3> FeatureForm::ClickedPoint() const {
    return workspace_.viewport_ ? workspace_.viewport_->ClickedPoint() : std::nullopt;
}

void FeatureForm::TurnToClick(const PickField* field) {
    const int round = aroundAxis_ ? RoundFaceIn(field) : -1;
    const auto at = round >= 0 ? ClickedPoint() : std::nullopt;
    const auto shape = at ? workspace_.session_.GetBodyShape(field->BodyId()) : kernel::Result<kernel::Shape>::Failure("");
    if (const auto angle = shape ? document::AngleOnRoundFace(shape.value, round, *at) : kernel::Result<double>::Failure("")) {
        aroundAxis_->setValue(std::round(10.0 * angle.value) / 10.0);
    }
}

FeatureForm::HolePlaceInputs FeatureForm::AddHolePlace(const QString& request) {
    HolePlaceInputs at;
    at.face = TargetFace(request);
    at.edges = Pick("edges", Tr("From edges:"), Tr("Click edges for distances, or a round edge for the center"), {Kind::Edge, Kind::Face}, true, true);
    Fill(at.edges, Kind::Edge, start_.targetBodyId, start_.targetEdgeIds);
    at.distances = {Length(param::kEdgeDistance1, "edgeDistance1", Tr("From the 1st edge:"), 10.0, 0.0),
                    Length(param::kEdgeDistance2, "edgeDistance2", Tr("From the 2nd edge:"), 10.0, 0.0)};
    at.u = Length(param::kOffsetU, "offsetU", Tr("Offset along 1:"), 0.0);
    at.v = Length(param::kOffsetV, "offsetV", Tr("Offset along 2:"), 0.0);
    return at;
}

void FeatureForm::ReadHolePlace(const HolePlaceInputs& in, FeatureNode& f) {
    f.targetEdgeIds = in.onFace() ? in.edges->Ids(Kind::Edge) : std::vector<std::string>();
    for (std::size_t i = f.targetEdgeIds.size(); i < 2; ++i) {
        Remove(f, {i == 0 ? param::kEdgeDistance1 : param::kEdgeDistance2});
    }
}

std::optional<kernel::Axis3> FeatureForm::HoleAt(const HolePlaceInputs& in) const {
    if (!in.onFace() || in.face->items.empty()) {
        return std::nullopt;
    }
    const auto plane = PlacePlane(in.face);
    if (!plane) {
        return std::nullopt;
    }
    std::vector<document::EdgeDistance> edges;
    for (const auto& edge : EdgesIn(in.edges)) {
        edges.push_back({edge, in.distances.at(std::min<std::size_t>(edges.size(), 1))->value()});
    }
    const Vec3 start = Along(Along(plane.value.origin, plane.value.xDir, in.u->value()), Across(plane.value), in.v->value());
    const auto at = document::PlaceHole(plane.value, start, edges);
    return at ? std::optional(kernel::Axis3{at.value, Along({}, plane.value.normal, -1.0)}) : std::nullopt;
}

void FeatureForm::ShowHolePlace(const HolePlaceInputs& in) {
    const auto edges = in.onFace() ? EdgesIn(in.edges) : std::vector<kernel::EdgeInfo>();
    panel_.SetShown(in.face->button, in.needsFace ? in.needsFace() : in.onFace());
    panel_.SetShown(in.edges->button, in.onFace());
    for (std::size_t i = 0; i < 2; ++i) {
        panel_.SetShown(in.distances.at(i), i < edges.size() && edges[i].curveType != kernel::EdgeCurveType::Circle);
    }
    panel_.SetShown(in.u, in.onFace() && edges.empty());
    panel_.SetShown(in.v, in.onFace() && edges.empty());
}

/// The questions of a Hole
class HoleForm final : public QObject {
public:
    explicit HoleForm(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    // What fills in the numbers of the head, and which list `size` holds now
    struct Filled {
        QString screw;
        int sizes = -1;
        int standard = 0;
        int fastener = 0;
        int pipeRow = -1;
    };

    void AskPlace();
    void AskUse();
    HoleUse UsedFor();
    void ListScrews(int standard, double wanted);
    void AskSizes();
    void ReadAnswers();
    QString ScrewNow();
    void OnInput();
    void FillFromScrew(bool screwed);

    FeatureForm& form_;
    FeatureForm::HolePlaceInputs at_;
    QComboBox* sketch_ = nullptr;
    PickField* body_ = nullptr;
    QCheckBox* flipped_ = nullptr;
    QComboBox* use_ = nullptr;
    QComboBox* seat_ = nullptr;
    bool oldClearance_ = false;
    bool tapped_ = false;
    QComboBox* screws_ = nullptr;
    QComboBox* fastener_ = nullptr;
    QComboBox* screw_ = nullptr;
    QComboBox* fit_ = nullptr;
    QComboBox* thread_ = nullptr;
    QComboBox* pipe_ = nullptr;
    QComboBox* size_ = nullptr;
    QComboBox* threadClass_ = nullptr;
    ValueBox* diameter_ = nullptr;
    ValueBox* pitch_ = nullptr;
    double nominal_ = 0.0;
    ValueBox* threadDepth_ = nullptr;
    QCheckBox* modeled_ = nullptr;
    QCheckBox* left_ = nullptr;
    QComboBox* extent_ = nullptr;
    ValueBox* depth_ = nullptr;
    ValueBox* tip_ = nullptr;
    ValueBox* headDiameter_ = nullptr;
    ValueBox* headDepth_ = nullptr;
    ValueBox* headAngle_ = nullptr;
    std::shared_ptr<Filled> filled_;
};

void HoleForm::Run() {
    AskPlace();

    // What the hole is for, and where the head goes
    AskUse();

    // Threads
    AskSizes();

    ReadAnswers();

    form_.PlaceByClicks(at_);
    form_.AddArrow("depth", depth_, [this]() -> std::optional<viewport::Handle> {
        const auto plane = at_.face->items.empty() || !at_.face->shown ? kernel::Result<kernel::Plane3>::Failure("")
                                                                       : form_.PlacePlane(at_.face);
        if (!plane) {
            return std::nullopt;
        }
        auto handle = FeatureForm::OnPlane(plane.value, at_.u->value(), at_.v->value(), -1);
        std::vector<document::EdgeDistance> edges;
        for (const auto& edge : form_.EdgesIn(at_.edges)) {
            edges.push_back({edge, at_.distances.at(std::min<std::size_t>(edges.size(), 1))->value()});
        }
        if (const auto placed = document::PlaceHole(plane.value, handle.origin, edges)) {
            handle.origin = placed.value;
        }
        handle.value = depth_->value();
        return handle;
    });

    filled_ = std::make_shared<Filled>(Filled{form_.IsNew() || oldClearance_ ? QString() : ScrewNow(), -1,
                                              screws_->currentIndex(), fastener_->currentIndex(), -1});
    if (oldClearance_) {
        seat_->setCurrentIndex(kNoSeat);
    }
    form_.OnChange([this] { OnInput(); });
}

void HoleForm::AskPlace() {
    const bool hadFace = form_.offered_.kind == FeatureForm::Kind::Face;
    auto* place = form_.panel_.AddChoice(QStringLiteral("place"), form_.Tr("Place:"), {form_.Tr("On a face")});
    at_ = form_.AddHolePlace(form_.Tr("Click where the hole goes on a flat or a round face"));
    form_.aroundAxis_ = form_.Angle(param::kAngleDeg, "angle", form_.Tr("Angle around the axis:"), 0.0, -360.0, 360.0);
    if (form_.IsNew()) {
        form_.TurnToClick(at_.face);
    }
    if (form_.workspace_.HasSketch()) {
        place->addItem(form_.Tr("At the points of a sketch"));
        sketch_ = form_.SketchChoice("sketch", form_.Tr("Sketch:"), FeatureForm::Shape::Points, form_.start_.referenceFeatureId);
        body_ = form_.TargetBody(form_.Tr("Select a body"));
        flipped_ = form_.Check(param::kFlipped, "flipped", form_.Tr("Drill the other way"));
        const auto chosen = form_.workspace_.session_.GetFeature(sketch_->currentData().toString().toStdString());
        const bool hasPoints = chosen && chosen->sketch && !document::LoosePointsOf(*chosen->sketch).empty();
        place->setCurrentIndex(form_.IsNew() ? (!hadFace && hasPoints ? 1 : 0) : (form_.start_.referenceFeatureId.empty() ? 0 : 1));
    }
    at_.onFace = [place]() { return place->currentIndex() == 0; };
    form_.OnRead([this, place, sketch = sketch_, at = at_](FeatureNode& f) {
        const bool onFace = place->currentIndex() == 0;
        f.referenceFeatureId = onFace ? std::string() : sketch->currentData().toString().toStdString();
        FeatureForm::ReadHolePlace(at, f);
        if (!onFace || form_.RoundFaceIn(at.face) < 0) {
            Remove(f, {param::kAngleDeg});
        }
    });
}

void HoleForm::AskUse() {
    use_ = form_.panel_.AddChoice(
        QStringLiteral("use"), form_.Tr("Hole:"),
        {form_.Tr("Simple"), form_.Tr("Clearance for a screw"), form_.Tr("Tapped"), form_.Tr("Tapped for a pipe")});
    seat_ = form_.Choice(param::kKind, "type", form_.Tr("Seat:"),
                         {form_.Tr("None"), form_.Tr("Counterbore"), form_.Tr("Countersink"), form_.Tr("Clearance"), form_.Tr("Spotface")}, 0);
    form_.AsIcons(use_, {"hole-simple", "hole-clearance", "hole-tapped", "hole-pipe"});
    form_.AsIcons(seat_, {"seat-none", "hole-counterbore", "hole-countersink", "hole-clearance", "hole-spotface"});
    form_.panel_.SetEntryShown(seat_, kOldClearance, false);
    oldClearance_ = seat_->currentIndex() == kOldClearance;
    tapped_ = form_.Whole(param::kTapped, 0) != 0;
    use_->setCurrentIndex(
        static_cast<int>(tapped_ ? (form_.Whole(param::kTaperThread, 0) != 0 ? HoleUse::PipeThread : HoleUse::Thread)
                         : oldClearance_ || form_.Value(param::kScrew, 0.0) > 0.0 ? HoleUse::Screw
                                                                                  : HoleUse::Plain));

    // Screws
    screws_ = form_.panel_.AddChoice(QStringLiteral("screwStandard"), form_.Tr("Standard:"), {form_.Tr("Metric (ISO)"), form_.Tr("Inch (ASME)")});
    fastener_ = form_.panel_.AddChoice(QStringLiteral("fastener"), form_.Tr("Fastener:"),
                                       {form_.Tr("Socket Head Cap Screw"), form_.Tr("Hex Bolt"), form_.Tr("Countersunk Screw")});
    screw_ = form_.panel_.AddChoice(QStringLiteral("screwSize"), form_.Tr("Size:"), {});
    fit_ = form_.panel_.AddChoice(QStringLiteral("fit"), form_.Tr("Fit:"), {form_.Tr("Close"), form_.Tr("Normal"), form_.Tr("Loose")});
    const double storedScrew = oldClearance_ ? form_.Value(param::kDiameter, 6.0) : form_.Value(param::kScrew, 6.0);
    const auto isListed = [](bool inch, double diameter) {
        const auto& all = generators::ScrewSizes(inch);
        return std::any_of(all.begin(), all.end(), [&](const auto& each) { return std::abs(each.diameter - diameter) < 1.0e-6; });
    };
    screws_->setCurrentIndex(!isListed(false, storedScrew) && isListed(true, storedScrew) ? 1 : 0);
    ListScrews(screws_->currentIndex(), storedScrew);
    fastener_->setCurrentIndex(std::clamp(form_.Whole(param::kFastener, 0), 0, 2));
    fit_->setCurrentIndex(std::clamp(form_.Whole(param::kFit, 1), 0, 2));
}

HoleUse HoleForm::UsedFor() {
    return static_cast<HoleUse>(use_->currentIndex());
}

void HoleForm::ListScrews(int standard, double wanted) {
    ListSizes(screw_, generators::ScrewSizes(standard == 1), wanted, [](const auto& size) { return size.diameter; });
}

void HoleForm::AskSizes() {
    thread_ = form_.panel_.AddChoice(QStringLiteral("thread"), form_.Tr("Thread:"),
                                     {form_.Tr("ISO Metric"), form_.Tr("ISO Metric, fine"), form_.Tr("Unified, UNC"),
                                      form_.Tr("Unified, UNF"), form_.Tr("Own values")});
    pipe_ = form_.panel_.AddChoice(QStringLiteral("pipeThread"), form_.Tr("Thread:"), {form_.Tr("NPT (ASME B1.20.1)"), form_.Tr("Rc (ISO 7-1)")});
    size_ = form_.panel_.AddChoice(QStringLiteral("threadSize"), form_.Tr("Size:"), {});
    threadClass_ = form_.panel_.AddChoice(QStringLiteral("threadClass"), form_.Tr("Class:"), {});
    diameter_ = form_.Positive(param::kDiameter, "diameter", form_.Tr("Diameter:"), 6.0);
    pitch_ = form_.Positive(param::kPitch, "pitch", form_.Tr("Pitch:"), 1.0);
    nominal_ = form_.Value(param::kDiameter, 6.0);
    if (UsedFor() == HoleUse::PipeThread) {
        TaperStandard standard{};
        if (generators::FindTaperThread(nominal_, form_.Value(param::kPitch, 1.0), &standard)) {
            pipe_->setCurrentIndex(static_cast<int>(standard));
        }
    } else if (tapped_) {
        ThreadSeries series{};
        thread_->setCurrentIndex(generators::FindThread(nominal_, form_.Value(param::kPitch, 1.0), &series) ? static_cast<int>(series) : kOwnThread);
    }
    ListClasses(threadClass_, IsUnified(thread_->currentIndex()), true);
    threadClass_->setCurrentIndex(std::clamp(form_.Whole(param::kThreadClass, 0), 0, threadClass_->count() - 1));

    threadDepth_ = form_.Length(param::kThreadDepth, "threadDepth", form_.Tr("Thread depth (0 is all):"), 0.0, 0.0);
    modeled_ = form_.Check(param::kModeled, "modeled", form_.Tr("Cut the thread into the solid"));
    left_ = form_.Check(param::kLeftHanded, "leftHanded", form_.Tr("Left-handed"));
    extent_ = form_.Choice(param::kThroughAll, "extent", form_.Tr("Termination:"), {form_.Tr("Distance"), form_.Tr("Through All")}, 0);
    form_.AsIcons(extent_, {"extent-distance", "extent-through-all"});
    depth_ = form_.Positive(param::kDepth, "depth", form_.Tr("Depth:"), 12.0);
    tip_ = form_.Angle(param::kPointAngleDeg, "pointAngle", form_.Tr("Tip angle (0 is flat):"), form_.IsNew() ? 118.0 : 0.0, 0.0, 179.0);
    headDiameter_ = form_.Positive(param::kHeadDiameter, "headDiameter", form_.Tr("Head diameter:"), 12.0);
    headDepth_ = form_.Positive(param::kHeadDepth, "headDepth", form_.Tr("Head depth:"), 6.0);
    headAngle_ = form_.Angle(param::kHeadAngleDeg, "headAngle", form_.Tr("Head angle:"), 90.0, 20.0, 160.0);
}

void HoleForm::ReadAnswers() {
    form_.OnRead([this](FeatureNode& f) {
        const HoleUse now = UsedFor();
        if (now != HoleUse::Thread && now != HoleUse::PipeThread) {
            Remove(f, {param::kTapped, param::kPitch, param::kThreadDepth, param::kModeled, param::kLeftHanded});
        } else {
            f.parameters[param::kTapped] = 1.0;
        }
        Remove(f, {param::kThreadClass, param::kTaperThread, param::kScrew, param::kFastener, param::kFit});
        const auto use2 = [&f](const char* name, double value) {
            f.parameters[name] = value;
            f.formulas.erase(name);
        };
        const auto row = static_cast<std::size_t>(std::max(0, size_->currentIndex()));
        if (now == HoleUse::Screw) {
            const double screwed = screw_->currentData().toDouble();
            use2(param::kScrew, screwed);
            use2(param::kFastener, fastener_->currentIndex());
            use2(param::kFit, fit_->currentIndex());
            use2(param::kDiameter, generators::ClearanceHole(screwed, static_cast<HoleFit>(fit_->currentIndex())));
        } else if (now == HoleUse::PipeThread) {
            const auto& chosen = generators::TaperThreads(static_cast<TaperStandard>(pipe_->currentIndex())).at(row);
            use2(param::kTaperThread, 1.0);
            use2(param::kDiameter, chosen.diameter);
            use2(param::kPitch, chosen.pitch);
            Remove(f, {param::kModeled, param::kLeftHanded});
        } else if (now == HoleUse::Thread) {
            use2(param::kThreadClass, std::max(0, threadClass_->currentIndex()));
            if (thread_->currentIndex() != kOwnThread) {
                const auto& chosen = generators::ThreadSizes(static_cast<ThreadSeries>(thread_->currentIndex())).at(row);
                use2(param::kDiameter, chosen.diameter);
                use2(param::kPitch, chosen.pitch);
            }
        }
    });
}

QString HoleForm::ScrewNow() {
    return UsedFor() != HoleUse::Screw
               ? QString()
               : QStringLiteral("%1 %2 %3").arg(fastener_->currentIndex()).arg(screw_->currentText()).arg(seat_->currentIndex());
}

void HoleForm::OnInput() {
    const bool onFace = at_.onFace();
    if (sketch_) {
        form_.panel_.SetShown(sketch_, !onFace);
        form_.panel_.SetShown(body_->button, !onFace);
        form_.panel_.SetShown(flipped_, !onFace);
    }
    form_.ShowHolePlace(at_);
    form_.panel_.SetShown(form_.aroundAxis_, at_.onFace() && form_.RoundFaceIn(at_.face) >= 0);
    form_.panel_.SetShown(depth_, extent_->currentIndex() == 0);
    form_.panel_.SetShown(tip_, extent_->currentIndex() == 0);

    const HoleUse now = UsedFor();
    const bool screwed = now == HoleUse::Screw;
    if (filled_->standard != screws_->currentIndex()) {
        filled_->standard = screws_->currentIndex();
        ListScrews(filled_->standard, screw_->currentData().toDouble());
    }
    if (screwed && filled_->fastener != fastener_->currentIndex()) {
        filled_->fastener = fastener_->currentIndex();
        if (seat_->currentIndex() != kNoSeat) { // The seat that this head needs
            seat_->setCurrentIndex(static_cast<HoleFastener>(filled_->fastener) == HoleFastener::Countersunk ? kCountersink : kCounterbore);
        }
    }
    FillFromScrew(screwed);
    form_.panel_.SetShown(screws_, screwed);
    form_.panel_.SetShown(fastener_, screwed);
    form_.panel_.SetShown(screw_, screwed);
    form_.panel_.SetShown(fit_, screwed);

    const bool threaded = now == HoleUse::Thread;
    const bool piped = now == HoleUse::PipeThread;
    const bool own = threaded && thread_->currentIndex() == kOwnThread;
    const int sizes = piped ? 10 + pipe_->currentIndex() : threaded && !own ? thread_->currentIndex()
                                                                            : filled_->sizes;
    if (sizes != filled_->sizes) {
        const double wanted = filled_->sizes < 0 ? nominal_ : size_->currentData().toDouble();
        filled_->sizes = sizes;
        const auto diameterOf = [](const auto& each) { return each.diameter; };
        piped ? ListSizes(size_, generators::TaperThreads(static_cast<TaperStandard>(pipe_->currentIndex())), wanted, diameterOf)
              : ListSizes(size_, generators::ThreadSizes(static_cast<ThreadSeries>(sizes)), wanted, diameterOf);
    }
    if (piped && filled_->pipeRow != sizes * 100 + size_->currentIndex()) {
        const bool isStored = filled_->pipeRow < 0 && !form_.IsNew() && form_.Whole(param::kTaperThread, 0) != 0;
        filled_->pipeRow = sizes * 100 + size_->currentIndex();
        const auto& chosen = generators::TaperThreads(static_cast<TaperStandard>(pipe_->currentIndex()))
                                 .at(static_cast<std::size_t>(size_->currentIndex()));
        if (!isStored) {
            threadDepth_->setValue(chosen.length);
            depth_->setValue(std::max(depth_->value(), std::ceil(chosen.length + 3.0 * chosen.pitch)));
        }
    }
    if (threaded) {
        ListClasses(threadClass_, IsUnified(thread_->currentIndex()), true);
    }
    form_.panel_.SetShown(thread_, threaded);
    form_.panel_.SetShown(pipe_, piped);
    form_.panel_.SetShown(size_, piped || (threaded && !own));
    form_.panel_.SetShown(threadClass_, threaded);
    form_.panel_.SetShown(diameter_, now == HoleUse::Plain || own);
    form_.panel_.SetShown(pitch_, own);
    form_.panel_.SetShown(threadDepth_, threaded || piped);
    form_.panel_.SetShown(modeled_, threaded);
    form_.panel_.SetShown(left_, threaded);
    const int kind = seat_->currentIndex();
    const bool recess = kind == kCounterbore || kind == document::kSpotfaceHole;
    form_.panel_.SetShown(headDiameter_, recess || kind == kCountersink);
    form_.panel_.SetShown(headDepth_, recess);
    form_.panel_.SetShown(headAngle_, kind == kCountersink);
}

void HoleForm::FillFromScrew(bool screwed) {
    if (const QString what = ScrewNow(); what != filled_->screw) {
        filled_->screw = what;
        const bool sinks = seat_->currentIndex() == kCountersink;
        const auto kind = sinks ? HoleFastener::Countersunk : static_cast<HoleFastener>(fastener_->currentIndex());
        const auto room = generators::SeatFor(screw_->currentData().toDouble(), kind);
        if (screwed && room.diameter > 0.0) {
            headDiameter_->setValue(room.diameter);
            if (room.depth > 0.0) {
                headDepth_->setValue(seat_->currentIndex() == document::kSpotfaceHole ? 1.0 : room.depth);
            }
            if (room.angleDeg > 0.0) {
                headAngle_->setValue(room.angleDeg);
            }
        }
    }
}

void FeatureForm::Hole() {
    (new HoleForm(*this))->Run();
}

void FeatureForm::Thread() {
    auto* face = TargetFace(Tr("Select a round face, such as a hole or a shaft"));
    auto* thread = panel_.AddChoice(QStringLiteral("thread"), Tr("Standard:"),
                                    {Tr("ISO Metric"), Tr("ISO Metric, fine"), Tr("Unified, UNC"), Tr("Unified, UNF"), Tr("Own values")});
    auto* size = panel_.AddChoice(QStringLiteral("threadSize"), Tr("Size:"), {});
    auto* threadClass = panel_.AddChoice(QStringLiteral("threadClass"), Tr("Class:"), {});
    auto* unified = panel_.AddCheck(QStringLiteral("unified"), Tr("Unified (inch) profile"), Whole(param::kStandard, 0) != 0);
    auto* pitch = Positive(param::kPitch, "pitch", Tr("Pitch:"), 1.25);
    auto* whole = panel_.AddCheck(QStringLiteral("fullLength"), Tr("Full length"), IsNew() || !start_.parameters.contains(param::kLength));
    auto* length = Positive(param::kLength, "length", Tr("Length:"), 10.0);
    auto* modeled = Check(param::kModeled, "modeled", Tr("Cut the thread into the solid"));
    Check(param::kLeftHanded, "leftHanded", Tr("Left-handed"));
    auto* flipped = Check(param::kFlipped, "flipped", Tr("Start at the other end"));
    if (!IsNew()) {
        ThreadSeries series{};
        thread->setCurrentIndex(start_.parameters.contains(param::kDiameter) &&
                                        generators::FindThread(Value(param::kDiameter, 0.0), Value(param::kPitch, 1.25), &series)
                                    ? static_cast<int>(series)
                                    : kOwnThread);
    }
    const auto isHole = [this, face]() {
        if (face->items.empty()) {
            return false;
        }
        const auto shape = workspace_.session_.GetBodyShape(face->BodyId());
        const auto index = workspace_.session_.ResolveFaceIndex(face->BodyId(), face->FirstId());
        return shape && index && kernel::IsHoleWall(shape.value, *index);
    };
    struct Listed {
        int series = -1;
        double diameter = -1.0;
        bool isHole = false;
    };
    auto listed = std::make_shared<Listed>();
    OnChange([=, this]() {
        const int series = thread->currentIndex();
        const bool own = series == kOwnThread;
        const Listed now{series, FaceDiameter(face), isHole()};
        if (!own && (now.series != listed->series || std::abs(now.diameter - listed->diameter) > 1.0e-6)) {
            const bool isFirst = listed->series < 0 && !IsNew();
            const auto& sizes = generators::ThreadSizes(static_cast<ThreadSeries>(series));
            if (isFirst) { // The size that is stored
                ListSizes(size, sizes, Value(param::kDiameter, 0.0), [](const auto& each) { return each.diameter; });
            } else { // The one that this face was drilled or turned for
                ListSizes(size, sizes, now.diameter, [&](const auto& each) { return now.isHole ? generators::TapDrill(each.diameter, each.pitch) : each.diameter; });
            }
        }
        const bool isInch = own ? unified->isChecked() : IsUnified(series);
        ListClasses(threadClass, isInch, now.isHole);
        if (listed->series < 0) {
            threadClass->setCurrentIndex(std::clamp(Whole(param::kThreadClass, 0), 0, threadClass->count() - 1));
        }
        *listed = now;
        panel_.SetShown(size, !own);
        panel_.SetShown(pitch, own);
        panel_.SetShown(unified, own);
        panel_.SetShown(length, !whole->isChecked());
        panel_.SetShown(flipped, modeled->isChecked() || !whole->isChecked());
    });
    OnRead([=](FeatureNode& f) {
        const int series = thread->currentIndex();
        const bool own = series == kOwnThread;
        f.parameters[param::kStandard] = (own ? unified->isChecked() : IsUnified(series)) ? 1.0 : 0.0;
        f.parameters[param::kThreadClass] = std::max(0, threadClass->currentIndex());
        Remove(f, {param::kDiameter});
        if (!own) {
            const auto& chosen = generators::ThreadSizes(static_cast<ThreadSeries>(series)).at(static_cast<std::size_t>(std::max(0, size->currentIndex())));
            f.parameters[param::kDiameter] = chosen.diameter;
            f.parameters[param::kPitch] = chosen.pitch;
            f.formulas.erase(param::kPitch);
        }
        if (whole->isChecked()) {
            Remove(f, {param::kLength});
        }
    });
}

} // namespace spark3d::ui::desktop
