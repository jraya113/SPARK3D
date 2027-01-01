#include "spark3d/drawing/view_geometry.hpp"

#include "bent_section.hpp"
#include "draft_view.hpp"
#include "model_sizes.hpp"
#include "shading.hpp"
#include "thread_lines.hpp"
#include "vec.hpp"
#include "view_compute.hpp"
#include "view_print.hpp"
#include "worker.hpp"

#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <Bnd_Box.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::drawing {

using namespace detail;

struct Model::Impl : std::enable_shared_from_this<Model::Impl> {
    std::vector<ModelDimension> dimensions;
    std::optional<BuildingPainter> building;
    std::map<int, ModelSource> sources; // When there are any, they do everything, and the rest is empty.
    std::vector<ModelAnnotation> annotations;
    std::vector<Body> bodies;
    std::vector<Arrangement> arrangements;
    std::map<std::string, std::shared_ptr<const ViewGeometry>> known;
    std::vector<FlatSheet> flats;
    std::map<const ViewGeometry*, std::vector<ShadedShape>> faces; // Of the views in `known`
    std::map<std::string, std::shared_ptr<const Raster>> shaded;

    Poser poser;
    struct Moved {
        std::shared_ptr<const std::vector<TopoDS_Shape>> shapes;
        std::string error;
    };
    std::map<std::string, Moved> overlaid;

    std::vector<std::pair<std::string, Bnd_Box>> extents; // Around each body, for what stands for a view until it is finished
    std::vector<Choice> annotated;                        // The bodies that each annotation is on

    // Found when the first view of some of the bodies needs them. Only for a job, see Work.
    std::map<const TopoDS_TShape*, std::string> contents; // As ContentOf, of the bodies
    std::vector<Bnd_Box> boxes;
    std::map<std::string, Choice> sized; // By the ID of the size
    std::map<std::size_t, Choice> joined; // By the index of a weld bead: the bodies that it touches

    const std::vector<Bnd_Box>& Boxes() {
        if (boxes.empty()) {
            std::transform(bodies.begin(), bodies.end(), std::back_inserter(boxes), [](const Body& body) { return BoxAround(body.shape); });
        }
        return boxes;
    }

    bool IsSizeOf(const ModelDimension& size, const Choice& chosen) {
        if (chosen.empty()) {
            return true;
        }
        const auto [it, isNew] = sized.try_emplace(size.id);
        if (isNew) {
            it->second = OwnersOf(PointsOf(size.size), bodies, Boxes());
        }
        return HaveCommon(it->second, chosen);
    }

    /// The bodies that a view of `chosen` draws. A weld is there when all that it joins is.
    std::vector<Body> Limited(const Choice& chosen) {
        std::vector<Body> out;
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            if (bodies[i].id != kWeldBody) {
                if (chosen.contains(bodies[i].id)) {
                    out.push_back(bodies[i]);
                }
                continue;
            }
            const auto [it, isNew] = joined.try_emplace(i);
            for (std::size_t k = 0; isNew && k < bodies.size(); ++k) {
                if (bodies[k].id != kWeldBody && !Boxes()[i].IsOut(Boxes()[k]) && DistanceBetween(bodies[i].shape, bodies[k].shape) < kTouch) {
                    it->second.insert(bodies[k].id);
                }
            }
            if (!it->second.empty() && std::includes(chosen.begin(), chosen.end(), it->second.begin(), it->second.end())) {
                out.push_back(bodies[i]);
            }
        }
        return out;
    }

    static std::string KeyOf(const Choice& chosen) {
        std::string key = chosen.empty() ? "" : " only";
        for (const auto& body : chosen) {
            key += ' ' + std::to_string(body.size()) + ':' + body;
        }
        return key;
    }

    /// The parts that stand somewhere else in this overlay than in the view.
    const Moved& PartsOf(const Overlay& overlay, int arrangement, const Choice& chosen) {
        std::ostringstream key;
        key.precision(12);
        key << static_cast<int>(overlay.kind) << ' ' << overlay.arrangement << ' ' << overlay.value << ' ' << arrangement << ' ' << overlay.target << KeyOf(chosen);
        const auto isShown = [&](const std::string& body) { return chosen.empty() || chosen.contains(body); };
        const auto [it, isNew] = overlaid.try_emplace(key.str());
        if (!isNew) {
            return it->second;
        }
        std::vector<TopoDS_Shape> found;
        const auto shiftOf = [&](int id, const std::string& body) {
            for (const auto& each : arrangements) {
                if (const auto by = each.moved.find(body); each.id == id && by != each.moved.end()) {
                    return by->second;
                }
            }
            return Vec3{};
        };
        if (overlay.kind == Overlay::Kind::Arrangement) {
            const auto to = std::find_if(arrangements.begin(), arrangements.end(), [&](const Arrangement& each) { return each.id == overlay.arrangement; });
            if (overlay.arrangement != 0 && to == arrangements.end()) {
                it->second.error = "The exploded view that an overlay shows is gone";
            } else {
                for (const auto& body : bodies) {
                    const Vec3 by = shiftOf(overlay.arrangement, body.id);
                    const Vec3 way = Add(by, Mul(shiftOf(arrangement, body.id), -1.0));
                    if (body.id == kWeldBody || !isShown(body.id) || std::hypot(way.x, way.y, way.z) < kSame || (overlay.arrangement != 0 && to->hidden.contains(body.id))) {
                        continue;
                    }
                    gp_Trsf motion;
                    motion.SetTranslation(gp_Vec(by.x, by.y, by.z));
                    found.push_back(body.shape.Moved(TopLoc_Location(motion)));
                }
            }
        } else if (!poser) {
            it->second.error = "The joint or parameter of an overlay is gone";
        } else if (auto posed = poser(overlay); !posed) {
            it->second.error = posed.error;
        } else {
            for (const auto& part : posed.value) {
                const kernel::Shape drawn = kernel::WithoutMeshes(part.shape);
                const TopoDS_Shape& shape = kernel::OcctShape(drawn);
                const auto was = std::find_if(bodies.begin(), bodies.end(), [&](const Body& each) { return each.id == part.id; });
                if (!shape.IsNull() && isShown(part.id) && (was == bodies.end() || !StandAlike(was->shape, shape))) {
                    found.push_back(BRepBuilderAPI_Copy(shape).Shape());
                }
            }
        }
        it->second.shapes = std::make_shared<const std::vector<TopoDS_Shape>>(std::move(found));
        return it->second;
    }

    /// As Compute, or the same view from before. `needsFaces` when the view is shaded, which a kept view of a cut model
    /// cannot be.
    ViewGeometry Drawn(const std::vector<Body>& of, const std::vector<Trail>& trails, const Frame& frame, const Cuts& cuts, bool needsFaces,
                       std::vector<ShadedShape>& seen) {
        const bool isCut = cuts.half || !cuts.breakOuts.empty() || !cuts.slices.empty();
        if (!AreViewsKept() || !cuts.overlays.empty() || (needsFaces && isCut)) {
            CountComputed();
            return Compute(of, trails, frame, cuts, seen);
        }
        ViewPrint print;
        print.Add(frame);
        NoteCuts(print, cuts);
        for (const auto& body : of) {
            const auto [content, isNew] = contents.try_emplace(body.shape.TShape().get());
            if (isNew) {
                content->second = ContentOf(body.shape);
            }
            print.Add(content->second);
            NoteBody(print, body);
        }
        for (const auto& trail : trails) {
            print.Add(trail.from);
            print.Add(trail.to);
        }
        const std::string name = print.Name();
        if (auto kept = ReadView(name)) {
            if (!isCut) {
                std::transform(of.begin(), of.end(), std::back_inserter(seen), [](const Body& body) { return ShadedShape{body.shape, body.color}; });
            }
            return std::move(*kept);
        }
        CountComputed();
        auto view = Compute(of, trails, frame, cuts, seen);
        if (view.error.empty()) {
            KeepView(name, view);
        }
        return view;
    }

    ViewGeometry Arranged(int id, const Choice& chosen, const Frame& frame, const Cuts& cuts, bool needsFaces, std::vector<ShadedShape>& seen) {
        if (chosen.empty()) {
            return Arranged(id, bodies, frame, cuts, needsFaces, seen);
        }
        const auto some = Limited(chosen);
        if (some.empty()) {
            ViewGeometry lost;
            lost.error = "The bodies that this view shows are gone";
            return lost;
        }
        return Arranged(id, some, frame, cuts, needsFaces, seen);
    }

    ViewGeometry Arranged(int id, const std::vector<Body>& of, const Frame& frame, const Cuts& cuts, bool needsFaces, std::vector<ShadedShape>& seen) {
        if (id == 0) {
            return Drawn(of, {}, frame, cuts, needsFaces, seen);
        }
        const auto it = std::find_if(arrangements.begin(), arrangements.end(), [id](const Arrangement& each) { return each.id == id; });
        if (it == arrangements.end()) {
            ViewGeometry lost;
            lost.error = "The exploded view that this one shows is gone";
            return lost;
        }
        std::vector<Body> placed;
        std::vector<Trail> trails;
        for (const auto& body : of) {
            // Weld beads belong to the parts together.
            if (it->hidden.contains(body.id) || body.id == kWeldBody) {
                continue;
            }
            placed.push_back(body);
            const auto by = it->moved.find(body.id);
            if (by == it->moved.end() || std::hypot(by->second.x, by->second.y, by->second.z) < kSame) {
                continue;
            }
            gp_Trsf motion;
            motion.SetTranslation(gp_Vec(by->second.x, by->second.y, by->second.z));
            placed.back().shape = body.shape.Moved(TopLoc_Location(motion));
            for (auto& thread : placed.back().threads) {
                thread.Move(motion);
            }
            if (it->trails) {
                Bnd_Box box;
                BRepBndLib::Add(body.shape, box);
                const Vec3 middle = Mul(Add(From(box.CornerMin()), From(box.CornerMax())), 0.5);
                trails.push_back({middle, Add(middle, by->second)});
            }
        }
        return Drawn(placed, trails, frame, cuts, needsFaces, seen);
    }

    // --- In the background ---
    bool background = false;
    bool stopped = false;
    bool abandoned = false; // The model is gone.
    mutable int guesses = 0;
    std::set<std::string> asked;
    std::function<void()> finished;
    mutable std::mutex mutex;         // For everything here but the bodies and extents
    std::condition_variable changed;

    /// Runs `job` at once, or later when this model works in the background, and waits for it a moment.
    /// What the job returns puts its result in place. `lock` holds the mutex, and `job` runs without it.
    template <class Job>
    void Work(std::unique_lock<std::mutex>& lock, const std::string& key, Job job) {
        if (!background) {
            lock.unlock();
            std::unique_lock computing(Computing());
            auto store = job(*this);
            computing.unlock();
            lock.lock();
            store();
            return;
        }
        if (stopped || !asked.insert(key).second) {
            return;
        }
        RunLater([self = shared_from_this(), key, job = std::move(job)]() {
            {
                const std::lock_guard own(self->mutex);
                if (self->abandoned || !self->asked.contains(key)) {
                    return;
                }
            }
            std::unique_lock computing(Computing());
            auto store = job(*self);
            computing.unlock();
            const std::lock_guard own(self->mutex);
            store();
            self->asked.erase(key);
            self->changed.notify_all();
            if (self->finished) {
                self->finished();
            }
        });
        changed.wait_for(lock, patience, [&]() { return !asked.contains(key); });
    }

    [[nodiscard]] std::shared_ptr<const ViewGeometry> BuildingGeometry(const BuildingView& view, double scale) {
        ViewGeometry lost;
        if (!building) {
            lost.error = "The building of this view is gone";
            return std::make_shared<const ViewGeometry>(std::move(lost));
        }
        const std::string key = drawing::KeyOf(view, scale);
        std::unique_lock lock(mutex);
        if (const auto it = known.find(key); it != known.end()) {
            return it->second;
        }
        Work(lock, key, [key, view, scale](Impl& impl) {
            ViewGeometry found;
            try {
                found = impl.building->draw(view, scale);
            } catch (const std::exception& failure) {
                found.error = std::string("This view could not be drawn: ") + failure.what();
            }
            return [&impl, key, done = std::make_shared<const ViewGeometry>(std::move(found))]() mutable { impl.known.try_emplace(key, std::move(done)); };
        });
        if (const auto it = known.find(key); it != known.end()) {
            return it->second;
        }
        ++guesses;
        return std::make_shared<const ViewGeometry>(UnfinishedBuilding(*building, view));
    }

    /// What stands for a view until it is finished.
    [[nodiscard]] std::shared_ptr<const ViewGeometry> Placeholder(const Frame& frame, const Choice& chosen) const {
        ++guesses;
        ViewGeometry out;
        out.pending = true;
        bool isFirst = true;
        for (const auto& [body, bounds] : extents) {
            if (!chosen.empty() && !chosen.contains(body)) {
                continue;
            }
            const gp_Pnt low = bounds.CornerMin();
            const gp_Pnt high = bounds.CornerMax();
            for (const double x : {low.X(), high.X()}) {
                for (const double y : {low.Y(), high.Y()}) {
                    for (const double z : {low.Z(), high.Z()}) {
                        const Vec2 at = Project(frame, {x, y, z});
                        out.low = isFirst ? at : Vec2{std::min(out.low.u, at.u), std::min(out.low.v, at.v)};
                        out.high = isFirst ? at : Vec2{std::max(out.high.u, at.u), std::max(out.high.v, at.v)};
                        isFirst = false;
                    }
                }
            }
        }
        return std::make_shared<const ViewGeometry>(std::move(out));
    }
};

Model::Model(std::vector<ModelBody> bodies, std::vector<ModelAnnotation> annotations, std::vector<Arrangement> arrangements,
             std::vector<FlatSheet> flats)
    : impl_(std::make_shared<Impl>()) {
    impl_->arrangements = std::move(arrangements);
    impl_->annotations = std::move(annotations);
    impl_->flats = std::move(flats);
    for (auto& body : bodies) {
        // A mesh has no edges to draw, and cutting it for a section would fail.
        const kernel::Shape drawn = kernel::WithoutMeshes(body.shape);
        const TopoDS_Shape& shape = kernel::OcctShape(drawn);
        if (!shape.IsNull()) {
            // Working out hidden lines writes to the shape. A copy keeps the order of the edges.
            impl_->bodies.push_back({std::move(body.id), BRepBuilderAPI_Copy(shape).Shape(), std::move(body.edgeIds), body.color, PlacedThreads(shape, body.threads), body.staysWhole});
        }
    }
    for (const auto& annotation : impl_->annotations) {
        for (const auto& bead : annotation.weld ? annotation.weld->beads : std::vector<kernel::Shape>{}) {
            impl_->bodies.push_back({kWeldBody, BRepBuilderAPI_Copy(kernel::OcctShape(bead)).Shape(), {}, {0.62, 0.60, 0.57}});
        }
    }
    if (!impl_->annotations.empty()) { // Now, because later another thread may be at work on the bodies.
        std::vector<Bnd_Box> boxes;
        std::transform(impl_->bodies.begin(), impl_->bodies.end(), std::back_inserter(boxes), [](const Body& body) { return BoxAround(body.shape); });
        for (const auto& annotation : impl_->annotations) {
            const auto* size = std::get_if<ModelSize>(&annotation.content);
            impl_->annotated.push_back(OwnersOf(size && !size->places.empty() ? PointsOf(*size) : std::vector<Vec3>{annotation.tip}, impl_->bodies, boxes));
        }
    }
}

std::shared_ptr<Model> Model::Of(std::map<int, ModelSource> sources) {
    auto all = std::make_shared<Model>(std::vector<ModelBody>{});
    all->impl_->sources = std::move(sources);
    return all;
}

Model::~Model() {
    const std::lock_guard lock(impl_->mutex);
    impl_->abandoned = true;
    impl_->finished = nullptr;
}

void Model::WorkInBackground() {
    for (const auto& [id, source] : impl_->sources) {
        if (source.model) {
            source.model->WorkInBackground();
        }
    }
    for (const auto& body : impl_->bodies) {
        Bnd_Box bounds;
        BRepBndLib::Add(body.shape, bounds);
        if (!bounds.IsVoid()) {
            impl_->extents.emplace_back(body.id, bounds);
        }
    }
    impl_->background = true;
}

void Model::OnFinished(std::function<void()> call) const {
    for (const auto& [id, source] : impl_->sources) {
        if (source.model) {
            source.model->OnFinished(call);
        }
    }
    const std::lock_guard lock(impl_->mutex);
    impl_->finished = std::move(call);
}

int Model::Waiting() const {
    int waiting = 0;
    for (const auto& [id, source] : impl_->sources) {
        waiting += source.model ? source.model->Waiting() : 0;
    }
    const std::lock_guard lock(impl_->mutex);
    return waiting + static_cast<int>(impl_->asked.size());
}

int Model::Guesses() const {
    int guesses = 0;
    for (const auto& [id, source] : impl_->sources) {
        guesses += source.model ? source.model->Guesses() : 0;
    }
    const std::lock_guard lock(impl_->mutex);
    return guesses + impl_->guesses;
}

void Model::Stop() const {
    for (const auto& [id, source] : impl_->sources) {
        if (source.model) {
            source.model->Stop();
        }
    }
    const std::lock_guard lock(impl_->mutex);
    impl_->stopped = true;
    impl_->asked.clear();
}

void Model::Continue() const {
    for (const auto& [id, source] : impl_->sources) {
        if (source.model) {
            source.model->Continue();
        }
    }
    const std::lock_guard lock(impl_->mutex);
    impl_->stopped = false;
}

bool Model::IsStopped() const {
    if (std::any_of(impl_->sources.begin(), impl_->sources.end(), [](const auto& each) { return each.second.model && each.second.model->IsStopped(); })) {
        return true;
    }
    const std::lock_guard lock(impl_->mutex);
    return impl_->stopped;
}

const std::vector<ModelAnnotation>& Model::Annotations(int source) const {
    const auto it = impl_->sources.find(source);
    return it != impl_->sources.end() && it->second.model ? it->second.model->Annotations() : impl_->annotations;
}

std::vector<ModelAnnotation> Model::Annotations(const Sheet& sheet, const View& view) const {
    if (const auto it = impl_->sources.find(SourceOf(sheet, view)); it != impl_->sources.end() && it->second.model) {
        return it->second.model->Annotations(sheet, view);
    }
    const auto& bodies = BodiesOf(sheet, view);
    if (bodies.empty()) {
        return impl_->annotations;
    }
    const Choice chosen(bodies.begin(), bodies.end());
    std::vector<ModelAnnotation> out;
    for (std::size_t i = 0; i < impl_->annotations.size(); ++i) {
        if (HaveCommon(impl_->annotated[i], chosen)) {
            out.push_back(impl_->annotations[i]);
        }
    }
    return out;
}

const std::vector<FlatSheet>& Model::Flats(int source) const {
    const auto it = impl_->sources.find(source);
    return it != impl_->sources.end() && it->second.model ? it->second.model->Flats() : impl_->flats;
}

std::vector<std::string> Model::StayingWhole(int source) const {
    if (const auto it = impl_->sources.find(source); it != impl_->sources.end() && it->second.model) {
        return it->second.model->StayingWhole();
    }
    std::vector<std::string> out;
    for (const auto& body : impl_->bodies) {
        if (body.staysWhole) {
            out.push_back(body.id);
        }
    }
    return out;
}

void Model::SetPoser(Poser poser) {
    impl_->poser = std::move(poser);
}

void Model::SetDimensions(std::vector<ModelDimension> dimensions) {
    impl_->dimensions = std::move(dimensions);
}

void Model::SetBuilding(BuildingPainter painter) {
    impl_->building = std::move(painter);
}

bool Model::Empty() const {
    return impl_->bodies.empty() && !impl_->building &&
           std::all_of(impl_->sources.begin(), impl_->sources.end(), [](const auto& each) { return !each.second.model || each.second.model->Empty(); });
}

/// Finds or asks for the lines of one view
class ViewRequest {
public:
    ViewRequest(const Model& model, const Sheet& sheet, const View& view) : model_(model), sheet_(sheet), view_(view) {}

    std::shared_ptr<const ViewGeometry> Run();

private:
    std::optional<std::shared_ptr<const ViewGeometry>> FlatPattern();
    std::optional<std::shared_ptr<const ViewGeometry>> FindWhole();
    std::optional<std::shared_ptr<const ViewGeometry>> MakePartKey();
    void MakeKey();

    const Model& model_;
    const Sheet& sheet_;
    const View& view_;
    Choice chosen_;
    std::string key_;
    std::string overlayError_;
    Cuts cuts_;
    const View* parent_ = nullptr;
    std::shared_ptr<const ViewGeometry> whole_;
    Region region_;
};

std::shared_ptr<const ViewGeometry> ViewRequest::Run() {
    if (view_.kind == ViewKind::Draft) {
        return std::make_shared<const ViewGeometry>(DraftGeometry(sheet_, view_));
    }
    if (!model_.impl_->sources.empty()) {
        const auto it = model_.impl_->sources.find(SourceOf(sheet_, view_));
        if (it != model_.impl_->sources.end() && it->second.model) {
            return it->second.model->Geometry(sheet_, view_);
        }
        ViewGeometry lost;
        lost.error = it == model_.impl_->sources.end() || it->second.error.empty() ? "The file that this view shows is gone" : it->second.error;
        return std::make_shared<const ViewGeometry>(std::move(lost));
    }
    if (view_.kind == ViewKind::Base && view_.building && !view_.crop) {
        return model_.impl_->BuildingGeometry(*view_.building, view_.scale);
    }
    const auto& bodies = BodiesOf(sheet_, view_);
    chosen_ = Choice(bodies.begin(), bodies.end());
    parent_ = FindView(sheet_, view_.parent);
    if ((view_.kind == ViewKind::Detail || view_.kind == ViewKind::Section) && !parent_) {
        ViewGeometry lost;
        lost.error = "The view that this one was made from is gone";
        return std::make_shared<const ViewGeometry>(std::move(lost));
    }
    if (auto early = FlatPattern()) {
        return std::move(*early);
    }
    if (auto early = FindWhole()) {
        return std::move(*early);
    }
    if (whole_) {
        if (auto early = MakePartKey()) {
            return std::move(*early);
        }
    } else {
        MakeKey();
    }
    std::unique_lock lock(model_.impl_->mutex);
    if (const auto it = model_.impl_->known.find(key_); it != model_.impl_->known.end()) {
        return it->second;
    }
    if (whole_) {
        auto part = std::make_shared<const ViewGeometry>(Clip(*whole_, region_));
        model_.impl_->faces[part.get()] = model_.impl_->faces[whole_.get()];
        return model_.impl_->known[key_] = std::move(part);
    }
    model_.impl_->Work(
        lock, key_,
        [this, key = key_, frame = view_.frame, cuts = cuts_, overlayError = overlayError_, chosen = chosen_,
         needsFaces = view_.shaded, arrangement = ArrangementOf(sheet_, view_)](Model::Impl& impl) {
            std::vector<ShadedShape> faces;
            ViewGeometry found;
            try {
                found = impl.Arranged(arrangement, chosen, frame, cuts, needsFaces, faces);
            } catch (const std::exception& failure) {
                found = {};
                found.error = std::string("This view could not be drawn: ") + failure.what();
            }
            found.overlayError = overlayError;
            const bool isTrue = !cuts.half || !cuts.half->bent || !cuts.half->bent->unfolds;
            if (arrangement == 0 && isTrue && cuts.slices.empty() &&
                found.error.empty()) { // Exploded parts are not where their sizes are.
                AddSizes(impl.dimensions, [&](const ModelDimension& size) { return impl.IsSizeOf(size, chosen); }, frame, found);
            }
            return [this, &impl, key = key_, faces = std::move(faces),
                    done = std::make_shared<const ViewGeometry>(std::move(found))]() mutable {
                if (impl.known.contains(key)) {
                    return; // Asked for again after a stop
                }
                impl.faces[done.get()] = std::move(faces);
                impl.known[key] = std::move(done);
            };
        });
    const auto it = model_.impl_->known.find(key_);
    return it != model_.impl_->known.end() ? it->second : model_.impl_->Placeholder(view_.frame, chosen_);
}

std::optional<std::shared_ptr<const ViewGeometry>> ViewRequest::FlatPattern() {
    if (view_.kind == ViewKind::Base && !view_.flat.empty() && !view_.crop) {
        const std::lock_guard lock(model_.impl_->mutex);
        auto& flat = model_.impl_->known["flat " + view_.flat];
        if (!flat) {
            const auto it = std::find_if(model_.impl_->flats.begin(), model_.impl_->flats.end(),
                                         [&](const FlatSheet& sheetOf) { return sheetOf.body == view_.flat; });
            ViewGeometry found;
            if (it != model_.impl_->flats.end()) {
                found = Unfolded(*it);
            } else {
                found.error = "The sheet metal part of this flat pattern is gone";
            }
            flat = std::make_shared<const ViewGeometry>(std::move(found));
        }
        return flat;
    }
    return std::nullopt;
}

std::optional<std::shared_ptr<const ViewGeometry>> ViewRequest::FindWhole() {
    if (view_.kind == ViewKind::Detail) {
        View from = *parent_;
        from.shaded = view_.shaded;
        whole_ = model_.Geometry(sheet_, from);
        region_ = DetailRegion(view_);
    } else if (view_.crop) {
        View uncropped = view_;
        uncropped.crop.reset();
        whole_ = model_.Geometry(sheet_, uncropped);
        region_ = *view_.crop;
        if (!whole_->error.empty()) {
            return whole_;
        }
    }
    return std::nullopt;
}

std::optional<std::shared_ptr<const ViewGeometry>> ViewRequest::MakePartKey() {
    if (whole_->pending) {
        auto part = *whole_;
        part.low = region_.Low();
        part.high = region_.High();
        return std::make_shared<const ViewGeometry>(std::move(part));
    }
    std::ostringstream text;
    text.precision(12);
    text << "part " << whole_.get() << ' ' << region_.round << ' ' << region_.from.u << ' ' << region_.from.v << ' '
         << region_.to.u << ' ' << region_.to.v;
    key_ = text.str();
    return std::nullopt;
}

void ViewRequest::MakeKey() {
    if (view_.kind == ViewKind::Section) {
        cuts_.half = Cut{Add(Mul(parent_->frame.right, view_.cutFrom.u), Mul(parent_->frame.up, view_.cutFrom.v)),
                         TowardViewer(view_.frame)};
        if (!view_.cutBends.empty()) {
            cuts_.half->bent = BentCut{parent_->frame, CutLineOf(view_), Unit(Project(parent_->frame, TowardViewer(view_.frame))), IsUnfolded(view_)};
        }
    }
    cuts_.breakOuts = view_.breakOuts;
    if (cuts_.half || !cuts_.breakOuts.empty()) {
        cuts_.whole = {view_.whole.begin(), view_.whole.end()};
    }
    for (const auto& slice : view_.slices) {
        const View* source = FindView(sheet_, slice.source);
        if (!source || Distance(slice.from, slice.to) < kSame) {
            continue;
        }
        const Vec2 along = Unit(Sub(slice.to, slice.from));
        const Vec3 line = Add(Mul(source->frame.right, along.u), Mul(source->frame.up, along.v));
        cuts_.slices.push_back({Add(Mul(source->frame.right, slice.from.u), Mul(source->frame.up, slice.from.v)),
                                Unit(Cross(line, TowardViewer(source->frame)))});
    }
    if (view_.slices.empty()) {
        for (const auto& overlay : view_.overlays) {
            const auto& parts = model_.impl_->PartsOf(overlay, ArrangementOf(sheet_, view_), chosen_);
            cuts_.overlays.push_back(parts.shapes);
            overlayError_ = parts.error.empty() ? overlayError_ : parts.error;
        }
    }
    key_ = std::to_string(ArrangementOf(sheet_, view_)) + ' ' + Key(view_.frame, cuts_) + Model::Impl::KeyOf(chosen_);
    if (view_.shaded && AreViewsKept()) {
        key_ += " shaded"; // One from before can have no faces.
    }
}

std::shared_ptr<const ViewGeometry> Model::Geometry(const Sheet& sheet, const View& view) const {
    return ViewRequest(*this, sheet, view).Run();
}

std::shared_ptr<const Raster> Model::Shading(const Sheet& sheet, const View& view) const {
    if (!impl_->sources.empty()) {
        const auto it = impl_->sources.find(SourceOf(sheet, view));
        return it != impl_->sources.end() && it->second.model ? it->second.model->Shading(sheet, view) : nullptr;
    }
    const auto geometry = Geometry(sheet, view);
    if (geometry->pending || !geometry->error.empty()) {
        return nullptr;
    }
    std::unique_lock lock(impl_->mutex);
    const auto faces = impl_->faces.find(geometry.get());
    if (faces == impl_->faces.end() || faces->second.empty()) {
        return nullptr;
    }
    std::ostringstream text;
    text.precision(12);
    text << "shaded " << geometry.get() << ' ' << view.scale;
    for (const bool upright : {true, false}) {
        for (const auto& part : BreaksOf(view, upright)) {
            text << ' ' << upright << ' ' << part.from << ' ' << part.to;
        }
    }
    const std::string key = text.str();
    if (const auto it = impl_->shaded.find(key); it != impl_->shaded.end()) {
        return it->second;
    }
    impl_->Work(lock, key, [key, view, geometry, shapes = faces->second](Impl& impl) {
        std::shared_ptr<const Raster> done;
        try {
            done = std::make_shared<const Raster>(Shade(shapes, view, *geometry));
        } catch (const std::exception&) {
            done = std::make_shared<const Raster>(); // Its lines are still there.
        }
        return [&impl, key, done = std::move(done)]() mutable {
            constexpr std::size_t kMost = 24; // Every scale that a view had is a picture of its own.
            if (impl.shaded.size() > kMost) {
                impl.shaded.clear();
            }
            impl.shaded[key] = std::move(done);
        };
    });
    const auto it = impl_->shaded.find(key);
    return it != impl_->shaded.end() ? it->second : nullptr;
}

} // namespace spark3d::drawing
