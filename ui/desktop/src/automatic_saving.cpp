#include "automatic_saving.hpp"

#include "document_window.hpp"
#include "parameter_dialog.hpp"
#include "recovery_store.hpp"
#include "recovery_window.hpp"
#include "settings.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"
#ifdef SPARK3D_HAS_SKETCH
#include "sketch_canvas.hpp"
#endif

#include <QApplication>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QPointer>
#include <QSpinBox>
#include <QTimer>

#include <algorithm>
#include <chrono>

namespace spark3d::ui::desktop {

namespace {

constexpr auto kOnSetting = "automaticSaving";
constexpr auto kMinutesSetting = "automaticSavingMinutes";
constexpr int kUsualMinutes = 1;
constexpr auto kSoon = std::chrono::seconds(10); // When a command is open

} // namespace

AutomaticSaving::AutomaticSaving(DesktopWorkspace& workspace)
    : QObject(&workspace),
      workspace_(workspace) {
    recovery_ = std::make_shared<RecoveryStore>(RecoveryStore::UsualFolder());
    recoveryTimer_ = new QTimer(this);
    recoveryTimer_->setObjectName(QStringLiteral("recoveryTimer"));
    recoveryTimer_->setSingleShot(true);
    connect(recoveryTimer_, &QTimer::timeout, this, [this]() {
        if (recovery_->IsBusy()) {
            recoveryTimer_->start(kSoon); // A large document is still being written.
        } else if (!workspace_.SketchHasChanges() && recovery_->IsCurrent(workspace_.recoveryKey_, workspace_.ContentText())) {
            PlanRecovery();
        } else {
            SaveForRecovery();
        }
    });
    // Tablets end programs in the background without asking them.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationSuspended && Settings().value(QLatin1String(kOnSetting), true).toBool()) {
            SaveForRecovery();
            recovery_->Wait();
        }
    });
    PlanRecovery();
}

void AutomaticSaving::SetRecoveryFolder(const QString& folder) {
    recovery_ = std::make_shared<RecoveryStore>(folder);
}

void AutomaticSaving::PlanRecovery() {
    if (Settings().value(QLatin1String(kOnSetting), true).toBool()) {
        recoveryTimer_->start(std::chrono::minutes(std::max(1, Settings().value(QLatin1String(kMinutesSetting), kUsualMinutes).toInt())));
    } else {
        recoveryTimer_->stop();
    }
}

bool AutomaticSaving::IsPlanned() const {
    return recoveryTimer_->isActive();
}

document::DocumentState AutomaticSaving::StateForRecovery() const {
    auto state = workspace_.WholeState(workspace_.documentPath_, nullptr);
#ifdef SPARK3D_HAS_SKETCH
    if (workspace_.SketchHasChanges()) {
        // The document only gets the sketch when it is finished.
        auto sketch = workspace_.openSketch_;
        sketch.sketch = std::make_shared<const document::SketchData>(workspace_.sketchCanvas_->Editor().Data());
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

void AutomaticSaving::SaveForRecovery() {
    PlanRecovery();
    if (!workspace_.IsModified()) {
        return;
    }
    if (ParameterDialog::Current() || !workspace_.session_.EditedFeatureId().empty() || QApplication::activeModalWidget()) {
        recoveryTimer_->start(kSoon); // The document may hold a preview now.
        return;
    }
    for (const auto& file : workspace_.components_.Drafts().Files()) { // Parts that were changed from here
        const QString name = QString::fromStdString(file);
        if (const auto draft = workspace_.components_.Drafts().Find(file); draft && !workspace_.DocumentAt(name)) {
            const QString key = QStringLiteral("part-%1").arg(QString::fromLatin1(QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Sha1).toHex()));
            recovery_->Write({key, *draft, QFileInfo(name).completeBaseName(), LastingPlaceOf(name), {}, {}});
        }
    }
    const QPointer<AutomaticSaving> self(this);
    // Without a surface on the screen, nothing can be drawn.
    const bool canDraw = QGuiApplication::applicationState() >= Qt::ApplicationInactive;
    recovery_->Write({workspace_.recoveryKey_, StateForRecovery(), workspace_.documentName_, LastingPlaceOf(workspace_.documentPath_), canDraw ? workspace_.PictureOfShown().image : QImage(),
                      workspace_.ContentText()},
                     [self](const QString& error) {
        QMetaObject::invokeMethod(
            qApp,
            [self, error]() {
                if (self && error.isEmpty()) {
                    self->recoveryFailed_ = false;
                } else if (self && !self->recoveryFailed_) {
                    self->recoveryFailed_ = true; // Said once, not every few minutes
                    self->workspace_.Refuse(tr("Automatic saving does not work: %1. Save your work yourself.").arg(error));
                }
            },
            Qt::QueuedConnection);
    });
}

void AutomaticSaving::ForgetRecovery() {
    ForgetRecovery(workspace_.recoveryKey_);
}

void AutomaticSaving::ForgetRecovery(const QString& key) {
    recovery_->Forget(key);
}

void AutomaticSaving::OfferRecovery() {
    const auto left = recovery_->Left();
    if (left.isEmpty()) {
        return;
    }
    RecoveryWindow window(left,
                          {[this](const RecoveredDocument& each) { return OpenRecovered(each); },
                           [this](const RecoveredDocument& each) {
                               if (!OpenRecovered(each)) {
                                   return false;
                               }
                               workspace_.OnSaveAs(); // Without a name it stays open with unsaved changes.
                               return true;
                           },
                           [this](const RecoveredDocument& each) { recovery_->Remove(each); }},
                          &workspace_);
    window.exec();
    for (const auto& each : window.Waiting()) {
        recovery_->Postpone(each);
    }
}

bool AutomaticSaving::OpenRecovered(const RecoveredDocument& left) {
    if (!workspace_.InNewTab([this, &left]() { return workspace_.ReadDocument(left.file, &left); }, left.name)) {
        return false;
    }
    workspace_.GoToTab(workspace_.FirstTab());
    // The old copy goes only when there is a new one.
    recovery_->Write({workspace_.recoveryKey_, StateForRecovery(), workspace_.documentName_, LastingPlaceOf(workspace_.documentPath_), QImage(left.picture), {}}, {}, left);
    return true;
}

void AutomaticSaving::OnAutomaticSaving() {
    ParameterDialog panel(tr("Automatic Saving"), &workspace_);
    auto* on = panel.AddCheck(QStringLiteral("on"), tr("Keep copies of unsaved changes"), Settings().value(QLatin1String(kOnSetting), true).toBool());
    auto* minutes = panel.AddCount(QStringLiteral("minutes"), tr("Every (minutes):"),
                                   Settings().value(QLatin1String(kMinutesSetting), kUsualMinutes).toInt(), 1, 60);
    if (!panel.Run()) {
        return;
    }
    Settings().setValue(QLatin1String(kOnSetting), on->isChecked());
    Settings().setValue(QLatin1String(kMinutesSetting), minutes->value());
    PlanRecovery();
    emit workspace_.StatusMessage(on->isChecked() ? tr("Unsaved changes are copied every %n minute(s).", nullptr, minutes->value())
                                       : tr("Automatic saving is off."));
}

} // namespace spark3d::ui::desktop
