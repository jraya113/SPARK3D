#include "model_versions.hpp"

#include "read_model.hpp"
#include "shape_painter.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/version_compare.hpp"
#include "spark3d/render/shape_mesh.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using document::BodyChange;
using render::Vec3f;

namespace {

constexpr Vec3f kPlain{0.80F, 0.83F, 0.87F};
constexpr Vec3f kAdded{0.20F, 0.78F, 0.34F};
constexpr Vec3f kGone{0.92F, 0.26F, 0.22F};
constexpr float kSteepest = 87.0F; // Degrees. Straight from above, there is no telling where the picture is up.

QString Say(const char* text) { return QCoreApplication::translate("ModelVersions", text); }

struct ChangedBody {
    std::vector<PaintedBody> marked;
};

void AddMesh(std::vector<PaintedBody>& list, const std::string& id, const kernel::Shape& shape, const Vec3f& color) {
    if (auto mesh = render::MeshOfShape(id, shape)) {
        list.push_back({std::move(mesh.value), color});
    }
}

std::vector<PaintedBody> MeshesOf(const document::ICommandSession& session) {
    std::vector<PaintedBody> out;
    for (const auto& body : session.ListBodies()) {
        if (const auto shape = session.GetBodyShape(body.id)) {
            AddMesh(out, body.id, shape.value, kPlain);
        }
    }
    return out;
}

double VolumeOf(const std::vector<kernel::DifferentRegion>& regions) {
    double sum = 0.0;
    for (const auto& region : regions) {
        sum += region.volume;
    }
    return sum;
}

QString LineOf(const BodyChange& body, document::LengthUnit unit) {
    using Kind = BodyChange::Kind;
    const QString name = QString::fromStdString(body.name);
    switch (body.kind) {
    case Kind::Changed:
        return Say("%1: +%2, \u2212%3").arg(name, viewport::VolumeText(VolumeOf(body.difference.extra), unit), viewport::VolumeText(VolumeOf(body.difference.missing), unit));
    case Kind::Added: return Say("%1: new").arg(name);
    case Kind::Removed: return Say("%1: gone").arg(name);
    case Kind::Unknown: return Say("%1: cannot be compared. %2").arg(name, QString::fromStdString(body.error));
    case Kind::Same: break;
    }
    return Say("%1: the same").arg(name);
}

QString LineOf(const document::ValueChange& value) {
    const QString what = QString::fromStdString(value.value.empty() ? value.what : value.what + ", " + value.value);
    const QString before = QString::fromStdString(value.before);
    const QString after = QString::fromStdString(value.after);
    if (value.isFeature) {
        return before.isEmpty() ? Say("%1: new").arg(what) : Say("%1: gone").arg(what);
    }
    if (before.isEmpty()) {
        return Say("%1: new, %2").arg(what, after);
    }
    return after.isEmpty() ? Say("%1: gone, was %2").arg(what, before) : Say("%1: %2 \u2192 %3").arg(what, before, after);
}

} // namespace

struct ModelVersions::Impl {
    std::vector<PaintedBody> before;
    std::vector<PaintedBody> after;
    std::vector<ChangedBody> changed; // As many as `bodies`
    QStringList bodies;
    QStringList values;
    QString summary;
    bool areSame = false;

    void Take(const document::VersionChanges& changes, document::LengthUnit unit) {
        areSame = changes.IsSame();
        for (const auto& body : changes.bodies) {
            if (body.kind == BodyChange::Kind::Same) {
                continue;
            }
            bodies << LineOf(body, unit);
            auto& marked = changed.emplace_back().marked;
            for (const auto& region : body.difference.extra) {
                AddMesh(marked, body.body, region.shape, kAdded);
            }
            for (const auto& region : body.difference.missing) {
                AddMesh(marked, body.body, region.shape, kGone);
            }
        }
        for (const auto& value : changes.values) {
            values << LineOf(value);
        }
        summary = areSame ? Say("The two versions are the same.")
                          : Say("Added (green): %1. Taken away (red): %2.").arg(viewport::VolumeText(changes.added, unit), viewport::VolumeText(changes.removed, unit));
    }

    /// What is missing for this reason looks as if someone had taken it away.
    void AddFault(const QString& text, const document::DocumentSession& session) {
        if (const auto fault = document::FirstFault(session.ListFeatures()); !fault.empty()) {
            summary += QLatin1Char('\n') + text.arg(QString::fromStdString(fault));
        }
    }
};

ModelVersions::ModelVersions(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ModelVersions::~ModelVersions() = default;

std::shared_ptr<const ModelVersions> ModelVersions::Read(const Version& before, const Version& after, QString& problem,
                                                         const std::function<bool()>& goesOn) {
    const auto stopped = [&goesOn]() { return goesOn && !goesOn(); };
    document::DocumentSession older;
    document::DocumentSession newer;
    for (const auto& [version, session] : {std::pair{&before, &older}, std::pair{&after, &newer}}) {
        if (const auto state = ReadModel(version->file, *session, version->from, true); !state) {
            problem = QString::fromStdString(state.error);
            return nullptr;
        }
        if (stopped()) {
            return nullptr;
        }
    }
    const auto unit = document::UnitOf(newer);
    const auto changes = document::CompareVersions(older, newer, unit, goesOn);
    if (stopped()) {
        return nullptr;
    }
    auto impl = std::make_unique<Impl>();
    impl->Take(changes, unit);
    impl->AddFault(Say("The first version has a fault, so it may not be whole: %1"), older);
    impl->AddFault(Say("The second version has a fault, so it may not be whole: %1"), newer);
    impl->before = MeshesOf(older);
    impl->after = MeshesOf(newer);
    if (impl->before.empty() && impl->after.empty()) {
        problem = Say("There is no body in these versions yet.");
        return nullptr;
    }
    return std::shared_ptr<const ModelVersions>(new ModelVersions(std::move(impl)));
}

bool ModelVersions::AreSame() const { return impl_->areSame; }
const QString& ModelVersions::Summary() const { return impl_->summary; }
const QStringList& ModelVersions::Bodies() const { return impl_->bodies; }
const QStringList& ModelVersions::Values() const { return impl_->values; }

QImage ModelVersions::Picture(int size, const Look& look, Show show, int body, bool isDraft) const {
    constexpr float kDegree = std::numbers::pi_v<float> / 180.0F;
    const float turn = look.turn * kDegree;
    const float tilt = std::clamp(look.tilt, -kSteepest, kSteepest) * kDegree;
    const Vec3f toEye{std::cos(tilt) * std::sin(turn), -std::cos(tilt) * std::cos(turn), std::sin(tilt)};
    std::vector<PaintedBody> marked;
    if (show == Show::Changes) {
        for (std::size_t i = 0; i < impl_->changed.size(); ++i) {
            if (body < 0 || static_cast<std::size_t>(body) == i) {
                marked.insert(marked.end(), impl_->changed[i].marked.begin(), impl_->changed[i].marked.end());
            }
        }
    }
    ShapePainter painter(isDraft ? size : size * ShapePainter::kFiner, toEye);
    painter.FixSize(look.zoom, look.x, look.y);
    const QImage picture = painter.Paint(show == Show::Before ? impl_->before : impl_->after, marked);
    return isDraft ? picture : picture.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

} // namespace spark3d::ui::desktop
