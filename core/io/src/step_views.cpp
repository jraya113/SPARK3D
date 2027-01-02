#include "step_views.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>

namespace spark3d::io {

namespace {

using kernel::Vec3;

constexpr const char* kModel = "DRAUGHTING_MODEL";
constexpr const char* kCamera = "CAMERA_MODEL_D3";
constexpr const char* kCutCamera = "CAMERA_MODEL_D3_MULTI_CLIPPING";

Vec3 Sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Along(const Vec3& from, const Vec3& way, double length) { return {from.x + way.x * length, from.y + way.y * length, from.z + way.z * length}; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double Length(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
std::optional<Vec3> Unit(const Vec3& v) {
    const double length = Length(v);
    return length > 1.0e-9 ? std::optional(Vec3{v.x / length, v.y / length, v.z / length}) : std::nullopt;
}

std::string Numbers(const Vec3& v) { return "(" + RealText(v.x) + "," + RealText(v.y) + "," + RealText(v.z) + ")"; }

int AddPlace(StepFileText& file, const Vec3& at, const Vec3& z, const Vec3& x) {
    const int point = file.Add("CARTESIAN_POINT(''," + Numbers(at) + ")");
    const int axis = file.Add("DIRECTION(''," + Numbers(z) + ")");
    const int way = file.Add("DIRECTION(''," + Numbers(x) + ")");
    return file.Add("AXIS2_PLACEMENT_3D(''," + Ref(point) + "," + Ref(axis) + "," + Ref(way) + ")");
}

/// The camera looks along its Z axis, and its Y axis points up. So its X axis points to the left.
std::optional<int> AddCamera(StepFileText& file, const StepView& view) {
    const auto z = Unit(Sub(view.target, view.eye));
    const auto x = z ? Unit(Cross(view.up, *z)) : std::nullopt;
    if (!x) {
        return std::nullopt;
    }
    const int place = AddPlace(file, view.eye, *z, *x);
    constexpr double kWide = 1.5; // Programs fit the height into their window.
    const double width = kWide * view.height;
    const double distance = Length(Sub(view.target, view.eye)); // The picture lies as far from the camera as the volume says.
    const int corner = file.Add("CARTESIAN_POINT(''," + Numbers({-0.5 * width, -0.5 * view.height, distance}) + ")");
    const int boxAxis = file.Add("DIRECTION(''," + Numbers({0.0, 0.0, 1.0}) + ")");
    const int boxWay = file.Add("DIRECTION(''," + Numbers({1.0, 0.0, 0.0}) + ")");
    const int boxPlace = file.Add("AXIS2_PLACEMENT_3D(''," + Ref(corner) + "," + Ref(boxAxis) + "," + Ref(boxWay) + ")");
    const int box = file.Add("PLANAR_BOX(''," + RealText(width) + "," + RealText(view.height) + "," + Ref(boxPlace) + ")");
    // The picture of a parallel view has no single point that it is seen from, so the point says nothing then.
    const int seenFrom = file.Add("CARTESIAN_POINT(''," + Numbers({0.0, 0.0, 0.0}) + ")");
    const int volume = file.Add(std::string("VIEW_VOLUME(") + (view.perspective ? ".CENTRAL." : ".PARALLEL.") + "," + Ref(seenFrom) + "," + RealText(distance) +
                                ",0.,.F.,0.,.F.,.F.," + Ref(box) + ")");
    const std::string common = "(" + Quoted(view.name) + "," + Ref(place) + "," + Ref(volume);
    if (const auto away = view.cut ? Unit(view.cut->away) : std::nullopt) {
        const Vec3 kept{-away->x, -away->y, -away->z}; // What lies on the side of the normal stays.
        const Vec3 aside = std::abs(kept.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
        const int plane = file.Add("PLANE(''," + Ref(AddPlace(file, view.cut->at, kept, *Unit(Cross(aside, kept)))) + ")");
        return file.Add(kCutCamera + common + ",(" + Ref(plane) + "))");
    }
    return file.Add(kCamera + common + ")");
}

/// Every view shows the parts once more, by their name in the file.
std::vector<int> AddParts(StepFileText& file) {
    std::vector<int> out;
    for (const char* kind : {"SHAPE_REPRESENTATION", "ADVANCED_BREP_SHAPE_REPRESENTATION", "MANIFOLD_SURFACE_SHAPE_REPRESENTATION"}) {
        for (const int id : file.All(kind)) {
            const auto fields = file.Fields(id, kind);
            const auto items = fields && fields->size() == 3 ? NumbersIn((*fields)[1]) : std::vector<int>{};
            const auto place = std::find_if(items.begin(), items.end(), [&](int item) { return file.Fields(item, "AXIS2_PLACEMENT_3D").has_value(); });
            if (place != items.end()) {
                const int map = file.Add("REPRESENTATION_MAP(" + Ref(*place) + "," + Ref(id) + ")");
                out.push_back(file.Add("MAPPED_ITEM(''," + Ref(map) + "," + Ref(*place) + ")"));
            }
        }
    }
    return out;
}

class Reading {
public:
    explicit Reading(const StepFileText& file)
        : file_(file) {}

    std::optional<StepView> Run(int model) {
        auto fields = file_.Fields(model, kModel);
        if (!fields || fields->size() < 3) {
            fields = file_.Fields(model, "REPRESENTATION");
        }
        if (!fields || fields->size() < 3) {
            return std::nullopt;
        }
        unit_ = UnitOf(NumberIn((*fields)[2]).value_or(0));
        StepView out;
        out.name = FromQuoted(fields->front());
        bool hasCamera = false;
        for (const int item : NumbersIn((*fields)[1])) {
            if (const auto camera = hasCamera ? std::nullopt : CameraFields(item)) {
                hasCamera = ReadCamera(*camera, out);
            } else if (file_.Fields(item, "DRAUGHTING_CALLOUT")) {
                out.annotations.push_back(static_cast<std::size_t>(item));
            }
        }
        return hasCamera ? std::optional(out) : std::nullopt;
    }

private:
    [[nodiscard]] double UnitOf(int context) const {
        const auto fields = file_.Fields(context, "GLOBAL_UNIT_ASSIGNED_CONTEXT");
        for (const int unit : fields && !fields->empty() ? NumbersIn(fields->front()) : std::vector<int>{}) {
            if (const auto length = UnitInMm(file_, unit)) {
                return *length;
            }
        }
        return 1.0;
    }

    /// Its name, place, volume, and planes.
    [[nodiscard]] std::optional<std::vector<std::string>> CameraFields(int id) const {
        for (const char* kind : {kCutCamera, kCamera}) {
            if (auto fields = file_.Fields(id, kind); fields && fields->size() >= 3) {
                return fields;
            }
        }
        // As a complex entity, which has the name apart from the rest.
        const auto name = file_.Fields(id, "REPRESENTATION_ITEM");
        auto fields = name ? file_.Fields(id, kCamera) : std::nullopt;
        if (!fields || fields->size() != 2) {
            return std::nullopt;
        }
        fields->insert(fields->begin(), name->front());
        if (const auto planes = file_.Fields(id, kCutCamera)) {
            fields->insert(fields->end(), planes->begin(), planes->end());
        }
        return fields;
    }

    [[nodiscard]] std::optional<Vec3> Three(int id, const char* kind, double scale) const {
        const auto fields = file_.Fields(id, kind);
        const auto values = fields && fields->size() == 2 ? RealsIn(fields->back()) : std::vector<double>{};
        return values.size() == 3 ? std::optional(Vec3{values[0] * scale, values[1] * scale, values[2] * scale}) : std::nullopt;
    }

    struct Place {
        Vec3 at;
        Vec3 z;
        Vec3 x;
    };
    [[nodiscard]] std::optional<Place> PlaceOf(int id) const {
        const auto fields = file_.Fields(id, "AXIS2_PLACEMENT_3D");
        if (!fields || fields->size() != 4) {
            return std::nullopt;
        }
        const auto at = Three(NumberIn((*fields)[1]).value_or(0), "CARTESIAN_POINT", unit_);
        const auto z = Unit(Three(NumberIn((*fields)[2]).value_or(0), "DIRECTION", 1.0).value_or(Vec3{0.0, 0.0, 1.0}));
        const auto x = Unit(Three(NumberIn((*fields)[3]).value_or(0), "DIRECTION", 1.0).value_or(Vec3{1.0, 0.0, 0.0}));
        return at && z && x ? std::optional(Place{*at, *z, *x}) : std::nullopt;
    }

    bool ReadCamera(const std::vector<std::string>& camera, StepView& out) const {
        const auto place = PlaceOf(NumberIn(camera[1]).value_or(0));
        const auto volume = file_.Fields(NumberIn(camera[2]).value_or(0), "VIEW_VOLUME");
        if (!place || !volume || volume->size() != 9) {
            return false;
        }
        const auto distance = RealsIn((*volume)[2]);
        const auto box = file_.Fields(NumberIn(volume->back()).value_or(0), "PLANAR_BOX");
        const auto height = box && box->size() == 4 ? RealsIn((*box)[2]) : std::vector<double>{};
        out.perspective = volume->front() == ".CENTRAL.";
        out.height = height.size() == 1 && height.front() > 0.0 ? height.front() * unit_ : out.height;
        // Some programs give no distance. Any one shows the same then, as the height says how much is seen.
        const double far = distance.size() == 1 && std::abs(distance.front()) * unit_ > 1.0e-6 ? std::abs(distance.front()) * unit_ : 2.0 * out.height;
        out.eye = place->at;
        out.target = Along(place->at, place->z, far);
        out.up = Cross(place->z, place->x);
        const auto planes = camera.size() > 3 ? NumbersIn(camera[3]) : std::vector<int>{};
        const auto plane = planes.size() == 1 ? file_.Fields(planes.front(), "PLANE") : std::nullopt;
        if (const auto cut = plane && plane->size() == 2 ? PlaceOf(NumberIn(plane->back()).value_or(0)) : std::nullopt) {
            out.cut = StepView::Cut{cut->at, {-cut->z.x, -cut->z.y, -cut->z.z}};
        }
        return true;
    }

    const StepFileText& file_;
    double unit_ = 1.0;
};

} // namespace

void AddViews(StepFileText& file, const std::vector<StepView>& views, const std::vector<WrittenAnnotation>& written) {
    const auto models = file.All(kModel);
    const auto whole = models.empty() ? std::nullopt : file.Fields(models.front(), kModel);
    if (views.empty() || !whole || whole->size() != 3) {
        return;
    }
    const auto parts = AddParts(file);
    for (const auto& view : views) {
        const auto camera = AddCamera(file, view);
        if (!camera) {
            continue;
        }
        std::vector<int> items{*camera};
        items.insert(items.end(), parts.begin(), parts.end());
        for (const auto i : view.annotations) {
            for (const int part : i < written.size() ? std::array{written[i].callout, written[i].plane} : std::array{0, 0}) {
                if (part > 0) {
                    items.push_back(part);
                }
            }
        }
        const int model = file.Add(std::string(kModel) + "(" + Quoted(view.name) + "," + ListOf(items) + "," + whole->back() + ")");
        file.Add("MECHANICAL_DESIGN_AND_DRAUGHTING_RELATIONSHIP('',''," + Ref(model) + "," + Ref(models.front()) + ")");
        file.Add("MODEL_GEOMETRIC_VIEW(" + Quoted(view.name) + ",''," + Ref(*camera) + "," + Ref(model) + ")");
    }
}

std::vector<StepView> ReadViews(const StepFileText& file) {
    std::vector<StepView> out;
    for (const int model : file.All(kModel)) {
        if (auto view = Reading(file).Run(model)) {
            out.push_back(std::move(*view));
        }
    }
    return out;
}

} // namespace spark3d::io
