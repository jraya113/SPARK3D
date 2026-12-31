// Refine: solves a study again with smaller elements at its highest stress, until that stays the same.
#include "simulation.hpp"

#include "spark3d/simulation/refine.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QTableWidget>
#include <QVBoxLayout>

#include <atomic>
#include <chrono>
#include <future>

namespace spark3d::ui::desktop {

namespace {

void ShowRounds(QWidget* parent, const QString& name, const simulation::RefineResult& refined, document::LengthUnit unit) {
    QDialog window(parent);
    window.setObjectName(QStringLiteral("refineWindow"));
    window.setWindowTitle(Simulation::tr("Refine %1").arg(name));
    window.resize(560, 320);
    auto* layout = new QVBoxLayout(&window);
    auto* words = new QLabel(QString::fromStdString(simulation::InWords(refined)), &window);
    words->setObjectName(QStringLiteral("refineAnswer"));
    words->setWordWrap(true);
    layout->addWidget(words);
    auto* table = new QTableWidget(static_cast<int>(refined.rounds.size()), 4, &window);
    table->setObjectName(QStringLiteral("refineTable"));
    table->setHorizontalHeaderLabels({Simulation::tr("Elements"), Simulation::tr("Size at the peak"), Simulation::tr("Highest stress"), Simulation::tr("Change")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    for (int r = 0; r < table->rowCount(); ++r) {
        const auto& round = refined.rounds[static_cast<std::size_t>(r)];
        const double before = r > 0 ? refined.rounds[static_cast<std::size_t>(r) - 1].stress : 0.0;
        const QStringList cells{QLocale().toString(static_cast<qulonglong>(round.elements)), viewport::LengthText(round.size, unit, 2),
                                Simulation::tr("%1 MPa").arg(QString::fromStdString(simulation::NumberText(round.stress))),
                                r > 0 ? QStringLiteral("%1 %").arg(QLocale().toString(100.0 * (round.stress - before) / before, 'f', 1)) : QString()};
        for (int c = 0; c < cells.size(); ++c) {
            table->setItem(r, c, new QTableWidgetItem(cells[c]));
        }
    }
    layout->addWidget(table, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &window);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &window, &QDialog::reject);
    layout->addWidget(buttons);
    window.exec();
}

} // namespace

void Simulation::OnRefine() {
    const auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (!simulation::CanRefine(study->kind)) {
        workspace_.Refuse(tr("Only studies of stress, heat and stress, and fatigue can be refined."));
        return;
    }
    if (const auto missing = simulation::MissingInput(*study); !missing.empty()) {
        workspace_.Refuse(tr("%1.").arg(QString::fromStdString(missing)));
        return;
    }
    auto request = RequestFor(*study);
    if (!request) {
        return;
    }
    std::atomic<bool> cancelled = false;
    std::atomic<int> rounds = 0;
    std::atomic<double> stress = 0.0;
    request->cancel = &cancelled;
    simulation::RefineOptions options;
    options.onRound = [&](const simulation::RefineRound& round) {
        stress = round.stress;
        ++rounds;
    };
    auto work = std::async(std::launch::async, [&]() { return simulation::RefineStudy(*request, options); });
    ShowProgress(
        tr("Refine"), cancelled, [&work]() { return work.wait_for(std::chrono::seconds(0)) == std::future_status::ready; },
        [&]() {
            const QString now = tr("Round %1 of up to %2…").arg(rounds + 1).arg(options.mostRounds);
            return rounds == 0 ? now : now + QLatin1Char('\n') + tr("The highest stress was %1 MPa in the last round.").arg(QString::fromStdString(simulation::NumberText(stress)));
        });
    auto refined = work.get();
    if (!refined) {
        workspace_.Refuse(refined.error.empty() ? tr("The simulation was cancelled.") : tr("%1.").arg(QString::fromStdString(refined.error)));
        return;
    }
    workspace_.ClearError();
    Keep(study->id, Solved{refined.value.result, {}, {}, {}});
    ShowRounds(&workspace_, QString::fromStdString(study->name), refined.value, workspace_.Unit());
}

} // namespace spark3d::ui::desktop
