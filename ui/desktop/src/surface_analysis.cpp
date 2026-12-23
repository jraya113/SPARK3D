// The checks for smooth shapes. They draw on the model while their panel is open.
#include "parameter_dialog.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/curve_bends.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "spark3d/kernel/surface_samples.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QColor>
#include <QComboBox>
#include <QLabel>
#include <QSignalBlocker>
#include <QSpinBox>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using Color = std::array<std::uint8_t, 3>;

constexpr Color kOutwards{206, 44, 44};
constexpr Color kInwards{34, 92, 204};
constexpr Color kLevel{212, 214, 218};
constexpr double kFlat = 1.0e-7; // Bends less than this, in 1/mm, count as none.

enum class Show { Strongest, Mean, Gaussian };

/// The surface of the picked body. It is only examined when another body is picked.
struct SampledBody {
    std::string id;
    kernel::Result<kernel::SurfaceSamples> samples;

    /// True when it is another body than before.
    bool Follow(const document::ICommandSession& session, const PickField& field) {
        const std::string wanted = field.items.empty() ? std::string() : field.BodyId();
        if (wanted == id) {
            return false;
        }
        id = wanted;
        const auto shape = session.GetBodyShape(id);
        samples = shape ? kernel::SampleSurface(shape.value) : kernel::Result<kernel::SurfaceSamples>::Failure(shape.error);
        return true;
    }
    [[nodiscard]] QString Problem() const {
        return samples.ok || id.empty() ? QString() : QString::fromStdString(samples.error);
    }
};

double ValueOf(const kernel::Bend& bend, Show show) {
    switch (show) {
    case Show::Strongest: return bend.most;
    case Show::Mean: return bend.Mean();
    case Show::Gaussian: break;
    }
    return bend.Gaussian();
}

/// From the full color of one side over grey to the other one. `value` goes from -1 to 1.
Color Blend(double value) {
    const Color& end = value < 0.0 ? kInwards : kOutwards;
    const double part = std::min(1.0, std::abs(value));
    Color color{};
    for (std::size_t i = 0; i < color.size(); ++i) {
        color[i] = static_cast<std::uint8_t>(std::lround(kLevel[i] + part * (end[i] - kLevel[i])));
    }
    return color;
}

/// The radius that most of the bent spots stay above, so that a few sharp ones don't set the scale.
double UsualRadius(const std::vector<kernel::Bend>& bends) {
    std::vector<double> bent;
    for (const auto& bend : bends) {
        if (std::abs(bend.most) > kFlat) {
            bent.push_back(std::abs(bend.most));
        }
    }
    if (bent.empty()) {
        return 10.0;
    }
    const auto at = bent.begin() + static_cast<std::ptrdiff_t>(0.95 * static_cast<double>(bent.size() - 1));
    std::nth_element(bent.begin(), at, bent.end());
    return 1.0 / *at;
}

QString Legend(const Color& color, const QString& text) {
    return QStringLiteral("<span style=\"color:%1\">&#9632;</span> %2")
        .arg(QColor(color[0], color[1], color[2]).name(), text.toHtmlEscaped());
}

} // namespace

void DesktopWorkspace::OnShowStripes() {
    if (!RequireBodies()) {
        return;
    }
    ParameterDialog panel(tr("Zebra Stripes"), this);
    auto* body = AddCheckedBody(panel);
    auto* count = panel.AddCount(QStringLiteral("count"), tr("Stripes:"), 16, 2, 100);
    auto* way = panel.AddChoice(QStringLiteral("direction"), tr("Direction:"), {tr("Level"), tr("Upright")});
    SampledBody sampled;
    RunCheck(panel, [&]() {
        sampled.Follow(session_, *body);
        panel.SetMessage(sampled.Problem());
        if (!viewport_) {
            return;
        }
        viewport_->SetPainting(std::nullopt);
        if (sampled.samples) {
            viewport::Painting painting;
            painting.points = sampled.samples.value.points;
            painting.normals = sampled.samples.value.normals;
            painting.triangles = sampled.samples.value.triangles;
            painting.stripes = count->value();
            painting.uprightStripes = way->currentIndex() == 1;
            viewport_->SetPainting(painting);
        }
    });
}

void DesktopWorkspace::OnShowCurvature() {
    if (!RequireBodies()) {
        return;
    }
    ParameterDialog panel(tr("Curvature"), this);
    auto* body = AddCheckedBody(panel);
    auto* what = panel.AddChoice(QStringLiteral("show"), tr("Show:"), {tr("Strongest bend"), tr("Average bend"), tr("Gaussian")});
    auto* full = panel.AddLength(QStringLiteral("radius"), tr("Full color at a radius of:"), 10.0, 0.001, 1.0e6);
    auto* note = panel.AddNote(QStringLiteral("facts"));
    note->setTextFormat(Qt::RichText);
    SampledBody sampled;
    RunCheck(panel, [&]() {
        const bool isOther = sampled.Follow(session_, *body);
        panel.SetMessage(sampled.Problem());
        note->setVisible(sampled.samples.ok);
        if (viewport_) {
            viewport_->SetPainting(std::nullopt);
        }
        if (!sampled.samples) {
            return;
        }
        const auto& samples = sampled.samples.value;
        if (isOther) {
            const QSignalBlocker quiet(full);
            full->setValue(UsualRadius(samples.bends));
        }
        const auto show = static_cast<Show>(what->currentIndex());
        const double scale = show == Show::Gaussian ? full->value() * full->value() : full->value();
        if (viewport_) {
            viewport::Painting painting;
            painting.points = samples.points;
            painting.normals = samples.normals;
            painting.triangles = samples.triangles;
            for (const auto& bend : samples.bends) {
                painting.pointColors.push_back(Blend(ValueOf(bend, show) * scale));
            }
            viewport_->SetPainting(painting);
        }
        double outwards = 0.0;
        double inwards = 0.0;
        for (const auto& bend : samples.bends) {
            outwards = std::max({outwards, bend.most, bend.least});
            inwards = std::min({inwards, bend.most, bend.least});
        }
        const auto radius = [this](double bend) {
            return std::abs(bend) > kFlat ? viewport::LengthText(1.0 / std::abs(bend), Unit(), 2) : tr("none");
        };
        const bool isGaussian = show == Show::Gaussian;
        note->setText(QStringList{Legend(kOutwards, isGaussian ? tr("Dome or bowl") : tr("Bends outwards")),
                                  Legend(kLevel, isGaussian ? tr("Can be unrolled") : tr("Flat")),
                                  Legend(kInwards, isGaussian ? tr("Saddle") : tr("Bends inwards")),
                                  tr("Smallest radius outwards: %1").arg(radius(outwards)),
                                  tr("Smallest radius inwards: %1").arg(radius(inwards))}
                          .join(QStringLiteral("<br>")));
    });
}

void DesktopWorkspace::OnShowCombs() {
    using viewport::SelectionKind;
    ParameterDialog panel(tr("Curvature Comb"), this);
    PickField wanted;
    wanted.request = tr("Select one or more edges");
    wanted.kinds = {SelectionKind::Edge};
    wanted.many = wanted.manyBodies = wanted.optional = true;
    for (const auto& item : selectedItems_) {
        if (item.kind == SelectionKind::Edge) {
            wanted.items.push_back(item);
        }
    }
    const std::string chosen = selection_.kind == SelectionKind::Sketch ? selection_.bodyId : std::string();
    auto* edges = panel.AddPickField(QStringLiteral("edges"), tr("Edges:"), wanted);
    auto* sketch = panel.AddChoice(QStringLiteral("sketch"), tr("Sketch:"), {tr("None")});
    AddReferences(sketch, document::FeatureType::Sketch);
    AddReferences(sketch, document::FeatureType::Sketch3D);
    if (sketch->count() == 1 && session_.ListBodies().empty()) {
        Refuse(tr("Add a body or draw a sketch first."));
        return;
    }
    if (!chosen.empty()) {
        sketch->setCurrentIndex(std::max(0, sketch->findData(QString::fromStdString(chosen))));
    } else if (session_.ListBodies().empty()) {
        sketch->setCurrentIndex(sketch->count() - 1);
    }
    auto* longest = panel.AddLength(QStringLiteral("longest"), tr("Longest line:"), 10.0, 0.001, 1.0e6);
    auto* count = panel.AddCount(QStringLiteral("count"), tr("Lines on each curve:"), 60, 5, 500);
    auto* note = panel.AddNote(QStringLiteral("facts"));
    std::string measured;
    RunCheck(panel, [&]() {
        std::vector<kernel::BendRun> runs;
        QString problem;
        const auto follow = [&](const kernel::Result<kernel::Shape>& shape, const std::vector<int>& indices) {
            const auto found = shape ? kernel::FollowBends(shape.value, indices, count->value())
                                     : kernel::Result<std::vector<kernel::BendRun>>::Failure(shape.error);
            if (found) {
                runs.insert(runs.end(), found.value.begin(), found.value.end());
            } else {
                problem = QString::fromStdString(found.error);
            }
        };
        std::map<std::string, std::vector<int>> byBody;
        for (const auto& item : edges->items) {
            byBody[item.bodyId].push_back(item.occtIndex);
        }
        std::string all;
        for (const auto& [body, indices] : byBody) {
            follow(session_.GetBodyShape(body), indices);
            all += body + ' ';
        }
        if (const auto id = sketch->currentData().toString().toStdString(); !id.empty()) {
            const auto f = session_.GetFeature(id);
            all += id;
            if (f && !f->curves.IsNull()) {
                follow(kernel::Result<kernel::Shape>::Success(f->curves), {});
            } else if (f && f->sketch) {
                follow(kernel::MakeLines(document::ProfileOf(*f->sketch), f->plane), {});
            }
        }
        panel.SetMessage(problem);
        double most = 0.0;
        kernel::Vec3 low{1.0e30, 1.0e30, 1.0e30};
        kernel::Vec3 high{-1.0e30, -1.0e30, -1.0e30};
        for (const auto& run : runs) {
            for (std::size_t i = 0; i < run.points.size(); ++i) {
                const auto& at = run.points[i];
                most = std::max(most, run.bends[i]);
                low = {std::min(low.x, at.x), std::min(low.y, at.y), std::min(low.z, at.z)};
                high = {std::max(high.x, at.x), std::max(high.y, at.y), std::max(high.z, at.z)};
            }
        }
        if (!runs.empty() && all != measured) { // A length that suits the new curves
            measured = all;
            const QSignalBlocker quiet(longest);
            longest->setValue(0.25 * std::hypot(high.x - low.x, high.y - low.y, high.z - low.z));
        }
        note->setText(runs.empty()    ? tr("Select edges, or a sketch.")
                      : most <= kFlat ? tr("Straight everywhere")
                                      : tr("Smallest radius: %1").arg(viewport::LengthText(1.0 / most, Unit(), 2)));
        if (!viewport_) {
            return;
        }
        viewport::Guides guides;
        for (const auto& run : runs) {
            std::vector<kernel::Vec3> ends;
            for (std::size_t i = 0; i < run.points.size() && most > kFlat; ++i) {
                // Away from the center, so that the lines do not cross each other
                const auto& at = run.points[i];
                const auto& toward = run.toward[i];
                const double length = longest->value() * run.bends[i] / most;
                const kernel::Vec3 end{at.x - length * toward.x, at.y - length * toward.y, at.z - length * toward.z};
                guides.helperLines.push_back({at, end});
                ends.push_back(end);
            }
            if (ends.size() > 1) {
                guides.chosenLines.push_back(std::move(ends));
            }
        }
        viewport_->SetGuides(guides);
    });
}

void DesktopWorkspace::OnShowReflection() {
    if (!RequireBodies()) {
        return;
    }
    ParameterDialog panel(tr("Reflection"), this);
    auto* body = AddCheckedBody(panel);
    auto* around = panel.AddChoice(QStringLiteral("around"), tr("Mirror:"), {tr("Studio lamps"), tr("Sky and land")});
    auto* turn = panel.AddAngle(QStringLiteral("turn"), tr("Turn:"), 0.0, -180.0, 180.0);
    SampledBody sampled;
    RunCheck(panel, [&]() {
        sampled.Follow(session_, *body);
        panel.SetMessage(sampled.Problem());
        if (!viewport_) {
            return;
        }
        viewport_->SetPainting(std::nullopt);
        if (sampled.samples) {
            viewport::Painting painting;
            painting.points = sampled.samples.value.points;
            painting.normals = sampled.samples.value.normals;
            painting.triangles = sampled.samples.value.triangles;
            painting.mirrors = around->currentIndex() == 0 ? viewport::Surroundings::Studio : viewport::Surroundings::Landscape;
            painting.turnDegrees = turn->value();
            viewport_->SetPainting(painting);
        }
    });
}

} // namespace spark3d::ui::desktop
