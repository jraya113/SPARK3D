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
#include <vector>

namespace spark3d::ui::desktop {

using simulation::Quantity;
using simulation::StudyKind;

namespace {

bool HasShapes(const simulation::StudyResult& result) {
    return result.study.kind == StudyKind::Vibration || result.study.kind == StudyKind::Buckling;
}

} // namespace

void Simulation::OnCompare() {
    std::vector<int> ids;
    for (const auto& study : editor_.Get().studies) {
        const auto it = results_.find(study.id);
        if (it != results_.end() && !it->second.result.steps.empty() && !it->second.result.flow) {
            ids.push_back(study.id);
        }
    }
    if (ids.size() < 2) {
        workspace_.Refuse(tr("Comparing needs the results of two studies, and flows cannot be compared. Simulate both studies first, for example "
                             "one and a changed copy of it."));
        return;
    }

    QDialog window(&workspace_);
    window.setObjectName(QStringLiteral("compareWindow"));
    window.setWindowTitle(tr("Compare Studies"));
    window.resize(std::min(1200, std::max(700, workspace_.width() - 80)), std::min(820, std::max(480, workspace_.height() - 60)));
    auto* column = new QVBoxLayout(&window);

    std::array<QComboBox*, 2> studies{};
    auto* choices = new QHBoxLayout;
    const auto addChoice = [&](const char* name, const QString& label) {
        auto* box = new QComboBox(&window);
        box->setObjectName(QString::fromLatin1(name));
        auto* text = new QLabel(label, &window);
        text->setBuddy(box);
        choices->addWidget(text);
        choices->addWidget(box, 1);
        return box;
    };
    studies[0] = addChoice("firstStudy", tr("Left:"));
    studies[1] = addChoice("secondStudy", tr("Right:"));
    auto* quantity = addChoice("comparedQuantity", tr("Show:"));
    column->addLayout(choices);
    for (auto* box : studies) {
        for (const int id : ids) {
            box->addItem(QString::fromStdString(Find(id)->name) + (IsOutOfDate(id) ? tr(" (out of date)") : QString()), id);
        }
    }
    // The study that is shown, and the one after it
    const int shown = std::max(0, studies[0]->findData(editor_.Get().active));
    const int count = static_cast<int>(ids.size());
    studies[0]->setCurrentIndex(std::min(shown, count - 2));
    studies[1]->setCurrentIndex(studies[0]->currentIndex() + 1);

    auto* view = new viewport::CompareView(2, &window);
    view->setObjectName(QStringLiteral("compareView"));
    view->setMinimumHeight(260);
    view->SetBackground(CurrentTheme().canvasTop, CurrentTheme().canvasBottom);
    column->addWidget(view, 3);
    auto* table = new QTableWidget(&window);
    table->setObjectName(QStringLiteral("compareTable"));
    table->setColumnCount(4);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    column->addWidget(table, 2);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &window);
    connect(buttons, &QDialogButtonBox::rejected, &window, &QDialog::reject);
    column->addWidget(buttons);

    const auto solvedOf = [&](std::size_t side) -> const Solved& { return results_.at(studies[side]->currentData().toInt()); };
    const auto draw = [&]() {
        // One choice stands for a quantity, or for the shape with this number.
        const int chosen = quantity->currentData().toInt();
        std::array<std::optional<viewport::ResultSurface>, 2> surfaces;
        std::array<std::size_t, 2> steps{};
        std::array<Quantity, 2> quantities{};
        std::array<bool, 2> has{};
        double scale = 0.0;
        for (std::size_t side = 0; side < 2; ++side) {
            const auto& result = solvedOf(side).result;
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
                const auto& result = solvedOf(side).result;
                surfaces[side] = Surface(solvedOf(side), steps[side], quantities[side],
                                         HasShapes(result) ? simulation::SuggestedScale(result, steps[side]) : scale);
                low = std::min(low, surfaces[side]->low);
                high = std::max(high, surfaces[side]->high);
            }
        }
        for (std::size_t side = 0; side < 2; ++side) {
            if (surfaces[side]) {
                surfaces[side]->low = low;
                surfaces[side]->high = high;
                view->ShowResult(static_cast<int>(side), *surfaces[side]);
            } else {
                view->ClearResult(static_cast<int>(side));
            }
        }
    };
    const auto choose = [&]() {
        const auto before = quantity->currentData();
        const QSignalBlocker quiet(quantity);
        quantity->clear();
        for (std::size_t side = 0; side < 2; ++side) {
            const auto& result = solvedOf(side).result;
            const auto offer = [&](const QString& name, int data) {
                if (quantity->findData(data) < 0) {
                    quantity->addItem(name, data);
                }
            };
            if (HasShapes(result)) {
                for (std::size_t i = 0; i < result.steps.size(); ++i) {
                    offer(tr("Shape %1").arg(i + 1), -static_cast<int>(i) - 1);
                }
            } else {
                for (const auto q : simulation::QuantitiesOf(result, 0)) {
                    if (result.cooling && q != Quantity::Temperature) {
                        continue; // The air is only shown in cuts and lines.
                    }
                    offer(tr(simulation::TitleOf(q)), static_cast<int>(q));
                }
            }
        }
        quantity->setCurrentIndex(std::max(0, quantity->findData(before)));

        table->setHorizontalHeaderLabels({tr("Result"), studies[0]->currentText(), studies[1]->currentText(), tr("Change")});
        const auto rows = simulation::Compare({&solvedOf(0).result, &solvedOf(1).result});
        table->setRowCount(static_cast<int>(rows.size()));
        for (std::size_t r = 0; r < rows.size(); ++r) {
            const auto cell = [&](int at, const QString& text) { table->setItem(static_cast<int>(r), at, new QTableWidgetItem(text)); };
            const auto value = [&](const std::optional<double>& v) {
                return v ? QStringLiteral("%1 %2").arg(QString::fromStdString(simulation::NumberText(*v)), QString::fromStdString(rows[r].unit)).trimmed()
                         : QStringLiteral("–");
            };
            cell(0, tr(rows[r].title.c_str()));
            cell(1, value(rows[r].values[0]));
            cell(2, value(rows[r].values[1]));
            const auto change = simulation::ChangeInPercent(rows[r]);
            cell(3, change ? QStringLiteral("%1%2 %").arg(*change > 0.0 ? QStringLiteral("+") : QString(), QLocale().toString(*change, 'f', 1)) : QString());
        }
        draw();
    };
    for (auto* box : studies) {
        connect(box, &QComboBox::currentIndexChanged, &window, [&]() {
            choose();
            view->FitAll();
        });
    }
    connect(quantity, &QComboBox::currentIndexChanged, &window, draw);
    choose();
    view->FitAll();
    window.exec();
}

} // namespace spark3d::ui::desktop
