// Makes a part from the views of a flat drawing.
#include "parameter_dialog.hpp"
#include "spark3d/document/part_from_views.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QSignalBlocker>

#include <algorithm>
#include <array>
#include <vector>

namespace spark3d::ui::desktop {

using document::DrawnSide;
using document::DrawnView;
using document::FeatureType;

namespace {

constexpr std::size_t kMostViews = 8;
constexpr QSize kPicture{300, 190};

/// The drawing in small, with the number of each view in its middle.
QPixmap SmallPicture(const document::SketchData& sketch, const std::vector<DrawnView>& views, const QPalette& colors, double ratio) {
    QPixmap picture(kPicture * ratio);
    picture.setDevicePixelRatio(ratio);
    picture.fill(colors.color(QPalette::Base));
    if (views.empty()) {
        return picture;
    }
    kernel::Vec2 min = views.front().min;
    kernel::Vec2 max = views.front().max;
    for (const auto& view : views) {
        min = {std::min(min.u, view.min.u), std::min(min.v, view.min.v)};
        max = {std::max(max.u, view.max.u), std::max(max.v, view.max.v)};
    }
    constexpr double kBorder = 10.0;
    const double scale = std::min((kPicture.width() - 2.0 * kBorder) / std::max(max.u - min.u, 1.0e-6),
                                  (kPicture.height() - 2.0 * kBorder) / std::max(max.v - min.v, 1.0e-6));
    const auto at = [&](const kernel::Vec2& p) {
        return QPointF(0.5 * kPicture.width() + (p.u - 0.5 * (min.u + max.u)) * scale,
                       0.5 * kPicture.height() - (p.v - 0.5 * (min.v + max.v)) * scale);
    };
    QPainter painter(&picture);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(colors.color(QPalette::Text), 1.2));
    for (const auto& curve : sketch.curves) {
        if (curve.construction) {
            continue;
        }
        QPolygonF line;
        for (const auto& p : kernel::SampleCurve(document::GeometryOf(sketch, curve))) {
            line << at(p);
        }
        painter.drawPolyline(line);
    }
    QFont font = painter.font();
    font.setBold(true);
    painter.setFont(font);
    for (std::size_t i = 0; i < views.size() && i < kMostViews; ++i) {
        const auto& view = views[i];
        const QPointF middle = at({0.5 * (view.min.u + view.max.u), 0.5 * (view.min.v + view.max.v)});
        const QRectF badge(middle - QPointF(10, 10), QSizeF(20, 20));
        painter.setPen(Qt::NoPen);
        painter.setBrush(colors.color(QPalette::Highlight));
        painter.drawEllipse(badge);
        painter.setPen(colors.color(QPalette::HighlightedText));
        painter.drawText(badge, Qt::AlignCenter, QString::number(i + 1));
    }
    return picture;
}

} // namespace

/// The panel that makes a part from a drawing
class DrawingReading {
public:
    explicit DrawingReading(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    bool BuildPanel();
    bool IsTaken(const std::string& id);
    document::ViewsToPart Wanted();
    void ShowUnused();
    void ShowDepth();
    void ReadDrawing();

    DesktopWorkspace& workspace_;
    ParameterDialog panel_{DesktopWorkspace::tr("Part from Drawing"), &workspace_};
    QComboBox* choice_ = nullptr;
    QLabel* picture_ = nullptr;
    QComboBox* angle_ = nullptr;
    std::vector<QComboBox*> sides_;
    QComboBox* inner_ = nullptr;
    ValueBox* depth_ = nullptr;
    QCheckBox* isPart_ = nullptr;
    QLabel* unused_ = nullptr;
    document::SketchData sketch_;
    std::vector<DrawnView> views_;
    bool hasBorder_ = false;
};

void DrawingReading::Run() {
    if (!BuildPanel()) {
        return;
    }

    ReadDrawing();
    QObject::connect(choice_, &QComboBox::currentIndexChanged, &panel_, [this]() { ReadDrawing(); });
    QObject::connect(angle_, &QComboBox::currentIndexChanged, &panel_, [this]() { ReadDrawing(); });
    for (auto* side : sides_) {
        QObject::connect(side, &QComboBox::currentIndexChanged, &panel_, [this]() { ShowDepth(); });
    }
    std::vector<document::FeatureNode> made;
    panel_.SetCheck([&]() {
        if (views_.size() > kMostViews) {
            return DesktopWorkspace::tr(
                       "This sketch has %1 separate groups of lines. Delete what is not a view, such as a frame.")
                .arg(views_.size());
        }
        if (hasBorder_ && !isPart_->isChecked()) {
            return DesktopWorkspace::tr(
                "A rectangle goes around all other lines. It looks like the border of the sheet, and the part would become as large as the sheet. "
                "Delete the border, the title block and the dimensions from the sketch, or insert the file again without their layers.");
        }
        auto parts = document::PartFromViews(sketch_, Wanted(), [this](const std::string& id) { return IsTaken(id); });
        made = parts ? std::move(parts.value) : std::vector<document::FeatureNode>();
        return QString::fromStdString(parts.error);
    });
    if (!panel_.Run()) {
        return;
    }
    workspace_.Report(workspace_.session_.AddFeatures(made),
                      DesktopWorkspace::tr("Made a part from %n view(s). Change it with its sketches in the browser.", nullptr,
                                           static_cast<int>(made.size() / 2)));
}

bool DrawingReading::BuildPanel() {
    choice_ = panel_.AddChoice(QStringLiteral("sketch"), DesktopWorkspace::tr("Sketch:"), {});
    workspace_.AddReferences(choice_, FeatureType::Sketch);
    if (choice_->count() == 0) {
        workspace_.Refuse(DesktopWorkspace::tr("Draw the views of the part in a sketch first, or insert a DXF, DWG, SVG or PDF file into one."));
        return false;
    }
    if (const int focused = choice_->findData(workspace_.FocusedFeature()); focused >= 0) {
        choice_->setCurrentIndex(focused);
    }
    picture_ = new QLabel(&panel_);
    picture_->setObjectName(QStringLiteral("picture"));
    panel_.AddWidget(picture_);
    angle_ = panel_.AddChoice(
        QStringLiteral("projection"), DesktopWorkspace::tr("Projection:"),
        {DesktopWorkspace::tr("Third angle (ASME), top view above"), DesktopWorkspace::tr("First angle (ISO), top view below")});
    for (std::size_t i = 0; i < kMostViews; ++i) {
        sides_.push_back(
            panel_.AddChoice(QStringLiteral("view%1").arg(i + 1), DesktopWorkspace::tr("View %1:").arg(i + 1),
                             {DesktopWorkspace::tr("Not used"), DesktopWorkspace::tr("Front"), DesktopWorkspace::tr("Back"),
                              DesktopWorkspace::tr("Top"), DesktopWorkspace::tr("Bottom"), DesktopWorkspace::tr("Left"),
                              DesktopWorkspace::tr("Right")}));
    }
    inner_ = panel_.AddChoice(QStringLiteral("inner"), DesktopWorkspace::tr("Lines inside a view:"),
                              {DesktopWorkspace::tr("Circles are holes"), DesktopWorkspace::tr("Every closed line is a hole"),
                               DesktopWorkspace::tr("They are only edges")});
    depth_ = panel_.AddLength(QStringLiteral("depth"), DesktopWorkspace::tr("Depth, which no view shows:"), 10.0, 0.001, 1.0e6);
    isPart_ = panel_.AddCheck(QStringLiteral("borderIsPart"), DesktopWorkspace::tr("The outer rectangle is an edge of the part"), false);
    unused_ = panel_.AddNote(QStringLiteral("unusedViews"));
    return true;
}

bool DrawingReading::IsTaken(const std::string& id) {
    const auto features = workspace_.session_.ListFeatures(); // Also those that are suppressed and have no body now
    return std::any_of(features.begin(), features.end(), [&](const auto& f) { return f.id == id || f.outputBodyId == id; });
}

document::ViewsToPart DrawingReading::Wanted() {
    document::ViewsToPart all{views_, static_cast<document::InnerLoops>(inner_->currentIndex()), depth_->value()};
    for (std::size_t i = 0; i < all.views.size(); ++i) {
        all.views[i].side = i < sides_.size() ? static_cast<DrawnSide>(sides_[i]->currentIndex()) : DrawnSide::None;
    }
    return all;
}

void DrawingReading::ShowUnused() {
    QStringList names;
    for (std::size_t i = 0; i < views_.size() && i < sides_.size(); ++i) {
        if (sides_[i]->currentIndex() == 0) {
            names << QString::number(i + 1);
        }
    }
    unused_->setText(DesktopWorkspace::tr("Not used, so nothing in it will be in the part: view %1").arg(names.join(QStringLiteral(", "))));
    panel_.SetShown(unused_, !names.isEmpty());
}

void DrawingReading::ShowDepth() {
    ShowUnused();
    const auto has = [&](DrawnSide a, DrawnSide b) -> int {
        for (std::size_t i = 0; i < views_.size() && i < sides_.size(); ++i) {
            const auto side = static_cast<DrawnSide>(sides_[i]->currentIndex());
            if (side == a || side == b) {
                return 1;
            }
        }
        return 0;
    };
    // Two views from different directions show all three sizes.
    panel_.SetShown(depth_, has(DrawnSide::Front, DrawnSide::Back) + has(DrawnSide::Top, DrawnSide::Bottom) +
                                    has(DrawnSide::Left, DrawnSide::Right) ==
                                1);
}

void DrawingReading::ReadDrawing() {
    const auto f = workspace_.session_.GetFeature(choice_->currentData().toString().toStdString());
    sketch_ = f && f->sketch ? *f->sketch : document::SketchData{};
    views_ = document::FindDrawnViews(sketch_, angle_->currentIndex() == 1);
    hasBorder_ = document::HasSheetBorder(sketch_);
    panel_.SetShown(isPart_, hasBorder_);
    picture_->setPixmap(SmallPicture(sketch_, views_, panel_.palette(), panel_.devicePixelRatioF()));
    for (std::size_t i = 0; i < sides_.size(); ++i) {
        const QSignalBlocker quiet(sides_[i]);
        panel_.SetShown(sides_[i], i < views_.size());
        sides_[i]->setCurrentIndex(i < views_.size() ? static_cast<int>(views_[i].side) : 0);
    }
    ShowDepth();
}

void DesktopWorkspace::OnPartFromDrawing() {
    DrawingReading(*this).Run();
}

} // namespace spark3d::ui::desktop
