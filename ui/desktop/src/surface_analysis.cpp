// The checks for smooth shapes. They draw on the model while their panel is open.
#include "parameter_dialog.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/curve_bends.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "spark3d/kernel/surface_heal.hpp"
#include "spark3d/kernel/surface_samples.hpp"
#include "spark3d/kernel/surface_smoothness.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QColor>
#include <QComboBox>
#include <QLabel>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVector3D>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numbers>
#include <optional>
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

constexpr std::array<Color, 5> kSeamColors{{{206, 44, 44}, {230, 126, 20}, {222, 186, 20}, {46, 150, 70}, {34, 92, 204}}};

/// By kernel::FaultKind
constexpr std::array<Color, 6> kFaultColors{{{206, 44, 44}, {230, 126, 20}, {222, 186, 20}, {150, 60, 190}, {34, 92, 204}, {0, 150, 150}}};

/// 0 for a gap, then by kernel::Smoothness.
std::size_t GradeOf(const kernel::Seam& seam) {
    return seam.smoothness ? 1U + static_cast<std::size_t>(*seam.smoothness) : 0U;
}

/// Draws a line as a thin tube.
void AddTube(viewport::Painting& painting, const std::vector<kernel::Vec3>& line, double radius, const Color& color) {
    constexpr std::uint32_t kSides = 8;
    std::vector<QVector3D> points;
    for (const auto& p : line) {
        const QVector3D at(static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z));
        if (points.empty() || (at - points.back()).length() > 1.0e-4F) {
            points.push_back(at);
        }
    }
    if (points.size() < 2) {
        return;
    }
    const auto base = static_cast<std::uint32_t>(painting.points.size());
    QVector3D side;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const QVector3D run = (points[std::min(i + 1, points.size() - 1)] - points[i == 0 ? 0 : i - 1]).normalized();
        if (i == 0) {
            side = QVector3D::crossProduct(run, std::abs(run.z()) < 0.9F ? QVector3D(0, 0, 1) : QVector3D(1, 0, 0));
        }
        side = (side - run * QVector3D::dotProduct(side, run)).normalized(); // Goes along without a twist
        const QVector3D up = QVector3D::crossProduct(run, side);
        for (std::uint32_t k = 0; k < kSides; ++k) {
            const double angle = 2.0 * std::numbers::pi * k / kSides;
            const QVector3D at = points[i] + (side * static_cast<float>(std::cos(angle)) + up * static_cast<float>(std::sin(angle))) *
                                                 static_cast<float>(radius);
            painting.points.push_back({at.x(), at.y(), at.z()});
        }
    }
    for (std::uint32_t i = 0; i + 1 < static_cast<std::uint32_t>(points.size()); ++i) {
        for (std::uint32_t k = 0; k < kSides; ++k) {
            const std::uint32_t a = base + i * kSides + k;
            const std::uint32_t b = base + i * kSides + (k + 1) % kSides;
            painting.triangles.push_back({a, b, a + kSides});
            painting.triangles.push_back({b, b + kSides, a + kSides});
            painting.colors.push_back(color);
            painting.colors.push_back(color);
        }
    }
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

PickField* DesktopWorkspace::AddCheckedBodies(ParameterDialog& panel) {
    PickField wanted;
    wanted.request = tr("Select one or more bodies");
    wanted.kinds = {viewport::SelectionKind::Body};
    wanted.many = wanted.manyBodies = true;
    auto* field = panel.AddPickField(QStringLiteral("bodies"), tr("Bodies:"), wanted);
    std::vector<viewport::SelectionInfo> items;
    for (const auto& item : selectedItems_) {
        if (item.kind == viewport::SelectionKind::Body) {
            items.push_back(item);
        }
    }
    if (items.empty()) {
        for (const auto& body : session_.ListBodies()) {
            items.push_back({viewport::SelectionKind::Body, body.id, {}, -1, body.id});
        }
    }
    panel.SetItems(field, items);
    return field;
}

std::pair<std::vector<kernel::Shape>, double> DesktopWorkspace::ShapesAndSize(const std::vector<std::string>& ids) const {
    std::vector<kernel::Shape> shapes;
    double size = 0.0;
    for (const auto& id : ids) {
        if (const auto shape = session_.GetBodyShape(id)) {
            shapes.push_back(shape.value);
        }
        if (const auto box = session_.GetBodyBoundingBox(id)) {
            size = std::max(size, std::hypot(box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()));
        }
    }
    return {std::move(shapes), size};
}

void DesktopWorkspace::ShowFaults() {
    ParameterDialog panel(tr("Check Model"), this);
    auto* field = AddCheckedBodies(panel);
    auto* smallest = panel.AddLength(QStringLiteral("smallest"), tr("Tiny is less than:"), 0.01, 0.0, 10.0);
    auto* note = panel.AddNote(QStringLiteral("facts"));
    note->setTextFormat(Qt::RichText);
    RunCheck(panel, [&]() {
        const auto ids = field->Ids(viewport::SelectionKind::Body);
        const auto [shapes, size] = ShapesAndSize(ids);
        const auto faults = kernel::FindFaults(shapes, smallest->value());
        // Some faults only show in the body as a whole.
        std::string wrong = faults.error;
        for (const auto& id : ids) {
            if (const auto report = session_.ValidateBody(id); wrong.empty() && !report.isValid) {
                wrong = report.message;
            }
        }
        panel.SetMessage(QString::fromStdString(wrong));
        note->setVisible(faults.ok && !ids.empty());
        viewport::Painting painting;
        std::array<int, kFaultColors.size()> counts{};
        for (const auto& fault : faults.value) {
            const auto kind = static_cast<std::size_t>(fault.kind);
            ++counts[kind];
            AddTube(painting, fault.line, size / 110.0, kFaultColors[kind]);
        }
        if (viewport_) {
            viewport_->SetPainting(painting.triangles.empty() ? std::nullopt : std::optional(painting));
        }
        if (faults.ok && faults.value.empty() && wrong.empty()) {
            note->setText(tr("No faults found."));
            return;
        }
        const std::array<QString, kFaultColors.size()> texts{tr("Open edges: %1"), tr("Tiny edges: %1"), tr("Narrow faces: %1"),
                                                             tr("Damaged faces: %1"), tr("Parts touch only along a line: %1"), tr("Walls without thickness: %1")};
        QStringList lines;
        for (std::size_t i = 0; i < texts.size(); ++i) {
            lines << Legend(kFaultColors[i], texts[i].arg(counts[i]));
        }
        note->setText(lines.join(QStringLiteral("<br>")));
    });
}

void DesktopWorkspace::OnCheckSmoothness() {
    if (!RequireBodies()) {
        return;
    }
    ParameterDialog panel(tr("Edge Smoothness"), this);
    auto* field = AddCheckedBodies(panel);
    auto* gap = panel.AddLength(QStringLiteral("gap"), tr("Gap from:"), 0.01, 0.0001, 10.0);
    auto* angle = panel.AddAngle(QStringLiteral("angle"), tr("Tangent up to:"), 0.1, 0.001, 10.0);
    auto* sharp = panel.AddAngle(QStringLiteral("sharp"), tr("Leave out edges sharper than:"), 30.0, 0.1, 180.0);
    sharp->setToolTip(tr("Edges like those of a box are meant to be sharp"));
    auto* note = panel.AddNote(QStringLiteral("facts"));
    note->setTextFormat(Qt::RichText);
    std::vector<std::string> checked;
    kernel::SmoothnessLimits limits;
    kernel::Result<std::vector<kernel::Seam>> seams;
    double size = 0.0;
    RunCheck(panel, [&]() {
        const auto ids = field->Ids(viewport::SelectionKind::Body);
        if (ids != checked || gap->value() != limits.gap || angle->value() != limits.angleDegrees) {
            checked = ids;
            limits.gap = gap->value();
            limits.angleDegrees = angle->value();
            limits.nearby = std::max(0.5, 5.0 * limits.gap);
            auto [shapes, reach] = ShapesAndSize(ids);
            size = reach;
            seams = kernel::CheckSmoothness(shapes, limits);
        }
        panel.SetMessage(seams.ok ? QString() : QString::fromStdString(seams.error));
        note->setVisible(seams.ok && !ids.empty());
        if (viewport_) {
            viewport_->SetPainting(std::nullopt);
        }
        if (!seams.ok) {
            return;
        }
        viewport::Painting painting;
        std::array<int, 5> counts{};
        int leftOut = 0;
        double widest = 0.0;
        double steepest = 0.0;
        for (const auto& seam : seams.value) {
            const std::size_t grade = GradeOf(seam);
            if (grade == 1 && seam.angleDegrees > sharp->value()) {
                ++leftOut;
                continue;
            }
            ++counts[grade];
            if (grade == 0) {
                widest = std::max(widest, seam.gap);
            } else {
                steepest = std::max(steepest, seam.angleDegrees);
            }
            AddTube(painting, seam.line, size / 110.0, kSeamColors[grade]);
        }
        if (viewport_ && !painting.triangles.empty()) {
            viewport_->SetPainting(painting);
        }
        const std::array<QString, 5> texts{tr("Gap: %1"), tr("Touching only (G0): %1"), tr("Tangent (G1): %1"),
                                           tr("Same curvature (G2): %1"), tr("Flowing (G3): %1")};
        QStringList lines;
        for (std::size_t i = 0; i < texts.size(); ++i) {
            lines << Legend(kSeamColors[i], texts[i].arg(counts[i]));
        }
        if (counts[0] > 0) {
            lines << tr("Widest gap: %1").arg(viewport::LengthText(widest, Unit(), 4));
        }
        if (steepest > angle->value()) {
            lines << tr("Largest angle: %1°").arg(steepest, 0, 'f', 2);
        }
        if (leftOut > 0) {
            lines << tr("Sharp edges left out: %1").arg(leftOut);
        }
        note->setText(lines.join(QStringLiteral("<br>")));
    });
}

/// The panel that shows how edges and curves bend
class CombPanel {
public:
    explicit CombPanel(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    using SelectionKind = viewport::SelectionKind;

    void Show();
    void DrawRuns(const std::vector<kernel::BendRun>& runs, double most, viewport::Guides& guides);

    DesktopWorkspace& workspace_;
    ParameterDialog panel_{DesktopWorkspace::tr("Curvature Comb"), &workspace_};
    PickField* edges_ = nullptr;
    QComboBox* sketch_ = nullptr;
    ValueBox* longest_ = nullptr;
    QSpinBox* count_ = nullptr;
    QLabel* note_ = nullptr;
    std::string measured_;
};

void CombPanel::Run() {
    PickField wanted;
    wanted.request = DesktopWorkspace::tr("Select one or more edges");
    wanted.kinds = {SelectionKind::Edge};
    wanted.many = wanted.manyBodies = wanted.optional = true;
    for (const auto& item : workspace_.selectedItems_) {
        if (item.kind == SelectionKind::Edge) {
            wanted.items.push_back(item);
        }
    }
    const std::string chosen = workspace_.selection_.kind == SelectionKind::Sketch ? workspace_.selection_.bodyId : std::string();
    edges_ = panel_.AddPickField(QStringLiteral("edges"), DesktopWorkspace::tr("Edges:"), wanted);
    sketch_ = panel_.AddChoice(QStringLiteral("sketch"), DesktopWorkspace::tr("Sketch:"), {DesktopWorkspace::tr("None")});
    workspace_.AddReferences(sketch_, document::FeatureType::Sketch);
    workspace_.AddReferences(sketch_, document::FeatureType::Sketch3D);
    if (sketch_->count() == 1 && workspace_.session_.ListBodies().empty()) {
        workspace_.Refuse(DesktopWorkspace::tr("Add a body or draw a sketch first."));
        return;
    }
    if (!chosen.empty()) {
        sketch_->setCurrentIndex(std::max(0, sketch_->findData(QString::fromStdString(chosen))));
    } else if (workspace_.session_.ListBodies().empty()) {
        sketch_->setCurrentIndex(sketch_->count() - 1);
    }
    longest_ = panel_.AddLength(QStringLiteral("longest"), DesktopWorkspace::tr("Longest line:"), 10.0, 0.001, 1.0e6);
    count_ = panel_.AddCount(QStringLiteral("count"), DesktopWorkspace::tr("Lines on each curve:"), 60, 5, 500);
    note_ = panel_.AddNote(QStringLiteral("facts"));
    workspace_.RunCheck(panel_, [this] { Show(); });
}

void CombPanel::Show() {
    std::vector<kernel::BendRun> runs;
    QString problem;
    const auto follow = [&](const kernel::Result<kernel::Shape>& shape, const std::vector<int>& indices) {
        const auto found = shape ? kernel::FollowBends(shape.value, indices, count_->value())
                                 : kernel::Result<std::vector<kernel::BendRun>>::Failure(shape.error);
        if (found) {
            runs.insert(runs.end(), found.value.begin(), found.value.end());
        } else {
            problem = QString::fromStdString(found.error);
        }
    };
    std::map<std::string, std::vector<int>> byBody;
    for (const auto& item : edges_->items) {
        byBody[item.bodyId].push_back(item.occtIndex);
    }
    std::string all;
    for (const auto& [body, indices] : byBody) {
        follow(workspace_.session_.GetBodyShape(body), indices);
        all += body + ' ';
    }
    if (const auto id = sketch_->currentData().toString().toStdString(); !id.empty()) {
        const auto f = workspace_.session_.GetFeature(id);
        all += id;
        if (f && !f->curves.IsNull()) {
            follow(kernel::Result<kernel::Shape>::Success(f->curves), {});
        } else if (f && f->sketch) {
            follow(kernel::MakeLines(document::ProfileOf(*f->sketch), f->plane), {});
        }
    }
    panel_.SetMessage(problem);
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
    if (!runs.empty() && all != measured_) { // A length that suits the new curves
        measured_ = all;
        const QSignalBlocker quiet(longest_);
        longest_->setValue(0.25 * std::hypot(high.x - low.x, high.y - low.y, high.z - low.z));
    }
    note_->setText(runs.empty()    ? DesktopWorkspace::tr("Select edges, or a sketch.")
                   : most <= kFlat ? DesktopWorkspace::tr("Straight everywhere")
                                   : DesktopWorkspace::tr("Smallest radius: %1").arg(viewport::LengthText(1.0 / most, workspace_.Unit(), 2)));
    if (!workspace_.viewport_) {
        return;
    }
    viewport::Guides guides;
    DrawRuns(runs, most, guides);
    workspace_.viewport_->SetGuides(guides);
}

void CombPanel::DrawRuns(const std::vector<kernel::BendRun>& runs, double most, viewport::Guides& guides) {
    for (const auto& run : runs) {
        std::vector<kernel::Vec3> ends;
        for (std::size_t i = 0; i < run.points.size() && most > kFlat; ++i) {
            // Away from the center, so that the lines do not cross each other
            const auto& at = run.points[i];
            const auto& toward = run.toward[i];
            const double length = longest_->value() * run.bends[i] / most;
            const kernel::Vec3 end{at.x - length * toward.x, at.y - length * toward.y, at.z - length * toward.z};
            guides.helperLines.push_back({at, end});
            ends.push_back(end);
        }
        if (ends.size() > 1) {
            guides.chosenLines.push_back(std::move(ends));
        }
    }
}

void DesktopWorkspace::OnShowCombs() {
    using viewport::SelectionKind;
    CombPanel(*this).Run();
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
