#include "motion_graph.hpp"

#include "circuit_graph.hpp"

#include <QHeaderView>
#include <QLocale>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

namespace {

std::size_t PeakOf(const std::vector<double>& values) {
    const auto found = std::max_element(values.begin(), values.end(), [](double a, double b) { return std::abs(a) < std::abs(b); });
    return static_cast<std::size_t>(found - values.begin());
}

} // namespace

MotionGraph::MotionGraph(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("motionGraph"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    auto* split = new QSplitter(Qt::Horizontal, this);
    list_ = new QTreeWidget(split);
    list_->setObjectName(QStringLiteral("motionCurves"));
    list_->setRootIsDecorated(false);
    list_->setHeaderLabels({tr("Value"), tr("Largest"), tr("At")});
    list_->setToolTip(tr("Check what to draw. A double-click shows the moment with the largest value."));
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list_->header()->setStretchLastSection(false);
    graph_ = new CircuitGraph(split);
    graph_->setObjectName(QStringLiteral("motionCurveGraph"));
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 3);
    layout->addWidget(split);
    connect(list_, &QTreeWidget::itemChanged, this, [this](const QTreeWidgetItem* item) {
        if (isFilling_ || !curves_) {
            return;
        }
        const auto& curve = curves_->at(static_cast<std::size_t>(item->data(0, Qt::UserRole).toInt()));
        if (item->checkState(0) == Qt::Checked) {
            for (const auto& other : *curves_) { // Newtons and millimeters don't share an axis.
                if (other.unit != curve.unit) {
                    chosen_.erase(other.name);
                }
            }
            chosen_.insert(curve.name);
        } else {
            chosen_.erase(curve.name);
        }
        Draw();
    });
    connect(list_, &QTreeWidget::itemDoubleClicked, this, [this](const QTreeWidgetItem* item) {
        if (curves_) {
            emit MomentPicked(seconds_[PeakOf(curves_->at(static_cast<std::size_t>(item->data(0, Qt::UserRole).toInt())).values)]);
        }
    });
}

void MotionGraph::Show(const motion::MotionResult* result, const std::vector<motion::Curve>* curves) {
    if (curves == curves_ && (!curves || seconds_.size() == result->moments.size())) {
        return;
    }
    curves_ = curves;
    seconds_.clear();
    isFilling_ = true;
    list_->clear();
    if (result && curves) {
        for (const auto& moment : result->moments) {
            seconds_.push_back(moment.seconds);
        }
        const auto isChosen = [this](const auto& curve) { return chosen_.contains(curve.name); };
        if (!curves->empty() && std::none_of(curves->begin(), curves->end(), isChosen)) {
            // Joint loads are what most people want to know.
            const auto force = std::find_if(curves->begin(), curves->end(), [](const auto& c) { return c.of == motion::Curve::Of::JointForce; });
            chosen_ = {(force == curves->end() ? curves->begin() : force)->name};
        }
        const QLocale locale;
        for (std::size_t i = 0; i < curves->size(); ++i) {
            const auto& curve = (*curves)[i];
            const auto peak = PeakOf(curve.values);
            auto* item = new QTreeWidgetItem(list_, {QString::fromStdString(curve.name),
                                                     locale.toString(curve.values[peak], 'g', 4) + QLatin1Char(' ') + QString::fromStdString(curve.unit),
                                                     locale.toString(seconds_[peak], 'f', 2) + QStringLiteral(" s")});
            item->setData(0, Qt::UserRole, static_cast<int>(i));
            item->setCheckState(0, isChosen(curve) ? Qt::Checked : Qt::Unchecked);
        }
    }
    isFilling_ = false;
    Draw();
}

void MotionGraph::Draw() {
    std::vector<CircuitGraph::Line> lines;
    QString unit;
    isFilling_ = true;
    for (int i = 0; curves_ && i < list_->topLevelItemCount(); ++i) {
        auto* item = list_->topLevelItem(i);
        const auto& curve = curves_->at(static_cast<std::size_t>(item->data(0, Qt::UserRole).toInt()));
        const bool isShown = chosen_.contains(curve.name);
        item->setCheckState(0, isShown ? Qt::Checked : Qt::Unchecked);
        const QColor color = CircuitGraph::LineColor(static_cast<int>(lines.size()));
        item->setForeground(0, isShown ? QBrush(color) : QBrush());
        if (isShown) {
            unit = QString::fromStdString(curve.unit);
            lines.push_back({QString::fromStdString(curve.name), color, &curve.values});
        }
    }
    isFilling_ = false;
    graph_->SetAxes({tr("Time in s"), tr("s"), unit, unit, curves_ ? tr("Check a value to draw it.") : tr("Run a motion study to see its values."), true, 3});
    graph_->Show(&seconds_, std::move(lines));
}

void MotionGraph::SetMoment(double seconds) { graph_->SetMarker(seconds); }

} // namespace spark3d::ui::desktop
