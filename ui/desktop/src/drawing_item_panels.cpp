// The panels for dimensions, notes and symbols of a drawing.
#include "drawing_item_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "parameter_dialog.hpp"
#include "sign_form.hpp"
#include "workspace_commands.hpp"
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/feature_notes.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;
using drawing::ToleranceKind;

void DrawingItemCommands::OnEditDrawingItem(int id) {
    ParameterDialog::RunCommand(&workspace_, [this, id]() {
        const auto& sheet = workspace_.drawingCanvas_->CurrentSheet();
        if (id == 0) {
            workspace_.commands_->sheets.OnSheetSetup();
        } else if (drawing::FindView(sheet, id)) {
            workspace_.commands_->views.EditDrawingView(id);
        } else if (drawing::FindDimension(sheet, id)) {
            EditDrawingDimension(id);
        } else if (const auto* note = drawing::FindNote(sheet, id)) {
            EditDrawingNote(*note);
        } else if (const auto* symbol = drawing::FindSymbol(sheet, id)) {
            EditDrawingSymbol(*symbol);
        } else if (const auto* table = drawing::FindTable(sheet, id)) {
            if (table->kind == drawing::TableKind::Revisions) {
                workspace_.commands_->tables.OnRevisionTable();
            } else if (table->kind == drawing::TableKind::Harness) {
                workspace_.commands_->tables.EditHarnessScale(id);
            } else if (table->kind == drawing::TableKind::Custom) {
                workspace_.commands_->tables.EditCustomTable(id);
            } else if (table->kind == drawing::TableKind::Parts) {
                workspace_.commands_->tables.EditPartsList(id);
            } else {
                emit workspace_.StatusMessage(tr("This table follows the model. Drag it to move it."));
            }
        } else if (drawing::FindMagnet(sheet, id)) {
            workspace_.commands_->symbols.EditMagneticLine(id);
        } else if (drawing::FindSketch(sheet, id)) {
            EditDrawingSketch(id);
        } else if (drawing::FindPicture(sheet, id)) {
            EditDrawingPicture(id);
        } else if (drawing::FindCenter(sheet, id)) {
            emit workspace_.StatusMessage(tr("This line follows the model. Press Delete to remove it."));
        }
    });
}

void DrawingItemCommands::EditDrawingDimension(int id) {
    const auto old = *drawing::FindDimension(workspace_.drawingCanvas_->CurrentSheet(), id);
    const auto geometry = [&]() {
        const auto& sheet = workspace_.drawingCanvas_->CurrentSheet();
        return workspace_.drawingCanvas_->CurrentModel().Geometry(sheet, *drawing::FindView(sheet, old.view));
    }();
    ParameterDialog panel(tr("Edit Dimension"), &workspace_);
    std::vector<std::pair<int, std::string>> styles;
    for (const auto& style : workspace_.drawing_.Get().styles.dimensions) {
        styles.emplace_back(style.id, style.name);
    }
    // A size that the part was made with changes the part.
    const std::string sizeId = drawing::ModelSizeOf(old);
    const int source = [&]() {
        const auto& sheet = workspace_.drawingCanvas_->CurrentSheet();
        return drawing::SourceOf(sheet, *drawing::FindView(sheet, old.view));
    }();
    SizeInPart size;
    ValueBox* inPart = nullptr;
    if (!sizeId.empty()) {
        if (const QString problem = WithDrawnDocument(source, [&]() { size = SizeOfPart(sizeId); }); !problem.isEmpty()) {
            size.problem = problem;
        }
        if (size.problem.isEmpty()) {
            panel.SetEvaluator({[this, source](const QString& formula) {
                std::optional<double> value;
                static_cast<void>(WithDrawnDocument(source, [&]() { value = workspace_.FormulaEvaluator()(formula); }));
                return value;
            }, [this, source](std::string_view name) {
                auto kind = document::ValueKind::Length;
                static_cast<void>(WithDrawnDocument(source, [&]() { kind = workspace_.FormulaEvaluator().KindOf()(name); }));
                return kind;
            }});
            const QString label = tr("Size in %1:").arg(size.feature);
            constexpr double kMost = 1.0e5;
            inPart = old.kind == drawing::DimensionKind::Angle ? panel.AddAngle(QStringLiteral("inPart"), label, size.value, 0.01, 179.99)
                                                               : panel.AddLength(QStringLiteral("inPart"), label, size.value, 0.001, kMost);
            if (!size.formula.isEmpty()) {
                inPart->SetFormula(size.formula);
            }
            inPart->setToolTip(tr("Changes the part itself. The drawing follows."));
        } else {
            panel.AddNote(QStringLiteral("inPartNote"))->setText(size.problem);
        }
    }
    // A circle can be measured in several ways, and a distance can go to its center or to one of its sides.
    using Kind = drawing::DimensionKind;
    using End = drawing::AnchorKind;
    static constexpr Kind kRound[] = {Kind::Diameter, Kind::Radius, Kind::ArcLength};
    QComboBox* round = nullptr;
    QCheckBox* jog = nullptr;
    if (drawing::IsRound(old.kind)) {
        round = panel.AddChoice(QStringLiteral("round"), tr("Shows:"), {tr("Diameter"), tr("Radius"), tr("Length of the arc")});
        round->setCurrentIndex(old.kind == Kind::Diameter ? 0 : old.kind == Kind::Radius ? 1 : 2);
        jog = panel.AddCheck(QStringLiteral("jog"), tr("Folded line, for a center that is far away"), old.jog);
    }
    static constexpr End kEnds[] = {End::Center, End::Nearest, End::Farthest};
    std::array<QComboBox*, 2> ends{};
    if (old.kind == Kind::Horizontal || old.kind == Kind::Vertical || old.kind == Kind::Aligned) {
        for (std::size_t i = 0; i < 2 && old.anchors.size() == 2; ++i) {
            const auto now = std::find(std::begin(kEnds), std::end(kEnds), old.anchors[i].kind);
            if (now != std::end(kEnds) && drawing::IsOnCircle(*geometry, old.anchors[i])) {
                ends[i] = panel.AddChoice(QStringLiteral("end%1").arg(i + 1), i == 0 ? tr("From the circle's:") : tr("To the circle's:"),
                                          {tr("Center"), tr("Nearest side"), tr("Farthest side")});
                ends[i]->setCurrentIndex(static_cast<int>(now - std::begin(kEnds)));
            }
        }
    }
    auto* gaps = drawing::IsRound(old.kind) || old.kind == Kind::Angle
                     ? nullptr
                     : panel.AddCheck(QStringLiteral("clear"), tr("Gaps where its lines cross other dimensions"), old.clear);
    auto* prefix = panel.AddText(QStringLiteral("prefix"), tr("Text before:"), QString::fromStdString(old.prefix));
    if (!drawing::IsRound(old.kind) && old.kind != Kind::Angle) {
        auto* diameter = panel.AddButton(QStringLiteral("diameterSign"), tr("\u00d8 before the size"));
        diameter->setToolTip(tr("Says that the size is a diameter. A second click takes the sign away."));
        connect(diameter, &QPushButton::clicked, &panel, [prefix]() {
            const QString sign(QChar(0x00d8));
            const QString text = prefix->text();
            prefix->setText(text.contains(sign) ? QString(text).remove(sign) : text + sign);
        });
    }
    auto* suffix = panel.AddText(QStringLiteral("suffix"), tr("Text after:"), QString::fromStdString(old.suffix));
    for (auto* text : {prefix, suffix}) {
        text->setToolTip(tr("ASME signs: (CB) counterbore, (CS) countersink, (SF) spotface, (DEEP) depth, (SQ) square, (ST) statistical "
                            "tolerance, (CF) continuous feature, (E) and other letters in a circle. Write a count as 4X."));
    }
    auto* style = AddStyleChoice(panel, styles, old.style);
    auto* decimals = panel.AddCount(QStringLiteral("decimals"), tr("Decimals:"), old.decimals, 0, 6);
    connect(style, &QComboBox::currentIndexChanged, &panel, [&]() {
        decimals->setValue(drawing::DimensionStyleOf(workspace_.drawing_.Get().styles, style->currentData().toInt()).decimals);
    });
    auto* tolerance = panel.AddChoice(QStringLiteral("tolerance"), tr("Tolerance:"),
                                      {tr("None"), tr("Symmetric (±)"), tr("Upper and lower"), tr("Limits")});
    tolerance->setCurrentIndex(static_cast<int>(old.tolerance));
    const bool isAngle = old.kind == drawing::DimensionKind::Angle;
    const auto add = [&](const QString& name, const QString& label, double value) {
        return isAngle ? panel.AddAngle(name, label, value, -1000.0, 1000.0) : panel.AddLength(name, label, value, -1000.0, 1000.0);
    };
    auto* upper = add(QStringLiteral("upper"), tr("Upper:"), old.upper);
    auto* lower = add(QStringLiteral("lower"), tr("Lower:"), old.lower);
    auto* meaning = panel.AddChoice(QStringLiteral("meaning"), tr("Meaning:"),
                                    {tr("Size to keep"), tr("Exact, in a box"), tr("Reference, in brackets")});
    meaning->setCurrentIndex(old.basic ? 1 : old.reference ? 2 : 0);
    const auto change = [&](Drawing&, Sheet& sheet) {
        auto& d = *drawing::FindDimension(sheet, id);
        d.prefix = prefix->text().toStdString();
        if (round) {
            const auto sign = [](Kind kind) { return std::string(kind == Kind::Diameter ? "\u00d8" : kind == Kind::Radius ? "R" : ""); };
            d.kind = kRound[static_cast<std::size_t>(std::max(0, round->currentIndex()))];
            if (d.kind != old.kind && d.prefix == sign(old.kind)) {
                d.prefix = sign(d.kind);
            }
            d.jog = jog->isChecked() && d.kind == Kind::Radius;
        }
        for (std::size_t i = 0; i < 2; ++i) {
            if (ends[i]) {
                d.anchors[i].kind = kEnds[static_cast<std::size_t>(std::max(0, ends[i]->currentIndex()))];
            }
        }
        d.clear = gaps && gaps->isChecked();
        d.suffix = suffix->text().toStdString();
        d.style = style->currentData().toInt();
        d.decimals = decimals->value();
        d.tolerance = static_cast<ToleranceKind>(tolerance->currentIndex());
        d.upper = upper->value();
        d.lower = lower->value();
        d.basic = meaning->currentIndex() == 1;
        d.reference = meaning->currentIndex() == 2;
        if (d.basic || d.reference) {
            d.tolerance = ToleranceKind::None;
        }
    };
    const auto show = [&]() {
        const auto kind = meaning->currentIndex() == 0 ? static_cast<ToleranceKind>(tolerance->currentIndex()) : ToleranceKind::None;
        panel.SetShown(tolerance, meaning->currentIndex() == 0);
        if (jog) {
            panel.SetShown(jog, round->currentIndex() == 1);
        }
        panel.SetShown(upper, kind != ToleranceKind::None);
        panel.SetShown(lower, kind == ToleranceKind::Deviation || kind == ToleranceKind::Limits);
    };
    show();
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        show();
        Drawing next = workspace_.drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex())]);
        workspace_.drawingCanvas_->SetPreview(std::move(next));
    });
    panel.SetCheck([&]() {
        const auto kind = meaning->currentIndex() == 0 ? static_cast<ToleranceKind>(tolerance->currentIndex()) : ToleranceKind::None;
        const bool hasBoth = kind == ToleranceKind::Deviation || kind == ToleranceKind::Limits;
        return hasBoth && lower->value() > upper->value()                 ? tr("The upper value must not be below the lower one.")
               : kind == ToleranceKind::Symmetric && upper->value() < 0.0 ? tr("The tolerance must not be negative.")
                                                                          : QString();
    });
    workspace_.drawingCanvas_->SetPreview(workspace_.drawing_.Get()); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel.Run();
    workspace_.drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        workspace_.drawingCanvas_->Edit(tr("Edit Dimension"), change);
        if (inPart && (inPart->Formula() != size.formula || (size.formula.isEmpty() && std::abs(inPart->value() - size.value) > 1.0e-9))) {
            static_cast<void>(ChangeSizeOfPart(source, sizeId, inPart->value(), inPart->Formula()));
        }
    }
}

void DrawingItemCommands::EditDrawingNote(drawing::Note note) {
    const bool isMeasured = note.kind != drawing::NoteKind::Text;
    ParameterDialog panel(note.id == 0 ? tr("Text") : isMeasured ? tr("Edit Note")
                                                                 : tr("Edit Text"),
                          &workspace_);
    auto* text = panel.AddLines(QStringLiteral("text"), tr("Text:"), QString::fromStdString(note.text));
    if (isMeasured) {
        panel.AddNote(QStringLiteral("measuredHelp"))->setText(tr("%1 stands for the size, which follows the model. Write around it.").arg(QString::fromLatin1(drawing::kMeasuredText)));
    }
    std::vector<std::pair<int, std::string>> styles;
    for (const auto& each : workspace_.drawing_.Get().styles.texts) {
        styles.emplace_back(each.id, each.name);
    }
    auto* style = AddStyleChoice(panel, styles, note.style);
    const auto heightOfStyle = [&]() { return drawing::TextStyleOf(workspace_.drawing_.Get().styles, style->currentData().toInt()).height; };
    auto* height = panel.AddLength(QStringLiteral("height"), tr("Letter height:"), note.height > 0.0 ? note.height : heightOfStyle(), 1.0, 50.0);
    connect(style, &QComboBox::currentIndexChanged, &panel, [&]() { height->setValue(heightOfStyle()); });
    text->setFocus();
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        note.text = text->toPlainText().trimmed().toStdString();
        note.style = style->currentData().toInt();
        note.height = std::abs(height->value() - heightOfStyle()) < 1.0e-4 ? 0.0 : height->value(); // 0 follows the style from now on.
        if (note.id == 0) {
            workspace_.drawingCanvas_->Stick(sheet, drawing::AddNote(drawing, sheet, note));
        } else {
            *drawing::FindNote(sheet, note.id) = note;
        }
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        Drawing next = workspace_.drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex())]);
        workspace_.drawingCanvas_->SetPreview(std::move(next));
    });
    panel.SetCheck([&]() { return text->toPlainText().trimmed().isEmpty() ? tr("Write the text first.") : QString(); });
    workspace_.drawingCanvas_->SetPreview(workspace_.drawing_.Get()); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel.Run();
    workspace_.drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        workspace_.drawingCanvas_->Edit(tr("Text"), change);
    }
}

void DrawingItemCommands::EditDrawingSymbol(drawing::Symbol symbol) {
    if (std::holds_alternative<drawing::Balloon>(symbol.sign)) {
        workspace_.commands_->symbols.EditBalloon(symbol);
        return;
    }
    if (std::holds_alternative<drawing::OwnSign>(symbol.sign)) {
        workspace_.commands_->symbols.EditOwnSign(symbol);
        return;
    }
    const QString title = SignTitle(symbol.sign);
    ParameterDialog panel(title, &workspace_);
    const auto form = AddSignFields(panel, symbol.sign, workspace_.drawing_.Get().standard);
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        symbol.sign = form.read();
        if (symbol.id == 0) {
            workspace_.drawingCanvas_->Stick(sheet, drawing::AddSymbol(drawing, sheet, symbol));
        } else {
            *drawing::FindSymbol(sheet, symbol.id) = symbol;
        }
    };
    const auto preview = [&]() {
        form.show();
        Drawing next = workspace_.drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex())]);
        workspace_.drawingCanvas_->SetPreview(std::move(next)); // Nothing else changes the sheet while the panel is open.
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    panel.SetCheck(form.check);
    preview();
    const bool accepted = panel.Run();
    workspace_.drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        workspace_.drawingCanvas_->Edit(title, change);
    }
}

} // namespace spark3d::ui::desktop
