// The sheets of a drawing.
#include "drawing_sheet_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_command_parts.hpp"
#include "drawing_file_models.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/drawing/template.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QTabBar>

#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using drawing::Drawing;
using drawing::Sheet;

// --- Sheets ---

void DrawingSheetCommands::OnNewSheet() {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->Edit(tr("New Sheet"), [](Drawing& drawing, Sheet&) { drawing::AddSheet(drawing); });
    workspace_.sheetTabs_->setCurrentIndex(workspace_.sheetTabs_->count() - 1);
    workspace_.drawingCanvas_->FitAll();
}

void DrawingSheetCommands::OnDeleteSheet() {
    if (workspace_.drawing_.Get().sheets.size() < 2) {
        return;
    }
    const auto index = workspace_.drawingCanvas_->SheetIndex();
    workspace_.drawingCanvas_->Edit(tr("Delete Sheet"), [index](Drawing& drawing, Sheet&) { drawing.sheets.erase(drawing.sheets.begin() + index); });
}

void DrawingSheetCommands::OnSheetSetup() { EditSheet(true); }

void DrawingSheetCommands::OnEditSheet() { EditSheet(false); }

/// The panel of a sheet of a drawing
class SheetPanel {
public:
    SheetPanel(DrawingSheetCommands& workspace, bool withDrawing, const Drawing& old, const Sheet& sheet,
               const drawing::DocumentInfo& info, const drawing::Model& model)
        : workspace_(workspace), withDrawing_(withDrawing), old_(old), sheet_(sheet), info_(info), model_(model) {}

    void Run();

private:
    void BuildPanel();
    void Change(Drawing& drawing, Sheet& shown);

    DrawingSheetCommands& workspace_;
    bool withDrawing_;
    const Drawing& old_;
    const Sheet& sheet_;
    const drawing::DocumentInfo& info_;
    const drawing::Model& model_;
    QString command_;
    ParameterDialog panel_{command_, &workspace_.workspace_};
    QLineEdit* name_ = nullptr;
    std::vector<drawing::SheetSize> papers_;
    QComboBox* size_ = nullptr;
    QComboBox* way_ = nullptr;
    QComboBox* corner_ = nullptr;
    QLineEdit* ownRevision_ = nullptr;
    QCheckBox* uncounted_ = nullptr;
    QCheckBox* unprinted_ = nullptr;
    QComboBox* projection_ = nullptr;
    QComboBox* standard_ = nullptr;
    QCheckBox* zones_ = nullptr;
    QLineEdit* title_ = nullptr;
    QLineEdit* number_ = nullptr;
    QLineEdit* author_ = nullptr;
    QLineEdit* revision_ = nullptr;
    QLineEdit* date_ = nullptr;
    QLineEdit* tolerances_ = nullptr;
    std::vector<std::pair<std::string, QLineEdit*>> others_;
};

void SheetPanel::Run() {
    BuildPanel();

    if (!withDrawing_) {
        for (QWidget* shared : std::initializer_list<QWidget*>{projection_, standard_, zones_, title_, number_, author_,
                                                               revision_, date_, tolerances_}) {
            panel_.SetShown(shared, false);
        }
        for (const auto& [own, line] : others_) {
            panel_.SetShown(line, false);
        }
    }

    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [&]() {
        Drawing next = workspace_.workspace_.drawing_.Get();
        Change(next, next.sheets[static_cast<std::size_t>(workspace_.workspace_.drawingCanvas_->SheetIndex())]);
        workspace_.workspace_.drawingCanvas_->SetPreview(std::move(next));
    });
    workspace_.workspace_.drawingCanvas_->SetPreview(workspace_.workspace_.drawing_.Get()); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel_.Run();
    workspace_.workspace_.drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        workspace_.workspace_.drawingCanvas_->Edit(command_, [this](Drawing& drawing, Sheet& shown) { Change(drawing, shown); });
    }
}

void SheetPanel::BuildPanel() {
    command_ = withDrawing_ ? DrawingSheetCommands::tr("Sheet Setup") : DrawingSheetCommands::tr("Edit Sheet");
    name_ = panel_.AddText(QStringLiteral("sheetName"), DrawingSheetCommands::tr("Sheet name:"), QString::fromStdString(sheet_.name));
    QStringList sizes;
    int current = -1;
    for (const auto& size : drawing::kSheetSizes) {
        const auto isPaper = [&](double width, double height) { return std::abs(size.width - width) < 0.01 && std::abs(size.height - height) < 0.01; };
        if (size.width < size.height) {
            continue; // Portrait is a choice of its own.
        }
        if (isPaper(sheet_.width, sheet_.height) || isPaper(sheet_.height, sheet_.width)) {
            current = static_cast<int>(papers_.size());
        }
        papers_.push_back(size);
        sizes << QString::fromLatin1(size.name);
    }
    size_ = panel_.AddChoice(QStringLiteral("sheetSize"), DrawingSheetCommands::tr("Paper:"), sizes);
    size_->setCurrentIndex(current);
    way_ = panel_.AddChoice(QStringLiteral("paperOrientation"), DrawingSheetCommands::tr("Orientation:"),
                            {DrawingSheetCommands::tr("Landscape"), DrawingSheetCommands::tr("Portrait")});
    way_->setCurrentIndex(sheet_.height > sheet_.width ? 1 : 0);
    corner_ = panel_.AddChoice(QStringLiteral("blockCorner"), DrawingSheetCommands::tr("Title block:"),
                               {DrawingSheetCommands::tr("Lower right"), DrawingSheetCommands::tr("Lower left"),
                                DrawingSheetCommands::tr("Upper right"), DrawingSheetCommands::tr("Upper left")});
    corner_->setCurrentIndex(static_cast<int>(sheet_.corner));
    ownRevision_ = panel_.AddText(QStringLiteral("sheetRevision"), DrawingSheetCommands::tr("Sheet revision:"),
                                  QString::fromStdString(sheet_.revision));
    ownRevision_->setToolTip(DrawingSheetCommands::tr("Only for this sheet. An empty field takes the revision of the drawing."));
    ownRevision_->setPlaceholderText(
        QString::fromStdString(old_.titleBlock.revision.empty() ? drawing::LastRevision(old_) : old_.titleBlock.revision));
    uncounted_ = panel_.AddCheck(QStringLiteral("uncounted"), DrawingSheetCommands::tr("Leave out of the count"), !sheet_.isCounted);
    unprinted_ = panel_.AddCheck(QStringLiteral("unprinted"), DrawingSheetCommands::tr("Leave out of prints and PDF files"), !sheet_.isPrinted);
    projection_ = panel_.AddChoice(QStringLiteral("projection"), DrawingSheetCommands::tr("Projection:"),
                                   {DrawingSheetCommands::tr("Third angle (ASME)"), DrawingSheetCommands::tr("First angle (ISO)")});
    projection_->setCurrentIndex(static_cast<int>(old_.projection));
    standard_ = panel_.AddChoice(QStringLiteral("standard"), DrawingSheetCommands::tr("Dimensions:"),
                                 {QStringLiteral("ASME Y14.5-2018"), QStringLiteral("ISO")});
    standard_->setCurrentIndex(static_cast<int>(old_.standard));
    zones_ = panel_.AddCheck(QStringLiteral("zones"), DrawingSheetCommands::tr("Zones along the border"), old_.zones);
    const auto field = [&](const char* id, const QString& label, const std::string& value, const std::string& usual = {}) {
        auto* line = panel_.AddText(QString::fromLatin1(id), label, QString::fromStdString(value));
        line->setPlaceholderText(QString::fromStdString(usual));
        return line;
    };
    const auto property = [&](const std::string& key, const std::string& otherwise = {}) {
        const auto it = info_.properties.find(key);
        return it == info_.properties.end() ? otherwise : it->second;
    };
    title_ = field("title", DrawingSheetCommands::tr("Title:"), old_.titleBlock.title, property("TITLE", info_.title));
    number_ = field("number", DrawingSheetCommands::tr("Drawing no.:"), old_.titleBlock.number, property("PART NUMBER", info_.title));
    author_ = field("author", DrawingSheetCommands::tr("Drawn by:"), old_.titleBlock.author, property("DESIGNER"));
    revision_ = field("revision", DrawingSheetCommands::tr("Revision:"), old_.titleBlock.revision, property("REVISION"));
    date_ = field("date", DrawingSheetCommands::tr("Date:"), old_.titleBlock.date, info_.date);
    tolerances_ = field("tolerances", DrawingSheetCommands::tr("Tolerances:"), old_.titleBlock.tolerances,
                        info_.tolerances.empty() ? std::string("X.X \u00b1...; X.XX \u00b1...; ANGLES \u00b1...") : info_.tolerances);
    tolerances_->setToolTip(DrawingSheetCommands::tr(
        "What a size without a tolerance of its own may be off. Separate several with a semicolon. "
        "An empty field takes the general tolerance of the model."));
    if (sheet_.block) {
        for (const auto& own : drawing::ExtraFields(*sheet_.block)) {
            const auto typed = old_.titleBlock.more.find(own);
            const QString label = QString::fromStdString(own);
            others_.emplace_back(
                own, panel_.AddText(QStringLiteral("own") + label,
                                    DrawingSheetCommands::tr("%1:").arg(label.left(1) + label.mid(1).toLower()),
                                    typed == old_.titleBlock.more.end() ? QString() : QString::fromStdString(typed->second)));
            others_.back().second->setPlaceholderText(QString::fromStdString(property(own)));
        }
    }
}

void SheetPanel::Change(Drawing& drawing, Sheet& shown) {
    if (!name_->text().trimmed().isEmpty()) {
        shown.name = name_->text().trimmed().toStdString();
    }
    drawing::SetCorner(shown, static_cast<drawing::BlockCorner>(corner_->currentIndex()));
    shown.revision = ownRevision_->text().trimmed().toStdString();
    shown.isCounted = !uncounted_->isChecked();
    shown.isPrinted = !unprinted_->isChecked();
    drawing::SetProjection(drawing, static_cast<drawing::Projection>(projection_->currentIndex()), Centers(model_));
    drawing.standard = static_cast<drawing::DimensionStandard>(standard_->currentIndex());
    drawing.zones = zones_->isChecked();
    if (size_->currentIndex() >= 0) {
        const auto& paper = papers_[static_cast<std::size_t>(size_->currentIndex())];
        const bool isUpright = way_->currentIndex() == 1;
        drawing::ResizeSheet(shown, isUpright ? paper.height : paper.width, isUpright ? paper.width : paper.height);
    }
    drawing.titleBlock = {title_->text().trimmed().toStdString(), number_->text().trimmed().toStdString(),
                          author_->text().trimmed().toStdString(), revision_->text().trimmed().toStdString(),
                          date_->text().trimmed().toStdString(), tolerances_->text().trimmed().toStdString(), drawing.titleBlock.more};
    for (const auto& [own, line] : others_) {
        drawing.titleBlock.more[own] = line->text().trimmed().toStdString();
    }
}

/// The panel of the sheet that is shown, with or without what all sheets share.
void DrawingSheetCommands::EditSheet(bool withDrawing) {
    workspace_.GoToSheet();
    const Drawing old = workspace_.drawing_.Get();
    const Sheet& sheet = workspace_.drawingCanvas_->CurrentSheet();
    const auto info = workspace_.DrawingInfo();
    const auto& model = workspace_.drawingCanvas_->CurrentModel();
    SheetPanel(*this, withDrawing, old, sheet, info, model).Run();
}

} // namespace spark3d::ui::desktop
