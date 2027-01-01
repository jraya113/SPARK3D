// The tabs of the open documents at the bottom of the window.
#include "disk_changes.hpp"
#include "open_document.hpp"
#include "parameter_dialog.hpp"
#include "part_parameter_host.hpp"
#include "stale_documents.hpp"

#include <QAction>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QMenu>
#include <QMetaObject>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStyle>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QWheelEvent>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

/// The tabs in a row that scrolls to the shown one when they do not fit into the window.
class TabStrip final : public QScrollArea {
public:
    TabStrip(QToolBar* tabs, QWidget* parent) : QScrollArea(parent) {
        setObjectName(QStringLiteral("documentTabStrip"));
        setFrameShape(QFrame::NoFrame);
        setFocusPolicy(Qt::NoFocus);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setWidget(tabs);
    }
    void Follow(QWidget* tab) {
        shown_ = tab;
        Later();
    }
    [[nodiscard]] QSize sizeHint() const override { return widget()->sizeHint(); }
    [[nodiscard]] QSize minimumSizeHint() const override { return {0, widget()->sizeHint().height()}; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == widget() && event->type() == QEvent::LayoutRequest) {
            Later(); // A tab came, went or has another text.
        }
        return QScrollArea::eventFilter(watched, event);
    }
    void resizeEvent(QResizeEvent* event) override {
        QScrollArea::resizeEvent(event);
        Later();
    }
    void wheelEvent(QWheelEvent* event) override {
        const QPoint by = event->angleDelta();
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - (by.y() != 0 ? by.y() : by.x()));
        event->accept();
    }

private:
    void Later() {
        if (!std::exchange(isWaiting_, true)) {
            QMetaObject::invokeMethod(this, [this]() { Arrange(); }, Qt::QueuedConnection);
        }
    }
    void Arrange() {
        isWaiting_ = false;
        widget()->resize(widget()->sizeHint());
        widget()->layout()->activate();
        updateGeometry();
        if (shown_) {
            const int left = shown_->mapTo(widget(), QPoint()).x();
            auto* bar = horizontalScrollBar();
            if (left < bar->value() || shown_->width() >= viewport()->width()) {
                bar->setValue(left);
            } else if (const int right = left + shown_->width(); right > bar->value() + viewport()->width()) {
                bar->setValue(right - viewport()->width());
            }
        }
    }

    QPointer<QWidget> shown_;
    bool isWaiting_ = false;
};

} // namespace

void DesktopWorkspace::BuildDocumentTabs() {
    auto* bar = new QToolBar(tr("Document Tabs"), this);
    bar->setObjectName(QStringLiteral("documentBar"));
    bar->setMovable(false);
    bar->setFloatable(false);
    documentTabs_ = new QToolBar(bar);
    documentTabs_->setObjectName(QStringLiteral("documentTabs"));
    homeTab_ = new QToolButton(bar);
    homeTab_->setObjectName(QStringLiteral("homeTab"));
    homeTab_->setText(tr("Home"));
    homeTab_->setCheckable(true);
    homeTab_->setFocusPolicy(Qt::NoFocus);
    bar->addWidget(homeTab_);
    connect(homeTab_, &QToolButton::clicked, this, [this]() { ShowHome(true); });
    modelControls_.push_back(homeTab_);
    // Lists all documents, because the tabs of many do not fit into the window.
    auto* all = new QToolButton(bar);
    all->setObjectName(QStringLiteral("documentList"));
    all->setText(tr("Open"));
    all->setToolTip(tr("Shows a list of all open documents"));
    all->setPopupMode(QToolButton::InstantPopup);
    all->setFocusPolicy(Qt::NoFocus);
    auto* list = new QMenu(all);
    all->setMenu(list);
    bar->addWidget(all);
    tabStrip_ = new TabStrip(documentTabs_, bar);
    bar->addWidget(tabStrip_);
    modelControls_.push_back(all);
    connect(list, &QMenu::aboutToShow, this, [this, list]() {
        list->clear();
        for (const auto& document : documents_) {
            QString name = document->tab->text();
            auto* entry = list->addAction(document->tab->icon(), name.replace(QLatin1Char('&'), QStringLiteral("&&")));
            entry->setCheckable(true);
            entry->setChecked(document == shown_);
            const std::weak_ptr<OpenDocument> weak = document;
            connect(entry, &QAction::triggered, this, [this, weak]() {
                ParameterDialog::RunCommand(this, [this, weak]() {
                    if (const auto wanted = weak.lock()) {
                        ShowDocument(wanted);
                    }
                });
            });
        }
    });
    BuildReturnButton();
    const auto partsOfShown = [this]() {
        std::set<std::shared_ptr<const document::ComponentPart>> parts;
        for (const auto& f : session_.ListFeatures()) {
            if (f.component && !f.notLoaded) {
                parts.insert(f.component);
            }
        }
        return StaleDocuments::Parts(parts.begin(), parts.end());
    };
    auto* stale = new StaleDocuments(components_, partsOfShown, *findChild<QToolButton*>(QStringLiteral("localUpdateButton")), this);
    new DiskChanges(this);
    PartParameterHost::Build(*this);
    connect(this, &DesktopWorkspace::DocumentMutated, stale, &StaleDocuments::CheckSoon);
    AddDocumentTab();
    shown_ = documents_.front();
    recoveryKey_ = NextRecoveryKey();
    MarkShownTab();
    addToolBar(Qt::BottomToolBarArea, bar);

    const auto step = [this](const QKeySequence& keys, std::size_t by) {
        auto* shortcut = new QShortcut(keys, this);
        connect(shortcut, &QShortcut::activated, this, [this, by]() {
            ParameterDialog::RunCommand(this, [this, by]() {
                const auto at = std::find(documents_.begin(), documents_.end(), shown_) - documents_.begin();
                ShowDocument(documents_[(static_cast<std::size_t>(at) + documents_.size() + by) % documents_.size()]);
            });
        });
    };
    constexpr auto kBack = static_cast<std::size_t>(-1);
    step(QKeySequence(Qt::CTRL | Qt::Key_PageDown), 1);
    step(QKeySequence(Qt::CTRL | Qt::Key_Tab), 1);
    step(QKeySequence(Qt::CTRL | Qt::Key_PageUp), kBack);
    step(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), kBack);
}

std::shared_ptr<DesktopWorkspace::OpenDocument> DesktopWorkspace::AddDocumentTab() {
    auto document = std::make_shared<OpenDocument>();
    document->recoveryKey = NextRecoveryKey();
    document->tab = new QToolButton(documentTabs_);
    document->tab->setIconSize(QSize(16, 16));
    document->tab->setProperty("closable", true); // Leaves room for the cross.
    document->tab->setCheckable(true);
    document->close = new QToolButton(document->tab);
    document->close->setFixedSize(18, 18);
    auto* inside = new QHBoxLayout(document->tab);
    inside->setContentsMargins(0, 0, 6, 0);
    inside->addWidget(document->close, 0, Qt::AlignRight | Qt::AlignVCenter);
    document->close->setObjectName(QStringLiteral("closeDocumentTab"));
    document->close->setText(QStringLiteral("×"));
    document->close->setToolTip(tr("Close this document"));
    for (auto* button : {document->tab, document->close}) {
        button->setFocusPolicy(Qt::NoFocus);
    }
    document->place = documentTabs_->addWidget(document->tab);
    const std::weak_ptr<OpenDocument> weak = document;
    connect(document->tab, &QToolButton::clicked, this, [this, weak]() {
        MarkShownTab(); // The click has checked the button, but the document can still refuse.
        ParameterDialog::RunCommand(this, [this, weak]() {
            if (const auto wanted = weak.lock()) {
                ShowDocument(wanted);
            }
        });
    });
    connect(document->close, &QToolButton::clicked, this, [this, weak]() {
        ParameterDialog::RunCommand(this, [this, weak]() {
            if (const auto wanted = weak.lock(); wanted && ShowDocument(wanted)) {
                // The click is not over yet, and this deletes the button.
                QMetaObject::invokeMethod(this, [this]() { OnCloseDocument(); }, Qt::QueuedConnection);
            }
        });
    });
    documents_.push_back(document);
    return document;
}

void DesktopWorkspace::MarkShownTab() {
    for (const auto& document : documents_) {
        const bool isShown = document == shown_;
        document->tab->setObjectName(isShown ? QStringLiteral("documentTab") : QStringLiteral("otherDocumentTab"));
        document->tab->setChecked(isShown && !homeTab_->isChecked());
    }
    activeDocTab_ = shown_->tab;
    if (auto* stale = findChild<StaleDocuments*>()) {
        stale->Show(shown_->tab);
    }
    static_cast<TabStrip*>(tabStrip_)->Follow(shown_->tab);
}

void DesktopWorkspace::SetShownTabVisible(bool visible) {
    shown_->place->setVisible(visible);
}

void DesktopWorkspace::RemoveDocumentTab(const std::shared_ptr<OpenDocument>& document) {
    documentTabs_->removeAction(document->place);
    document->place->deleteLater(); // With its buttons
    std::erase(documents_, document);
}

} // namespace spark3d::ui::desktop
