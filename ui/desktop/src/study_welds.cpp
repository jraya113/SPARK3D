// The welds of a study: which ones it takes, how it checks them, and the list of what they carry.
#include "study_welds.hpp"

#include "parameter_dialog.hpp"
#include "simulation.hpp"
#include "spark3d/document/welds.hpp"
#include "spark3d/simulation/weld_check.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::ui::desktop {

using simulation::StudyKind;
using simulation::WeldCode;

namespace {

constexpr std::array kCodes{WeldCode::Eurocode, WeldCode::Aisc}; // In the order of the list

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

QString Number(double value, const QString& unit) {
    return value > 0.0 ? Text(simulation::NumberText(value)) + unit : QStringLiteral("–");
}

/// What the window of the welds shows.
struct WeldList {
    struct Row {
        QStringList cells;
        bool fails = false;
    };
    QString facts;
    QStringList titles;
    std::vector<Row> rows;
};

WeldList StrengthOf(const simulation::StudyResult& result, document::LengthUnit unit) {
    const auto* most = simulation::MostUsedWeld(result);
    WeldList out;
    out.facts = (most ? Simulation::tr("%1 is used most.").arg(Text(NameOfPart(result, most->bodyId))) : Simulation::tr("The strength of these welds is not known.")) +
                QLatin1Char(' ') +
                Simulation::tr("Checked by %1. The loads must have their safety factors in them.").arg(QString::fromLatin1(simulation::TitleOf(result.study.welds.code)));
    out.titles = {Simulation::tr("Weld"), Simulation::tr("Force"), Simulation::tr("Length"), Simulation::tr("Throat"),
                  Simulation::tr("Stress"), Simulation::tr("Allowed"), Simulation::tr("Used"), Simulation::tr("Note")};
    const QString pressure = QStringLiteral(" MPa");
    const auto length = [unit](double mm) { return mm > 0.0 ? viewport::LengthText(mm, unit, 2) : QStringLiteral("–"); };
    for (const auto& weld : result.welds) {
        QStringList notes;
        for (const auto& note : weld.notes) {
            notes << Text(note) + QLatin1Char('.');
        }
        const QString used = weld.allowed > 0.0 ? QStringLiteral("%1 %").arg(std::ceil(100.0 * weld.use - 1.0e-6)) : QStringLiteral("–");
        out.rows.push_back({{Text(NameOfPart(result, weld.bodyId)), Number(std::hypot(weld.force.x, weld.force.y, weld.force.z), QStringLiteral(" N")), length(weld.length),
                             length(weld.throat), Number(weld.stress, pressure), Number(weld.allowed, pressure), used, notes.join(QLatin1Char(' '))},
                            weld.use > 1.0});
    }
    return out;
}

WeldList LivesOf(const simulation::StudyResult& result) {
    WeldList out;
    out.facts = Simulation::tr("Where a crack starts first at each weld, by the hot-spot method of the International Institute of Welding. More than 95 of 100 welds last longer.");
    out.titles = {Simulation::tr("Weld"), Simulation::tr("A crack starts"), Simulation::tr("Stress"), Simulation::tr("Life"), Simulation::tr("Loads can grow")};
    const QString none = QStringLiteral("–");
    for (const auto& weld : result.fatigue->welds) {
        const bool known = weld.isKnown;
        out.rows.push_back({{Text(NameOfPart(result, weld.bodyId)), Text(CrackPlaceText(result, weld)), known ? Text(simulation::NumberText(weld.stress)) + QStringLiteral(" MPa") : none,
                             known ? Text(simulation::CyclesText(weld.cycles)) : none, known ? QStringLiteral("× ") + Text(simulation::NumberText(weld.reserve)) : none},
                            known && weld.reserve < 1.0});
    }
    return out;
}

} // namespace

StudyWeldFields::StudyWeldFields(ParameterDialog& panel, const document::ICommandSession& session, const simulation::WeldCheck& check, bool isNew)
    : panel_(panel), session_(session) {
    take_ = panel.AddCheck(QStringLiteral("takeWelds"), Simulation::tr("Take the welds between them"), isNew);
    take_->setToolTip(Simulation::tr("Adds the welds to the study. The bodies then hold together only where they are welded."));
    code_ = panel.AddChoice(QStringLiteral("weldCode"), Simulation::tr("Check welds by:"), {Simulation::tr("EN 1993-1-8 (Europe)"), Simulation::tr("AISC 360 (USA)")});
    code_->setCurrentIndex(static_cast<int>(std::ranges::find(kCodes, check.code) - kCodes.begin()));
    code_->setToolTip(Simulation::tr("The loads of the study must have their safety factors in them, as both standards ask."));
    filler_ = panel.AddNumber(QStringLiteral("fillerStrength"), Simulation::tr("Strength of the filler:"), Simulation::tr(" MPa"), check.fillerMPa, 100.0, 2000.0, 0);
    filler_->setToolTip(Simulation::tr("Its tensile strength: 482 MPa for E70, 551 MPa for E80"));
    across_ = panel.AddCheck(QStringLiteral("strongerAcross"), Simulation::tr("Welds are stronger across their length"), check.strongerAcross);
    across_->setToolTip(Simulation::tr("AISC 360 allows up to 1.5 times as much. Not for the ends of rectangular tubes, or when some welds carry their load along and others across."));
}

std::vector<std::string> StudyWeldFields::Missing(const std::vector<std::string>& bodyIds, StudyKind kind) const {
    if (!simulation::PartsAtWelds(kind)) {
        return {};
    }
    auto welds = document::WeldsBetween(session_, bodyIds);
    std::erase_if(welds, [&](const std::string& id) { return std::ranges::find(bodyIds, id) != bodyIds.end(); });
    return welds;
}

void StudyWeldFields::Show(const std::vector<std::string>& bodyIds, StudyKind kind) {
    const auto missing = Missing(bodyIds, kind);
    const bool has = std::ranges::any_of(bodyIds, [this](const auto& id) { return document::WeldOf(session_, id).has_value(); });
    const bool checks = simulation::ChecksWelds(kind) && (has || (!missing.empty() && take_->isChecked()));
    const bool isAisc = kCodes.at(static_cast<std::size_t>(std::max(0, code_->currentIndex()))) == WeldCode::Aisc;
    panel_.SetShown(take_, !missing.empty());
    panel_.SetShown(code_, checks);
    panel_.SetShown(filler_, checks && isAisc);
    panel_.SetShown(across_, checks && isAisc);
}

std::vector<std::string> StudyWeldFields::WithWelds(std::vector<std::string> bodyIds, StudyKind kind) const {
    if (take_->isChecked()) {
        const auto missing = Missing(bodyIds, kind);
        bodyIds.insert(bodyIds.end(), missing.begin(), missing.end());
    }
    return bodyIds;
}

simulation::WeldCheck StudyWeldFields::Read() const {
    return {kCodes.at(static_cast<std::size_t>(std::max(0, code_->currentIndex()))), filler_->value(), across_->isChecked()};
}

simulation::WeldCheck UsualWeldCheck(const document::ICommandSession& session, bool inInches) {
    simulation::WeldCheck check;
    check.code = inInches ? WeldCode::Aisc : WeldCode::Eurocode;
    std::optional<double> weakest;
    for (const auto& f : session.ListFeatures()) {
        const auto strength = f.type == document::FeatureType::Weld ? simulation::FillerStrength(f.text) : std::nullopt;
        if (strength) {
            weakest = std::min(weakest.value_or(*strength), *strength);
        }
    }
    check.fillerMPa = weakest.value_or(check.fillerMPa);
    return check;
}

std::vector<simulation::WeldedJoint> WeldsOfStudy(const document::ICommandSession& session, const simulation::Study& study) {
    std::vector<simulation::WeldedJoint> out;
    if (!simulation::PartsAtWelds(study.kind)) {
        return out;
    }
    for (const auto& id : simulation::BodiesOf(study)) {
        const auto weld = document::WeldOf(session, id);
        if (!weld) {
            continue;
        }
        auto facts = document::DescribeWeld(session, *weld);
        out.push_back({id, document::JoinedBodies(*weld), facts ? std::move(facts.value.sections) : std::vector<kernel::WeldSection>()});
    }
    return out;
}

void ShowWeldStrength(QWidget& parent, const simulation::StudyResult& result, document::LengthUnit unit) {
    const bool lasts = result.fatigue && !result.fatigue->welds.empty();
    const WeldList list = lasts ? LivesOf(result) : StrengthOf(result, unit);
    QDialog window(&parent);
    window.setObjectName(QStringLiteral("weldStrengthWindow"));
    window.setWindowTitle(Simulation::tr("Welds of %1").arg(Text(result.study.name)));
    window.resize(860, 420);
    auto* layout = new QVBoxLayout(&window);
    auto* facts = new QLabel(list.facts, &window);
    facts->setObjectName(QStringLiteral("weldStrengthFacts"));
    facts->setWordWrap(true);
    layout->addWidget(facts);
    auto* table = new QTableWidget(static_cast<int>(list.rows.size()), static_cast<int>(list.titles.size()), &window);
    table->setObjectName(QStringLiteral("weldStrengthTable"));
    table->setHorizontalHeaderLabels(list.titles);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->verticalHeader()->hide();
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto& [cells, fails] = list.rows[static_cast<std::size_t>(row)];
        for (int column = 0; column < cells.size(); ++column) {
            auto* cell = new QTableWidgetItem(cells.at(column));
            cell->setToolTip(cells.at(column));
            auto font = cell->font();
            font.setBold(fails);
            cell->setFont(font);
            table->setItem(row, column, cell);
        }
    }
    table->resizeColumnsToContents();
    table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &window);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &window, &QDialog::reject);
    layout->addWidget(buttons);
    window.exec();
}

} // namespace spark3d::ui::desktop
