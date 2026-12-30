// Compare Versions: what is different from an older or newer file of the same part.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_address.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "model_files.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/version_compare.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>

#include <memory>
#include <utility>

namespace spark3d::ui::desktop {

void DesktopWorkspace::OnCompareVersions() {
    if (!RequireBodies()) {
        return;
    }
    const QString folder = documentPath_.isEmpty() ? QString() : FolderWith(documentPath_);
    const QString file = files::OpenFileName(this, tr("Compare with Another Version"), folder, OpenFilter(true));
    if (file.isEmpty()) {
        return;
    }
    const auto other = std::make_unique<document::DocumentSession>();
    if (IsModelFile(file)) {
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        const auto state = document::LoadDocument(ToPath(file), &components_);
        const auto opened = state ? other->LoadState(state.value) : document::CommandResult{};
        QGuiApplication::restoreOverrideCursor();
        if (!state || !opened.ok) {
            Refuse(QString::fromStdString(state ? opened.error : state.error));
            return;
        }
    } else {
        const auto parts = ImportFile(file);
        if (!parts) {
            Refuse(QString::fromStdString(parts.error));
            return;
        }
        if (parts.value.features.empty()) {
            return; // The user canceled.
        }
        if (const auto added = other->AddFeatures(parts.value.features); !added.ok) {
            Refuse(QString::fromStdString(added.error));
            return;
        }
    }

    ParameterDialog panel(tr("Compare Versions"), this);
    auto* which = panel.AddChoice(QStringLiteral("which"), tr("%1 is:").arg(QFileInfo(file).fileName()), {tr("The older version"), tr("The newer version")});
    panel.SetSection(ParameterDialog::Section::Output);
    auto* summary = panel.AddNote(QStringLiteral("summary"));
    auto* bodies = panel.AddList(QStringLiteral("bodies"), tr("Bodies. Click one to see only that:"), false);
    auto* values = panel.AddList(QStringLiteral("values"), tr("Sizes and features:"), false);
    values->setWordWrap(true);

    using Kind = document::BodyChange::Kind;
    document::VersionChanges changes;
    // Green was added and red was taken away. The rest of the model steps back.
    const auto paint = [&]() {
        if (!viewport_) {
            return;
        }
        document::FeaturePreview preview;
        const int row = bodies->currentRow();
        for (const auto& body : session_.ListBodies()) {
            preview.removedBodyIds.push_back(body.id);
        }
        for (std::size_t i = 0; i < changes.bodies.size(); ++i) {
            if (row >= 0 && static_cast<std::size_t>(row) != i) {
                continue;
            }
            for (const auto& region : changes.bodies[i].difference.extra) {
                preview.changes.push_back({kernel::BooleanOp::Fuse, region.shape});
            }
            for (const auto& region : changes.bodies[i].difference.missing) {
                preview.changes.push_back({kernel::BooleanOp::Cut, region.shape});
            }
        }
        viewport_->ShowPreview(preview);
    };
    const auto compare = [&]() {
        const bool isOlder = which->currentIndex() == 0;
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        changes = isOlder ? document::CompareVersions(*other, session_, Unit()) : document::CompareVersions(session_, *other, Unit());
        QGuiApplication::restoreOverrideCursor();
        const QSignalBlocker quiet(bodies);
        bodies->clear();
        values->clear();
        for (const auto& body : changes.bodies) {
            const QString name = QString::fromStdString(body.name);
            double added = 0.0;
            double removed = 0.0;
            for (const auto& region : body.difference.extra) {
                added += region.volume;
            }
            for (const auto& region : body.difference.missing) {
                removed += region.volume;
            }
            switch (body.kind) {
            case Kind::Same: bodies->addItem(tr("%1: the same").arg(name)); break;
            case Kind::Changed: bodies->addItem(tr("%1: +%2, \u2212%3").arg(name, viewport::VolumeText(added, Unit()), viewport::VolumeText(removed, Unit()))); break;
            case Kind::Added: bodies->addItem(tr("%1: new").arg(name)); break;
            case Kind::Removed: bodies->addItem(tr("%1: gone").arg(name)); break;
            case Kind::Unknown: bodies->addItem(tr("%1: cannot be compared. %2").arg(name, QString::fromStdString(body.error))); break;
            }
        }
        for (const auto& value : changes.values) {
            const QString what = QString::fromStdString(value.value.empty() ? value.what : value.what + ", " + value.value);
            const QString before = QString::fromStdString(value.before);
            const QString after = QString::fromStdString(value.after);
            if (value.isFeature) {
                values->addItem(before.isEmpty() ? tr("%1: new").arg(what) : tr("%1: gone").arg(what));
                continue;
            }
            values->addItem(before.isEmpty() ? tr("%1: new, %2").arg(what, after) : after.isEmpty() ? tr("%1: gone, was %2").arg(what, before) : tr("%1: %2 \u2192 %3").arg(what, before, after));
        }
        panel.SetShown(values, values->count() > 0);
        summary->setText(changes.IsSame() ? tr("The two versions are the same.")
                                          : tr("Added (green): %1\nTaken away (red): %2").arg(viewport::VolumeText(changes.added, Unit()), viewport::VolumeText(changes.removed, Unit())));
        paint();
    };
    connect(which, &QComboBox::currentIndexChanged, &panel, compare);
    connect(bodies, &QListWidget::currentRowChanged, &panel, paint);
    compare();
    panel.OnlyClose();
    static_cast<void>(panel.Run());
    if (viewport_) {
        viewport_->ClearPreview();
    }
}

} // namespace spark3d::ui::desktop
