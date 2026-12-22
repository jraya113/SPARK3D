#include "sign_form.hpp"

#include "parameter_dialog.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QLabel>
#include <QLineEdit>

#include <array>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("spark3d::ui::desktop::SignForm", text);
}

std::string Written(const QLineEdit* line) {
    return line->text().trimmed().toStdString();
}

QLineEdit* AddLine(ParameterDialog& panel, const QString& name, const QString& label, const std::string& value) {
    return panel.AddText(name, label, QString::fromStdString(value));
}

SignForm DatumForm(ParameterDialog& panel, const drawing::Datum& datum) {
    auto* letter = AddLine(panel, QStringLiteral("letter"), Tr("Letter:"), datum.letter);
    return {[=]() { return drawing::Datum{Written(letter)}; },
            [=]() { return Written(letter).empty() ? Tr("Write a letter.") : QString(); }, []() {}};
}

SignForm SurfaceForm(ParameterDialog& panel, const drawing::SurfaceTexture& surface) {
    auto* process = panel.AddChoice(QStringLiteral("process"), Tr("Material removal:"), {Tr("Any"), Tr("Required"), Tr("Not allowed")});
    process->setCurrentIndex(static_cast<int>(surface.process));
    auto* value = AddLine(panel, QStringLiteral("value"), Tr("Roughness:"), surface.value);
    return {[=]() { return drawing::SurfaceTexture{static_cast<drawing::SurfaceProcess>(process->currentIndex()), Written(value)}; },
            []() { return QString(); }, []() {}};
}

SignForm ToleranceForm(ParameterDialog& panel, const drawing::GeometricTolerance& tolerance) {
    auto* what = panel.AddChoice(QStringLiteral("characteristic"), Tr("Limits:"),
                                 {Tr("Straightness"), Tr("Flatness"), Tr("Roundness"), Tr("Cylindricity"), Tr("Profile of a line"),
                                  Tr("Profile of a surface"), Tr("Angularity"), Tr("Perpendicularity"), Tr("Parallelism"), Tr("Position"),
                                  Tr("Concentricity"), Tr("Symmetry"), Tr("Runout"), Tr("Total runout")});
    what->setCurrentIndex(static_cast<int>(tolerance.characteristic));
    auto* round = panel.AddCheck(QStringLiteral("diameter"), Tr("Round zone (Ø)"), tolerance.diameter);
    auto* value = AddLine(panel, QStringLiteral("value"), Tr("Tolerance:"), tolerance.value);
    std::array<QLineEdit*, 3> datums{};
    const std::array labels{Tr("First datum:"), Tr("Second datum:"), Tr("Third datum:")};
    for (std::size_t i = 0; i < datums.size(); ++i) {
        datums[i] = AddLine(panel, QStringLiteral("datum%1").arg(i + 1), labels[i],
                            i < tolerance.datums.size() ? tolerance.datums[i] : std::string());
    }
    panel.AddNote(QStringLiteral("modifierHelp"))->setText(Tr("Write (M) or (L) after a value for a letter in a circle."));
    return {[=]() {
                drawing::GeometricTolerance out{static_cast<drawing::Characteristic>(what->currentIndex()), round->isChecked(), Written(value), {}};
                for (const auto* field : datums) {
                    if (auto letter = Written(field); !letter.empty()) {
                        out.datums.push_back(std::move(letter));
                    }
                }
                return out;
            },
            [=]() { return Written(value).empty() ? Tr("Write the tolerance first.") : QString(); }, []() {}};
}

/// The inputs for the weld on one side of the joint.
struct WeldSide {
    QComboBox* kind = nullptr;
    QLineEdit* size = nullptr;
    QLineEdit* length = nullptr;
    QLineEdit* angle = nullptr;
    QLineEdit* root = nullptr;
    QComboBox* contour = nullptr;
    QLineEdit* finish = nullptr;

    [[nodiscard]] bool IsGroove() const {
        using enum drawing::WeldKind;
        const auto now = static_cast<drawing::WeldKind>(kind->currentIndex());
        return now == Square || now == V || now == Bevel || now == U || now == J || now == FlareV || now == FlareBevel;
    }
    [[nodiscard]] bool HasContour() const { return contour->currentIndex() > 0; }
    [[nodiscard]] drawing::WeldSign Read() const {
        return {static_cast<drawing::WeldKind>(kind->currentIndex()), Written(size), Written(length),
                IsGroove() ? Written(angle) : std::string(), IsGroove() ? Written(root) : std::string(),
                static_cast<drawing::WeldContour>(contour->currentIndex()), HasContour() ? Written(finish) : std::string()};
    }
    void Show(ParameterDialog& panel, bool shown) const {
        for (QWidget* input : std::initializer_list<QWidget*>{kind, size, length, contour}) {
            panel.SetShown(input, shown);
        }
        panel.SetShown(angle, shown && IsGroove());
        panel.SetShown(root, shown && IsGroove());
        panel.SetShown(finish, shown && HasContour());
    }
};

/// `suffix` tells the inputs of the second side from those of the first.
WeldSide AddWeldSide(ParameterDialog& panel, const drawing::WeldSign& sign, const QString& suffix, const QString& kindLabel) {
    WeldSide side;
    side.kind = panel.AddChoice(QStringLiteral("weld") + suffix, kindLabel,
                                {Tr("Fillet"), Tr("Square groove"), Tr("V groove"), Tr("Bevel groove"), Tr("U groove"), Tr("J groove"),
                                 Tr("Flare V groove"), Tr("Flare bevel groove"), Tr("Plug or slot"), Tr("Spot or projection"), Tr("Seam"),
                                 Tr("Back or backing"), Tr("Surfacing"), Tr("Edge")});
    side.kind->setCurrentIndex(static_cast<int>(sign.kind));
    side.size = AddLine(panel, QStringLiteral("size") + suffix, Tr("Size:"), sign.size);
    side.length = AddLine(panel, QStringLiteral("length") + suffix, Tr("Length:"), sign.length);
    side.length->setPlaceholderText(Tr("30, or 30-60 for pieces"));
    side.angle = AddLine(panel, QStringLiteral("angle") + suffix, Tr("Groove angle:"), sign.angle);
    side.root = AddLine(panel, QStringLiteral("root") + suffix, Tr("Root gap:"), sign.root);
    side.contour = panel.AddChoice(QStringLiteral("contour") + suffix, Tr("Surface:"), {Tr("Any"), Tr("Flush"), Tr("Convex"), Tr("Concave")});
    side.contour->setCurrentIndex(static_cast<int>(sign.contour));
    side.finish = AddLine(panel, QStringLiteral("finish") + suffix, Tr("Finished by:"), sign.finish);
    side.finish->setPlaceholderText(Tr("G for grinding"));
    return side;
}

SignForm WeldForm(ParameterDialog& panel, const drawing::Weld& weld) {
    enum Sides { Arrow,
                 Other,
                 BothSame,
                 BothDifferent };
    auto* sides = panel.AddChoice(QStringLiteral("side"), Tr("Side:"),
                                  {Tr("Arrow side"), Tr("Other side"), Tr("Both sides"), Tr("Both sides, different")});
    sides->setCurrentIndex(!weld.other              ? Arrow
                           : !weld.arrow            ? Other
                           : *weld.arrow == *weld.other ? BothSame
                                                        : BothDifferent);
    const auto first = weld.arrow ? *weld.arrow : weld.other.value_or(drawing::WeldSign{});
    const auto one = AddWeldSide(panel, first, {}, Tr("Weld:"));
    const auto two = AddWeldSide(panel, weld.other.value_or(first), QStringLiteral("2"), Tr("Other side:"));
    auto* tail = AddLine(panel, QStringLiteral("tail"), Tr("Process or note:"), weld.tail);
    auto* around = panel.AddCheck(QStringLiteral("allAround"), Tr("All around"), weld.allAround);
    auto* onSite = panel.AddCheck(QStringLiteral("onSite"), Tr("Welded on site"), weld.onSite);
    auto* staggered = panel.AddCheck(QStringLiteral("staggered"), Tr("Staggered pieces"), weld.staggered);
    auto* standard = panel.AddChoice(QStringLiteral("standard"), Tr("Drawn as in:"), {Tr("AWS A2.4"), Tr("ISO 2553")});
    standard->setCurrentIndex(static_cast<int>(weld.standard));
    const auto isBoth = [=]() { return sides->currentIndex() == BothSame || sides->currentIndex() == BothDifferent; };
    return {[=]() {
                drawing::Weld out;
                const auto sign = one.Read();
                out.arrow.reset();
                if (sides->currentIndex() != Other) {
                    out.arrow = sign;
                }
                if (sides->currentIndex() != Arrow) {
                    out.other = sides->currentIndex() == BothDifferent ? two.Read() : sign;
                }
                out.tail = Written(tail);
                out.allAround = around->isChecked();
                out.onSite = onSite->isChecked();
                out.staggered = isBoth() && staggered->isChecked();
                out.standard = static_cast<drawing::WeldStandard>(standard->currentIndex());
                return out;
            },
            []() { return QString(); },
            [=, &panel]() {
                one.Show(panel, true);
                two.Show(panel, sides->currentIndex() == BothDifferent);
                panel.SetShown(staggered, isBoth());
            }};
}

} // namespace

QString SignTitle(const drawing::Sign& sign) {
    if (std::holds_alternative<drawing::Datum>(sign)) {
        return Tr("Datum");
    }
    if (std::holds_alternative<drawing::SurfaceTexture>(sign)) {
        return Tr("Surface Texture");
    }
    if (std::holds_alternative<drawing::GeometricTolerance>(sign)) {
        return Tr("Geometric Tolerance");
    }
    return std::holds_alternative<drawing::Weld>(sign) ? Tr("Weld Symbol") : Tr("Balloon");
}

SignForm AddSignFields(ParameterDialog& panel, const drawing::Sign& sign) {
    SignForm form{[sign]() { return sign; }, []() { return QString(); }, []() {}};
    if (const auto* datum = std::get_if<drawing::Datum>(&sign)) {
        form = DatumForm(panel, *datum);
    } else if (const auto* surface = std::get_if<drawing::SurfaceTexture>(&sign)) {
        form = SurfaceForm(panel, *surface);
    } else if (const auto* tolerance = std::get_if<drawing::GeometricTolerance>(&sign)) {
        form = ToleranceForm(panel, *tolerance);
    } else if (const auto* weld = std::get_if<drawing::Weld>(&sign)) {
        form = WeldForm(panel, *weld);
    }
    form.show();
    return form;
}

} // namespace spark3d::ui::desktop
