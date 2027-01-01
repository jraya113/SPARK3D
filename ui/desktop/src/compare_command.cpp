// Compare Versions: what is different from an older or newer file of the same part.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "annotation_model.hpp"
#include "document_address.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "model_files.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "workspace_commands.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/version_compare.hpp"
#include "spark3d/mbd/comparison.hpp"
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

/// The panel that compares two versions of a part
class VersionComparison {
public:
    VersionComparison(DesktopWorkspace& workspace, const QString& file, const std::unique_ptr<document::DocumentSession>& other)
        : workspace_(workspace), file_(file), other_(other) {}

    void Run();

private:
    using Kind = document::BodyChange::Kind;

    /// Green was added and red was taken away. The rest of the model steps back.
    void Paint();
    void Compare();
    /// What is written on the two versions
    void CompareWritten(bool isOlder);

    DesktopWorkspace& workspace_;
    const QString& file_;
    const std::unique_ptr<document::DocumentSession>& other_;
    ParameterDialog panel_{DesktopWorkspace::tr("Compare Versions"), &workspace_};
    QComboBox* which_ = nullptr;
    QLabel* summary_ = nullptr;
    QListWidget* bodies_ = nullptr;
    QListWidget* values_ = nullptr;
    QListWidget* written_ = nullptr;
    document::VersionChanges changes_;
};

void VersionComparison::Run() {
    which_ = panel_.AddChoice(QStringLiteral("which"), DesktopWorkspace::tr("%1 is:").arg(QFileInfo(file_).fileName()),
                              {DesktopWorkspace::tr("The older version"), DesktopWorkspace::tr("The newer version")});
    panel_.SetSection(ParameterDialog::Section::Output);
    summary_ = panel_.AddNote(QStringLiteral("summary"));
    bodies_ = panel_.AddList(QStringLiteral("bodies"), DesktopWorkspace::tr("Bodies. Click one to see only that:"), false);
    values_ = panel_.AddList(QStringLiteral("values"), DesktopWorkspace::tr("Sizes and features:"), false);
    values_->setWordWrap(true);
    written_ = panel_.AddList(QStringLiteral("annotationChanges"), DesktopWorkspace::tr("Annotations. Click one to see where it is:"), false);
    written_->setWordWrap(true);

    QObject::connect(which_, &QComboBox::currentIndexChanged, &panel_, [this]() { Compare(); });
    QObject::connect(bodies_, &QListWidget::currentRowChanged, &panel_, [this]() { Paint(); });
    QObject::connect(written_, &QListWidget::currentItemChanged, &panel_, [this](const QListWidgetItem* line) {
        if (const int id = line ? line->data(Qt::UserRole).toInt() : 0; id > 0) {
            workspace_.commands_->annotations.SelectAnnotation(id);
        }
    });
    Compare();
    panel_.OnlyClose();
    static_cast<void>(panel_.Run());
    if (workspace_.viewport_) {
        workspace_.viewport_->ClearPreview();
    }
}

void VersionComparison::Paint() {
    if (!workspace_.viewport_) {
        return;
    }
    document::FeaturePreview preview;
    const int row = bodies_->currentRow();
    for (const auto& body : workspace_.session_.ListBodies()) {
        preview.removedBodyIds.push_back(body.id);
    }
    for (std::size_t i = 0; i < changes_.bodies.size(); ++i) {
        if (row >= 0 && static_cast<std::size_t>(row) != i) {
            continue;
        }
        for (const auto& region : changes_.bodies[i].difference.extra) {
            preview.changes.push_back({kernel::BooleanOp::Fuse, region.shape});
        }
        for (const auto& region : changes_.bodies[i].difference.missing) {
            preview.changes.push_back({kernel::BooleanOp::Cut, region.shape});
        }
    }
    workspace_.viewport_->ShowPreview(preview);
}

void VersionComparison::Compare() {
    const bool isOlder = which_->currentIndex() == 0;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    changes_ = isOlder ? document::CompareVersions(*other_, workspace_.session_, workspace_.Unit())
                       : document::CompareVersions(workspace_.session_, *other_, workspace_.Unit());
    QGuiApplication::restoreOverrideCursor();
    const QSignalBlocker quiet(bodies_);
    bodies_->clear();
    values_->clear();
    for (const auto& body : changes_.bodies) {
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
        case Kind::Same: bodies_->addItem(DesktopWorkspace::tr("%1: the same").arg(name)); break;
        case Kind::Changed:
            bodies_->addItem(
                DesktopWorkspace::tr("%1: +%2, \u2212%3")
                    .arg(name, viewport::VolumeText(added, workspace_.Unit()), viewport::VolumeText(removed, workspace_.Unit())));
            break;
        case Kind::Added: bodies_->addItem(DesktopWorkspace::tr("%1: new").arg(name)); break;
        case Kind::Removed: bodies_->addItem(DesktopWorkspace::tr("%1: gone").arg(name)); break;
        case Kind::Unknown: bodies_->addItem(DesktopWorkspace::tr("%1: cannot be compared. %2").arg(name, QString::fromStdString(body.error))); break;
        }
    }
    for (const auto& value : changes_.values) {
        const QString what = QString::fromStdString(value.value.empty() ? value.what : value.what + ", " + value.value);
        const QString before = QString::fromStdString(value.before);
        const QString after = QString::fromStdString(value.after);
        if (value.isFeature) {
            values_->addItem(before.isEmpty() ? DesktopWorkspace::tr("%1: new").arg(what) : DesktopWorkspace::tr("%1: gone").arg(what));
            continue;
        }
        values_->addItem(before.isEmpty()  ? DesktopWorkspace::tr("%1: new, %2").arg(what, after)
                         : after.isEmpty() ? DesktopWorkspace::tr("%1: gone, was %2").arg(what, before)
                                           : DesktopWorkspace::tr("%1: %2 \u2192 %3").arg(what, before, after));
    }
    panel_.SetShown(values_, values_->count() > 0);
    CompareWritten(isOlder);
    summary_->setText(changes_.IsSame() && written_->count() == 0 ? DesktopWorkspace::tr("The two versions are the same.")
                                                                  : DesktopWorkspace::tr("Added (green): %1\nTaken away (red): %2")
                                                                        .arg(viewport::VolumeText(changes_.added, workspace_.Unit()),
                                                                             viewport::VolumeText(changes_.removed, workspace_.Unit())));
    Paint();
}

void VersionComparison::CompareWritten(bool isOlder) {
    using Change = mbd::AnnotationChange::Kind;
    const AnnotationModel theirs(*other_);
    const auto& ours = workspace_.commands_->annotations.Annotations();
    const auto& before = isOlder ? theirs : ours;
    const auto& after = isOlder ? ours : theirs;
    const QSignalBlocker quiet(written_);
    written_->clear();
    for (const auto& change : mbd::CompareAnnotations(before.set, before.part, after.set, after.part)) {
        const QString was = QString::fromStdString(change.was).simplified();
        const QString is = QString::fromStdString(change.is).simplified();
        auto* line = new QListWidgetItem(change.kind == Change::Added       ? DesktopWorkspace::tr("New: %1").arg(is)
                                         : change.kind == Change::Removed   ? DesktopWorkspace::tr("Gone: %1").arg(was)
                                         : change.kind == Change::Elsewhere ? DesktopWorkspace::tr("On another face: %1").arg(is)
                                                                            : DesktopWorkspace::tr("%1 \u2192 %2").arg(was, is),
                                         written_);
        line->setData(Qt::UserRole, isOlder ? change.after : change.before);
    }
    panel_.SetShown(written_, written_->count() > 0);
}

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
    VersionComparison(*this, file, other).Run();
}

} // namespace spark3d::ui::desktop
