// Starts a command before there is a sketch for it, tells the user at the pointer what to pick, and
// shows the menu of an open command panel.
#include "app_options.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/desktop/marking_menu_widget.hpp"

#include <QComboBox>
#include <QLabel>
#include <QTimer>
#include <QTreeWidget>

#include <algorithm>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

using document::FeatureType;

namespace {

constexpr QLatin1String kChoice("panel.choice:");

/// "Flipped: into the sketch plane" is "Flipped" in a menu.
QString ShortName(const QString& entry) {
    return entry.section(QLatin1Char(':'), 0, 0);
}

} // namespace

bool DesktopWorkspace::OnTablet() const {
    return ParameterDialog::HostOr(nullptr) != nullptr || (viewport_ && viewport_->parentWidget() != viewportHost_);
}

bool DesktopWorkspace::IsSketchUsed(const std::string& id, const std::string& exceptBy) const {
    const auto features = session_.ListFeatures();
    if (document::ReadBrowserNotes(session_).sharedSketches.contains(id)) {
        return false; // Shared, so that more features can use it
    }
    return std::any_of(features.begin(), features.end(), [&](const auto& f) {
        return f.id != exceptBy && document::IsActive(f) && f.type != FeatureType::Sketch &&
               (f.referenceFeatureId == id ||
                std::find(f.referenceFeatureIds.begin(), f.referenceFeatureIds.end(), id) != f.referenceFeatureIds.end());
    });
}

bool DesktopWorkspace::HasProfile() {
    if (const auto focused = session_.GetFeature(FocusedFeature().toStdString());
        focused && focused->type == FeatureType::Sketch && document::IsActive(*focused)) {
        lastSketchId_ = focused->id; // The user may use a sketch again by selecting it in the browser.
        return true;
    }
    const auto features = session_.ListFeatures();
    return std::any_of(features.begin(), features.end(), [this](const auto& f) {
        return f.type == FeatureType::Sketch && document::IsActive(f) && f.sketch && !IsSketchUsed(f.id) &&
               !document::ProfileOf(*f.sketch).empty();
    });
}

std::optional<DesktopWorkspace::SheetSketch> DesktopWorkspace::SheetSketchOf(FeatureType type) {
    using Kind = SheetSketch::Kind;
    switch (type) {
    case FeatureType::SheetMetalFace: return SheetSketch{"sheet.face", Kind::Closed};
    case FeatureType::SheetMetalContour: return SheetSketch{"sheet.contour", Kind::Open};
    case FeatureType::SheetMetalRoll: return SheetSketch{"sheet.roll", Kind::Open};
    case FeatureType::SheetMetalFold: return SheetSketch{"sheet.fold", Kind::Open};
    case FeatureType::SheetMetalRip: return SheetSketch{"sheet.rip", Kind::Open};
    case FeatureType::SheetMetalCut: return SheetSketch{"sheet.cut", Kind::Closed};
    case FeatureType::SheetMetalPunch: return SheetSketch{"sheet.punch", Kind::Points};
    case FeatureType::SheetMetalMark: return SheetSketch{"sheet.mark", Kind::Open};
    case FeatureType::SheetMetalLoft: return SheetSketch{"sheet.loft", Kind::Lines, 2};
    default: return std::nullopt;
    }
}

bool DesktopWorkspace::Fits(const SheetSketch& wanted, const document::FeatureNode& f) {
    if (f.type != FeatureType::Sketch || !f.sketch || !document::IsActive(f)) {
        return false;
    }
    switch (wanted.kind) {
    case SheetSketch::Kind::Closed: return document::IsClosedProfile(*f.sketch);
    case SheetSketch::Kind::Open: return !document::ProfileOf(*f.sketch).empty() && !document::IsClosedProfile(*f.sketch);
    case SheetSketch::Kind::Lines: return !document::ProfileOf(*f.sketch).empty();
    case SheetSketch::Kind::Points: return !document::LoosePointsOf(*f.sketch).empty();
    }
    return false;
}

bool DesktopWorkspace::HasSketchFor(const SheetSketch& wanted) {
    if (const auto focused = session_.GetFeature(FocusedFeature().toStdString()); focused && Fits(wanted, *focused)) {
        lastSketchId_ = focused->id;
        return true;
    }
    const auto features = session_.ListFeatures();
    return std::count_if(features.begin(), features.end(), [&](const auto& f) {
        return Fits(wanted, f) && !IsSketchUsed(f.id);
    }) >= wanted.count;
}

void DesktopWorkspace::StartWithSketch(const char* commandId, FirstShape shape) {
    resumeCommand_ = QString::fromLatin1(commandId);
    firstShape_ = shape;
    OnStartFaceSketch(); // On the selected face or plane, or else on the one that the user clicks next
}

QString DesktopWorkspace::PlanePrompt() const {
    switch (firstShape_) {
    case FirstShape::Rectangle: return tr("Click a flat face or a plane for the bottom of the box. Esc cancels.");
    case FirstShape::Circle: return tr("Click a flat face or a plane for the bottom of the cylinder. Esc cancels.");
    case FirstShape::None: break;
    }
    return resumeCommand_.isEmpty() ? tr("Click a flat face or a plane to sketch on it. Esc cancels.")
                                    : tr("%1: click a flat face or a plane to draw the profile on. Esc cancels.")
                                          .arg(CommandLabel(resumeCommand_));
}

void DesktopWorkspace::ForgetStart() {
    resumeCommand_.clear();
    redefineSketch_.clear();
    firstShape_ = FirstShape::None;
}

void DesktopWorkspace::FinishAndResume() {
    const QString command = resumeCommand_;
    const bool isShape = firstShape_ != FirstShape::None; // A box or a cylinder, whose sketch nobody asked for
    if (!OnFinishSketch()) {
        return;
    }
    ForgetStart();
    const auto sketch = session_.GetFeature(lastSketchId_);
    for (const auto type : {FeatureType::SheetMetalFace, FeatureType::SheetMetalContour, FeatureType::SheetMetalRoll,
                            FeatureType::SheetMetalFold, FeatureType::SheetMetalRip, FeatureType::SheetMetalPunch,
                            FeatureType::SheetMetalLoft, FeatureType::SheetMetalCut, FeatureType::SheetMetalMark}) {
        const auto wanted = SheetSketchOf(type);
        if (command != QLatin1String(wanted->command)) {
            continue;
        }
        if (sketch && Fits(*wanted, *sketch)) {
            QTimer::singleShot(0, this, [this, command]() { ExecuteRegistryCommand(command); });
            return;
        }
        switch (wanted->kind) {
        case SheetSketch::Kind::Closed: Refuse(tr("%1 needs a closed outline.").arg(CommandLabel(command))); return;
        case SheetSketch::Kind::Open:
            Refuse(tr("%1 needs lines or arcs that do not close.").arg(CommandLabel(command)));
            return;
        case SheetSketch::Kind::Lines: Refuse(tr("%1 needs lines or arcs.").arg(CommandLabel(command))); return;
        case SheetSketch::Kind::Points: Refuse(tr("%1 needs a point for every punch.").arg(CommandLabel(command))); return;
        }
    }
    if (!command.isEmpty() && sketch && sketch->sketch && !document::ProfileOf(*sketch->sketch).empty() &&
        !IsSketchUsed(lastSketchId_)) {
        QTimer::singleShot(0, this, [this, command, isShape, made = lastSketchId_]() {
            ExecuteRegistryCommand(command); // Returns when its panel has closed.
            const auto features = session_.ListFeatures();
            if (isShape && !features.empty() && features.back().id == made && !ParameterDialog::Current()) {
                Report(session_.RemoveFeature(made), tr("Ready"));
            }
        });
    }
}

// --- What to pick next ---

void DesktopWorkspace::ShowPickHint(const QPoint& at) {
    const auto* panel = ParameterDialog::Current();
    const QString text = !viewport_ || viewport_->CurrentNavigationTool() != viewport::NavigationTool::None ? QString()
                         : panel                                                                            ? panel->Prompt()
                         : choosingPlane_ ? tr("Click a flat face or a plane")
                                          : QString();
    if (text.isEmpty() || !Options().pointerNote) {
        HidePickHint();
        return;
    }
    if (!pickHint_) {
        pickHint_ = new QLabel(viewportHost_);
        pickHint_->setObjectName(QStringLiteral("pickHint"));
        pickHint_->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    pickHint_->setText(text);
    pickHint_->adjustSize();
    const QPoint place = at + QPoint(18, 20);
    pickHint_->move(std::clamp(place.x(), 0, std::max(0, viewportHost_->width() - pickHint_->width())),
                    std::clamp(place.y(), 0, std::max(0, viewportHost_->height() - pickHint_->height())));
    pickHint_->show();
    pickHint_->raise();
}

void DesktopWorkspace::HidePickHint() {
    if (pickHint_) {
        pickHint_->hide();
    }
}

void DesktopWorkspace::ShowPrompt() {
    if (const auto* panel = ParameterDialog::Current(); panel && isVisible()) {
        const QString prompt = panel->Prompt();
        emit StatusMessage(prompt.isEmpty() ? tr("Press Enter to finish, or change the values first.") : prompt);
        if (prompt.isEmpty()) {
            HidePickHint();
        } else if (pickHint_ && pickHint_->isVisible()) {
            pickHint_->setText(prompt);
            pickHint_->adjustSize();
        }
    }
}

// --- The menu of an open panel ---

void DesktopWorkspace::ShowPanelMenu(const QPoint& at) {
    const auto* panel = ParameterDialog::Current();
    std::array<MarkingMenuWidget::Entry, 8> around;
    around[0] = {QStringLiteral("panel.repeat"), tr("Apply and New"), QStringLiteral("add")};
    around[2] = {QStringLiteral("panel.ok"), tr("OK"), QStringLiteral("ok")};
    around[6] = {QStringLiteral("panel.cancel"), tr("Cancel"), QStringLiteral("cancel")};
    std::vector<MarkingMenuWidget::Entry> list;
    for (const auto* choice : panel->IconChoices()) {
        for (int i = 0; i < choice->count(); ++i) {
            if (i != choice->currentIndex() && panel->IsEntryShown(choice, i)) {
                list.push_back({QStringLiteral("%1%2:%3").arg(kChoice).arg(choice->objectName()).arg(i),
                                QStringLiteral("%1: %2").arg(panel->LabelOf(choice), ShortName(choice->itemText(i))), {}});
            }
        }
    }
    list.push_back({QStringLiteral("select.other"), tr("Select Other..."), {}});
    if (panel->ActiveField() && panel->ActiveField()->many) {
        list.push_back({QStringLiteral("select.more"), tr("Select More..."), {}});
    }
    list.push_back({QStringLiteral("view.previous"), tr("Previous View"), {}});
    list.push_back({QStringLiteral("view.iso"), tr("Home View"), {}});
    markingMenu_->ShowEntries(at, around, list);
}

bool DesktopWorkspace::RunPanelCommand(const QString& id) {
    if (!id.startsWith(QLatin1String("panel."))) {
        return false;
    }
    auto* panel = ParameterDialog::Current();
    if (!panel) {
        return true;
    }
    if (id == QLatin1String("panel.ok")) {
        panel->accept();
    } else if (id == QLatin1String("panel.cancel")) {
        panel->reject();
    } else if (id == QLatin1String("panel.repeat")) {
        panel->ApplyAndRepeat();
    } else if (id.startsWith(kChoice)) {
        const QString name = id.section(QLatin1Char(':'), 1, 1);
        if (auto* choice = panel->findChild<QComboBox*>(name)) {
            const int index = id.section(QLatin1Char(':'), 2, 2).toInt();
            choice->setCurrentIndex(index);
            emit choice->activated(index);
        }
    }
    return true;
}

} // namespace spark3d::ui::desktop
