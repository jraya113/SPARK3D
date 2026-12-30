// Cost Estimate: a rough price for a body from its sizes and the rates of the shop.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "settings.hpp"
#include "spark3d/document/part_cost.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>
#include <QSpinBox>

#include <algorithm>
#include <cmath>
#include <vector>

namespace spark3d::ui::desktop {

using document::CostLine;
using document::MakingWay;
using document::ShopRates;

void DesktopWorkspace::OnEstimateCost() {
    if (!RequireBodies()) {
        return;
    }
    ParameterDialog panel(tr("Cost Estimate"), this);
    auto* body = AddCheckedBody(panel);
    auto* way = panel.AddChoice(QStringLiteral("way"), tr("Made by:"), {tr("Milling"), tr("Turning"), tr("3D printing"), tr("Cutting and bending sheet")});
    auto* count = panel.AddCount(QStringLiteral("count"), tr("Number of parts:"), 1, 1, 1000000);

    // The shop's own numbers, which the next estimate starts from. Prices have no currency.
    struct Rate {
        const char* key;
        QString label;
        double ShopRates::*value;
        double most;
        std::vector<MakingWay> ways; // Empty for all
        double factor = 1.0;         // Shown in percent
        int lengths = 0;             // How many lengths are multiplied in it: 3 in a volume
        ValueBox* box = nullptr;
    };
    const auto unit = Unit();
    const bool inInches = unit == document::LengthUnit::Inch;
    std::vector<Rate> rates{{"materialPerKg", tr("Material per kg:"), &ShopRates::materialPerKg, 1.0e6, {}},
                            {"hour", tr("Machine per hour:"), &ShopRates::hour, 1.0e6, {}},
                            {"setupMinutes", tr("Minutes for each setup:"), &ShopRates::setupMinutes, 1.0e5, {}},
                            {"removal", inInches ? tr("Removes, in\u00b3 per minute:") : tr("Removes, cm\u00b3 per minute:"), &ShopRates::removal, 1.0e6, {MakingWay::Milling, MakingWay::Turning}, 1.0, 3},
                            {"finishing", inInches ? tr("Finishes, in\u00b2 per minute:") : tr("Finishes, cm\u00b2 per minute:"), &ShopRates::finishing, 1.0e6, {MakingWay::Milling, MakingWay::Turning}, 1.0, 2},
                            {"holeSeconds", tr("Seconds for each hole:"), &ShopRates::holeSeconds, 1.0e5, {MakingWay::Milling, MakingWay::Turning}},
                            {"printing", inInches ? tr("Prints, in\u00b3 per hour:") : tr("Prints, cm\u00b3 per hour:"), &ShopRates::printing, 1.0e6, {MakingWay::Printing}, 1.0, 3},
                            {"infill", tr("Infill in percent:"), &ShopRates::infill, 100.0, {MakingWay::Printing}, 100.0},
                            {"cutting", inInches ? tr("Cuts, inches per minute:") : tr("Cuts, mm per minute:"), &ShopRates::cutting, 1.0e6, {MakingWay::Sheet}, 1.0, 1},
                            {"bendSeconds", tr("Seconds for each bend:"), &ShopRates::bendSeconds, 1.0e5, {MakingWay::Sheet}},
                            {"extra", tr("Extra in percent:"), &ShopRates::extra, 1000.0, {}}};
    auto settings = Settings();
    // A printer costs less per hour than a mill, so each way of making has rates of its own.
    auto shown = MakingWay::Milling;
    const auto keyOf = [](MakingWay each, const Rate& rate) { return QStringLiteral("cost/%1/%2").arg(static_cast<int>(each)).arg(QLatin1String(rate.key)); };
    const auto stored = [&](const Rate& rate) { return settings.value(keyOf(shown, rate), document::UsualRates(shown).*rate.value * rate.factor).toDouble(); };
    // The settings are metric, with cm for areas and volumes.
    const auto scaleOf = [inInches](const Rate& rate) { return inInches ? std::pow(rate.lengths == 1 ? 25.4 : 2.54, -rate.lengths) : 1.0; };
    for (auto& rate : rates) {
        rate.box = panel.AddNumber(QString::fromLatin1(rate.key), rate.label, {}, stored(rate) * scaleOf(rate), 0.0, rate.most);
    }
    const auto metric = [&](const Rate& rate) { // A number that nobody has changed keeps its digits.
        const double before = stored(rate);
        const bool isSame = std::abs(rate.box->value() - before * scaleOf(rate)) <= 0.5 * std::pow(10.0, -rate.box->decimals()) + 1.0e-12;
        return isSame ? before : rate.box->value() / scaleOf(rate);
    };
    const auto keep = [&]() {
        for (const auto& rate : rates) {
            settings.setValue(keyOf(shown, rate), metric(rate));
        }
    };
    panel.SetSection(ParameterDialog::Section::Output);
    auto* note = panel.AddNote(QStringLiteral("cost"));
    note->setTextFormat(Qt::PlainText);
    note->setTextInteractionFlags(Qt::TextSelectableByMouse);

    const auto volume = [&](double cm3) {
        return inInches ? viewport::VolumeText(1000.0 * cm3, unit, 0) : tr("%1 cm\u00b3").arg(QLocale().toString(cm3, 'f', 1));
    };
    const auto money = [](double value) { return QLocale().toString(value, 'f', 2); };
    const auto show = [&]() {
        const auto chosen = static_cast<MakingWay>(std::max(0, way->currentIndex()));
        if (chosen != shown) {
            keep();
            shown = chosen;
            for (const auto& rate : rates) {
                const QSignalBlocker quiet(rate.box);
                rate.box->setValue(stored(rate) * scaleOf(rate));
            }
        }
        ShopRates now;
        for (const auto& rate : rates) {
            panel.SetShown(rate.box, rate.ways.empty() || std::find(rate.ways.begin(), rate.ways.end(), chosen) != rate.ways.end());
            now.*rate.value = metric(rate) / rate.factor;
        }
        const std::string id = body->items.empty() ? std::string() : body->BodyId();
        if (id.empty()) {
            note->clear();
            return;
        }
        const auto material = MaterialOfBody(id);
        const auto cost = document::EstimateCost(session_, id, chosen, now, material.density, count->value());
        panel.SetMessage(cost ? QString() : QString::fromStdString(cost.error));
        if (!cost) {
            note->clear();
            return;
        }
        const auto textOf = [&](const CostLine& line) {
            const QString minutes = tr("%1 min").arg(QLocale().toString(line.minutes, 'f', 1));
            switch (line.kind) {
            case CostLine::Kind::Material: return tr("Material, %1 kg").arg(QLocale().toString(line.amount, 'f', 3));
            case CostLine::Kind::Setup: return tr("Setups: %1, %2 for each part").arg(line.amount).arg(minutes);
            case CostLine::Kind::Removal: return tr("Removing %1, %2").arg(volume(line.amount), minutes);
            case CostLine::Kind::Finishing: return tr("Finishing %1, %2").arg(inInches ? viewport::AreaText(100.0 * line.amount, unit, 0) : tr("%1 cm\u00b2").arg(QLocale().toString(line.amount, 'f', 1)), minutes);
            case CostLine::Kind::Holes: return tr("Holes: %1, %2").arg(line.amount).arg(minutes);
            case CostLine::Kind::Printing: return tr("Printing %1, %2").arg(volume(line.amount), minutes);
            case CostLine::Kind::Cutting: return tr("Cutting %1, %2").arg(viewport::LengthText(line.amount, unit, 0), minutes);
            case CostLine::Kind::Bending: return tr("Bends: %1, %2").arg(line.amount).arg(minutes);
            case CostLine::Kind::Extra: return tr("Extra, %1 %").arg(QLocale().toString(line.amount, 'f', 1));
            }
            return QString();
        };
        QStringList lines{QString::fromStdString(material.name)};
        for (const auto& line : cost.value.lines) {
            lines << QStringLiteral("%1: %2").arg(textOf(line), money(line.cost));
        }
        lines << tr("Each part: %1").arg(money(cost.value.each));
        if (count->value() > 1) {
            lines << tr("All %1 parts: %2").arg(count->value()).arg(money(cost.value.all));
        }
        lines << tr("A rough figure from the sizes, not a quotation.");
        note->setText(lines.join(QLatin1Char('\n')));
    };
    std::string guessed;
    const auto guess = [&]() { // Another body may be made in another way.
        const std::string id = body->items.empty() ? std::string() : body->BodyId();
        if (!id.empty() && id != guessed) {
            guessed = id;
            const QSignalBlocker quiet(way);
            way->setCurrentIndex(static_cast<int>(document::LikelyWay(session_, id)));
        }
        show();
    };
    panel.OnlyClose();
    RunCheck(panel, guess);
    keep();
}

} // namespace spark3d::ui::desktop
