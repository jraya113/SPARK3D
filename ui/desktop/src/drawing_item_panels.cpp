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

/// The panel of a dimension of a drawing
class DimensionEditing {
public:
    DimensionEditing(DrawingItemCommands& workspace, int id, const drawing::Dimension& old,
                     const std::shared_ptr<const drawing::ViewGeometry>& geometry)
        : workspace_(workspace), id_(id), old_(old), geometry_(geometry) {}

    void Run();

private:
    // A circle can be measured in several ways, and a distance can go to its center or to one of its sides.
    using Kind = drawing::DimensionKind;

    using End = drawing::AnchorKind;

    static constexpr Kind kRound[] = {Kind::Diameter, Kind::Radius, Kind::ArcLength};

    static constexpr End kEnds[] = {End::Center, End::Nearest, End::Farthest};

    void AskSize();
    void AskShape();
    void AskTexts();
    void Change(Drawing&, Sheet& sheet);
    void Show();

    DrawingItemCommands& workspace_;
    int id_;
    const drawing::Dimension& old_;
    const std::shared_ptr<const drawing::ViewGeometry>& geometry_;
    ParameterDialog panel_{DrawingItemCommands::tr("Edit Dimension"), &workspace_.workspace_};
    std::vector<std::pair<int, std::string>> styles_;
    std::string sizeId_;
    int source_ = 0;
    DrawingItemCommands::SizeInPart size_;
    ValueBox* inPart_ = nullptr;
    QComboBox* round_ = nullptr;
    QCheckBox* jog_ = nullptr;
    std::array<QComboBox*, 2> ends_{};
    QCheckBox* gaps_ = nullptr;
    QLineEdit* prefix_ = nullptr;
    QLineEdit* suffix_ = nullptr;
    QComboBox* style_ = nullptr;
    QSpinBox* decimals_ = nullptr;
    QComboBox* tolerance_ = nullptr;
    ValueBox* upper_ = nullptr;
    ValueBox* lower_ = nullptr;
    QComboBox* meaning_ = nullptr;
};

void DimensionEditing::Run() {
    for (const auto& style : workspace_.workspace_.drawing_.Get().styles.dimensions) {
        styles_.emplace_back(style.id, style.name);
    }
    // A size that the part was made with changes the part.
    sizeId_ = drawing::ModelSizeOf(old_);
    source_ = [&]() {
        const auto& sheet = workspace_.workspace_.drawingCanvas_->CurrentSheet();
        return drawing::SourceOf(sheet, *drawing::FindView(sheet, old_.view));
    }();
    AskSize();
    AskShape();
    AskTexts();
    Show();
    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [&]() {
        Show();
        Drawing next = workspace_.workspace_.drawing_.Get();
        Change(next, next.sheets[static_cast<std::size_t>(workspace_.workspace_.drawingCanvas_->SheetIndex())]);
        workspace_.workspace_.drawingCanvas_->SetPreview(std::move(next));
    });
    panel_.SetCheck([&]() {
        const auto kind = meaning_->currentIndex() == 0 ? static_cast<ToleranceKind>(tolerance_->currentIndex()) : ToleranceKind::None;
        const bool hasBoth = kind == ToleranceKind::Deviation || kind == ToleranceKind::Limits;
        return hasBoth && lower_->value() > upper_->value()
                   ? DrawingItemCommands::tr("The upper value must not be below the lower one.")
               : kind == ToleranceKind::Symmetric && upper_->value() < 0.0
                   ? DrawingItemCommands::tr("The tolerance must not be negative.")
                   : QString();
    });
    workspace_.workspace_.drawingCanvas_->SetPreview(workspace_.workspace_.drawing_.Get()); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel_.Run();
    workspace_.workspace_.drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        workspace_.workspace_.drawingCanvas_->Edit(DrawingItemCommands::tr("Edit Dimension"),
                                                   [this](Drawing& drawing, Sheet& sheet) { Change(drawing, sheet); });
        if (inPart_ && (inPart_->Formula() != size_.formula || (size_.formula.isEmpty() && std::abs(inPart_->value() - size_.value) > 1.0e-9))) {
            static_cast<void>(workspace_.ChangeSizeOfPart(source_, sizeId_, inPart_->value(), inPart_->Formula()));
        }
    }
}

void DimensionEditing::AskSize() {
    if (!sizeId_.empty()) {
        if (const QString problem = workspace_.WithDrawnDocument(source_, [&]() { size_ = workspace_.SizeOfPart(sizeId_); }); !problem.isEmpty()) {
            size_.problem = problem;
        }
        if (size_.problem.isEmpty()) {
            panel_.SetEvaluator({[this, source = source_](const QString& formula) {
                                     std::optional<double> value;
                                     static_cast<void>(workspace_.WithDrawnDocument(
                                         source, [&]() { value = workspace_.workspace_.FormulaEvaluator()(formula); }));
                                     return value;
                                 },
                                 [this, source = source_](std::string_view name) {
                                     auto kind = document::ValueKind::Length;
                                     static_cast<void>(workspace_.WithDrawnDocument(
                                         source, [&]() { kind = workspace_.workspace_.FormulaEvaluator().KindOf()(name); }));
                                     return kind;
                                 }});
            const QString label = DrawingItemCommands::tr("Size in %1:").arg(size_.feature);
            constexpr double kMost = 1.0e5;
            inPart_ = old_.kind == drawing::DimensionKind::Angle ? panel_.AddAngle(QStringLiteral("inPart"), label, size_.value, 0.01, 179.99)
                                                                 : panel_.AddLength(QStringLiteral("inPart"), label, size_.value, 0.001, kMost);
            if (!size_.formula.isEmpty()) {
                inPart_->SetFormula(size_.formula);
            }
            inPart_->setToolTip(DrawingItemCommands::tr("Changes the part itself. The drawing follows."));
        } else {
            panel_.AddNote(QStringLiteral("inPartNote"))->setText(size_.problem);
        }
    }
}

void DimensionEditing::AskShape() {
    if (drawing::IsRound(old_.kind)) {
        round_ = panel_.AddChoice(QStringLiteral("round"), DrawingItemCommands::tr("Shows:"),
                                  {DrawingItemCommands::tr("Diameter"), DrawingItemCommands::tr("Radius"),
                                   DrawingItemCommands::tr("Length of the arc")});
        round_->setCurrentIndex(old_.kind == Kind::Diameter ? 0 : old_.kind == Kind::Radius ? 1
                                                                                            : 2);
        jog_ = panel_.AddCheck(QStringLiteral("jog"), DrawingItemCommands::tr("Folded line, for a center that is far away"), old_.jog);
    }
    if (old_.kind == Kind::Horizontal || old_.kind == Kind::Vertical || old_.kind == Kind::Aligned) {
        for (std::size_t i = 0; i < 2 && old_.anchors.size() == 2; ++i) {
            const auto now = std::find(std::begin(kEnds), std::end(kEnds), old_.anchors[i].kind);
            if (now != std::end(kEnds) && drawing::IsOnCircle(*geometry_, old_.anchors[i])) {
                ends_[i] = panel_.AddChoice(
                    QStringLiteral("end%1").arg(i + 1),
                    i == 0 ? DrawingItemCommands::tr("From the circle's:") : DrawingItemCommands::tr("To the circle's:"),
                    {DrawingItemCommands::tr("Center"), DrawingItemCommands::tr("Nearest side"),
                     DrawingItemCommands::tr("Farthest side")});
                ends_[i]->setCurrentIndex(static_cast<int>(now - std::begin(kEnds)));
            }
        }
    }
    gaps_ = drawing::IsRound(old_.kind) || old_.kind == Kind::Angle
                ? nullptr
                : panel_.AddCheck(QStringLiteral("clear"), DrawingItemCommands::tr("Gaps where its lines cross other dimensions"), old_.clear);
}

void DimensionEditing::AskTexts() {
    prefix_ = panel_.AddText(QStringLiteral("prefix"), DrawingItemCommands::tr("Text before:"), QString::fromStdString(old_.prefix));
    if (!drawing::IsRound(old_.kind) && old_.kind != Kind::Angle) {
        auto* diameter = panel_.AddButton(QStringLiteral("diameterSign"), DrawingItemCommands::tr("\u00d8 before the size"));
        diameter->setToolTip(DrawingItemCommands::tr("Says that the size is a diameter. A second click takes the sign away."));
        QObject::connect(diameter, &QPushButton::clicked, &panel_, [this, prefix = prefix_]() {
            const QString sign(QChar(0x00d8));
            const QString text = prefix->text();
            prefix->setText(text.contains(sign) ? QString(text).remove(sign) : text + sign);
        });
    }
    suffix_ = panel_.AddText(QStringLiteral("suffix"), DrawingItemCommands::tr("Text after:"), QString::fromStdString(old_.suffix));
    for (auto* text : {prefix_, suffix_}) {
        text->setToolTip(DrawingItemCommands::tr(
            "ASME signs: (CB) counterbore, (CS) countersink, (SF) spotface, (DEEP) depth, (SQ) square, (ST) statistical "
            "tolerance, (CF) continuous feature, (E) and other letters in a circle. Write a count as 4X."));
    }
    style_ = AddStyleChoice(panel_, styles_, old_.style);
    decimals_ = panel_.AddCount(QStringLiteral("decimals"), DrawingItemCommands::tr("Decimals:"), old_.decimals, 0, 6);
    QObject::connect(style_, &QComboBox::currentIndexChanged, &panel_, [&]() {
        decimals_->setValue(drawing::DimensionStyleOf(workspace_.workspace_.drawing_.Get().styles, style_->currentData().toInt()).decimals);
    });
    tolerance_ = panel_.AddChoice(QStringLiteral("tolerance"), DrawingItemCommands::tr("Tolerance:"),
                                  {DrawingItemCommands::tr("None"), DrawingItemCommands::tr("Symmetric (±)"),
                                   DrawingItemCommands::tr("Upper and lower"), DrawingItemCommands::tr("Limits")});
    tolerance_->setCurrentIndex(static_cast<int>(old_.tolerance));
    const bool isAngle = old_.kind == drawing::DimensionKind::Angle;
    const auto add = [&](const QString& name, const QString& label, double value) {
        return isAngle ? panel_.AddAngle(name, label, value, -1000.0, 1000.0) : panel_.AddLength(name, label, value, -1000.0, 1000.0);
    };
    upper_ = add(QStringLiteral("upper"), DrawingItemCommands::tr("Upper:"), old_.upper);
    lower_ = add(QStringLiteral("lower"), DrawingItemCommands::tr("Lower:"), old_.lower);
    meaning_ = panel_.AddChoice(QStringLiteral("meaning"), DrawingItemCommands::tr("Meaning:"),
                                {DrawingItemCommands::tr("Size to keep"), DrawingItemCommands::tr("Exact, in a box"),
                                 DrawingItemCommands::tr("Reference, in brackets")});
    meaning_->setCurrentIndex(old_.basic ? 1 : old_.reference ? 2
                                                              : 0);
}

void DimensionEditing::Change(Drawing&, Sheet& sheet) {
    auto& d = *drawing::FindDimension(sheet, id_);
    d.prefix = prefix_->text().toStdString();
    if (round_) {
        const auto sign = [](Kind kind) { return std::string(kind == Kind::Diameter ? "\u00d8" : kind == Kind::Radius ? "R"
                                                                                                                      : ""); };
        d.kind = kRound[static_cast<std::size_t>(std::max(0, round_->currentIndex()))];
        if (d.kind != old_.kind && d.prefix == sign(old_.kind)) {
            d.prefix = sign(d.kind);
        }
        d.jog = jog_->isChecked() && d.kind == Kind::Radius;
    }
    for (std::size_t i = 0; i < 2; ++i) {
        if (ends_[i]) {
            d.anchors[i].kind = kEnds[static_cast<std::size_t>(std::max(0, ends_[i]->currentIndex()))];
        }
    }
    d.clear = gaps_ && gaps_->isChecked();
    d.suffix = suffix_->text().toStdString();
    d.style = style_->currentData().toInt();
    d.decimals = decimals_->value();
    d.tolerance = static_cast<ToleranceKind>(tolerance_->currentIndex());
    d.upper = upper_->value();
    d.lower = lower_->value();
    d.basic = meaning_->currentIndex() == 1;
    d.reference = meaning_->currentIndex() == 2;
    if (d.basic || d.reference) {
        d.tolerance = ToleranceKind::None;
    }
}

void DimensionEditing::Show() {
    const auto kind = meaning_->currentIndex() == 0 ? static_cast<ToleranceKind>(tolerance_->currentIndex()) : ToleranceKind::None;
    panel_.SetShown(tolerance_, meaning_->currentIndex() == 0);
    if (jog_) {
        panel_.SetShown(jog_, round_->currentIndex() == 1);
    }
    panel_.SetShown(upper_, kind != ToleranceKind::None);
    panel_.SetShown(lower_, kind == ToleranceKind::Deviation || kind == ToleranceKind::Limits);
}

void DrawingItemCommands::EditDrawingDimension(int id) {
    const auto old = *drawing::FindDimension(workspace_.drawingCanvas_->CurrentSheet(), id);
    const auto geometry = [&]() {
        const auto& sheet = workspace_.drawingCanvas_->CurrentSheet();
        return workspace_.drawingCanvas_->CurrentModel().Geometry(sheet, *drawing::FindView(sheet, old.view));
    }();
    DimensionEditing(*this, id, old, geometry).Run();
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
