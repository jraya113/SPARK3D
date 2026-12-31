// The part of the Loft panel that says which points of the sections belong together.
#include "feature_form.hpp"
#include "feature_form_loft.hpp"
#include "spark3d/document/space_sketch.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QComboBox>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::Vec3;

namespace {

constexpr double kReachOfClick = 14.0; // Pixels
constexpr double kPullOfCorner = 6.0;  // Pixels that a corner may be farther away than the line
constexpr double kPullOfMiddle = 3.0;

double Distance(const Vec3& a, const Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}
bool IsMiddle(double place) {
    return std::abs(place - std::floor(place) - 0.5) < 1.0e-9;
}

} // namespace

FeatureForm::LoftPoints::LoftPoints(FeatureForm& form, QListWidget* sections, std::function<bool()> allowed, std::function<bool()> forSurface)
    : form_(form), sections_(sections), allowed_(std::move(allowed)), forSurface_(std::move(forSurface)) {
    auto& panel = form_.panel_;
    list_ = panel.AddList(QStringLiteral("matchSets"), Tr("Points that belong together:"), false);
    add_ = panel.AddButton(QStringLiteral("addSet"), Tr("Match Points"));
    add_->setToolTip(Tr("Sets which point of each section the loft joins, for example to take a twist out"));
    remove_ = panel.AddButton(QStringLiteral("removeSet"), Tr("Remove Points"));
    section_ = panel.AddChoice(QStringLiteral("matchSection"), Tr("Point on:"), {});
    place_ = panel.AddNumber(QStringLiteral("matchPlace"), Tr("Place:"), QString(), 0.0, 0.0, 10000.0);
    place_->setToolTip(Tr("Counts the sides of the section: 2 is the corner after the second side, and 2.5 the middle of the third"));

    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && !filling_) {
            chosen_ = static_cast<std::size_t>(row);
            Refresh();
        }
    });
    connect(section_, &QComboBox::currentIndexChanged, this, [this]() {
        if (!filling_) {
            Refresh();
        }
    });
    connect(place_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (!filling_ && chosen_ < sets_.size() && section_->currentIndex() >= 0) {
            sets_[chosen_][section_->currentData().toString().toStdString()] = value;
            Refresh();
            form_.Changed();
        }
    });
    connect(add_, &QPushButton::clicked, this, &LoftPoints::Add);
    connect(remove_, &QPushButton::clicked, this, [this]() {
        if (chosen_ < sets_.size()) {
            sets_.erase(sets_.begin() + static_cast<std::ptrdiff_t>(chosen_));
            chosen_ = sets_.empty() ? 0 : std::min(chosen_, sets_.size() - 1);
            Refresh();
            form_.Changed();
        }
    });
    if (auto* view = View()) {
        connect(view, &viewport::ViewportWidget::PlaceClicked, this, &LoftPoints::Click);
    }

    Follow();
    for (const auto& places : form_.start_.matchedPlaces) {
        std::map<std::string, double> set;
        for (std::size_t i = 0; i < std::min(places.size(), outlines_.size()); ++i) {
            set[outlines_[i].id] = places[i];
        }
        sets_.push_back(std::move(set));
    }
    form_.OnChange([this]() {
        Follow();
        Refresh();
    });
    form_.OnRead([this](document::FeatureNode& f) {
        f.matchedPlaces.clear();
        if (!allowed_()) {
            return;
        }
        for (const auto& set : sets_) {
            auto& places = f.matchedPlaces.emplace_back();
            for (const auto& outline : outlines_) {
                places.push_back(PlaceIn(set, outline));
            }
        }
    });
    Refresh();
}

FeatureForm::LoftPoints::~LoftPoints() {
    if (auto* view = View()) {
        view->SetPlaceClicks(false);
        view->SetGuides({});
    }
}

QString FeatureForm::LoftPoints::Tr(const char* text) const {
    return DesktopWorkspace::tr(text);
}

viewport::ViewportWidget* FeatureForm::LoftPoints::View() const {
    return form_.workspace_.viewport_;
}

double FeatureForm::LoftPoints::PlaceIn(const std::map<std::string, double>& set, const Outline& outline) const {
    const auto place = set.find(outline.id);
    return place == set.end() ? 0.0 : place->second;
}

std::optional<Vec3> FeatureForm::LoftPoints::PointOf(const std::map<std::string, double>& set, const Outline& outline) const {
    if (outline.points.empty()) {
        return std::nullopt;
    }
    const auto at = kernel::PointOnOutline(outline.shape, PlaceIn(set, outline));
    return at ? std::optional(at.value) : std::nullopt;
}

/// Reads the sections again when others are checked, or in another order.
void FeatureForm::LoftPoints::Follow() {
    std::vector<std::string> ids;
    std::vector<QString> names;
    for (int i = 0; i < sections_->count(); ++i) {
        if (sections_->item(i)->checkState() == Qt::Checked) {
            ids.push_back(sections_->item(i)->data(Qt::UserRole).toString().toStdString());
            names.push_back(sections_->item(i)->text());
        }
    }
    const bool forSurface = forSurface_();
    if (ids == shownIds_ && forSurface == shownForSurface_) {
        return;
    }
    shownIds_ = ids;
    shownForSurface_ = forSurface;
    outlines_.clear();
    for (std::size_t i = 0; i < ids.size(); ++i) {
        Outline outline;
        outline.id = ids[i];
        outline.name = names[i];
        if (const auto f = form_.workspace_.session_.GetFeature(ids[i])) {
            if (const auto shape = document::LoftSectionOf(*f, forSurface)) {
                outline.shape = shape.value;
                if (auto points = kernel::PointsOfOutline(shape.value)) {
                    outline.points = std::move(points.value);
                    outline.isPoint = outline.points.size() == 1;
                }
            }
        }
        outlines_.push_back(std::move(outline));
    }
    // The points of sections that are new here lie where those of the others are.
    for (std::size_t s = 0; s < sets_.size(); ++s) {
        for (const auto& outline : outlines_) {
            if (!sets_[s].contains(outline.id)) {
                sets_[s][outline.id] = Likely(sets_[s], outline);
            }
        }
    }
    const QSignalBlocker quiet(section_);
    const QVariant before = section_->currentData();
    section_->clear();
    for (const auto& outline : outlines_) {
        if (!outline.isPoint) {
            section_->addItem(outline.name, QString::fromStdString(outline.id));
        }
    }
    section_->setCurrentIndex(std::max(0, section_->findData(before)));
}

/// The place on an outline that lies in the same direction from its middle as the point of the set on
/// the section before it. Corners and middles come first.
double FeatureForm::LoftPoints::Likely(const std::map<std::string, double>& set, const Outline& outline) const {
    const auto middleOf = [](const Outline& o) {
        Vec3 sum;
        for (const auto& p : o.points) {
            const double part = 1.0 / static_cast<double>(o.points.size());
            sum = {sum.x + part * p.at.x, sum.y + part * p.at.y, sum.z + part * p.at.z};
        }
        return sum;
    };
    const Outline* from = nullptr;
    for (const auto& other : outlines_) {
        if (&other == &outline && from) {
            break;
        }
        if (&other != &outline && !other.isPoint && !other.points.empty() && set.contains(other.id)) {
            from = &other;
        }
    }
    if (!from || outline.isPoint || outline.points.empty()) {
        return 0.0;
    }
    const auto at = PointOf(set, *from);
    if (!at) {
        return 0.0;
    }
    const Vec3 there = middleOf(*from);
    const Vec3 here = middleOf(outline);
    const Vec3 wanted{here.x + at->x - there.x, here.y + at->y - there.y, here.z + at->z - there.z};
    double size = 0.0;
    for (const auto& p : outline.points) {
        size = std::max(size, Distance(p.at, here));
    }
    double best = 0.0;
    double least = std::numeric_limits<double>::max();
    for (const auto& p : outline.points) {
        const double pull = p.corner ? 0.15 : IsMiddle(p.place) ? 0.05 : 0.0;
        if (const double away = Distance(p.at, wanted) - pull * size; away < least) {
            least = away;
            best = p.place;
        }
    }
    return best;
}

void FeatureForm::LoftPoints::Add() {
    const auto first = std::ranges::find_if(outlines_, [](const auto& o) { return !o.isPoint && !o.points.empty(); });
    if (first == outlines_.end()) {
        return;
    }
    // A corner of the first section that has no point yet, or else the middle of a side
    const auto isFree = [&](const kernel::OutlinePoint& p) {
        return std::ranges::none_of(sets_, [&](const auto& set) {
            const auto taken = PointOf(set, *first);
            return taken && Distance(*taken, p.at) < 1.0e-3;
        });
    };
    auto place = std::ranges::find_if(first->points, [&](const auto& p) { return p.corner && isFree(p); });
    if (place == first->points.end()) {
        place = std::ranges::find_if(first->points, [&](const auto& p) { return IsMiddle(p.place) && isFree(p); });
    }
    if (place == first->points.end()) {
        place = std::ranges::find_if(first->points, isFree);
    }
    if (place == first->points.end()) {
        return;
    }
    std::map<std::string, double> set{{first->id, place->place}};
    for (const auto& outline : outlines_) {
        if (outline.id != first->id) {
            set[outline.id] = Likely(set, outline);
        }
    }
    sets_.push_back(std::move(set));
    chosen_ = sets_.size() - 1;
    Refresh();
    form_.Changed();
}

void FeatureForm::LoftPoints::Refresh() {
    const bool before = std::exchange(filling_, true);
    list_->clear();
    for (std::size_t i = 0; i < sets_.size(); ++i) {
        list_->addItem(Tr("Points %1").arg(i + 1));
    }
    const bool allowed = allowed_();
    const bool has = allowed && chosen_ < sets_.size();
    if (has) {
        list_->setCurrentRow(static_cast<int>(chosen_));
        const auto outline = std::ranges::find(outlines_, section_->currentData().toString().toStdString(), &Outline::id);
        const double place = outline == outlines_.end() ? 0.0 : PlaceIn(sets_[chosen_], *outline);
        if (std::abs(place_->value() - place) > 5.0e-4) { // Not the box that is being typed into
            place_->setValue(place);
        }
    }
    filling_ = before;
    auto& panel = form_.panel_;
    panel.SetShown(add_, allowed && outlines_.size() > 1);
    panel.SetShown(list_, has);
    panel.SetShown(remove_, has);
    panel.SetShown(section_, has);
    panel.SetShown(place_, has);

    auto* view = View();
    if (!view) {
        return;
    }
    view->SetPlaceClicks(has);
    viewport::Guides guides;
    for (std::size_t i = 0; has && i < sets_.size(); ++i) {
        std::vector<Vec3> line;
        for (const auto& outline : outlines_) {
            if (const auto at = PointOf(sets_[i], outline)) {
                line.push_back(*at);
                (i == chosen_ ? guides.chosenPoints : guides.points).push_back(*at);
            }
        }
        guides.helperLines.push_back(std::move(line));
    }
    view->SetGuides(guides);
}

/// Puts the chosen point of a section where the user clicks on its line.
void FeatureForm::LoftPoints::Click(double x, double y) {
    if (chosen_ >= sets_.size() || !allowed_()) {
        return;
    }
    const auto* view = View();
    const auto camera = view->CaptureCameraState();
    const Outline* hit = nullptr;
    double place = 0.0;
    double least = kReachOfClick * form_.workspace_.PointerReach();
    for (const auto& outline : outlines_) {
        for (const auto& point : outline.points) {
            const auto at = outline.isPoint ? std::nullopt : viewport::ProjectToScreen(camera, view->width(), view->height(), point.at);
            if (!at) {
                continue;
            }
            const double away = std::hypot(at->x - x, at->y - y) - (point.corner ? kPullOfCorner : IsMiddle(point.place) ? kPullOfMiddle : 0.0);
            if (away < least) {
                least = away;
                hit = &outline;
                place = point.place;
            }
        }
    }
    if (!hit) {
        return;
    }
    sets_[chosen_][hit->id] = place;
    {
        const QSignalBlocker quiet(section_);
        section_->setCurrentIndex(section_->findData(QString::fromStdString(hit->id)));
    }
    Refresh();
    form_.Changed();
}

} // namespace spark3d::ui::desktop
