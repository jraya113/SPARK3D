// The panels of the commands that change meshes.
#include "feature_form.hpp"
#include "file_dialogs.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QImage>
#include <QImageReader>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::MeshOperation;
using kernel::Vec3;

namespace {

/// The brightness of a picture. A texture shows no more than some hundred points across.
std::shared_ptr<const meshedit::HeightMap> ReadHeights(const QString& file) {
    constexpr int kMost = 400;
    QImageReader reader(file);
    reader.setAutoTransform(true); // Photos may be stored on their side.
    QImage picture = reader.read();
    if (picture.isNull()) {
        return nullptr;
    }
    if (picture.hasAlphaChannel()) { // What shows through is low.
        QImage ground(picture.size(), QImage::Format_RGB32);
        ground.fill(Qt::black);
        QPainter(&ground).drawImage(0, 0, picture);
        picture = ground;
    }
    if (std::max(picture.width(), picture.height()) > kMost) {
        picture = picture.scaled(kMost, kMost, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    picture = picture.convertToFormat(QImage::Format_Grayscale8);
    auto heights = std::make_shared<meshedit::HeightMap>();
    heights->width = picture.width();
    heights->height = picture.height();
    for (int row = 0; row < picture.height(); ++row) {
        heights->levels.append(reinterpret_cast<const char*>(picture.constScanLine(row)), static_cast<std::size_t>(picture.width()));
    }
    return heights;
}

} // namespace

/// The places on a mesh that the user clicks, while the panel is open.
class FeatureForm::MeshPlaces final : public QObject {
public:
    /// At most `most` places; one more click starts anew. 0 has no limit.
    MeshPlaces(FeatureForm& form, PickField* body, std::size_t most, std::function<double()> radius)
        : form_(form), body_(body), most_(most), radius_(std::move(radius)), places_(form.start_.places) {
        note_ = form_.panel_.AddNote(QStringLiteral("places"));
        undo_ = form_.panel_.AddButton(QStringLiteral("removeLast"), DesktopWorkspace::tr("Remove Last Place"));
        connect(undo_, &QPushButton::clicked, this, [this]() {
            if (!places_.empty()) {
                places_.pop_back();
                Refresh();
                form_.Changed();
            }
        });
        form_.OnRead([this](FeatureNode& f) { f.places = places_; });
        form_.OnChange([this]() { Refresh(); });
        if (auto* view = View()) {
            connect(view, &viewport::ViewportWidget::PlaceClicked, this, &MeshPlaces::Click);
            connect(body_->button, &QToolButton::clicked, this, [this]() { View()->SetPlaceClicks(false); });
        }
    }
    ~MeshPlaces() override {
        if (auto* view = View()) {
            view->SetPlaceClicks(false);
            view->SetGuides({});
        }
    }

    [[nodiscard]] std::size_t Count() const { return places_.size(); }

private:
    [[nodiscard]] viewport::ViewportWidget* View() const { return form_.OnDesktop() ? form_.workspace_.viewport_ : nullptr; }

    void Click(double x, double y) {
        const auto at = View()->SurfacePoint(x, y);
        if (!at) {
            return;
        }
        if (most_ > 0 && places_.size() >= most_) {
            places_.clear();
        }
        places_.push_back(*at);
        Refresh();
        form_.Changed();
    }

    void Refresh() {
        const std::string body = body_->BodyId();
        if (body != shownBody_) {
            if (!shownBody_.empty()) {
                places_.clear(); // They lie on the other body.
            }
            shownBody_ = body;
            if (auto* view = View(); view && !body.empty()) {
                view->SetPlaceClicks(true);
                QTimer::singleShot(0, this, [view]() { // The color of a selected mesh would hide what changes.
                    const QSignalBlocker quiet(view);
                    view->ClearSelection();
                });
            }
        }
        note_->setText(DesktopWorkspace::tr("Places clicked: %1").arg(places_.size()));
        undo_->setEnabled(!places_.empty());
        auto* view = View();
        if (!view) {
            return;
        }
        viewport::Guides guides;
        guides.chosenPoints = places_;
        const double radius = radius_ ? radius_() : 0.0;
        for (const auto& p : places_) {
            if (!(radius > 0.0)) {
                break;
            }
            // Three circles show the ball that takes out the triangles.
            for (int plane = 0; plane < 3; ++plane) {
                std::vector<Vec3> circle;
                for (int i = 0; i <= 48; ++i) {
                    const double angle = 2.0 * std::numbers::pi * i / 48.0;
                    const double a = radius * std::cos(angle), b = radius * std::sin(angle);
                    circle.push_back(plane == 0   ? Vec3{p.x + a, p.y + b, p.z}
                                     : plane == 1 ? Vec3{p.x + a, p.y, p.z + b}
                                                  : Vec3{p.x, p.y + a, p.z + b});
                }
                guides.helperLines.push_back(std::move(circle));
            }
        }
        view->SetGuides(guides);
    }

    FeatureForm& form_;
    PickField* body_;
    std::size_t most_;
    std::function<double()> radius_;
    std::vector<Vec3> places_;
    std::string shownBody_;
    QLabel* note_ = nullptr;
    QPushButton* undo_ = nullptr;
};

void FeatureForm::ChangeMesh() {
    const auto kind = static_cast<MeshOperation>(Whole(param::kKind, 0));
    const bool isSolid = kind == MeshOperation::FromSolid;
    if (IsNew() && offered_.kind == Kind::None) {
        // The only body that fits needs no click.
        std::vector<std::string> fitting;
        for (const auto& body : workspace_.session_.ListBodies()) {
            const auto shape = workspace_.session_.GetBodyShape(body.id);
            if (shape && kernel::IsMesh(shape.value) != isSolid) {
                fitting.push_back(body.id);
            }
        }
        if (fitting.size() == 1) {
            start_.targetBodyId = fitting.front();
        }
    }
    auto* body = TargetBody(isSolid ? Tr("Select the solid to convert") : Tr("Select the mesh to change"));
    const auto meshOf = [this, body]() {
        const auto shape = workspace_.session_.GetBodyShape(body->BodyId());
        return shape && kernel::IsMesh(shape.value) ? kernel::TrianglesOf(shape.value) : kernel::Triangles{};
    };
    switch (kind) {
    case MeshOperation::Combine: MeshCombine(body->BodyId()); break;
    case MeshOperation::Cut: {
        PlaneInputs(Tr("Cut at:"), 2);
        Length(param::kOffset, "offset", Tr("Offset:"), 0.0);
        Check(param::kFlipped, "flipped", Tr("Keep the other side"));
        Check(param::kClosed, "closed", Tr("Close the cut"), true)->setToolTip(Tr("Needs a mesh without openings"));
        break;
    }
    case MeshOperation::Shell:
        Positive(param::kThickness, "thickness", Tr("Wall thickness:"), 2.0);
        Check(param::kOutside, "outside", Tr("Wall on the outside"));
        Length(param::kDetail, "detail", Tr("Triangle size, 0 for automatic:"), 0.0, 0.0);
        break;
    case MeshOperation::Smooth:
        Count(param::kPasses, "passes", Tr("Strength:"), 10)->setRange(1, 200);
        Check(param::kKeepEdges, "keepEdges", Tr("Keep sharp edges"), true);
        break;
    case MeshOperation::Remesh: {
        // A length that gives about as many triangles as there are now.
        const auto mesh = meshOf();
        double sum = 0.0;
        for (const auto& c : mesh.corners) {
            const auto &a = mesh.points[c[0]], &b = mesh.points[c[1]];
            sum += std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
        }
        const double usual = mesh.corners.empty() ? 2.0 : sum / static_cast<double>(mesh.corners.size());
        Positive(param::kLength, "length", Tr("Triangle size:"), std::max(0.01, std::round(usual * 100.0) / 100.0));
        Check(param::kKeepEdges, "keepEdges", Tr("Keep sharp edges"), true);
        break;
    }
    case MeshOperation::Reduce: {
        const auto count = static_cast<int>(std::min<std::size_t>(meshOf().corners.size(), meshedit::kMaxTriangles));
        Count(param::kCount, "count", Tr("Triangles:"), std::max(4, count / 2))->setRange(4, static_cast<double>(meshedit::kMaxTriangles));
        break;
    }
    case MeshOperation::Repair:
    case MeshOperation::Rebuild: {
        auto* way = panel_.AddChoice(QStringLiteral("way"), Tr("Method:"), {Tr("Close openings"), Tr("Rebuild the surface")});
        way->setCurrentIndex(kind == MeshOperation::Rebuild ? 1 : 0);
        way->setToolTip(Tr("Rebuilding works on any mesh, but makes sharp edges a little rounder"));
        auto* detail = Length(param::kDetail, "detail", Tr("Triangle size, 0 for automatic:"), 0.0, 0.0);
        auto* note = panel_.AddNote(QStringLiteral("check"));
        OnRead([way](FeatureNode& f) {
            f.parameters[param::kKind] = static_cast<double>(way->currentIndex() == 1 ? MeshOperation::Rebuild : MeshOperation::Repair);
        });
        OnChange([=, this, shown = std::string()]() mutable {
            panel_.SetShown(detail, way->currentIndex() == 1);
            if (body->BodyId() == shown) {
                return;
            }
            shown = body->BodyId();
            const auto check = meshedit::CheckMesh(kernel::JoinCorners(meshOf()));
            note->setText(check.Closed() ? Tr("This mesh is closed and in order.")
                                         : Tr("Openings: %1. Edges with too many triangles: %2. Edges with turned triangles: %3.")
                                               .arg(check.openings)
                                               .arg(check.badEdges)
                                               .arg(check.turnedEdges));
        });
        break;
    }
    case MeshOperation::EraseAndFill: {
        auto* radius = Length(param::kRadius, "radius", Tr("Radius to erase:"), 5.0, 0.0);
        radius->setToolTip(Tr("0 erases nothing and fills the opening that you click"));
        meshPlaces_ = std::make_shared<MeshPlaces>(*this, body, 0, [radius]() { return radius->value(); });
        problemOfInputs_ = [this]() { return meshPlaces_->Count() > 0 ? QString() : Tr("Click the places on the mesh to erase and fill"); };
        break;
    }
    case MeshOperation::Bridge:
        meshPlaces_ = std::make_shared<MeshPlaces>(*this, body, 2, nullptr);
        problemOfInputs_ = [this]() { return meshPlaces_->Count() == 2 ? QString() : Tr("Click the mesh near each of the two openings"); };
        break;
    case MeshOperation::Texture: MeshTexture(body); break;
    case MeshOperation::FromSolid:
        Length(param::kDetail, "detail", Tr("Largest error, 0 for automatic:"), 0.0, 0.0);
        break;
    }
}

void FeatureForm::MeshTexture(PickField* body) {
    using Pattern = meshedit::TexturePattern;
    auto* pattern = Choice(param::kPattern, "pattern", Tr("Pattern:"),
                           {Tr("Picture"), Tr("Bumps"), Tr("Hexagons"), Tr("Knurl"), Tr("Ribs"), Tr("Waves")},
                           static_cast<int>(Pattern::Bumps));
    auto* choose = panel_.AddButton(QStringLiteral("choosePicture"), Tr("Choose Picture..."));
    auto* invert = panel_.AddButton(QStringLiteral("invertPicture"), Tr("Swap High and Low"));
    auto* width = Positive(param::kWidth, "width", Tr("Width:"), 20.0);
    auto* height = Positive(param::kHeight, "height", Tr("Height:"), 20.0);
    Angle(param::kAngleDeg, "angle", Tr("Turn:"), 0.0);
    Length(param::kDepth, "depth", Tr("Depth:"), 0.5)->setToolTip(Tr("A negative depth sinks the texture"));
    auto* spacing = Positive(param::kSpacing, "spacing", Tr("Spacing:"), 3.0);
    const auto share = [this](const char* parameter, const char* name, const QString& label) {
        auto* box = Number(parameter, name, label, Unit::Ratio, 0.8, 0.0, 1.0);
        box->setToolTip(Tr("How much of the spacing a bump takes, from 0 to 1"));
        return box;
    };
    auto* first = share(param::kShare, "share", Tr("Size at the left:"));
    auto* last = share(param::kShare2, "share2", Tr("Size at the right:"));
    Length(param::kDetail, "detail", Tr("Triangle size, 0 for automatic:"), 0.0, 0.0);
    heights_ = start_.heights;
    connect(choose, &QPushButton::clicked, this, [this]() {
        QStringList endings;
        for (const auto& format : QImageReader::supportedImageFormats()) {
            endings << QStringLiteral("*.") + QString::fromLatin1(format);
        }
        const QString file = files::OpenFileName(&panel_, Tr("Choose Picture"), QString(), Tr("Pictures (%1)").arg(endings.join(QLatin1Char(' '))));
        if (file.isEmpty()) {
            return;
        }
        auto heights = ReadHeights(file);
        if (!heights) {
            workspace_.Refuse(Tr("This picture cannot be read."));
            return;
        }
        heights_ = std::move(heights);
        Changed();
    });
    connect(invert, &QPushButton::clicked, this, [this]() {
        if (heights_) {
            auto turned = *heights_;
            for (auto& level : turned.levels) {
                level = static_cast<char>(255 - static_cast<unsigned char>(level));
            }
            heights_ = std::make_shared<const meshedit::HeightMap>(std::move(turned));
            Changed();
        }
    });
    OnRead([this, pattern](FeatureNode& f) {
        f.heights = pattern->currentIndex() == static_cast<int>(Pattern::Picture) ? heights_ : nullptr;
    });
    OnChange([=, this]() {
        const auto kind = static_cast<Pattern>(pattern->currentIndex());
        const bool picture = kind == Pattern::Picture;
        const bool grows = kind == Pattern::Bumps || kind == Pattern::Hexagons || kind == Pattern::Ribs;
        panel_.SetShown(choose, picture);
        panel_.SetShown(invert, picture && heights_);
        panel_.SetShown(height, !picture); // It follows from the picture.
        panel_.SetShown(spacing, !picture);
        panel_.SetShown(first, grows);
        panel_.SetShown(last, grows);
    });
    static_cast<void>(width);
    meshPlaces_ = std::make_shared<MeshPlaces>(*this, body, 1, nullptr);
    problemOfInputs_ = [this, pattern]() {
        if (pattern->currentIndex() == static_cast<int>(Pattern::Picture) && !heights_) {
            return Tr("Choose a picture");
        }
        return meshPlaces_->Count() == 1 ? QString() : Tr("Click the mesh where the middle of the texture goes");
    };
}

void FeatureForm::MeshCombine(const std::string& first) {
    auto* tools = panel_.AddPickField(QStringLiteral("toolBodies"), Tr("Other bodies:"),
                                      {nullptr, Tr("Select one or more bodies"), {Kind::Body}, true, true, false, true, {}});
    Fill(tools, Kind::Body, {}, start_.toolBodyIds);
    const auto bodies = workspace_.session_.ListBodies();
    if (IsNew() && bodies.size() == 2 && !first.empty()) {
        Fill(tools, Kind::Body, {}, {bodies.front().id == first ? bodies.back().id : bodies.front().id});
    }
    auto* operation = panel_.AddChoice(QStringLiteral("operation"), Tr("Operation:"),
                                       {Tr("Join"), Tr("Cut the others away"), Tr("Keep the overlap")});
    operation->setCurrentIndex(start_.booleanOp == kernel::BooleanOp::Fuse ? 0 : start_.booleanOp == kernel::BooleanOp::Cut ? 1 : 2);
    AsIcons(operation, {"union", "subtract", "intersect"});
    OnRead([tools, operation](FeatureNode& f) {
        f.toolBodyIds = tools->Ids(Kind::Body);
        f.booleanOp = operation->currentIndex() == 0   ? kernel::BooleanOp::Fuse
                      : operation->currentIndex() == 1 ? kernel::BooleanOp::Cut
                                                       : kernel::BooleanOp::Common;
    });
    Check(param::kKeepTools, "keepTools", Tr("Keep the other bodies"));
}

} // namespace spark3d::ui::desktop
