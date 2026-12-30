#include "result_legend.hpp"

#include "theme.hpp"

#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>

#include <array>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kMargin = 14;

std::optional<double> NumberIn(const QLineEdit& field) {
    bool ok = false;
    const double value = QLocale().toDouble(field.text().trimmed(), &ok);
    return ok ? std::optional(value) : std::nullopt;
}

} // namespace

ResultLegend::ResultLegend(QWidget* host, std::function<void()> changed, std::function<void(int index)> shows)
    : QFrame(host),
      changed_(std::move(changed)) {
    setObjectName(QStringLiteral("resultLegend"));
    const auto& theme = CurrentTheme();
    setStyleSheet(QStringLiteral("QFrame#resultLegend { background: %1; border: 1px solid %2; border-radius: 4px; } QLabel { color: %3; }")
                      .arg(theme.surface.name(), theme.border.name(), theme.text.name()));
    setAutoFillBackground(true);
    auto* grid = new QGridLayout(this);
    grid->setContentsMargins(8, 6, 8, 6);
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(4);
    const auto choice = [this](const char* name, const QString& tip) {
        auto* box = new QComboBox(this);
        box->setObjectName(QString::fromLatin1(name));
        box->setToolTip(tip);
        box->setFocusPolicy(Qt::NoFocus);
        return box;
    };
    const auto end = [this](const char* name, const QString& tip) {
        auto* field = new QLineEdit(this);
        field->setObjectName(QString::fromLatin1(name));
        field->setToolTip(tip);
        field->setFixedWidth(70);
        connect(field, &QLineEdit::editingFinished, this, &ResultLegend::TakeEnds);
        return field;
    };
    quantities_ = choice("legendQuantity", tr("What the colors show"));
    connect(quantities_, &QComboBox::activated, this, [shows = std::move(shows)](int index) { shows(index); });
    colors_ = choice("legendColors", tr("The colors from the lowest to the highest value"));
    colors_->addItems({tr("Rainbow"), tr("Blue to red"), tr("Viridis")});
    connect(colors_, &QComboBox::activated, this, [this]() { changed_(); });
    low_ = end("legendLow", tr("The value at the low end of the colors. Lower ones get the same color."));
    high_ = end("legendHigh", tr("The value at the high end of the colors. Type the yield strength to see at once where the part bends for good."));
    automatic_ = new QToolButton(this);
    automatic_->setObjectName(QStringLiteral("legendAuto"));
    automatic_->setText(tr("Auto"));
    automatic_->setToolTip(tr("Fits the colors to the lowest and the highest value again"));
    connect(automatic_, &QToolButton::clicked, this, [this]() {
        ends_.erase(quantity_);
        changed_();
    });
    cut_ = choice("legendCut", tr("Takes one side of the body away, to look inside"));
    cut_->addItems({tr("No cut"), tr("Cut across X"), tr("Cut across Y"), tr("Cut across Z")});
    place_ = new QSlider(Qt::Horizontal, this);
    place_->setObjectName(QStringLiteral("legendCutPlace"));
    place_->setToolTip(tr("Moves the cut"));
    place_->setRange(1, 99);
    place_->setValue(50);
    place_->setFocusPolicy(Qt::NoFocus);
    connect(cut_, &QComboBox::activated, this, [this](int index) {
        place_->setEnabled(index > 0);
        changed_();
    });
    connect(place_, &QSlider::valueChanged, this, [this]() { changed_(); });
    place_->setEnabled(false);

    grid->addWidget(quantities_, 0, 0, 1, 4);
    grid->addWidget(colors_, 1, 0, 1, 4);
    grid->addWidget(low_, 2, 0);
    grid->addWidget(new QLabel(tr("to"), this), 2, 1);
    grid->addWidget(high_, 2, 2);
    grid->addWidget(automatic_, 2, 3);
    grid->addWidget(cut_, 3, 0, 1, 2);
    grid->addWidget(place_, 3, 2, 1, 2);
    host->installEventFilter(this);
    hide();
}

void ResultLegend::SetQuantities(const QComboBox& like) {
    const QSignalBlocker quiet(quantities_);
    quantities_->clear();
    for (int i = 0; i < like.count(); ++i) {
        quantities_->addItem(like.itemText(i));
    }
    quantities_->setCurrentIndex(like.currentIndex());
}

void ResultLegend::TakeEnds() {
    const auto low = NumberIn(*low_);
    const auto high = NumberIn(*high_);
    // Leaving a field without a change must not turn the shown ends into wishes.
    const bool lowTyped = low_->isModified();
    const bool highTyped = high_->isModified();
    if (!lowTyped && !highTyped) {
        return;
    }
    auto next = ends_[quantity_];
    if (lowTyped) {
        next.low = low;
    }
    if (highTyped) {
        next.high = high;
    }
    ends_[quantity_] = next;
    changed_();
}

void ResultLegend::Apply(viewport::ResultSurface& surface, simulation::Quantity quantity) {
    quantity_ = quantity;
    surface.colors = static_cast<viewport::ResultSurface::Colors>(colors_->currentIndex());
    if (const auto own = ends_.find(quantity); own != ends_.end()) {
        const double low = own->second.low.value_or(surface.low);
        const double high = own->second.high.value_or(surface.high);
        if (low < high) { // Otherwise the colors would have no order.
            surface.low = low;
            surface.high = high;
        } else {
            ends_.erase(own);
        }
    }
    const auto show = [](QLineEdit& field, double value) {
        field.setText(QLocale().toString(value, 'g', 4)); // Also takes back an end that could not be used
        field.setModified(false);
    };
    show(*low_, surface.low);
    show(*high_, surface.high);
    automatic_->setEnabled(ends_.contains(quantity));
    Place();
}

std::optional<simulation::CutPlane> ResultLegend::Cut(const kernel::BoundingBox& box) const {
    const int axis = cut_->isVisibleTo(this) ? cut_->currentIndex() - 1 : -1;
    if (axis < 0) {
        return std::nullopt;
    }
    const std::array low{box.min.x, box.min.y, box.min.z};
    const std::array high{box.max.x, box.max.y, box.max.z};
    const auto a = static_cast<std::size_t>(axis);
    simulation::CutPlane plane;
    plane.normal = {axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0};
    plane.offset = low[a] + 0.01 * place_->value() * (high[a] - low[a]);
    return plane;
}

void ResultLegend::SetCanCut(bool on) {
    cut_->setVisible(on);
    place_->setVisible(on);
}

void ResultLegend::Forget() {
    ends_.clear();
}

void ResultLegend::Place() {
    adjustSize();
    move(kMargin, parentWidget()->height() - height() - kMargin);
    raise();
}

bool ResultLegend::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize && !isHidden()) {
        Place();
    }
    return QFrame::eventFilter(watched, event);
}

} // namespace spark3d::ui::desktop
