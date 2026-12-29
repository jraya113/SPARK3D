#include "flat_pattern_tab.hpp"

#include "ribbon_builder.hpp"

#include <QTabWidget>
#include <QToolButton>

#include <utility>

namespace spark3d::ui::desktop {

FlatPatternTab::FlatPatternTab(QTabWidget& ribbon) : QObject(&ribbon), ribbon_(ribbon) {
    // A button with a command of its own in the RibbonItem would close the panel first.
    const auto add = [this](const char* name, const QString& text, const char* icon, const QString& tip, std::function<void()> Actions::*action) {
        auto* button = MakeLargeButton(&ribbon_, {QString::fromLatin1(name), text, QString::fromLatin1(icon), {}, tip});
        connect(button, &QToolButton::clicked, this, [this, action]() {
            if (const auto run = actions_.*action) {
                run();
            }
        });
        buttons_.push_back(button);
        return button;
    };
    bends_ = add("flatBendTableButton", tr("Save Bend\nTable"), "bend-table",
                 tr("Saves the bends of the flat sheet as a table for a spreadsheet"), &Actions::saveBends);
    auto* check = add("flatCheckButton", tr("Check\nSheet"), "annotation-check",
                      tr("Looks for tight bends and for holes that a bend would pull out of shape"), &Actions::check);
    auto* dxf = add("flatDxfButton", tr("Save\nDXF"), "export-dxf", tr("Saves the flat sheet for a cutting machine"), &Actions::saveDxf);
    auto* fold = add("flatFoldBackButton", tr("Go to\nFolded Part"), "sheet-refold", tr("Folds the part again and closes the flat pattern"),
                     &Actions::foldBack);
    index_ = ribbon_.addTab(MakeRibbonTab(&ribbon_, {{tr("Manage"), {bends_, check}}, {tr("Export"), {dxf}}, {tr("Folded Part"), {fold}, true}}),
                            tr("Flat Pattern"));
    Enable(false, false);
    ribbon_.setTabVisible(index_, false);
}

FlatPatternTab* FlatPatternTab::Of(const QTabWidget& ribbon) {
    return ribbon.findChild<FlatPatternTab*>(Qt::FindDirectChildrenOnly);
}

void FlatPatternTab::Enable(bool on, bool hasBends) {
    for (auto* button : buttons_) {
        button->setEnabled(on && (button != bends_ || hasBends));
    }
}

void FlatPatternTab::Open(Actions actions, bool hasBends) {
    actions_ = std::move(actions);
    isOpen_ = true;
    before_ = ribbon_.currentIndex();
    Enable(true, hasBends);
    ribbon_.setTabVisible(index_, true);
    ribbon_.setCurrentIndex(index_);
}

void FlatPatternTab::Close() {
    isOpen_ = false;
    actions_ = {};
    Enable(false, false);
    if (ribbon_.currentIndex() == index_ && ribbon_.isTabVisible(before_)) {
        ribbon_.setCurrentIndex(before_);
    }
    ribbon_.setTabVisible(index_, false);
}

} // namespace spark3d::ui::desktop
