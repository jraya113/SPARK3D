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

/// The panel that estimates what a part costs
class CostPanel {
public:
    explicit CostPanel(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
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

    void ReadRates();
    static QString KeyOf(MakingWay each, const Rate& rate);
    double Stored(const Rate& rate);
    /// The settings are metric, with cm for areas and volumes.
    double ScaleOf(const Rate& rate);
    double Metric(const Rate& rate);
    void Keep();
    QString Volume(double cm3);
    static QString Money(double value);
    void Show();
    QString TextOf(const CostLine& line);
    void Finish();

    DesktopWorkspace& workspace_;
    ParameterDialog panel_{DesktopWorkspace::tr("Cost Estimate"), &workspace_};
    PickField* body_ = nullptr;
    QComboBox* way_ = nullptr;
    QSpinBox* count_ = nullptr;
    document::LengthUnit unit_{};
    bool inInches_ = false;
    std::vector<Rate> rates_;
    QSettings settings_ = Settings();
    document::MakingWay shown_{};
    QLabel* note_ = nullptr;
};

void CostPanel::Run() {
    body_ = workspace_.AddCheckedBody(panel_);
    way_ = panel_.AddChoice(QStringLiteral("way"), DesktopWorkspace::tr("Made by:"),
                            {DesktopWorkspace::tr("Milling"), DesktopWorkspace::tr("Turning"),
                             DesktopWorkspace::tr("3D printing"), DesktopWorkspace::tr("Cutting and bending sheet")});
    count_ = panel_.AddCount(QStringLiteral("count"), DesktopWorkspace::tr("Number of parts:"), 1, 1, 1000000);

    ReadRates();
    for (auto& rate : rates_) {
        rate.box = panel_.AddNumber(QString::fromLatin1(rate.key), rate.label, {}, Stored(rate) * ScaleOf(rate), 0.0, rate.most);
    }
    panel_.SetSection(ParameterDialog::Section::Output);
    note_ = panel_.AddNote(QStringLiteral("cost"));
    note_->setTextFormat(Qt::PlainText);
    note_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    Finish();
}

void CostPanel::ReadRates() {
    unit_ = workspace_.Unit();
    inInches_ = unit_ == document::LengthUnit::Inch;
    rates_ = std::vector<Rate>{
        {"materialPerKg", DesktopWorkspace::tr("Material per kg:"), &ShopRates::materialPerKg, 1.0e6, {}},
        {"hour", DesktopWorkspace::tr("Machine per hour:"), &ShopRates::hour, 1.0e6, {}},
        {"setupMinutes", DesktopWorkspace::tr("Minutes for each setup:"), &ShopRates::setupMinutes, 1.0e5, {}},
        {"removal",
         inInches_ ? DesktopWorkspace::tr("Removes, in\u00b3 per minute:")
                   : DesktopWorkspace::tr("Removes, cm\u00b3 per minute:"),
         &ShopRates::removal,
         1.0e6,
         {MakingWay::Milling, MakingWay::Turning},
         1.0,
         3},
        {"finishing",
         inInches_ ? DesktopWorkspace::tr("Finishes, in\u00b2 per minute:")
                   : DesktopWorkspace::tr("Finishes, cm\u00b2 per minute:"),
         &ShopRates::finishing,
         1.0e6,
         {MakingWay::Milling, MakingWay::Turning},
         1.0,
         2},
        {"holeSeconds",
         DesktopWorkspace::tr("Seconds for each hole:"),
         &ShopRates::holeSeconds,
         1.0e5,
         {MakingWay::Milling, MakingWay::Turning}},
        {"printing",
         inInches_ ? DesktopWorkspace::tr("Prints, in\u00b3 per hour:") : DesktopWorkspace::tr("Prints, cm\u00b3 per hour:"),
         &ShopRates::printing,
         1.0e6,
         {MakingWay::Printing},
         1.0,
         3},
        {"infill", DesktopWorkspace::tr("Infill in percent:"), &ShopRates::infill, 100.0, {MakingWay::Printing}, 100.0},
        {"cutting",
         inInches_ ? DesktopWorkspace::tr("Cuts, inches per minute:") : DesktopWorkspace::tr("Cuts, mm per minute:"),
         &ShopRates::cutting,
         1.0e6,
         {MakingWay::Sheet},
         1.0,
         1},
        {"bendSeconds", DesktopWorkspace::tr("Seconds for each bend:"), &ShopRates::bendSeconds, 1.0e5, {MakingWay::Sheet}},
        {"extra", DesktopWorkspace::tr("Extra in percent:"), &ShopRates::extra, 1000.0, {}}};
    // A printer costs less per hour than a mill, so each way of making has rates of its own.
    shown_ = MakingWay::Milling;
}

QString CostPanel::KeyOf(MakingWay each, const Rate& rate) {
    return QStringLiteral("cost/%1/%2").arg(static_cast<int>(each)).arg(QLatin1String(rate.key));
}

double CostPanel::Stored(const Rate& rate) {
    return settings_.value(KeyOf(shown_, rate), document::UsualRates(shown_).*rate.value * rate.factor).toDouble();
}

double CostPanel::ScaleOf(const Rate& rate) {
    return inInches_ ? std::pow(rate.lengths == 1 ? 25.4 : 2.54, -rate.lengths) : 1.0;
}

double CostPanel::Metric(const Rate& rate) {
    // A number that nobody has changed keeps its digits.
    const double before = Stored(rate);
    const bool isSame = std::abs(rate.box->value() - before * ScaleOf(rate)) <= 0.5 * std::pow(10.0, -rate.box->decimals()) + 1.0e-12;
    return isSame ? before : rate.box->value() / ScaleOf(rate);
}

void CostPanel::Keep() {
    for (const auto& rate : rates_) {
        settings_.setValue(KeyOf(shown_, rate), Metric(rate));
    }
}

QString CostPanel::Volume(double cm3) {
    return inInches_ ? viewport::VolumeText(1000.0 * cm3, unit_, 0) : DesktopWorkspace::tr("%1 cm\u00b3").arg(QLocale().toString(cm3, 'f', 1));
}

QString CostPanel::Money(double value) {
    return QLocale().toString(value, 'f', 2);
}

void CostPanel::Show() {
    const auto chosen = static_cast<MakingWay>(std::max(0, way_->currentIndex()));
    if (chosen != shown_) {
        Keep();
        shown_ = chosen;
        for (const auto& rate : rates_) {
            const QSignalBlocker quiet(rate.box);
            rate.box->setValue(Stored(rate) * ScaleOf(rate));
        }
    }
    ShopRates now;
    for (const auto& rate : rates_) {
        panel_.SetShown(rate.box, rate.ways.empty() || std::find(rate.ways.begin(), rate.ways.end(), chosen) != rate.ways.end());
        now.*rate.value = Metric(rate) / rate.factor;
    }
    const std::string id = body_->items.empty() ? std::string() : body_->BodyId();
    if (id.empty()) {
        note_->clear();
        return;
    }
    const auto material = workspace_.MaterialOfBody(id);
    const auto cost = document::EstimateCost(workspace_.session_, id, chosen, now, material.density, count_->value());
    panel_.SetMessage(cost ? QString() : QString::fromStdString(cost.error));
    if (!cost) {
        note_->clear();
        return;
    }
    QStringList lines{QString::fromStdString(material.name)};
    for (const auto& line : cost.value.lines) {
        lines << QStringLiteral("%1: %2").arg(TextOf(line), Money(line.cost));
    }
    lines << DesktopWorkspace::tr("Each part: %1").arg(Money(cost.value.each));
    if (count_->value() > 1) {
        lines << DesktopWorkspace::tr("All %1 parts: %2").arg(count_->value()).arg(Money(cost.value.all));
    }
    lines << DesktopWorkspace::tr("A rough figure from the sizes, not a quotation.");
    note_->setText(lines.join(QLatin1Char('\n')));
}

QString CostPanel::TextOf(const CostLine& line) {
    const QString minutes = DesktopWorkspace::tr("%1 min").arg(QLocale().toString(line.minutes, 'f', 1));
    switch (line.kind) {
    case CostLine::Kind::Material: return DesktopWorkspace::tr("Material, %1 kg").arg(QLocale().toString(line.amount, 'f', 3));
    case CostLine::Kind::Setup: return DesktopWorkspace::tr("Setups: %1, %2 for each part").arg(line.amount).arg(minutes);
    case CostLine::Kind::Removal: return DesktopWorkspace::tr("Removing %1, %2").arg(Volume(line.amount), minutes);
    case CostLine::Kind::Finishing:
        return DesktopWorkspace::tr("Finishing %1, %2")
            .arg(inInches_ ? viewport::AreaText(100.0 * line.amount, unit_, 0)
                           : DesktopWorkspace::tr("%1 cm\u00b2").arg(QLocale().toString(line.amount, 'f', 1)),
                 minutes);
    case CostLine::Kind::Holes: return DesktopWorkspace::tr("Holes: %1, %2").arg(line.amount).arg(minutes);
    case CostLine::Kind::Printing: return DesktopWorkspace::tr("Printing %1, %2").arg(Volume(line.amount), minutes);
    case CostLine::Kind::Cutting: return DesktopWorkspace::tr("Cutting %1, %2").arg(viewport::LengthText(line.amount, unit_, 0), minutes);
    case CostLine::Kind::Bending: return DesktopWorkspace::tr("Bends: %1, %2").arg(line.amount).arg(minutes);
    case CostLine::Kind::Extra: return DesktopWorkspace::tr("Extra, %1 %").arg(QLocale().toString(line.amount, 'f', 1));
    }
    return QString();
}

void CostPanel::Finish() {
    std::string guessed;
    const auto guess = [&]() { // Another body may be made in another way.
        const std::string id = body_->items.empty() ? std::string() : body_->BodyId();
        if (!id.empty() && id != guessed) {
            guessed = id;
            const QSignalBlocker quiet(way_);
            way_->setCurrentIndex(static_cast<int>(document::LikelyWay(workspace_.session_, id)));
        }
        Show();
    };
    panel_.OnlyClose();
    workspace_.RunCheck(panel_, guess);
    Keep();
}

void DesktopWorkspace::OnEstimateCost() {
    if (!RequireBodies()) {
        return;
    }
    CostPanel(*this).Run();
}

} // namespace spark3d::ui::desktop
