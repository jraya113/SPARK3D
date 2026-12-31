#include "weld_seam.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace spark3d::kernel::weld {

namespace {

constexpr double kSmooth = 0.02; // Seams that turn by less than this, in radians, go on without a corner

/// On the outside of a corner, the way along one face leaves the other one.
bool IsInside(const Seam& seam) {
    const auto station = StationAt(seam, 0.5 * (seam.from + seam.to));
    constexpr double kStep = 0.05;
    return station && DistanceTo(seam.first, station->root.Translated(station->first * (kStep + seam.gap))) < 0.2 * kStep &&
           DistanceTo(seam.second, station->root.Translated(station->second * kStep)) < 0.2 * kStep;
}

void AddSeam(const TopoDS_Edge& edge, const TopoDS_Face& first, const TopoDS_Face& second, std::vector<Seam>& out) {
    if (BRep_Tool::Degenerated(edge)) {
        return;
    }
    Seam seam;
    seam.curve = BRep_Tool::Curve(edge, seam.from, seam.to);
    seam.first = first;
    seam.second = second;
    if (!seam.curve.IsNull() && seam.Length() > kTouch && IsInside(seam)) {
        out.push_back(std::move(seam));
    }
}

/// Where an edge of the first face runs along the second one at an even distance. The seam lies on the second face.
void AddAcrossGap(const TopoDS_Face& first, const TopoDS_Face& second, double mostGap, std::vector<Seam>& out) {
    for (TopExp_Explorer it(first, TopAbs_EDGE); it.More(); it.Next()) {
        const TopoDS_Edge& edge = TopoDS::Edge(it.Current());
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        Seam seam;
        seam.curve = BRep_Tool::Curve(edge, seam.from, seam.to);
        if (seam.curve.IsNull()) {
            continue;
        }
        std::optional<gp_Vec> way;
        bool isEven = true;
        for (const double share : {0.02, 0.25, 0.5, 0.75, 0.98}) {
            const gp_Pnt at = seam.curve->Value(std::lerp(seam.from, seam.to, share));
            const BRepExtrema_DistShapeShape distance(BRepBuilderAPI_MakeVertex(at).Vertex(), second);
            if (!distance.IsDone() || distance.Value() > mostGap || distance.Value() < kTouch) {
                isEven = false;
                break;
            }
            const gp_Vec own(at, distance.PointOnShape2(1));
            isEven = isEven && (!way || (own - *way).Magnitude() < 1.0e-3);
            way = own;
        }
        if (!isEven || !way) {
            continue;
        }
        seam.gap = way->Magnitude();
        seam.curve = Handle(Geom_Curve)::DownCast(seam.curve->Translated(*way));
        seam.first = first;
        seam.second = second;
        if (seam.Length() > kTouch && IsInside(seam)) {
            out.push_back(std::move(seam));
        }
    }
}

std::vector<Seam> SeamsBetween(const TopoDS_Face& first, const TopoDS_Face& second, double mostGap) {
    std::vector<Seam> out;
    Bnd_Box one;
    Bnd_Box two;
    BRepBndLib::Add(first, one);
    BRepBndLib::Add(second, two);
    one.Enlarge(mostGap + kTouch);
    if (one.IsOut(two)) {
        return out;
    }
    BRepAlgoAPI_Section section(first, second, false);
    section.Approximation(true);
    section.Build();
    if (section.IsDone()) {
        for (TopExp_Explorer it(section.Shape(), TopAbs_EDGE); it.More(); it.Next()) {
            AddSeam(TopoDS::Edge(it.Current()), first, second, out);
        }
    }
    if (out.empty() && mostGap > kTouch) {
        AddAcrossGap(first, second, mostGap, out);
    }
    return out;
}

gp_Pnt StartOf(const Seam& seam) { return seam.curve->Value(seam.from); }
gp_Pnt EndOf(const Seam& seam) { return seam.curve->Value(seam.to); }

/// Takes the seam that starts or ends at `at` out of `rest`, turned so that it starts there.
std::optional<Seam> TakeAt(const gp_Pnt& at, std::vector<Seam>& rest) {
    constexpr double kNearby = 1.0e-3;
    for (auto it = rest.begin(); it != rest.end(); ++it) {
        const bool starts = StartOf(*it).Distance(at) < kNearby;
        if (starts || EndOf(*it).Distance(at) < kNearby) {
            Seam out = std::move(*it);
            rest.erase(it);
            if (!starts) {
                std::swap(out.from, out.to);
            }
            return out;
        }
    }
    return std::nullopt;
}

std::vector<Chain> ChainsOf(std::vector<Seam> rest) {
    std::vector<Chain> out;
    while (!rest.empty()) {
        Chain chain{{rest.front()}, false};
        rest.erase(rest.begin());
        while (auto next = TakeAt(EndOf(chain.seams.back()), rest)) {
            chain.seams.push_back(std::move(*next));
        }
        chain.isClosed = EndOf(chain.seams.back()).Distance(StartOf(chain.seams.front())) < 1.0e-3;
        while (!chain.isClosed) {
            auto before = TakeAt(StartOf(chain.seams.front()), rest);
            if (!before) {
                break;
            }
            std::swap(before->from, before->to);
            chain.seams.insert(chain.seams.begin(), std::move(*before));
        }
        out.push_back(std::move(chain));
    }
    return out;
}

/// Splits a chain where it has a sharp corner.
std::vector<Chain> SmoothRuns(const Chain& chain) {
    std::vector<Seam> seams = chain.seams;
    bool isClosed = chain.isClosed;
    if (isClosed) {
        for (std::size_t i = 0; i < seams.size(); ++i) {
            if (!GoesOn(seams[(i + seams.size() - 1) % seams.size()], seams[i])) {
                std::rotate(seams.begin(), seams.begin() + static_cast<std::ptrdiff_t>(i), seams.end());
                isClosed = false;
                break;
            }
        }
    }
    std::vector<Chain> out{{{seams.front()}, isClosed}};
    for (std::size_t i = 1; i < seams.size(); ++i) {
        if (!GoesOn(seams[i - 1], seams[i])) {
            out.push_back({{}, false});
        }
        out.back().seams.push_back(seams[i]);
    }
    return out;
}

/// Where the pieces are on a run of this length.
std::vector<std::pair<double, double>> PlacesOn(double length, const WeldSpans& spans, bool isBack) {
    if (spans.pitch <= 0.0) {
        const double each = std::min(spans.each, length);
        return {{0.5 * (length - each), 0.5 * (length + each)}};
    }
    constexpr int kMost = 10000;
    int count = std::max(1, static_cast<int>(std::floor(std::min((length - spans.each) / spans.pitch, 1.0 * kMost) + 1.0e-6)) + 1);
    if (spans.count > 0) {
        count = std::min(count, spans.count);
    }
    const double begin = 0.5 * (length - spans.each - spans.pitch * (count - 1)) + (spans.staggered && isBack ? 0.5 * spans.pitch : 0.0);
    std::vector<std::pair<double, double>> places;
    for (int i = 0; i < count; ++i) {
        const double from = std::max(0.0, begin + spans.pitch * i);
        const double to = std::min(length, begin + spans.pitch * i + spans.each);
        if (to - from > 0.01) {
            places.emplace_back(from, to);
        }
    }
    return places;
}

Chain Cut(const Chain& run, double from, double to) {
    Chain out;
    double before = 0.0;
    for (const auto& seam : run.seams) {
        const double length = seam.Length();
        const double begin = std::max(from - before, 0.0);
        const double end = std::min(to - before, length);
        if (end - begin > kTouch) {
            Seam part = seam;
            part.from = begin > 0.0 ? seam.At(begin) : seam.from;
            part.to = end < length ? seam.At(end) : seam.to;
            out.seams.push_back(std::move(part));
        }
        before += length;
    }
    return out;
}

using Faces = std::vector<TopoDS_Face>;

bool Has(const Faces& faces, const TopoDS_Shape& face) {
    return std::any_of(faces.begin(), faces.end(), [&](const TopoDS_Face& own) { return own.IsSame(face); });
}

Faces ChosenFaces(const WeldFaces& side) {
    const ShapeMap all = SubShapes(UnwrapShape(side.body), TopAbs_FACE);
    Faces out;
    for (const int index : side.faces) {
        if (index < 0 || index >= all.Extent()) {
            return {};
        }
        out.push_back(TopoDS::Face(all.FindKey(index + 1)));
    }
    return out;
}

Faces OtherFaces(const WeldFaces& side, const Faces& without, const Faces& alsoWithout) {
    const ShapeMap all = SubShapes(UnwrapShape(side.body), TopAbs_FACE);
    Faces out;
    for (int i = 1; i <= all.Extent(); ++i) {
        if (!Has(without, all.FindKey(i)) && !Has(alsoWithout, all.FindKey(i))) {
            out.push_back(TopoDS::Face(all.FindKey(i)));
        }
    }
    return out;
}

std::vector<Seam> AllSeams(const Faces& walls, const Faces& plates, double mostGap) {
    std::vector<Seam> out;
    for (const auto& wall : walls) {
        for (const auto& plate : plates) {
            if (!wall.IsSame(plate)) {
                auto more = SeamsBetween(wall, plate, mostGap);
                std::move(more.begin(), more.end(), std::back_inserter(out));
            }
        }
    }
    return out;
}

bool AreClosed(const std::vector<Chain>& chains) {
    return !chains.empty() && std::all_of(chains.begin(), chains.end(), [](const Chain& chain) { return chain.isClosed; });
}

/// Where two faces of a wall or of a tube are the two sides of the same material.
std::optional<double> ThicknessBetween(const TopoDS_Face& face, const TopoDS_Face& back) {
    const BRepAdaptor_Surface one(face);
    const BRepAdaptor_Surface two(back);
    if (one.GetType() != two.GetType()) {
        return std::nullopt;
    }
    if (one.GetType() == GeomAbs_Plane) {
        const gp_Pnt at = one.Plane().Location();
        const auto normal = NormalAt(face, at);
        const auto other = NormalAt(back, two.Plane().Location());
        const double thickness = normal ? -gp_Vec(at, two.Plane().Location()).Dot(*normal) : 0.0;
        return other && normal && normal->Dot(*other) < -0.999 && thickness > kTouch ? std::optional(thickness) : std::nullopt;
    }
    if (one.GetType() == GeomAbs_Cylinder && one.Cylinder().Axis().IsCoaxial(two.Cylinder().Axis(), 1.0e-4, kTouch)) {
        const double thickness = std::abs(one.Cylinder().Radius() - two.Cylinder().Radius());
        return thickness > kTouch ? std::optional(thickness) : std::nullopt;
    }
    return std::nullopt;
}

/// The seams of the faces at the back of the walls, which are the nearest ones that meet the plates as well.
std::vector<Seam> SeamsAtBack(const Faces& walls, const Faces& others, const Faces& plates, double mostGap) {
    std::vector<Seam> out;
    for (const auto& wall : walls) {
        double nearest = 1.0e9;
        std::vector<Seam> own;
        for (const auto& face : others) {
            const auto thickness = ThicknessBetween(wall, face);
            if (thickness && *thickness < nearest + kTouch) {
                if (auto seams = AllSeams({face}, plates, mostGap); !seams.empty()) {
                    if (*thickness < nearest - kTouch) {
                        own.clear();
                    }
                    nearest = std::min(nearest, *thickness);
                    std::move(seams.begin(), seams.end(), std::back_inserter(own));
                }
            }
        }
        std::move(own.begin(), own.end(), std::back_inserter(out));
    }
    return out;
}

/// The corners of `first` as the wall that stands on `second`.
Corners CornersAt(const Faces& walls, const Faces& others, const Faces& plates, const Faces& morePlates, const FilletBead& bead) {
    if (!bead.allAround) {
        return {ChainsOf(AllSeams(walls, plates, bead.mostGap)), bead.bothSides ? ChainsOf(SeamsAtBack(walls, others, plates, bead.mostGap)) : std::vector<Chain>()};
    }
    Faces all = walls;
    all.insert(all.end(), others.begin(), others.end());
    Faces under = plates;
    under.insert(under.end(), morePlates.begin(), morePlates.end());
    Corners out;
    for (auto& chain : ChainsOf(AllSeams(all, under, bead.mostGap))) {
        const bool isChosen = std::any_of(chain.seams.begin(), chain.seams.end(), [&](const Seam& seam) { return Has(walls, seam.first) && Has(plates, seam.second); });
        const bool isOnPlate = std::any_of(chain.seams.begin(), chain.seams.end(), [&](const Seam& seam) { return Has(plates, seam.second); });
        if (isChosen) {
            out.chains.push_back(std::move(chain));
        } else if (bead.bothSides && isOnPlate) {
            out.back.push_back(std::move(chain)); // Inside a tube, or on the other side of a wall from edge to edge
        }
    }
    return out;
}

/// Where an edge of the first face runs along an edge of the second one, and both look the same way.
void AddButts(const TopoDS_Face& first, const TopoDS_Face& second, double mostGap, std::vector<Seam>& out) {
    for (TopExp_Explorer it(first, TopAbs_EDGE); it.More(); it.Next()) {
        const TopoDS_Edge& edge = TopoDS::Edge(it.Current());
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        Seam seam;
        seam.curve = BRep_Tool::Curve(edge, seam.from, seam.to);
        if (seam.curve.IsNull() || seam.Length() < kTouch) {
            continue;
        }
        seam.first = first;
        seam.second = second;
        bool isBeside = true;
        for (const double share : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            const gp_Pnt at = seam.curve->Value(std::lerp(seam.from, seam.to, share));
            const auto own = NormalAt(first, at);
            const auto other = NormalAt(second, at);
            const double distance = DistanceTo(second, at);
            isBeside = isBeside && own && other && own->Dot(*other) > 0.99 && distance <= mostGap + kTouch;
            if (!isBeside) {
                break;
            }
            seam.gap = std::max(seam.gap, distance > kTouch ? distance : 0.0);
        }
        if (isBeside) {
            out.push_back(std::move(seam));
        }
    }
}

std::vector<Seam> AllButts(const Faces& ones, const Faces& twos, double mostGap) {
    std::vector<Seam> out;
    for (const auto& one : ones) {
        for (const auto& two : twos) {
            Bnd_Box near;
            Bnd_Box far;
            BRepBndLib::Add(one, near);
            BRepBndLib::Add(two, far);
            near.Enlarge(mostGap + kTouch);
            if (!one.IsSame(two) && !near.IsOut(far)) {
                AddButts(one, two, mostGap, out);
            }
        }
    }
    return out;
}

} // namespace

/// Points out of the material.
std::optional<gp_Vec> NormalAt(const TopoDS_Face& face, const gp_Pnt& at) {
    const GeomAPI_ProjectPointOnSurf nearest(at, BRep_Tool::Surface(face));
    if (nearest.NbPoints() == 0) {
        return std::nullopt;
    }
    double u = 0.0;
    double v = 0.0;
    nearest.LowerDistanceParameters(u, v);
    const BRepAdaptor_Surface surface(face, false);
    BRepLProp_SLProps properties(surface, u, v, 1, 1.0e-7);
    if (!properties.IsNormalDefined()) {
        return std::nullopt;
    }
    const gp_Vec normal(properties.Normal());
    return face.Orientation() == TopAbs_REVERSED ? normal.Reversed() : normal;
}

gp_Vec Seam::WayAt(double parameter) const {
    gp_Pnt at;
    gp_Vec way;
    curve->D1(parameter, at, way);
    if (way.Magnitude() > 1.0e-12) {
        way.Normalize();
    }
    return to < from ? way.Reversed() : way;
}

double Seam::Length() const {
    return GCPnts_AbscissaPoint::Length(GeomAdaptor_Curve(curve, std::min(from, to), std::max(from, to)));
}

double Seam::At(double along) const {
    const GeomAdaptor_Curve adaptor(curve, std::min(from, to), std::max(from, to));
    return GCPnts_AbscissaPoint(adaptor, to > from ? along : -along, from).Parameter();
}

double Chain::Length() const {
    return std::accumulate(seams.begin(), seams.end(), 0.0, [](double sum, const Seam& seam) { return sum + seam.Length(); });
}

double DistanceTo(const TopoDS_Shape& shape, const gp_Pnt& at) {
    const BRepExtrema_DistShapeShape distance(BRepBuilderAPI_MakeVertex(at).Vertex(), shape);
    return distance.IsDone() ? distance.Value() : 1.0e9;
}

gp_Pnt OnSurface(const TopoDS_Face& face, const gp_Pnt& at) {
    const GeomAPI_ProjectPointOnSurf nearest(at, BRep_Tool::Surface(face));
    return nearest.NbPoints() == 0 ? at : nearest.NearestPoint();
}

std::optional<Station> StationAt(const Seam& seam, double parameter) {
    Station out;
    seam.curve->D1(parameter, out.root, out.along);
    const auto one = NormalAt(seam.first, out.root);
    const auto two = NormalAt(seam.second, out.root);
    if (!one || !two || out.along.Magnitude() < 1.0e-9 || one->Crossed(*two).Magnitude() < 0.05) {
        return std::nullopt;
    }
    out.along.Normalize();
    if (seam.to < seam.from) {
        out.along.Reverse();
    }
    out.first = one->Crossed(out.along).Normalized();
    out.second = two->Crossed(out.along).Normalized();
    if (out.first.Dot(*two) < 0.0) {
        out.first.Reverse();
    }
    if (out.second.Dot(*one) < 0.0) {
        out.second.Reverse();
    }
    return out;
}

bool GoesOn(const Seam& seam, const Seam& next) {
    return seam.WayAt(seam.to).Angle(next.WayAt(next.from)) < kSmooth;
}

std::optional<double> ThicknessUnder(const Shape& body, const TopoDS_Face& face) {
    std::optional<double> out;
    for (const auto& other : OtherFaces({body, {}}, {face}, {})) {
        if (const auto thickness = ThicknessBetween(face, other); thickness && (!out || *thickness < *out)) {
            out = thickness;
        }
    }
    return out;
}

Result<Corners> FindButts(const WeldFaces& first, const WeldFaces& second, double mostGap, bool allAround) {
    using Out = Result<Corners>;
    const Faces one = ChosenFaces(first);
    const Faces two = ChosenFaces(second);
    if (one.empty() || two.empty()) {
        return Out::Failure("A face of the weld is gone");
    }
    Corners out;
    if (!allAround) {
        out.chains = ChainsOf(AllButts(one, two, mostGap));
    } else {
        Faces all = one;
        Faces others = two;
        for (auto& face : OtherFaces(first, one, two)) {
            all.push_back(std::move(face));
        }
        for (auto& face : OtherFaces(second, two, one)) {
            others.push_back(std::move(face));
        }
        out.chains = ChainsOf(AllButts(all, others, mostGap));
        std::erase_if(out.chains, [&](const Chain& chain) {
            return std::none_of(chain.seams.begin(), chain.seams.end(), [&](const Seam& seam) { return Has(one, seam.first) && Has(two, seam.second); });
        });
    }
    return out.chains.empty() ? Out::Failure("These faces do not lie beside each other") : Out::Success(std::move(out));
}

Result<Corners> FindCorners(const WeldFaces& first, const WeldFaces& second, const FilletBead& bead) {
    using Out = Result<Corners>;
    const Faces one = ChosenFaces(first);
    const Faces two = ChosenFaces(second);
    if (one.empty() || two.empty()) {
        return Out::Failure("A face of the weld is gone");
    }
    // In one body, the faces around the second one could lead away from the weld.
    const bool isOneBody = UnwrapShape(first.body).IsSame(UnwrapShape(second.body));
    const Faces oneMore = bead.allAround || bead.bothSides ? OtherFaces(first, one, two) : Faces();
    const Faces twoMore = bead.allAround || bead.bothSides ? OtherFaces(second, two, one) : Faces();
    Corners found = CornersAt(one, oneMore, two, isOneBody ? Faces() : twoMore, bead);
    if (found.chains.empty()) {
        return Out::Failure(bead.mostGap > kTouch ? "These faces do not form an inside corner, or they are too far apart" : "These faces do not form an inside corner");
    }
    // It does not matter which of the two was chosen first. Between two bodies, all around is the same either way.
    const bool isDone = (!bead.allAround || !isOneBody || AreClosed(found.chains)) && (!bead.bothSides || bead.allAround || !found.back.empty());
    if (!isDone) {
        Corners swapped = CornersAt(two, twoMore, one, {}, bead);
        if (bead.allAround ? AreClosed(swapped.chains) : !swapped.back.empty()) {
            found = std::move(swapped);
            found.isSwapped = true;
        }
    }
    if (bead.bothSides && !bead.allAround && found.back.empty()) {
        return Out::Failure("There is no face for the weld on the other side");
    }
    return Out::Success(std::move(found));
}

std::vector<Chain> PiecesOf(const Chain& chain, const WeldSpans& spans, bool isBack) {
    if (spans.each <= 0.0) {
        return {chain};
    }
    std::vector<Chain> out;
    for (const auto& run : SmoothRuns(chain)) {
        const double length = run.Length();
        for (const auto& [from, to] : PlacesOn(length, spans, isBack)) {
            out.push_back(to - from > length - kTouch ? run : Cut(run, from, to));
        }
    }
    return out;
}

} // namespace spark3d::kernel::weld
