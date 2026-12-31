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

QString DesktopWorkspace::ContentText() const { return QStringLiteral("%1 %2").arg(session_.ContentId()).arg(drawing_.ContentId()); }

void DesktopWorkspace::BuildRecovery() {
    recovery_ = std::make_shared<RecoveryStore>(RecoveryStore::UsualFolder());
    recoveryTimer_ = new QTimer(this);
    recoveryTimer_->setObjectName(QStringLiteral("recoveryTimer"));
    recoveryTimer_->setSingleShot(true);
    connect(recoveryTimer_, &QTimer::timeout, this, [this]() {
        if (recovery_->IsBusy()) {
            recoveryTimer_->start(kSoon); // A large document is still being written.
        } else if (!SketchHasChanges() && recovery_->IsCurrent(recoveryKey_, ContentText())) {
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
    for (const auto& file : components_.Drafts().Files()) { // Parts that were changed from here
        const QString name = QString::fromStdString(file);
        if (const auto draft = components_.Drafts().Find(file); draft && !DocumentAt(name)) {
            const QString key = QStringLiteral("part-%1").arg(QString::fromLatin1(QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Sha1).toHex()));
            recovery_->Write({key, *draft, QFileInfo(name).completeBaseName(), LastingPlaceOf(name), {}, {}});
        }
    }
    const QPointer<DesktopWorkspace> self(this);
    // Without a surface on the screen, nothing can be drawn.
    const bool canDraw = QGuiApplication::applicationState() >= Qt::ApplicationInactive;
    recovery_->Write({recoveryKey_, StateForRecovery(), documentName_, LastingPlaceOf(documentPath_), canDraw ? PictureOfShown().image : QImage(),
                      ContentText()},
                     [self](const QString& error) {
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
    RecoveryWindow window(left,
                          {[this](const RecoveredDocument& each) { return OpenRecovered(each); },
                           [this](const RecoveredDocument& each) {
                               if (!OpenRecovered(each)) {
                                   return false;
                               }
                               OnSaveAs(); // Without a name it stays open with unsaved changes.
                               return true;
                           },
                           [this](const RecoveredDocument& each) { recovery_->Remove(each); }},
                          this);
    window.exec();
    for (const auto& each : window.Waiting()) {
        recovery_->Postpone(each);
    }
}

bool DesktopWorkspace::OpenRecovered(const RecoveredDocument& left) {
    if (!InNewTab([this, &left]() { return ReadDocument(left.file, &left); }, left.name)) {
        return false;
    }
    GoToTab(FirstTab());
    // The old copy goes only when there is a new one.
    recovery_->Write({recoveryKey_, StateForRecovery(), documentName_, LastingPlaceOf(documentPath_), QImage(left.picture), {}}, {}, left);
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
