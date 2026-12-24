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

void DesktopWorkspace::OnPartFromDrawing() {
    ParameterDialog panel(tr("Part from Drawing"), this);
    auto* choice = panel.AddChoice(QStringLiteral("sketch"), tr("Sketch:"), {});
    AddReferences(choice, FeatureType::Sketch);
    if (choice->count() == 0) {
        Refuse(tr("Draw the views of the part in a sketch first, or insert a DXF, DWG, SVG or PDF file into one."));
        return;
    }
    if (const int focused = choice->findData(FocusedFeature()); focused >= 0) {
        choice->setCurrentIndex(focused);
    }
    auto* picture = new QLabel(&panel);
    picture->setObjectName(QStringLiteral("picture"));
    panel.AddWidget(picture);
    auto* angle = panel.AddChoice(QStringLiteral("projection"), tr("Projection:"),
                                  {tr("Third angle (ASME), top view above"), tr("First angle (ISO), top view below")});
    std::vector<QComboBox*> sides;
    for (std::size_t i = 0; i < kMostViews; ++i) {
        sides.push_back(panel.AddChoice(QStringLiteral("view%1").arg(i + 1), tr("View %1:").arg(i + 1),
                                        {tr("Not used"), tr("Front"), tr("Back"), tr("Top"), tr("Bottom"), tr("Left"), tr("Right")}));
    }
    auto* inner = panel.AddChoice(QStringLiteral("inner"), tr("Lines inside a view:"),
                                  {tr("Circles are holes"), tr("Every closed line is a hole"), tr("They are only edges")});
    auto* depth = panel.AddLength(QStringLiteral("depth"), tr("Depth, which no view shows:"), 10.0, 0.001, 1.0e6);
    auto* isPart = panel.AddCheck(QStringLiteral("borderIsPart"), tr("The outer rectangle is an edge of the part"), false);
    auto* unused = panel.AddNote(QStringLiteral("unusedViews"));

    document::SketchData sketch;
    std::vector<DrawnView> views;
    const auto isTaken = [this](const std::string& id) {
        const auto features = session_.ListFeatures(); // Also those that are suppressed and have no body now
        return std::any_of(features.begin(), features.end(), [&](const auto& f) { return f.id == id || f.outputBodyId == id; });
    };
    const auto wanted = [&]() {
        document::ViewsToPart all{views, static_cast<document::InnerLoops>(inner->currentIndex()), depth->value()};
        for (std::size_t i = 0; i < all.views.size(); ++i) {
            all.views[i].side = i < sides.size() ? static_cast<DrawnSide>(sides[i]->currentIndex()) : DrawnSide::None;
        }
        return all;
    };
    bool hasBorder = false;
    const auto showUnused = [&]() {
        QStringList names;
        for (std::size_t i = 0; i < views.size() && i < sides.size(); ++i) {
            if (sides[i]->currentIndex() == 0) {
                names << QString::number(i + 1);
            }
        }
        unused->setText(tr("Not used, so nothing in it will be in the part: view %1").arg(names.join(QStringLiteral(", "))));
        panel.SetShown(unused, !names.isEmpty());
    };
    const auto showDepth = [&]() {
        showUnused();
        const auto has = [&](DrawnSide a, DrawnSide b) -> int {
            for (std::size_t i = 0; i < views.size() && i < sides.size(); ++i) {
                const auto side = static_cast<DrawnSide>(sides[i]->currentIndex());
                if (side == a || side == b) {
                    return 1;
                }
            }
            return 0;
        };
        // Two views from different directions show all three sizes.
        panel.SetShown(depth, has(DrawnSide::Front, DrawnSide::Back) + has(DrawnSide::Top, DrawnSide::Bottom) +
                                      has(DrawnSide::Left, DrawnSide::Right) == 1);
    };
    const auto read = [&]() {
        const auto f = session_.GetFeature(choice->currentData().toString().toStdString());
        sketch = f && f->sketch ? *f->sketch : document::SketchData{};
        views = document::FindDrawnViews(sketch, angle->currentIndex() == 1);
        hasBorder = document::HasSheetBorder(sketch);
        panel.SetShown(isPart, hasBorder);
        picture->setPixmap(SmallPicture(sketch, views, panel.palette(), panel.devicePixelRatioF()));
        for (std::size_t i = 0; i < sides.size(); ++i) {
            const QSignalBlocker quiet(sides[i]);
            panel.SetShown(sides[i], i < views.size());
            sides[i]->setCurrentIndex(i < views.size() ? static_cast<int>(views[i].side) : 0);
        }
        showDepth();
    };
    read();
    connect(choice, &QComboBox::currentIndexChanged, &panel, read);
    connect(angle, &QComboBox::currentIndexChanged, &panel, read);
    for (auto* side : sides) {
        connect(side, &QComboBox::currentIndexChanged, &panel, showDepth);
    }
    std::vector<document::FeatureNode> made;
    panel.SetCheck([&]() {
        if (views.size() > kMostViews) {
            return tr("This sketch has %1 separate groups of lines. Delete what is not a view, such as a frame.").arg(views.size());
        }
        if (hasBorder && !isPart->isChecked()) {
            return tr("A rectangle goes around all other lines. It looks like the border of the sheet, and the part would become as large as the sheet. "
                      "Delete the border, the title block and the dimensions from the sketch, or insert the file again without their layers.");
        }
        auto parts = document::PartFromViews(sketch, wanted(), isTaken);
        made = parts ? std::move(parts.value) : std::vector<document::FeatureNode>();
        return QString::fromStdString(parts.error);
    });
    if (!panel.Run()) {
        return;
    }
    Report(session_.AddFeatures(made), tr("Made a part from %n view(s). Change it with its sketches in the browser.", nullptr,
                                          static_cast<int>(made.size() / 2)));
}

} // namespace spark3d::ui::desktop
