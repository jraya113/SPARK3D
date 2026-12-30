#include "parameter_dialog.hpp"
#include "recovery_store.hpp"
#include "settings.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"
#ifdef SPARK3D_HAS_SKETCH
#include "sketch_canvas.hpp"
#endif

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>

namespace spark3d::ui::desktop {

namespace {

constexpr auto kOnSetting = "automaticSaving";
constexpr auto kMinutesSetting = "automaticSavingMinutes";
constexpr int kUsualMinutes = 5;
constexpr auto kSoon = std::chrono::seconds(10); // When a command is open

} // namespace

void DesktopWorkspace::BuildRecovery() {
    recovery_ = std::make_shared<RecoveryStore>(RecoveryStore::UsualFolder());
    recoveryTimer_ = new QTimer(this);
    recoveryTimer_->setObjectName(QStringLiteral("recoveryTimer"));
    recoveryTimer_->setSingleShot(true);
    connect(recoveryTimer_, &QTimer::timeout, this, [this]() { SaveForRecovery(); });
    // Tablets end programs in the background without asking them.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationSuspended && Settings().value(QLatin1String(kOnSetting), true).toBool()) {
            SaveForRecovery();
            recovery_->Wait();
        }
    });
    PlanRecovery();
}

void DesktopWorkspace::SetRecoveryFolder(const QString& folder) {
    recovery_ = std::make_shared<RecoveryStore>(folder);
}

void DesktopWorkspace::PlanRecovery() {
    if (Settings().value(QLatin1String(kOnSetting), true).toBool()) {
        recoveryTimer_->start(std::chrono::minutes(std::max(1, Settings().value(QLatin1String(kMinutesSetting), kUsualMinutes).toInt())));
    } else {
        recoveryTimer_->stop();
    }
}

document::DocumentState DesktopWorkspace::StateForRecovery() const {
    auto state = WholeState(documentPath_, nullptr);
#ifdef SPARK3D_HAS_SKETCH
    if (SketchHasChanges()) {
        // The document only gets the sketch when it is finished.
        auto sketch = openSketch_;
        sketch.sketch = std::make_shared<const document::SketchData>(sketchCanvas_->Editor().Data());
        const auto old = std::find_if(state.features.begin(), state.features.end(), [&](const auto& f) { return f.id == sketch.id; });
        if (old != state.features.end()) {
            *old = std::move(sketch);
        } else {
            sketch.id = "recovered_sketch";
            sketch.name = tr("Recovered Sketch").toStdString();
            state.features.push_back(std::move(sketch));
        }
    }
#endif
    return state;
}

void DesktopWorkspace::SaveForRecovery() {
    PlanRecovery();
    if (!IsModified()) {
        return;
    }
    if (ParameterDialog::Current() || !session_.EditedFeatureId().empty() || QApplication::activeModalWidget()) {
        recoveryTimer_->start(kSoon); // The document may hold a preview now.
        return;
    }
    const QPointer<DesktopWorkspace> self(this);
    recovery_->Write(recoveryKey_, StateForRecovery(), documentName_, LastingPlaceOf(documentPath_), [self](const QString& error) {
        QMetaObject::invokeMethod(
            qApp,
            [self, error]() {
                if (self && error.isEmpty()) {
                    self->recoveryFailed_ = false;
                } else if (self && !self->recoveryFailed_) {
                    self->recoveryFailed_ = true; // Said once, not every few minutes
                    self->Refuse(tr("Automatic saving does not work: %1. Save your work yourself.").arg(error));
                }
            },
            Qt::QueuedConnection);
    });
}

void DesktopWorkspace::ForgetRecovery() {
    if (recovery_) {
        recovery_->Forget(recoveryKey_);
    }
}

void DesktopWorkspace::OfferRecovery() {
    const auto left = recovery_->Left();
    if (left.isEmpty()) {
        return;
    }
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("recoveryDialog"));
    dialog.setWindowTitle(tr("Recover Documents"));
    dialog.resize(560, 300);
    auto* layout = new QVBoxLayout(&dialog);
    auto* text = new QLabel(tr("SPARK3D closed before these changes were saved. Open a document to go on from its last automatic copy."), &dialog);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* table = new QTableWidget(static_cast<int>(left.size()), 3, &dialog);
    table->setObjectName(QStringLiteral("recoveryTable"));
    table->setHorizontalHeaderLabels({tr("Document"), tr("Copied"), tr("Saved as")});
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->horizontalHeader()->setStretchLastSection(true);
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto& each = left[row];
        table->setItem(row, 0, new QTableWidgetItem(each.name));
        table->setItem(row, 1, new QTableWidgetItem(QLocale().toString(each.time, QLocale::ShortFormat)));
        table->setItem(row, 2, new QTableWidgetItem(each.original.file.isEmpty() ? tr("Never saved") : ShownFile(each.original.file)));
    }
    table->resizeColumnsToContents();
    table->selectRow(0);
    layout->addWidget(table);
    auto* buttons = new QDialogButtonBox(&dialog);
    auto* open = buttons->addButton(tr("Open"), QDialogButtonBox::AcceptRole);
    open->setObjectName(QStringLiteral("recoveryOpen"));
    auto* remove = buttons->addButton(tr("Delete"), QDialogButtonBox::DestructiveRole);
    remove->setObjectName(QStringLiteral("recoveryDelete"));
    buttons->addButton(tr("Later"), QDialogButtonBox::RejectRole)->setObjectName(QStringLiteral("recoveryLater"));
    layout->addWidget(buttons);

    QList<bool> gone(left.size(), false);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(open, &QPushButton::clicked, &dialog, [&]() {
        const int row = table->currentRow();
        if (row >= 0 && OpenRecovered(left[row])) {
            dialog.accept();
        }
    });
    connect(remove, &QPushButton::clicked, &dialog, [&]() {
        const int row = table->currentRow();
        if (row < 0 || QMessageBox::question(&dialog, dialog.windowTitle(),
                                             tr("Delete the unsaved changes to %1? This cannot be undone.").arg(left[row].name)) != QMessageBox::Yes) {
            return;
        }
        recovery_->Remove(left[row]);
        gone[row] = true;
        table->hideRow(row);
        const auto next = std::find(gone.begin(), gone.end(), false);
        if (next == gone.end()) {
            dialog.accept();
        } else {
            table->selectRow(static_cast<int>(next - gone.begin()));
        }
    });
    dialog.exec();
}

bool DesktopWorkspace::OpenRecovered(const RecoveredDocument& left) {
    if (!InNewTab([this, &left]() { return ReadDocument(left.file, &left); }, left.name)) {
        return false;
    }
    // The old copy goes only when there is a new one.
    recovery_->Write(recoveryKey_, StateForRecovery(), documentName_, LastingPlaceOf(documentPath_), {}, left);
    return true;
}

void DesktopWorkspace::OnAutomaticSaving() {
    ParameterDialog panel(tr("Automatic Saving"), this);
    auto* on = panel.AddCheck(QStringLiteral("on"), tr("Keep copies of unsaved changes"), Settings().value(QLatin1String(kOnSetting), true).toBool());
    auto* minutes = panel.AddCount(QStringLiteral("minutes"), tr("Every (minutes):"),
                                   Settings().value(QLatin1String(kMinutesSetting), kUsualMinutes).toInt(), 1, 60);
    if (!panel.Run()) {
        return;
    }
    Settings().setValue(QLatin1String(kOnSetting), on->isChecked());
    Settings().setValue(QLatin1String(kMinutesSetting), minutes->value());
    PlanRecovery();
    emit StatusMessage(on->isChecked() ? tr("Unsaved changes are copied every %n minute(s).", nullptr, minutes->value())
                                       : tr("Automatic saving is off."));
}

} // namespace spark3d::ui::desktop
