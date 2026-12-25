#include "sign_form.hpp"

#include "parameter_dialog.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>

#include <array>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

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

using drawing::Characteristic;

constexpr int kCharacteristics = 14;

QString NameOf(Characteristic what, drawing::DimensionStandard standard) {
    const bool isAsme = standard == drawing::DimensionStandard::Asme;
    const std::array<QString, kCharacteristics> names{Tr("Straightness"), Tr("Flatness"), isAsme ? Tr("Circularity") : Tr("Roundness"), Tr("Cylindricity"),
                           Tr("Profile of a line"), Tr("Profile of a surface"), Tr("Angularity"), Tr("Perpendicularity"),
                           Tr("Parallelism"), Tr("Position"), Tr("Concentricity"), Tr("Symmetry"), Tr("Runout"), Tr("Total runout")};
    return names.at(static_cast<std::size_t>(what));
}

/// The names of what a tolerance limits. ASME calls roundness circularity, and no longer has
/// concentricity and symmetry, so they are only offered where they are in use.
void FillCharacteristics(QComboBox* box, drawing::DimensionStandard standard, std::optional<Characteristic> now) {
    const bool isAsme = standard == drawing::DimensionStandard::Asme;
    for (int i = 0; i < kCharacteristics; ++i) {
        const auto what = static_cast<Characteristic>(i);
        const bool isGone = isAsme && (what == Characteristic::Concentricity || what == Characteristic::Symmetry);
        if (!isGone || now == what) {
            box->addItem(NameOf(what, standard), i);
        }
    }
    if (now) {
        box->setCurrentIndex(box->findData(static_cast<int>(*now)));
    }
}

std::string Joined(const std::vector<std::string>& datums) {
    std::string out;
    for (const auto& datum : datums) {
        out += (out.empty() ? "" : ", ") + datum;
    }
    return out;
}

SignForm ToleranceForm(ParameterDialog& panel, const drawing::GeometricTolerance& tolerance, drawing::DimensionStandard standard) {
    auto* what = panel.AddChoice(QStringLiteral("characteristic"), Tr("Limits:"), {});
    auto* round = panel.AddCheck(QStringLiteral("diameter"), Tr("Round zone (Ø)"), tolerance.diameter);
    auto* value = AddLine(panel, QStringLiteral("value"), Tr("Tolerance:"), tolerance.value);
    std::array<QLineEdit*, 3> datums{};
    const std::array labels{Tr("First datum:"), Tr("Second datum:"), Tr("Third datum:")};
    for (std::size_t i = 0; i < datums.size(); ++i) {
        datums[i] = AddLine(panel, QStringLiteral("datum%1").arg(i + 1), labels[i],
                            i < tolerance.datums.size() ? tolerance.datums[i] : std::string());
    }
    auto* reach = panel.AddChoice(QStringLiteral("reach"), Tr("Goes:"), {Tr("Over this face"), Tr("All around"), Tr("All over the part")});
    const auto second = tolerance.more.empty() ? drawing::ToleranceRow{} : tolerance.more.front();
    constexpr int kNoRow = -2;
    constexpr int kSameSign = -1;
    auto* row = panel.AddChoice(QStringLiteral("secondRow"), Tr("Second row:"), {});
    auto* rowRound = panel.AddCheck(QStringLiteral("secondDiameter"), Tr("Round zone in the second row (Ø)"), second.diameter);
    auto* rowValue = AddLine(panel, QStringLiteral("secondValue"), Tr("Its tolerance:"), second.value);
    auto* rowDatums = AddLine(panel, QStringLiteral("secondDatums"), Tr("Its datums:"), Joined(second.datums));
    rowDatums->setPlaceholderText(QStringLiteral("A, B"));
    {
        const QSignalBlocker quiet(what);
        const QSignalBlocker quietReach(reach);
        const QSignalBlocker quietRow(row);
        FillCharacteristics(what, standard, tolerance.characteristic);
        reach->setCurrentIndex(static_cast<int>(tolerance.reach));
        row->addItem(Tr("None"), kNoRow);
        row->addItem(Tr("Composite, with the same sign"), kSameSign);
        FillCharacteristics(row, standard, second.characteristic);
        if (!second.characteristic) {
            row->setCurrentIndex(tolerance.more.empty() ? 0 : 1);
        }
    }
    panel.AddNote(QStringLiteral("modifierHelp"))
        ->setText(Tr("Letters in a circle: write (M), (L), (P), (F), (T), (U) or (I) after a value, and (M) or (L) after a datum. "
                     "(DP) is the triangle of a dynamic profile, and (TR) the one of a datum that may shift."));
    const auto isProfile = [what]() {
        const auto now = static_cast<Characteristic>(what->currentData().toInt());
        return now == Characteristic::LineProfile || now == Characteristic::SurfaceProfile;
    };
    const auto hasRow = [row]() { return row->currentData().toInt() != kNoRow; };
    return {[=]() {
                drawing::GeometricTolerance out{static_cast<Characteristic>(what->currentData().toInt()), round->isChecked(), Written(value), {}};
                for (const auto* field : datums) {
                    if (auto letter = Written(field); !letter.empty()) {
                        out.datums.push_back(std::move(letter));
                    }
                }
                if (isProfile()) {
                    out.reach = static_cast<drawing::ToleranceReach>(reach->currentIndex());
                }
                if (hasRow()) {
                    drawing::ToleranceRow next{std::nullopt, rowRound->isChecked(), Written(rowValue), {}};
                    if (const int sign = row->currentData().toInt(); sign != kSameSign) {
                        next.characteristic = static_cast<Characteristic>(sign);
                    }
                    for (const auto& letter : rowDatums->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                        if (const auto name = letter.trimmed(); !name.isEmpty()) {
                            next.datums.push_back(name.toStdString());
                        }
                    }
                    out.more.push_back(std::move(next));
                    if (tolerance.more.size() > 1) { // Rows that came with a file and have no inputs here
                        out.more.insert(out.more.end(), tolerance.more.begin() + 1, tolerance.more.end());
                    }
                }
                return out;
            },
            [=]() { return Written(value).empty() || (hasRow() && Written(rowValue).empty()) ? Tr("Write the tolerance first.") : QString(); },
            [=, &panel]() {
                panel.SetShown(reach, isProfile());
                for (QWidget* input : std::initializer_list<QWidget*>{rowRound, rowValue, rowDatums}) {
                    panel.SetShown(input, hasRow());
                }
            }};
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
    const auto before = drawing::SplitTail(weld.tail);
    auto* tail = AddLine(panel, QStringLiteral("tail"), Tr("Process or note:"), before.text);
    auto* places = panel.AddCount(QStringLiteral("places"), Tr("Places:"), before.places, 1, 9999);
    places->setToolTip(Tr("How many equal welds this symbol stands for. The Weld Table counts all of them"));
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
                auto note = drawing::SplitTail(Written(tail));
                if (note.places == 1) { // Unless the note was typed with its number
                    note.places = places->value();
                }
                out.tail = drawing::JoinTail(note);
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

QString CharacteristicTitle(Characteristic what, drawing::DimensionStandard standard) { return NameOf(what, standard); }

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
    if (std::holds_alternative<drawing::OwnSign>(sign)) {
        return Tr("Symbol");
    }
    return std::holds_alternative<drawing::Weld>(sign) ? Tr("Weld Symbol") : Tr("Balloon");
}

SignForm AddSignFields(ParameterDialog& panel, const drawing::Sign& sign, drawing::DimensionStandard standard) {
    SignForm form{[sign]() { return sign; }, []() { return QString(); }, []() {}};
    if (const auto* datum = std::get_if<drawing::Datum>(&sign)) {
        form = DatumForm(panel, *datum);
    } else if (const auto* surface = std::get_if<drawing::SurfaceTexture>(&sign)) {
        form = SurfaceForm(panel, *surface);
    } else if (const auto* tolerance = std::get_if<drawing::GeometricTolerance>(&sign)) {
        form = ToleranceForm(panel, *tolerance, standard);
    } else if (const auto* weld = std::get_if<drawing::Weld>(&sign)) {
        form = WeldForm(panel, *weld);
    }
    form.show();
    return form;
}

} // namespace spark3d::ui::desktop
