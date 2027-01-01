#include "fatigue_fields.hpp"

#include "parameter_dialog.hpp"
#include "simulation.hpp"
#include "spark3d/simulation/fatigue.hpp"

#include <QComboBox>
#include <QLineEdit>
#include <QLocale>

#include <algorithm>
#include <array>

namespace spark3d::ui::desktop {

using simulation::LoadCycle;
using simulation::MeanCorrection;
using simulation::SurfaceFinish;

namespace {

// In the order of the lists
constexpr std::array kCycles{LoadCycle::OnAndOff, LoadCycle::BackAndForth, LoadCycle::Ratio, LoadCycle::History};
constexpr std::array kMeans{MeanCorrection::Goodman, MeanCorrection::Gerber, MeanCorrection::Soderberg, MeanCorrection::None};
constexpr std::array kFinishes{SurfaceFinish::Polished, SurfaceFinish::Ground, SurfaceFinish::Machined, SurfaceFinish::Rolled, SurfaceFinish::Forged, SurfaceFinish::Welded};

template <typename Values>
QStringList TitlesOf(const Values& values) {
    QStringList out;
    for (const auto value : values) {
        out << Simulation::tr(simulation::TitleOf(value));
    }
    return out;
}

template <typename Values, typename Value>
void Choose(QComboBox& box, const Values& values, Value value) {
    box.setCurrentIndex(static_cast<int>(std::ranges::find(values, value) - values.begin()));
}

template <typename Values>
auto Chosen(const QComboBox& box, const Values& values) {
    return values.at(static_cast<std::size_t>(std::max(0, box.currentIndex())));
}

/// So that it can be read back in every language.
QString HistoryText(const std::vector<double>& history) {
    QStringList values;
    for (const double value : history) {
        values << QString::number(value, 'g', 10);
    }
    return values.join(QLatin1Char(' '));
}

} // namespace

FatigueFields::FatigueFields(ParameterDialog& panel, const simulation::FatigueSettings& settings) : panel_(panel), before_(settings) {
    cycle_ = panel.AddChoice(QStringLiteral("loadCycle"), Simulation::tr("The loads change:"), TitlesOf(kCycles));
    Choose(*cycle_, kCycles, settings.cycle);
    ratio_ = panel.AddNumber(QStringLiteral("loadRatio"), Simulation::tr("Lowest load:"), Simulation::tr(" times the highest"), settings.ratio, -1.0, 0.99, 3);
    history_ = panel.AddText(QStringLiteral("loadHistory"), Simulation::tr("Load history:"), HistoryText(settings.history));
    history_->setPlaceholderText(QStringLiteral("0 1 0.4 0.9 0"));
    history_->setMaxLength(2000000);
    history_->setToolTip(Simulation::tr("How large the loads are, one after the other, as multiples of the loads of the study. Paste a column of a spreadsheet, or type numbers with spaces between them. Use a point for decimals."));
    wanted_ = panel.AddNumber(QStringLiteral("wantedCycles"), Simulation::tr("Should last for:"), Simulation::tr(" cycles"), settings.wantedCycles, 1.0, 1.0e11, 0);
    finish_ = panel.AddChoice(QStringLiteral("surfaceFinish"), Simulation::tr("Surface:"), TitlesOf(kFinishes));
    Choose(*finish_, kFinishes, settings.finish);
    finish_->setToolTip(Simulation::tr("Cracks start at the surface. The rougher it is, the shorter is the life."));
    mean_ = panel.AddChoice(QStringLiteral("meanCorrection"), Simulation::tr("Steady part of the load:"), TitlesOf(kMeans));
    Choose(*mean_, kMeans, settings.mean);
    mean_->setToolTip(Simulation::tr("A pull that never goes away shortens the life too. Goodman is usual, Gerber fits tough metals best, and Soderberg is the most careful one."));
    QStringList shares;
    for (const double share : simulation::SurvivalShares()) {
        shares << Simulation::tr("%1 of 100 parts").arg(QLocale().toString(100.0 * share, 'g', 4));
    }
    survive_ = panel.AddChoice(QStringLiteral("surviveShare"), Simulation::tr("Has to be true for:"), shares);
    Choose(*survive_, simulation::SurvivalShares(), settings.survive);
    if (survive_->currentIndex() < 0) {
        Choose(*survive_, simulation::SurvivalShares(), simulation::FatigueSettings{}.survive);
    }
}

void FatigueFields::Show(bool on) {
    const auto cycle = Chosen(*cycle_, kCycles);
    const bool welded = Chosen(*finish_, kFinishes) == SurfaceFinish::Welded; // Its curve has both of these in it.
    panel_.SetShown(cycle_, on);
    panel_.SetShown(ratio_, on && cycle == LoadCycle::Ratio);
    panel_.SetShown(history_, on && cycle == LoadCycle::History);
    panel_.SetShown(wanted_, on);
    panel_.SetShown(finish_, on);
    panel_.SetShown(mean_, on && !welded && cycle != LoadCycle::BackAndForth);
    panel_.SetShown(survive_, on && !welded);
}

simulation::FatigueSettings FatigueFields::Read() const {
    auto now = before_;
    now.cycle = Chosen(*cycle_, kCycles);
    now.ratio = ratio_->value();
    if (now.cycle == LoadCycle::History) {
        if (auto read = simulation::ReadHistory(history_->text().toStdString())) {
            now.history = std::move(read.value);
        }
    }
    now.wantedCycles = wanted_->value();
    now.finish = Chosen(*finish_, kFinishes);
    now.mean = Chosen(*mean_, kMeans);
    now.survive = Chosen(*survive_, simulation::SurvivalShares());
    return now;
}

QString FatigueFields::Problem() const {
    if (Chosen(*cycle_, kCycles) != LoadCycle::History) {
        return {};
    }
    const auto read = simulation::ReadHistory(history_->text().toStdString());
    return read ? QString() : Simulation::tr("%1.").arg(QString::fromStdString(read.error));
}

} // namespace spark3d::ui::desktop
