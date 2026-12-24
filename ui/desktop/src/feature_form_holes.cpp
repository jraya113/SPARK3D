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

void FeatureForm::PlaceByClicks(const HolePlaceInputs& in) {
    const auto planeOf = [this, face = in.face]() -> std::optional<kernel::Plane3> {
        if (face->items.empty() || !face->shown) {
            return std::nullopt;
        }
        const auto plane = PlacePlane(face);
        return plane ? std::optional(plane.value) : std::nullopt;
    };
    const auto start = [in](const kernel::Plane3& plane) {
        return Along(Along(plane.origin, plane.xDir, in.u->value()), Across(plane), in.v->value());
    };
    const auto moveTo = [in](const kernel::Plane3& plane, const Vec3& at) {
        const Vec3 from = Along(at, plane.origin, -1.0);
        in.u->setValue(Dot(from, plane.xDir));
        in.v->setValue(Dot(from, Across(plane)));
    };
    /// Where the hole is with the given edges
    const auto placeWith = [this, in, start](const kernel::Plane3& plane, std::size_t count) {
        std::vector<document::EdgeDistance> edges;
        for (const auto& edge : EdgesIn(in.edges)) {
            if (edges.size() < count) {
                edges.push_back({edge, in.distances.at(std::min<std::size_t>(edges.size(), 1))->value()});
            }
        }
        const auto at = document::PlaceHole(plane, start(plane), edges);
        return at ? at.value : start(plane);
    };
    struct Known {
        std::string face;
        std::vector<viewport::SelectionInfo> edges;
    };
    auto known = std::make_shared<Known>(Known{in.face->FirstId(), in.edges->items});
    if (OnDesktop() && !in.face->items.empty()) {
        panel_.Activate(in.edges);
    }
    OnChange([=, this]() {
        if (!in.onFace()) {
            return;
        }
        const bool hadEdges = !in.edges->items.empty();
        // A click on a face puts the hole there, also while edges are being picked.
        const auto clicked = std::find_if(in.edges->items.begin(), in.edges->items.end(), [](const auto& item) { return item.kind == Kind::Face; });
        const bool onSame = clicked != in.edges->items.end();
        if (onSame) {
            in.face->items = {*clicked};
            in.edges->items.clear();
            panel_.SetItems(in.face, in.face->items);
            panel_.SetItems(in.edges, {});
        }
        if (onSame || known->face != in.face->FirstId()) {
            TurnToClick(in.face);
        }
        const auto plane = planeOf();
        if (onSame || known->face != in.face->FirstId()) {
            known->face = in.face->FirstId();
            if (!onSame && hadEdges) {
                panel_.SetItems(in.edges, {}); // They belong to another face.
            }
            const auto at = workspace_.viewport_ ? workspace_.viewport_->ClickedPoint() : std::nullopt;
            if (plane && at) {
                moveTo(*plane, *at);
                for (auto* box : {in.u, in.v}) { // A click is not more exact than this.
                    box->setValue(std::round(10.0 * box->value()) / 10.0);
                }
            }
            if (plane) {
                panel_.Activate(in.edges);
            }
        }
        if (plane && in.edges->items != known->edges) {
            auto items = in.edges->items;
            const auto infos = EdgesIn(in.edges);
            // A round edge gives the center alone, and of straight edges the last two count.
            if (infos.size() == items.size() && !infos.empty()) {
                if (infos.back().curveType == kernel::EdgeCurveType::Circle) {
                    items.erase(items.begin(), items.end() - 1);
                } else {
                    for (std::size_t i = infos.size(); i-- > 0;) {
                        if (infos[i].curveType == kernel::EdgeCurveType::Circle) {
                            items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
                        }
                    }
                    if (items.size() > 2) {
                        items.erase(items.begin(), items.end() - 2);
                    }
                }
            }
            // The hole stays where it is until a distance changes.
            const std::vector<viewport::SelectionInfo> before = known->edges;
            in.edges->items = before;
            const Vec3 at = placeWith(*plane, before.size());
            in.edges->items = items;
            moveTo(*plane, at);
            const auto left = EdgesIn(in.edges);
            for (std::size_t i = 0; i < std::min<std::size_t>(left.size(), 2); ++i) {
                if (const auto way = document::AwayFromEdge(*plane, at, left[i])) {
                    in.distances.at(i)->setValue(std::max(0.0, Dot(Along(at, left[i].start, -1.0), *way)));
                }
            }
            known->edges = items;
            panel_.SetItems(in.edges, items);
            panel_.Activate(in.edges);
        }
        known->edges = in.edges->items;
    });
    for (std::size_t i = 0; i < 2; ++i) {
        AddArrow(i == 0 ? "edge1" : "edge2", in.distances.at(i), [=, this]() -> std::optional<viewport::Handle> {
            const auto plane = planeOf();
            const auto edges = EdgesIn(in.edges);
            if (!plane || i >= edges.size()) {
                return std::nullopt;
            }
            const Vec3 at = placeWith(*plane, edges.size());
            const auto way = document::AwayFromEdge(*plane, at, edges[i]);
            if (!way) {
                return std::nullopt;
            }
            viewport::Handle handle;
            handle.value = in.distances.at(i)->value();
            handle.origin = Along(at, *way, -handle.value);
            handle.direction = *way;
            return handle;
        });
    }
    const auto offset = [=](ValueBox* box, bool first) {
        return [=]() -> std::optional<viewport::Handle> {
            const auto plane = planeOf();
            if (!plane || !in.edges->items.empty()) {
                return std::nullopt;
            }
            auto handle = OnPlane(*plane, first ? 0.0 : in.u->value(), first ? in.v->value() : 0.0, first ? 0 : 1);
            handle.value = box->value();
            return handle;
        };
    };
    AddArrow("offsetU", in.u, offset(in.u, true));
    AddArrow("offsetV", in.v, offset(in.v, false));
}

void FeatureForm::TurnToClick(const PickField* field) {
    const int round = aroundAxis_ ? RoundFaceIn(field) : -1;
    const auto at = round >= 0 && workspace_.viewport_ ? workspace_.viewport_->ClickedPoint() : std::nullopt;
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
    panel_.SetShown(in.face->button, in.onFace());
    panel_.SetShown(in.edges->button, in.onFace());
    for (std::size_t i = 0; i < 2; ++i) {
        panel_.SetShown(in.distances.at(i), i < edges.size() && edges[i].curveType != kernel::EdgeCurveType::Circle);
    }
    panel_.SetShown(in.u, in.onFace() && edges.empty());
    panel_.SetShown(in.v, in.onFace() && edges.empty());
}

void FeatureForm::Hole() {
    const bool hadFace = offered_.kind == Kind::Face;
    auto* place = panel_.AddChoice(QStringLiteral("place"), Tr("Place:"), {Tr("On a face")});
    HolePlaceInputs at = AddHolePlace(Tr("Click where the hole goes on a flat or a round face"));
    aroundAxis_ = Angle(param::kAngleDeg, "angle", Tr("Angle around the axis:"), 0.0, -360.0, 360.0);
    if (IsNew()) {
        TurnToClick(at.face);
    }
    QComboBox* sketch = nullptr;
    PickField* body = nullptr;
    QCheckBox* flipped = nullptr;
    if (workspace_.HasSketch()) {
        place->addItem(Tr("At the points of a sketch"));
        sketch = SketchChoice("sketch", Tr("Sketch:"), Shape::Points, start_.referenceFeatureId);
        body = TargetBody(Tr("Select a body"));
        flipped = Check(param::kFlipped, "flipped", Tr("Drill the other way"));
        const auto chosen = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        const bool hasPoints = chosen && chosen->sketch && !document::LoosePointsOf(*chosen->sketch).empty();
        place->setCurrentIndex(IsNew() ? (!hadFace && hasPoints ? 1 : 0) : (start_.referenceFeatureId.empty() ? 0 : 1));
    }
    at.onFace = [place]() { return place->currentIndex() == 0; };
    OnRead([this, place, sketch, at](FeatureNode& f) {
        const bool onFace = place->currentIndex() == 0;
        f.referenceFeatureId = onFace ? std::string() : sketch->currentData().toString().toStdString();
        ReadHolePlace(at, f);
        if (!onFace || RoundFaceIn(at.face) < 0) {
            Remove(f, {param::kAngleDeg});
        }
    });

    // What the hole is for, and where the head goes
    auto* use = panel_.AddChoice(QStringLiteral("use"), Tr("Hole:"), {Tr("Simple"), Tr("Clearance for a screw"), Tr("Tapped"), Tr("Tapped for a pipe")});
    auto* seat = Choice(param::kKind, "type", Tr("Seat:"),
                        {Tr("None"), Tr("Counterbore"), Tr("Countersink"), Tr("Clearance"), Tr("Spotface")}, 0);
    AsIcons(use, {"hole-simple", "hole-clearance", "hole-tapped", "hole-pipe"});
    AsIcons(seat, {"seat-none", "hole-counterbore", "hole-countersink", "hole-clearance", "hole-spotface"});
    panel_.SetEntryShown(seat, kOldClearance, false);
    const bool oldClearance = seat->currentIndex() == kOldClearance;
    const bool tapped = Whole(param::kTapped, 0) != 0;
    use->setCurrentIndex(static_cast<int>(tapped ? (Whole(param::kTaperThread, 0) != 0 ? HoleUse::PipeThread : HoleUse::Thread)
                                          : oldClearance || Value(param::kScrew, 0.0) > 0.0 ? HoleUse::Screw
                                                                                            : HoleUse::Plain));
    const auto usedFor = [use]() { return static_cast<HoleUse>(use->currentIndex()); };

    // Screws
    auto* screws = panel_.AddChoice(QStringLiteral("screwStandard"), Tr("Standard:"), {Tr("Metric (ISO)"), Tr("Inch (ASME)")});
    auto* fastener = panel_.AddChoice(QStringLiteral("fastener"), Tr("Fastener:"), {Tr("Socket Head Cap Screw"), Tr("Hex Bolt"), Tr("Countersunk Screw")});
    auto* screw = panel_.AddChoice(QStringLiteral("screwSize"), Tr("Size:"), {});
    auto* fit = panel_.AddChoice(QStringLiteral("fit"), Tr("Fit:"), {Tr("Close"), Tr("Normal"), Tr("Loose")});
    const double storedScrew = oldClearance ? Value(param::kDiameter, 6.0) : Value(param::kScrew, 6.0);
    const auto isListed = [](bool inch, double diameter) {
        const auto& all = generators::ScrewSizes(inch);
        return std::any_of(all.begin(), all.end(), [&](const auto& each) { return std::abs(each.diameter - diameter) < 1.0e-6; });
    };
    screws->setCurrentIndex(!isListed(false, storedScrew) && isListed(true, storedScrew) ? 1 : 0);
    const auto listScrews = [screw](int standard, double wanted) {
        ListSizes(screw, generators::ScrewSizes(standard == 1), wanted, [](const auto& size) { return size.diameter; });
    };
    listScrews(screws->currentIndex(), storedScrew);
    fastener->setCurrentIndex(std::clamp(Whole(param::kFastener, 0), 0, 2));
    fit->setCurrentIndex(std::clamp(Whole(param::kFit, 1), 0, 2));

    // Threads
    auto* thread = panel_.AddChoice(QStringLiteral("thread"), Tr("Thread:"),
                                    {Tr("ISO Metric"), Tr("ISO Metric, fine"), Tr("Unified, UNC"), Tr("Unified, UNF"), Tr("Own values")});
    auto* pipe = panel_.AddChoice(QStringLiteral("pipeThread"), Tr("Thread:"), {Tr("NPT (ASME B1.20.1)"), Tr("Rc (ISO 7-1)")});
    auto* size = panel_.AddChoice(QStringLiteral("threadSize"), Tr("Size:"), {});
    auto* threadClass = panel_.AddChoice(QStringLiteral("threadClass"), Tr("Class:"), {});
    auto* diameter = Positive(param::kDiameter, "diameter", Tr("Diameter:"), 6.0);
    auto* pitch = Positive(param::kPitch, "pitch", Tr("Pitch:"), 1.0);
    const double nominal = Value(param::kDiameter, 6.0);
    if (usedFor() == HoleUse::PipeThread) {
        TaperStandard standard{};
        if (generators::FindTaperThread(nominal, Value(param::kPitch, 1.0), &standard)) {
            pipe->setCurrentIndex(static_cast<int>(standard));
        }
    } else if (tapped) {
        ThreadSeries series{};
        thread->setCurrentIndex(generators::FindThread(nominal, Value(param::kPitch, 1.0), &series) ? static_cast<int>(series) : kOwnThread);
    }
    ListClasses(threadClass, IsUnified(thread->currentIndex()), true);
    threadClass->setCurrentIndex(std::clamp(Whole(param::kThreadClass, 0), 0, threadClass->count() - 1));

    auto* threadDepth = Length(param::kThreadDepth, "threadDepth", Tr("Thread depth (0 is all):"), 0.0, 0.0);
    auto* modeled = Check(param::kModeled, "modeled", Tr("Cut the thread into the solid"));
    auto* left = Check(param::kLeftHanded, "leftHanded", Tr("Left-handed"));
    auto* extent = Choice(param::kThroughAll, "extent", Tr("Termination:"), {Tr("Distance"), Tr("Through All")}, 0);
    AsIcons(extent, {"extent-distance", "extent-through-all"});
    auto* depth = Positive(param::kDepth, "depth", Tr("Depth:"), 12.0);
    auto* tip = Angle(param::kPointAngleDeg, "pointAngle", Tr("Tip angle (0 is flat):"), IsNew() ? 118.0 : 0.0, 0.0, 179.0);
    auto* headDiameter = Positive(param::kHeadDiameter, "headDiameter", Tr("Head diameter:"), 12.0);
    auto* headDepth = Positive(param::kHeadDepth, "headDepth", Tr("Head depth:"), 6.0);
    auto* headAngle = Angle(param::kHeadAngleDeg, "headAngle", Tr("Head angle:"), 90.0, 20.0, 160.0);

    OnRead([=](FeatureNode& f) {
        const HoleUse now = usedFor();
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
        const auto row = static_cast<std::size_t>(std::max(0, size->currentIndex()));
        if (now == HoleUse::Screw) {
            const double screwed = screw->currentData().toDouble();
            use2(param::kScrew, screwed);
            use2(param::kFastener, fastener->currentIndex());
            use2(param::kFit, fit->currentIndex());
            use2(param::kDiameter, generators::ClearanceHole(screwed, static_cast<HoleFit>(fit->currentIndex())));
        } else if (now == HoleUse::PipeThread) {
            const auto& chosen = generators::TaperThreads(static_cast<TaperStandard>(pipe->currentIndex())).at(row);
            use2(param::kTaperThread, 1.0);
            use2(param::kDiameter, chosen.diameter);
            use2(param::kPitch, chosen.pitch);
            Remove(f, {param::kModeled, param::kLeftHanded});
        } else if (now == HoleUse::Thread) {
            use2(param::kThreadClass, std::max(0, threadClass->currentIndex()));
            if (thread->currentIndex() != kOwnThread) {
                const auto& chosen = generators::ThreadSizes(static_cast<ThreadSeries>(thread->currentIndex())).at(row);
                use2(param::kDiameter, chosen.diameter);
                use2(param::kPitch, chosen.pitch);
            }
        }
    });

    PlaceByClicks(at);
    AddArrow("depth", depth, [=, this]() -> std::optional<viewport::Handle> {
        const auto plane = at.face->items.empty() || !at.face->shown ? kernel::Result<kernel::Plane3>::Failure("")
                                                                     : PlacePlane(at.face);
        if (!plane) {
            return std::nullopt;
        }
        auto handle = OnPlane(plane.value, at.u->value(), at.v->value(), -1);
        std::vector<document::EdgeDistance> edges;
        for (const auto& edge : EdgesIn(at.edges)) {
            edges.push_back({edge, at.distances.at(std::min<std::size_t>(edges.size(), 1))->value()});
        }
        if (const auto placed = document::PlaceHole(plane.value, handle.origin, edges)) {
            handle.origin = placed.value;
        }
        handle.value = depth->value();
        return handle;
    });

    // What fills in the numbers of the head, and which list `size` holds now
    struct Filled {
        QString screw;
        int sizes = -1;
        int standard = 0;
        int fastener = 0;
        int pipeRow = -1;
    };
    const auto screwNow = [=]() {
        return usedFor() != HoleUse::Screw
                   ? QString()
                   : QStringLiteral("%1 %2 %3").arg(fastener->currentIndex()).arg(screw->currentText()).arg(seat->currentIndex());
    };
    auto filled = std::make_shared<Filled>(Filled{IsNew() || oldClearance ? QString() : screwNow(), -1, screws->currentIndex(), fastener->currentIndex(), -1});
    if (oldClearance) {
        seat->setCurrentIndex(kNoSeat);
    }
    OnChange([=, this]() {
        const bool onFace = at.onFace();
        if (sketch) {
            panel_.SetShown(sketch, !onFace);
            panel_.SetShown(body->button, !onFace);
            panel_.SetShown(flipped, !onFace);
        }
        ShowHolePlace(at);
        panel_.SetShown(aroundAxis_, at.onFace() && RoundFaceIn(at.face) >= 0);
        panel_.SetShown(depth, extent->currentIndex() == 0);
        panel_.SetShown(tip, extent->currentIndex() == 0);

        const HoleUse now = usedFor();
        const bool screwed = now == HoleUse::Screw;
        if (filled->standard != screws->currentIndex()) {
            filled->standard = screws->currentIndex();
            listScrews(filled->standard, screw->currentData().toDouble());
        }
        if (screwed && filled->fastener != fastener->currentIndex()) {
            filled->fastener = fastener->currentIndex();
            if (seat->currentIndex() != kNoSeat) { // The seat that this head needs
                seat->setCurrentIndex(static_cast<HoleFastener>(filled->fastener) == HoleFastener::Countersunk ? kCountersink : kCounterbore);
            }
        }
        if (const QString what = screwNow(); what != filled->screw) {
            filled->screw = what;
            const bool sinks = seat->currentIndex() == kCountersink;
            const auto kind = sinks ? HoleFastener::Countersunk : static_cast<HoleFastener>(fastener->currentIndex());
            const auto room = generators::SeatFor(screw->currentData().toDouble(), kind);
            if (screwed && room.diameter > 0.0) {
                headDiameter->setValue(room.diameter);
                if (room.depth > 0.0) {
                    headDepth->setValue(seat->currentIndex() == document::kSpotfaceHole ? 1.0 : room.depth);
                }
                if (room.angleDeg > 0.0) {
                    headAngle->setValue(room.angleDeg);
                }
            }
        }
        panel_.SetShown(screws, screwed);
        panel_.SetShown(fastener, screwed);
        panel_.SetShown(screw, screwed);
        panel_.SetShown(fit, screwed);

        const bool threaded = now == HoleUse::Thread;
        const bool piped = now == HoleUse::PipeThread;
        const bool own = threaded && thread->currentIndex() == kOwnThread;
        const int sizes = piped ? 10 + pipe->currentIndex() : threaded && !own ? thread->currentIndex() : filled->sizes;
        if (sizes != filled->sizes) {
            const double wanted = filled->sizes < 0 ? nominal : size->currentData().toDouble();
            filled->sizes = sizes;
            const auto diameterOf = [](const auto& each) { return each.diameter; };
            piped ? ListSizes(size, generators::TaperThreads(static_cast<TaperStandard>(pipe->currentIndex())), wanted, diameterOf)
                  : ListSizes(size, generators::ThreadSizes(static_cast<ThreadSeries>(sizes)), wanted, diameterOf);
        }
        if (piped && filled->pipeRow != sizes * 100 + size->currentIndex()) {
            const bool isStored = filled->pipeRow < 0 && !IsNew() && Whole(param::kTaperThread, 0) != 0;
            filled->pipeRow = sizes * 100 + size->currentIndex();
            const auto& chosen = generators::TaperThreads(static_cast<TaperStandard>(pipe->currentIndex())).at(static_cast<std::size_t>(size->currentIndex()));
            if (!isStored) {
                threadDepth->setValue(chosen.length);
                depth->setValue(std::max(depth->value(), std::ceil(chosen.length + 3.0 * chosen.pitch)));
            }
        }
        if (threaded) {
            ListClasses(threadClass, IsUnified(thread->currentIndex()), true);
        }
        panel_.SetShown(thread, threaded);
        panel_.SetShown(pipe, piped);
        panel_.SetShown(size, piped || (threaded && !own));
        panel_.SetShown(threadClass, threaded);
        panel_.SetShown(diameter, now == HoleUse::Plain || own);
        panel_.SetShown(pitch, own);
        panel_.SetShown(threadDepth, threaded || piped);
        panel_.SetShown(modeled, threaded);
        panel_.SetShown(left, threaded);
        const int kind = seat->currentIndex();
        const bool recess = kind == kCounterbore || kind == document::kSpotfaceHole;
        panel_.SetShown(headDiameter, recess || kind == kCountersink);
        panel_.SetShown(headDepth, recess);
        panel_.SetShown(headAngle, kind == kCountersink);
    });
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
