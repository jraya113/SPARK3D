// The window with the results of two studies side by side.
#include "simulation.hpp"
#include "spark3d/simulation/compare.hpp"
#include "spark3d/viewport/compare_view.hpp"
#include "theme.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <optional>
#include <vector>

namespace spark3d::ui::desktop {

using simulation::Quantity;
using simulation::StudyKind;

namespace {

bool HasShapes(const simulation::StudyResult& result) {
    return result.study.kind == StudyKind::Vibration || result.study.kind == StudyKind::Buckling;
}

} // namespace

/// The window that shows two studies side by side
class StudyComparison {
public:
    StudyComparison(Simulation& workspace, std::vector<int>& ids) : workspace_(workspace), ids_(ids) {}

    void Run();

private:
    void BuildChoices();
    void BuildView();
    const Simulation::Solved& SolvedOf(std::size_t side);
    void Draw();
    void Choose();

    Simulation& workspace_;
    std::vector<int>& ids_;
    QDialog window_{&workspace_.workspace_};
    QVBoxLayout* column_ = nullptr;
    std::array<QComboBox*, 2> studies_{};
    QComboBox* quantity_ = nullptr;
    viewport::CompareView* view_ = nullptr;
    QTableWidget* table_ = nullptr;
};

void StudyComparison::Run() {
    window_.setObjectName(QStringLiteral("compareWindow"));
    window_.setWindowTitle(QObject::tr("Compare Studies"));
    window_.resize(std::min(1200, std::max(700, workspace_.workspace_.width() - 80)),
                   std::min(820, std::max(480, workspace_.workspace_.height() - 60)));
    column_ = new QVBoxLayout(&window_);

    BuildChoices();
    // The study that is shown, and the one after it
    const int shown = std::max(0, studies_[0]->findData(workspace_.editor_.Get().active));
    const int count = static_cast<int>(ids_.size());
    studies_[0]->setCurrentIndex(std::min(shown, count - 2));
    studies_[1]->setCurrentIndex(studies_[0]->currentIndex() + 1);

    BuildView();

    for (auto* box : studies_) {
        QObject::connect(box, &QComboBox::currentIndexChanged, &window_, [&]() {
            Choose();
            view_->FitAll();
        });
    }
    QObject::connect(quantity_, &QComboBox::currentIndexChanged, &window_, [this]() { Draw(); });
    Choose();
    view_->FitAll();
    window_.exec();
}

void StudyComparison::BuildChoices() {
    auto* choices = new QHBoxLayout;
    const auto addChoice = [&](const char* name, const QString& label) {
        auto* box = new QComboBox(&window_);
        box->setObjectName(QString::fromLatin1(name));
        auto* text = new QLabel(label, &window_);
        text->setBuddy(box);
        choices->addWidget(text);
        choices->addWidget(box, 1);
        return box;
    };
    studies_[0] = addChoice("firstStudy", QObject::tr("Left:"));
    studies_[1] = addChoice("secondStudy", QObject::tr("Right:"));
    quantity_ = addChoice("comparedQuantity", QObject::tr("Show:"));
    column_->addLayout(choices);
    for (auto* box : studies_) {
        for (const int id : ids_) {
            box->addItem(QString::fromStdString(workspace_.Find(id)->name) +
                             (workspace_.IsOutOfDate(id) ? QObject::tr(" (out of date)") : QString()),
                         id);
        }
    }
}

void StudyComparison::BuildView() {
    view_ = new viewport::CompareView(2, &window_);
    view_->setObjectName(QStringLiteral("compareView"));
    view_->setMinimumHeight(260);
    view_->SetBackground(CurrentTheme().canvasTop, CurrentTheme().canvasBottom);
    column_->addWidget(view_, 3);
    table_ = new QTableWidget(&window_);
    table_->setObjectName(QStringLiteral("compareTable"));
    table_->setColumnCount(4);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    column_->addWidget(table_, 2);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &window_);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &window_, &QDialog::reject);
    column_->addWidget(buttons);
}

const Simulation::Solved& StudyComparison::SolvedOf(std::size_t side) {
    return workspace_.results_.at(studies_[side]->currentData().toInt());
}

void StudyComparison::Draw() {
    // One choice stands for a quantity, or for the shape with this number.
    const int chosen = quantity_->currentData().toInt();
    std::array<std::optional<viewport::ResultSurface>, 2> surfaces;
    std::array<std::size_t, 2> steps{};
    std::array<Quantity, 2> quantities{};
    std::array<bool, 2> has{};
    double scale = 0.0;
    for (std::size_t side = 0; side < 2; ++side) {
        const auto& result = SolvedOf(side).result;
        const bool shapes = HasShapes(result);
        steps[side] = chosen < 0 ? static_cast<std::size_t>(-chosen - 1) : 0;
        quantities[side] = chosen < 0 ? Quantity::Displacement : static_cast<Quantity>(chosen);
        has[side] = shapes == (chosen < 0) && steps[side] < result.steps.size() &&
                    !simulation::ValuesOf(result, steps[side], quantities[side]).empty();
        if (has[side] && !result.steps[steps[side]].displacement.empty()) {
            const double own = simulation::SuggestedScale(result, steps[side]);
            scale = scale == 0.0 || shapes ? own : std::min(scale, own); // The same for both, so that they can be compared
        }
    }
    double low = 1.0e300;
    double high = -1.0e300;
    for (std::size_t side = 0; side < 2; ++side) {
        if (has[side]) {
            const auto& result = SolvedOf(side).result;
            surfaces[side] = workspace_.Surface(SolvedOf(side), steps[side], quantities[side],
                                                HasShapes(result) ? simulation::SuggestedScale(result, steps[side]) : scale);
            low = std::min(low, surfaces[side]->low);
            high = std::max(high, surfaces[side]->high);
        }
    }
    for (std::size_t side = 0; side < 2; ++side) {
        if (surfaces[side]) {
            surfaces[side]->low = low;
            surfaces[side]->high = high;
            view_->ShowResult(static_cast<int>(side), *surfaces[side]);
        } else {
            view_->ClearResult(static_cast<int>(side));
        }
    }
}

void StudyComparison::Choose() {
    const auto before = quantity_->currentData();
    const QSignalBlocker quiet(quantity_);
    quantity_->clear();
    for (std::size_t side = 0; side < 2; ++side) {
        const auto& result = SolvedOf(side).result;
        const auto offer = [&](const QString& name, int data) {
            if (quantity_->findData(data) < 0) {
                quantity_->addItem(name, data);
            }
        };
        if (HasShapes(result)) {
            for (std::size_t i = 0; i < result.steps.size(); ++i) {
                offer(QObject::tr("Shape %1").arg(i + 1), -static_cast<int>(i) - 1);
            }
        } else {
            for (const auto q : simulation::QuantitiesOf(result, 0)) {
                if (result.cooling && q != Quantity::Temperature) {
                    continue; // The air is only shown in cuts and lines.
                }
                offer(QObject::tr(simulation::TitleOf(q)), static_cast<int>(q));
            }
        }
    }
    quantity_->setCurrentIndex(std::max(0, quantity_->findData(before)));

    table_->setHorizontalHeaderLabels({QObject::tr("Result"), studies_[0]->currentText(), studies_[1]->currentText(), QObject::tr("Change")});
    const auto rows = simulation::Compare({&SolvedOf(0).result, &SolvedOf(1).result});
    table_->setRowCount(static_cast<int>(rows.size()));
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const auto cell = [&](int at, const QString& text) { table_->setItem(static_cast<int>(r), at, new QTableWidgetItem(text)); };
        const auto value = [&](const std::optional<double>& v) {
            return v ? QStringLiteral("%1 %2").arg(QString::fromStdString(simulation::NumberText(*v)), QString::fromStdString(rows[r].unit)).trimmed()
                     : QStringLiteral("–");
        };
        cell(0, QObject::tr(rows[r].title.c_str()));
        cell(1, value(rows[r].values[0]));
        cell(2, value(rows[r].values[1]));
        const auto change = simulation::ChangeInPercent(rows[r]);
        cell(3, change ? QStringLiteral("%1%2 %").arg(*change > 0.0 ? QStringLiteral("+") : QString(),
                                                      QLocale().toString(*change, 'f', 1))
                       : QString());
    }
    Draw();
}

void Simulation::OnCompare() {
    std::vector<int> ids;
    for (const auto& study : editor_.Get().studies) {
        const auto it = results_.find(study.id);
        if (it != results_.end() && !it->second.result.steps.empty() && !it->second.result.flow) {
            ids.push_back(study.id);
        }
    }
    if (ids.size() < 2) {
        workspace_.Refuse(tr(
            "Comparing needs the results of two studies, and flows cannot be compared. Simulate both studies first, for example "
            "one and a changed copy of it."));
        return;
    }
    StudyComparison(*this, ids).Run();
}

} // namespace spark3d::ui::desktop
