// The panel of Control Points: a net over a face whose points the user moves.
#include "feature_form.hpp"
#include "spark3d/kernel/surface_points.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QComboBox>
#include <QGuiApplication>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using kernel::Vec3;

namespace {

constexpr double kNearPoint = 10.0; // Pixels

Vec3 Along(const Vec3& from, const Vec3& way, double by) {
    return {from.x + by * way.x, from.y + by * way.y, from.z + by * way.z};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

} // namespace

/// The net while the panel is open. Points count row by row, as in kernel::ControlPoints.
class FeatureForm::PointNetEditing final : public QObject {
public:
    explicit PointNetEditing(FeatureForm& form);
    ~PointNetEditing() override;

private:
    [[nodiscard]] QString Tr(const char* text) const { return DesktopWorkspace::tr(text); }
    [[nodiscard]] viewport::ViewportWidget* View() const { return form_.workspace_.viewport_; }
    [[nodiscard]] kernel::PointNet Net() const;
    [[nodiscard]] bool ByAxes() const { return way_->currentIndex() == 1; }
    [[nodiscard]] Vec3 PlaceOf(int index) const { return Along(net_.points[Index(index)].at, offsets_[Index(index)], 1.0); }
    [[nodiscard]] static std::size_t Index(int index) { return static_cast<std::size_t>(index); }
    [[nodiscard]] bool HasMoves() const;
    /// The last one that was chosen. Its numbers are in the boxes.
    [[nodiscard]] std::optional<int> Leader() const { return chosen_.empty() ? std::nullopt : std::optional(chosen_.back()); }

    /// Reads the net again when the face or the size of the net is another one.
    void Follow();
    void Refresh();
    void FillList();
    void FillBoxes();
    void ShowGuides();
    void Click(double x, double y);
    void ChooseWhole(bool rows);
    void Move(const Vec3& change, double outwards);
    void PutBack();

    FeatureForm& form_;
    PickField* face_ = nullptr;
    ValueBox* across_ = nullptr;
    ValueBox* along_ = nullptr;
    QComboBox* borders_ = nullptr;
    QListWidget* list_ = nullptr;
    QPushButton* rows_ = nullptr;
    QPushButton* columns_ = nullptr;
    QComboBox* way_ = nullptr;
    ValueBox* out_ = nullptr;
    std::array<ValueBox*, 3> by_{};
    QPushButton* back_ = nullptr;

    std::string shownFace_;
    kernel::PointNet shownNet_;
    kernel::ControlPoints net_;
    std::vector<Vec3> offsets_;
    std::vector<int> chosen_; // In the order in which the user chose them
    QString problem_;
    bool filling_ = false; // The inputs follow the net, and not the other way round
};

FeatureForm::PointNetEditing::PointNetEditing(FeatureForm& form) : form_(form) {
    auto& panel = form_.panel_;
    face_ = form_.TargetFace(Tr("Select the face to bend"));
    across_ = form_.Count(param::kPointsAcross, "pointsAcross", Tr("Points across:"), 6);
    along_ = form_.Count(param::kPointsAlong, "pointsAlong", Tr("Points along:"), 6);
    for (auto* box : {across_, along_}) {
        box->setRange(4, 24);
        box->setToolTip(Tr("More points change smaller areas. Put all points back before you change this"));
    }
    borders_ = form_.Choice(param::kBorders, "borders", Tr("Borders:"),
                            {Tr("Move too"), Tr("Stay in place"), Tr("Stay tangent (G1)"), Tr("Keep their curvature (G2)")},
                            static_cast<int>(kernel::BorderHold::InPlace));
    list_ = panel.AddList(QStringLiteral("points"), Tr("Points to move:"), false);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    rows_ = panel.AddButton(QStringLiteral("wholeRows"), Tr("Select Whole Rows"));
    columns_ = panel.AddButton(QStringLiteral("wholeColumns"), Tr("Select Whole Columns"));
    way_ = panel.AddChoice(QStringLiteral("way"), Tr("Move:"), {Tr("Out of the face"), Tr("Along X, Y and Z")});
    const auto length = [&](const char* name, const QString& label) {
        return panel.AddLength(QString::fromLatin1(name), label, 0.0, -kReach, kReach);
    };
    out_ = length("outward", Tr("Outward:"));
    by_ = {length("x", Tr("Along X:")), length("y", Tr("Along Y:")), length("z", Tr("Along Z:"))};
    back_ = panel.AddButton(QStringLiteral("putBack"), Tr("Put Points Back"));

    connect(list_, &QListWidget::itemSelectionChanged, this, [this]() {
        if (filling_) {
            return;
        }
        std::vector<int> now;
        for (const auto* item : list_->selectedItems()) {
            now.push_back(item->data(Qt::UserRole).toInt());
        }
        std::erase_if(chosen_, [&](int index) { return std::ranges::find(now, index) == now.end(); });
        for (const int index : now) {
            if (std::ranges::find(chosen_, index) == chosen_.end()) {
                chosen_.push_back(index);
            }
        }
        Refresh();
    });
    connect(rows_, &QPushButton::clicked, this, [this]() { ChooseWhole(true); });
    connect(columns_, &QPushButton::clicked, this, [this]() { ChooseWhole(false); });
    connect(back_, &QPushButton::clicked, this, &PointNetEditing::PutBack);
    connect(out_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (const auto leader = Leader(); leader && !filling_) {
            Move({}, value - Dot(offsets_[Index(*leader)], net_.points[Index(*leader)].normal));
        }
    });
    for (std::size_t axis = 0; axis < 3; ++axis) {
        connect(by_[axis], &QDoubleSpinBox::valueChanged, this, [this, axis](double value) {
            if (const auto leader = Leader(); leader && !filling_) {
                const Vec3& have = offsets_[Index(*leader)];
                Move({axis == 0 ? value - have.x : 0.0, axis == 1 ? value - have.y : 0.0, axis == 2 ? value - have.z : 0.0}, 0.0);
            }
        });
    }
    form_.ArrowsAlongAxes(by_, [this]() -> std::optional<Vec3> {
        const auto leader = Leader();
        return leader && ByAxes() ? std::optional(net_.points[Index(*leader)].at) : std::nullopt;
    });
    form_.AddArrow("outward", out_, [this]() -> std::optional<viewport::Handle> {
        const auto leader = Leader();
        if (!leader || ByAxes()) {
            return std::nullopt;
        }
        viewport::Handle handle;
        handle.direction = net_.points[Index(*leader)].normal;
        handle.value = out_->value();
        handle.origin = Along(PlaceOf(*leader), handle.direction, -handle.value);
        return handle;
    });

    form_.OnChange([this]() { Follow(); });
    form_.problemOfInputs_ = [this]() {
        return !problem_.isEmpty() ? problem_ : HasMoves() ? QString() : Tr("Click a point of the net, and drag its arrow");
    };
    form_.OnRead([this](FeatureNode& f) {
        f.pointMoves.clear();
        for (std::size_t i = 0; i < offsets_.size(); ++i) {
            if (const Vec3& by = offsets_[i]; by.x != 0.0 || by.y != 0.0 || by.z != 0.0) {
                f.pointMoves.push_back({net_.points[i].row, net_.points[i].column, by});
            }
        }
    });
    for (const auto& move : form_.start_.pointMoves) {
        const auto known = std::ranges::find_if(net_.points, [&](const auto& p) { return p.row == move.row && p.column == move.column; });
        if (known != net_.points.end()) {
            offsets_[Index(static_cast<int>(known - net_.points.begin()))] = move.offset;
        }
    }
    if (auto* view = View()) {
        connect(view, &viewport::ViewportWidget::PlaceClicked, this, &PointNetEditing::Click);
        connect(face_->button, &QToolButton::clicked, this, [this]() { View()->SetPlaceClicks(false); }); // To pick another face
    }
    Refresh();
}

FeatureForm::PointNetEditing::~PointNetEditing() {
    if (auto* view = View()) {
        view->SetPlaceClicks(false);
        view->SetGuides({});
    }
}

kernel::PointNet FeatureForm::PointNetEditing::Net() const {
    return {static_cast<int>(across_->value()), static_cast<int>(along_->value()), static_cast<kernel::BorderHold>(borders_->currentIndex())};
}

bool FeatureForm::PointNetEditing::HasMoves() const {
    return std::ranges::any_of(offsets_, [](const Vec3& by) { return Dot(by, by) > 0.0; });
}

void FeatureForm::PointNetEditing::Follow() {
    const std::string face = face_->items.empty() ? std::string() : face_->BodyId() + "|" + face_->FirstId();
    const auto wanted = Net();
    const bool isOther = face != shownFace_ || wanted.across != shownNet_.across || wanted.along != shownNet_.along;
    if (isOther || wanted.borders != shownNet_.borders) {
        shownFace_ = face;
        shownNet_ = wanted;
        net_ = {};
        problem_.clear();
        if (!face.empty()) {
            const auto shape = form_.workspace_.session_.GetBodyShape(face_->BodyId());
            const auto index = form_.workspace_.session_.ResolveFaceIndex(face_->BodyId(), face_->FirstId());
            const auto found = shape && index ? kernel::ControlPointsOf(shape.value, *index, wanted)
                                              : kernel::Result<kernel::ControlPoints>::Failure("The face is missing");
            net_ = found.value;
            problem_ = QString::fromStdString(found.error);
        }
        if (isOther) {
            chosen_.clear();
            offsets_.assign(net_.points.size(), Vec3{});
        }
        offsets_.resize(net_.points.size());
        std::erase_if(chosen_, [this](int i) { return Index(i) >= net_.points.size() || !net_.points[Index(i)].moves; });
        if (auto* view = View()) {
            view->SetPlaceClicks(!net_.points.empty());
            if (isOther && !net_.points.empty()) {
                QTimer::singleShot(0, this, [view]() { // Its color would hide how the face changes. The field keeps the face.
                    const QSignalBlocker quiet(view);
                    view->ClearSelection();
                });
            }
        }
    }
    if (!filling_) {
        Refresh();
    }
}

void FeatureForm::PointNetEditing::Refresh() {
    const bool before = std::exchange(filling_, true);
    FillList();
    FillBoxes();
    filling_ = before;
    auto& panel = form_.panel_;
    const bool has = !chosen_.empty();
    across_->setEnabled(!HasMoves());
    along_->setEnabled(!HasMoves());
    panel.SetShown(list_, !net_.points.empty());
    panel.SetShown(rows_, has);
    panel.SetShown(columns_, has);
    panel.SetShown(way_, has);
    panel.SetShown(out_, has && !ByAxes());
    for (auto* box : by_) {
        panel.SetShown(box, has && ByAxes());
    }
    panel.SetShown(back_, has);
    ShowGuides();
    form_.PlaceArrows();
}

void FeatureForm::PointNetEditing::FillList() {
    const QSignalBlocker quiet(list_);
    list_->clear();
    for (std::size_t i = 0; i < net_.points.size(); ++i) {
        const auto& point = net_.points[i];
        if (!point.moves) {
            continue;
        }
        const bool moved = Dot(offsets_[i], offsets_[i]) > 0.0;
        auto* item = new QListWidgetItem((moved ? Tr("Row %1, column %2, moved") : Tr("Row %1, column %2")).arg(point.row + 1).arg(point.column + 1), list_);
        item->setData(Qt::UserRole, static_cast<int>(i));
        item->setSelected(std::ranges::find(chosen_, static_cast<int>(i)) != chosen_.end());
    }
    if (!list_->selectedItems().isEmpty()) {
        list_->scrollToItem(list_->selectedItems().constLast());
    }
}

void FeatureForm::PointNetEditing::FillBoxes() {
    const auto leader = Leader();
    const Vec3 by = leader ? offsets_[Index(*leader)] : Vec3{};
    const std::array<double, 4> values{by.x, by.y, by.z, leader ? Dot(by, net_.points[Index(*leader)].normal) : 0.0};
    const std::array<ValueBox*, 4> boxes{by_[0], by_[1], by_[2], out_};
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        if (std::abs(boxes[i]->value() - values[i]) > 5.0e-4) { // Not the box that is being typed into
            boxes[i]->setValue(values[i]);
        }
    }
}

void FeatureForm::PointNetEditing::ShowGuides() {
    auto* view = View();
    if (!view) {
        return;
    }
    viewport::Guides guides;
    const int across = shownNet_.across;
    const int along = net_.points.empty() ? 0 : shownNet_.along;
    for (int row = 0; row < along; ++row) {
        std::vector<Vec3> line;
        for (int column = 0; column < across + (net_.closedAcross ? 1 : 0); ++column) {
            line.push_back(PlaceOf(row * across + column % across));
        }
        guides.helperLines.push_back(std::move(line));
    }
    for (int column = 0; column < across && along > 0; ++column) {
        std::vector<Vec3> line;
        for (int row = 0; row < along + (net_.closedAlong ? 1 : 0); ++row) {
            line.push_back(PlaceOf(row % along * across + column));
        }
        guides.helperLines.push_back(std::move(line));
    }
    for (int i = 0; i < static_cast<int>(net_.points.size()); ++i) {
        if (net_.points[Index(i)].moves) {
            (std::ranges::find(chosen_, i) != chosen_.end() ? guides.chosenPoints : guides.points).push_back(PlaceOf(i));
        }
    }
    view->SetGuides(guides);
}

void FeatureForm::PointNetEditing::Click(double x, double y) {
    const auto* view = View();
    const auto camera = view->CaptureCameraState();
    std::optional<int> hit;
    const double reach = kNearPoint * form_.workspace_.PointerReach();
    double least = reach;
    double nearest = 0.0; // Of points that lie behind each other, the front one
    for (int i = 0; i < static_cast<int>(net_.points.size()); ++i) {
        const Vec3 place = PlaceOf(i);
        const auto at = net_.points[Index(i)].moves ? viewport::ProjectToScreen(camera, view->width(), view->height(), place) : std::nullopt;
        if (!at) {
            continue;
        }
        const double distance = std::hypot(at->x - x, at->y - y);
        const double depth = std::hypot(place.x - camera.position[0], place.y - camera.position[1], place.z - camera.position[2]);
        if (distance < least - 2.0 || (distance < least + 2.0 && distance < reach && hit && depth < nearest)) {
            least = distance;
            nearest = depth;
            hit = i;
        }
    }
    const bool adds = (QGuiApplication::keyboardModifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) != 0;
    if (!adds) {
        chosen_.clear();
    }
    if (hit && std::erase(chosen_, *hit) == 0) {
        chosen_.push_back(*hit);
    }
    Refresh();
}

void FeatureForm::PointNetEditing::ChooseWhole(bool rows) {
    const auto lineOf = [&](int index) { return rows ? net_.points[Index(index)].row : net_.points[Index(index)].column; };
    std::vector<int> lines;
    for (const int index : chosen_) {
        lines.push_back(lineOf(index));
    }
    for (int i = 0; i < static_cast<int>(net_.points.size()); ++i) {
        if (net_.points[Index(i)].moves && std::ranges::find(lines, lineOf(i)) != lines.end() && std::ranges::find(chosen_, i) == chosen_.end()) {
            chosen_.insert(chosen_.begin(), i); // The boxes keep the numbers of the last one.
        }
    }
    Refresh();
}

void FeatureForm::PointNetEditing::Move(const Vec3& change, double outwards) {
    for (const int index : chosen_) {
        Vec3& offset = offsets_[Index(index)];
        offset = Along(Along(offset, change, 1.0), net_.points[Index(index)].normal, outwards);
    }
    Refresh();
    form_.Changed();
}

void FeatureForm::PointNetEditing::PutBack() {
    for (const int index : chosen_) {
        offsets_[Index(index)] = {};
    }
    Refresh();
    form_.Changed();
}

void FeatureForm::ControlPoints() {
    pointNet_ = std::make_shared<PointNetEditing>(*this);
}

} // namespace spark3d::ui::desktop
